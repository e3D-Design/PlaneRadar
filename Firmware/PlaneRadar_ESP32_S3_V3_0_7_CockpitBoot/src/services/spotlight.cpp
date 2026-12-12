#include "spotlight.h"
#include "time_service.h"
#include "spotlight_jpeg_format.h"
#include "target_selection.h"
#include "spotlight_ca.h"
#include "radar_location.h"
#include "../ui/radar_range.h"
#include <Preferences.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <ctime>

namespace services::spotlight {
namespace {
constexpr size_t kMetaLimit=8192, kJpegLimit=96*1024;
constexpr uint32_t kMinRequestMs=18000;
Settings cfg;
SemaphoreHandle_t lock=nullptr;
struct Job {char hex[8]={}, contact[161]={}; uint32_t generation=0;};
Job pending;
Photo ready;
uint32_t finishedGen=0;
char finishedStatus[64]={};
char workerDiagnostic[192]="NO REQUEST COMPLETED";
uint32_t workerDiagSeq=0, seenDiagSeq=0;
char lastDiagnostic[192]="NO REQUEST COMPLETED";
uint32_t lastRequest=0, retryDelay=kMinRequestMs, acceptedGen=0;
bool requestedOnce=false;
// Producer-owned state; worker only sees copied jobs and publishes one result.
adsb::Aircraft target{};
char previousHex[8]={};
char link[384]={},author[128]={},lastLink[384]={},lastAuthor[128]={},status[64]="NO PHOTO";
uint32_t gen=0, phaseStart=0, lastSelect=0;
bool showing=false, selectedValid=false, running=false, targetLive=false, manualMode=false;
bool waitingForClock=false; // producer-owned; pending job remains in worker queue
static adsb::Aircraft list[adsb::kMaxAircraft];
Photo incoming;
void freePhoto(Photo& p){if(p.jpeg)heap_caps_free(p.jpeg);p=Photo{};}
template<size_t N> void copy(char (&dst)[N],const char* src){snprintf(dst,N,"%s",src?src:"");}
bool hexValid(const char* s){if(strlen(s)!=6)return false;for(int i=0;i<6;i++)if(!((s[i]>='0'&&s[i]<='9')||(s[i]>='a'&&s[i]<='f')||(s[i]>='A'&&s[i]<='F')))return false;return true;}
bool urlAllowed(const char* url,bool image){if(!url||strncmp(url,"https://",8)||strlen(url)>=384)return false;const char* h=url+8;const char* slash=strchr(h,'/');if(!slash)return false;size_t len=slash-h;for(const char* p=h;*p;++p)if((unsigned char)*p<=32||*p=='\\'||*p=='"'||*p=='\'')return false;
 const char* domain=image?".plnspttrs.net":"www.planespotters.net";size_t n=strlen(domain);if(!image)return len==n&&!strncmp(h,domain,n);if(len<=n||strncmp(slash-n,domain,n))return false;for(const char* p=h;p<slash;++p)if(!((*p>='a'&&*p<='z')||(*p>='0'&&*p<='9')||*p=='-'||*p=='.'))return false;return true;}
float km(const adsb::Aircraft& a){const double lat=location::lat(),lon=location::lon();double dx=(a.lon-lon)*111.195*cos(lat*0.0174532925199433),dy=(a.lat-lat)*111.195;return float(sqrt(dx*dx+dy*dy));}
class LimitedSink:public Stream {
 public: LimitedSink(uint8_t* p,size_t cap):data(p),limit(cap){}
 size_t write(uint8_t b) override{return write(&b,1);}
 size_t write(const uint8_t* b,size_t n) override {if(n>limit-used){overflow=true;return 0;}memcpy(data+used,b,n);used+=n;return n;}
 int available() override{return 0;} int read() override{return -1;} int peek() override{return -1;} void flush() override{}
 uint8_t* data;size_t limit,used=0;bool overflow=false;
};
// No redirects, no insecure fallback, no cookies, no local location or device ID in request.
int get(const char* url,const char* contact,uint8_t* dst,size_t capacity,size_t& len,bool image){
 len=0;
 WiFiClientSecure client;client.setCACert(kSpotlightCA);client.setHandshakeTimeout(5);
 HTTPClient http;http.setConnectTimeout(3500);http.setTimeout(3500);http.setReuse(false);http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
 String agent="PlaneRadar/2.8.2";if(*contact){agent+=" (";agent+=contact;agent+=")";}
 if(!http.begin(client,url))return -1;
 http.setUserAgent(agent);http.addHeader("Accept",image?"image/jpeg":"application/json");http.addHeader("Accept-Encoding","identity");int code=http.GET();if(code==200){int size=http.getSize();if(size>0&&size_t(size)>capacity)code=-2;else{LimitedSink sink(dst,capacity);int got=http.writeToStream(&sink);if(got<0||sink.overflow||!sink.used||(size>=0&&sink.used!=size_t(size)))code=-3;else len=sink.used;}}http.end();Serial.printf("SPOTLIGHT %s: HTTP=%d bytes=%u\n",image?"IMAGE":"API",code,unsigned(len));return code;
}
void clearSelection(){++gen;waitingForClock=false;selectedValid=false;showing=false;targetLive=false;freePhoto(incoming);link[0]=author[0]=0;copy(status,"NO PHOTO");if(lock){xSemaphoreTake(lock,portMAX_DELAY);acceptedGen=0;pending=Job{};freePhoto(ready);finishedGen=0;xSemaphoreGive(lock);}}
void beginRadar(){clearSelection();phaseStart=millis();lastSelect=phaseStart-1000;running=true;}
void requestPhoto(){if(!cfg.photos||!validContact(cfg.contact)||!lock||!hexValid(target.hex)){copy(status,cfg.photos?"PHOTO NOT AVAILABLE":"PHOTOS OFF");return;}waitingForClock=!clocktime::valid();Job j;copy(j.hex,target.hex);copy(j.contact,cfg.contact);j.generation=gen;xSemaphoreTake(lock,portMAX_DELAY);acceptedGen=j.generation;pending=j;const bool throttled=requestedOnce&&millis()-lastRequest<retryDelay;xSemaphoreGive(lock);copy(status,waitingForClock?"PHOTO WAIT / TIME SYNC":throttled?"PHOTO WAIT / RATE LIMIT":"PHOTO QUEUED");if(waitingForClock)Serial.println("SPOTLIGHT queued: waiting for system clock");}
bool selectTarget(){unsigned long fetched=0;size_t n=adsb::snapshotAircraft(list,adsb::kMaxAircraft,&fetched);if(!fetched||millis()-fetched>30000)return false;size_t candidates[adsb::kMaxAircraft], count=0;for(size_t i=0;i<n;++i){if(!hexValid(list[i].hex)||!std::isfinite(list[i].lat)||!std::isfinite(list[i].lon))continue;if(km(list[i])<=ui::radar::rangeCurrent().outer_km)candidates[count++]=i;}if(!count)return false;
 // Avoid immediate repeat if there is another target, even in random mode.
 if(count>1)for(size_t i=0;i<count;++i)if(!strcmp(list[candidates[i]].hex,previousHex)){candidates[i]=candidates[--count];break;}
 size_t pick=0;if(cfg.selection==1){for(size_t i=1;i<count;++i)if(km(list[candidates[i]])<km(list[candidates[pick]]))pick=i;}else if(cfg.selection==2){bool found=false;for(size_t i=0;i<count;++i){const char* x=list[candidates[i]].hex;if(strcmp(x,previousHex)>0&&(!found||strcmp(x,list[candidates[pick]].hex)<0)){pick=i;found=true;}}if(!found)for(size_t i=1;i<count;++i)if(strcmp(list[candidates[i]].hex,list[candidates[pick]].hex)<0)pick=i;}else pick=esp_random()%count;
 target=list[candidates[pick]];selectedValid=true;targetLive=true;requestPhoto();return true;}
void refreshTarget(){targetLive=false;unsigned long fetched=0;size_t n=adsb::snapshotAircraft(list,adsb::kMaxAircraft,&fetched);if(!fetched||millis()-fetched>30000)return;for(size_t i=0;i<n;++i)if(!strcmp(list[i].hex,target.hex)){target=list[i];targetLive=km(target)<=ui::radar::rangeCurrent().outer_km;return;}}
// Manual selection uses a fresh snapshot and only contacts within the current
// outer ring. Keep the chosen ICAO even when it disappears; never silently
// switch a tracked target to a different aircraft.
void manualSelect(int steps){
 unsigned long fetched=0;size_t n=adsb::snapshotAircraft(list,adsb::kMaxAircraft,&fetched);
 targetLive=false;
 if(!fetched||millis()-fetched>30000)return;
 size_t count=0;
 for(size_t i=0;i<n;++i){
   const auto& a=list[i];
   if(!hexValid(a.hex)||!std::isfinite(a.lat)||!std::isfinite(a.lon)||km(a)>ui::radar::rangeCurrent().outer_km)continue;
   if(a.pos_age_ms>30000u||uint32_t(millis()-fetched)>30000u-a.pos_age_ms)continue;
   list[count++]=a;
 }
 std::sort(list,list+count,[](const adsb::Aircraft& a,const adsb::Aircraft& b){return strcmp(a.hex,b.hex)<0;});
 const int idx=targetSelection::choose(list,count,selectedValid?target.hex:"",steps);
 if(idx<0)return;
 target=list[idx];selectedValid=true;targetLive=true;
 if(steps)Serial.printf("TARGET selected %s | %s\n",target.hex,target.callsign);
}
void returnManual(){
 const auto saved=target;const bool had=selectedValid;
 clearSelection();target=saved;selectedValid=had;running=true;
 manualSelect(0);lastSelect=millis();
 Serial.println("TARGET radar");
}
Job takePending(){
 Job j;
 xSemaphoreTake(lock,portMAX_DELAY);
 if(pending.generation&&clocktime::valid()&&(!requestedOnce||millis()-lastRequest>=retryDelay)){
   j=pending;pending=Job{};requestedOnce=true;lastRequest=millis();
 }
 xSemaphoreGive(lock);
 return j;
}
bool jobAllowed(uint32_t generation){xSemaphoreTake(lock,portMAX_DELAY);bool allowed=acceptedGen==generation;xSemaphoreGive(lock);return allowed;}
}
bool validContact(const char* c){if(!c||strlen(c)<8||strlen(c)>160)return false;for(const char* p=c;*p;++p)if((unsigned char)*p<=32||(unsigned char)*p>=127||*p=='('||*p==')')return false;return (!strncmp(c,"https://",8)&&strlen(c)>12&&strchr(c+8,'.'))||(!strncmp(c,"mailto:",7)&&strchr(c+7,'@')&&strchr(strchr(c+7,'@'),'.'));}
void init(){lock=xSemaphoreCreateMutex();Preferences p;if(p.begin("spotlight",true)){if(p.getBytesLength("cfg")==sizeof(cfg))p.getBytes("cfg",&cfg,sizeof(cfg));p.end();}cfg.contact[sizeof(cfg.contact)-1]=0;if(cfg.radarSeconds<10||cfg.radarSeconds>60)cfg.radarSeconds=10;if(cfg.portraitSeconds<5||cfg.portraitSeconds>20)cfg.portraitSeconds=8;if(cfg.selection>2)cfg.selection=0;if(!validContact(cfg.contact))cfg.photos=false;}
const Settings& settings(){return cfg;}
bool save(const Settings& s){if(s.radarSeconds<10||s.radarSeconds>60||s.portraitSeconds<5||s.portraitSeconds>20||s.selection>2||(s.photos&&!validContact(s.contact)))return false;Preferences p;if(!p.begin("spotlight",false))return false;bool ok=p.putBytes("cfg",&s,sizeof(s))==sizeof(s);p.end();if(!ok)return false;cfg=s;manualMode=false;clearSelection();lastLink[0]=lastAuthor[0]=0;running=false;return true;}
void toggle(){Settings s=cfg;s.enabled=!s.enabled;if(save(s))Serial.printf("SPOTLIGHT enabled=%u\n",unsigned(s.enabled));}
void enterManual(){
 clearSelection();manualMode=true;running=true;phaseStart=lastSelect=millis();
 manualSelect(0);Serial.println("TARGET manual on");
}
void exitManual(){if(!manualMode)return;manualMode=false;beginRadar();Serial.println("TARGET manual off");}
void manualTurn(int steps){if(manualMode&&!showing&&steps){manualSelect(steps);lastSelect=millis();}}
void manualClick(){
 if(!manualMode)return;
 if(showing){returnManual();return;}
 manualSelect(0);lastSelect=millis();
 if(!selectedValid||!targetLive){Serial.println("TARGET no live aircraft");return;}
 showing=true;phaseStart=millis();requestPhoto();
 Serial.printf("TARGET portrait %s | photo=%s\n",target.hex,status);
}
bool manual(){return manualMode;}
bool hasTarget(){return selectedValid;}
void update(bool connected){
 if(!connected||(!cfg.enabled&&!manualMode)){if(running){clearSelection();running=false;}manualMode=false;return;}
 if(!running)beginRadar();
 const uint32_t now=millis();
 if(!manualMode&&!selectedValid&&!showing&&now-lastSelect>=1000){lastSelect=now;selectTarget();}
 if(waitingForClock&&clocktime::valid()){waitingForClock=false;copy(status,"PHOTO QUEUED");Serial.println("SPOTLIGHT: system clock valid; photo released");}
 if(lock){xSemaphoreTake(lock,portMAX_DELAY);if(seenDiagSeq!=workerDiagSeq){seenDiagSeq=workerDiagSeq;copy(lastDiagnostic,workerDiagnostic);}if(selectedValid&&finishedGen==gen){copy(status,finishedStatus);finishedGen=0;if(ready.generation==gen&&ready.jpeg){freePhoto(incoming);incoming=ready;ready=Photo{};copy(link,incoming.link);copy(author,incoming.author);}}xSemaphoreGive(lock);}
 if(manualMode){if(now-lastSelect>=500){lastSelect=now;manualSelect(0);}return;}
 if(selectedValid&&now-lastSelect>=1000){lastSelect=now;refreshTarget();}
 if(!showing&&now-phaseStart>=uint32_t(cfg.radarSeconds)*1000){if(selectedValid){refreshTarget();}if(selectedValid&&targetLive){showing=true;phaseStart=now;copy(previousHex,target.hex);Serial.printf("SPOTLIGHT portrait | photo=%s\n",status);}else beginRadar();}
 else if(showing&&now-phaseStart>=uint32_t(cfg.portraitSeconds)*1000){beginRadar();Serial.println("SPOTLIGHT radar");}}
void returnToRadar(){if(showing){if(manualMode){returnManual();return;}beginRadar();Serial.println("SPOTLIGHT radar (encoder)");}}
bool active(){return showing;}
bool live(){return targetLive;}
bool highlight(const char* hex){return running&&!showing&&selectedValid&&!strcmp(target.hex,hex)&&(manualMode?targetLive:millis()-phaseStart>=uint32_t(cfg.radarSeconds)*1000-1200);}
const adsb::Aircraft& selected(){return target;}
float distanceKm(){return km(target);}
uint32_t remainingMs(){uint32_t d=durationMs(),elapsed=millis()-phaseStart;return elapsed>=d?0:d-elapsed;}
uint32_t durationMs(){return uint32_t(cfg.portraitSeconds)*1000;}
uint32_t generation(){return gen;}
const char* photoStatus(){return status;}
const char* photoDiagnostic(){return lastDiagnostic;}
void recordDecodeFailed(const char* reason){snprintf(lastDiagnostic,sizeof(lastDiagnostic),"JPEG RECEIVED; DECODE FAILED: %s",reason);copy(status,"PHOTO DECODE FAILED");Serial.printf("SPOTLIGHT decode: FAILED | %s\n",reason);}
const char* originalLink(){return lastLink;}
const char* photographer(){return author;}
const char* lastPhotographer(){return lastAuthor;}
void recordDisplayed(const char* decoder){copy(lastLink,link);copy(lastAuthor,author);snprintf(lastDiagnostic,sizeof(lastDiagnostic),"PHOTO DECODED AND DISPLAYED (%s)",decoder);Serial.printf("SPOTLIGHT decode: OK | %s\n",decoder);}
Photo takePhoto(){Photo p=incoming;incoming=Photo{};return p;}
void fetchPending(){
 if(!lock)return;
 const Job j=takePending();
 if(!j.generation||!jobAllowed(j.generation))return;
 Serial.println("SPOTLIGHT request: started");
 Photo result;result.generation=j.generation;
 const char* msg="PHOTO META MEMORY";
 char detail[192]="metadata buffer allocation failed";
 int apiCode=0,imageCode=0;
 uint8_t* meta=static_cast<uint8_t*>(heap_caps_malloc(kMetaLimit,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
 if(meta){
   char url[96];snprintf(url,sizeof(url),"https://api.planespotters.net/pub/photos/hex/%s",j.hex);
   size_t len=0;
   apiCode=get(url,j.contact,meta,kMetaLimit,len,false);
   if(apiCode==200){
     JsonDocument filter;
     filter["photos"][0]["thumbnail"]["src"]=true;
     filter["photos"][0]["thumbnail_large"]["src"]=true;
     filter["photos"][0]["link"]=true;
     filter["photos"][0]["photographer"]=true;
     JsonDocument doc;
     if(deserializeJson(doc,meta,len,DeserializationOption::Filter(filter))){
       msg="PHOTO JSON ERROR";snprintf(detail,sizeof(detail),"API HTTP 200, JSON parse failed (%u bytes)",unsigned(len));
     }else{
       JsonVariantConst p=doc["photos"][0];
       const char* small=p["thumbnail"]["src"]|"";
       const char* large=p["thumbnail_large"]["src"]|"";
       const char* original=p["link"]|"",*who=p["photographer"]|"";
       if(!*small&&!*large){msg="NO PHOTO FOR AIRCRAFT";copy(detail,"API HTTP 200, no thumbnail returned");}
       else if(!urlAllowed(original,false)||!*who||strlen(who)>=sizeof(result.author)){
         msg="PHOTO CREDIT / LINK INVALID";copy(detail,"API HTTP 200, original link or photographer missing/invalid");
       }else if(!urlAllowed(small,true)&&!urlAllowed(large,true)){
         msg="PHOTO IMAGE URL REJECTED";copy(detail,"API HTTP 200, image URL not on approved HTTPS domain");
       }else{
         copy(result.author,who);copy(result.link,original);
         result.jpeg=static_cast<uint8_t*>(heap_caps_malloc(kJpegLimit,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
         if(!result.jpeg){msg="PHOTO IMAGE MEMORY";copy(detail,"JPEG buffer allocation failed");}
         else{
           const char* candidates[]={small,large};
           for(unsigned i=0;i<2;++i){
             const char* img=candidates[i];
             if(!urlAllowed(img,true)||(i&&strcmp(small,large)==0))continue;
             if(!jobAllowed(j.generation)){msg="PHOTO CANCELLED";copy(detail,"target changed before image download");break;}
             result.length=0;result.width=result.height=0;
             imageCode=get(img,"",result.jpeg,kJpegLimit,result.length,true);
             if(imageCode==200){
               const auto f=inspectJpeg(result.jpeg,result.length);
               const bool baseline=f.sof==0xc0, progressive=f.sof==0xc2;
               const char* why=f.error;
               if(!why&&(f.precision!=8||!(f.components==1||f.components==3)))why="unsupported precision/components";
               if(!why&&!baseline&&!progressive)why="unsupported SOF";
               if(!why&&progressive&&!kExtraJpegDecoder)why="progressive decoder missing (stb_image.h)";
               if(!why){
                 result.length=f.length;result.width=f.width;result.height=f.height;result.sof=f.sof;
                 msg="PHOTO READY";snprintf(detail,sizeof(detail),"API 200; IMAGE 200; SOF FF%02X; %ux%u; %u bytes",unsigned(f.sof),unsigned(f.width),unsigned(f.height),unsigned(f.length));
                 Serial.printf("SPOTLIGHT thumbnail %u: %s\n",i,detail);break;
               }
               msg=progressive&&!f.error&&!kExtraJpegDecoder?"PROGRESSIVE DECODER MISSING":"PHOTO JPEG FORMAT";
               snprintf(detail,sizeof(detail),"API 200; IMAGE 200; SOF FF%02X; %ux%u; precision %u; %u bytes; %s",unsigned(f.sof),unsigned(f.width),unsigned(f.height),unsigned(f.precision),unsigned(result.length),why);
               Serial.printf("SPOTLIGHT thumbnail %u: %s\n",i,detail);
             }
             else {msg=imageCode==403?"PHOTO IMAGE 403":imageCode==429?"PHOTO IMAGE RATE LIMIT":"PHOTO IMAGE HTTP ERROR";snprintf(detail,sizeof(detail),"API 200; IMAGE HTTP=%d",imageCode);}
             // No retries on authentication/rate limiting or transport failure; only try the other returned thumbnail if the image is absent or not decodable.
             if(imageCode!=200&&imageCode!=404&&imageCode!=-2)break;
           }
           if(strcmp(msg,"PHOTO READY")){freePhoto(result);}
         }
       }
     }
   }else{
     msg=apiCode==403?"PHOTO API 403":apiCode==429?"PHOTO RATE LIMIT":"PHOTO API HTTP ERROR";
     snprintf(detail,sizeof(detail),"API HTTP=%d (negative: client/transport/body error)",apiCode);
   }
   heap_caps_free(meta);
 }
 xSemaphoreTake(lock,portMAX_DELAY);
 retryDelay=(apiCode==429||imageCode==429)?120000u:(apiCode==403||imageCode==403)?300000u:kMinRequestMs;
 copy(workerDiagnostic,detail);++workerDiagSeq;
 if(acceptedGen==j.generation){freePhoto(ready);ready=result;finishedGen=j.generation;copy(finishedStatus,msg);}else freePhoto(result);
 xSemaphoreGive(lock);
 Serial.printf("SPOTLIGHT result: %s | %s\n",msg,detail);
}
}
