#include "map_store.h"
#include "map_format.h"
#include "../ui/zoom_math.h"
#include "map_page.h"
#include "menu_page.h"
#include "radar_location.h"
#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <LittleFS.h>
#include <esp_system.h>
#include <esp_random.h>
#include <cstdio>
#include <cstring>
#include <esp_heap_caps.h>

namespace services::mapstore {
namespace {
constexpr char kTemp[]="/map.tmp";
constexpr char kMount[]="/littlefs";
constexpr char kPartition[]="spiffs";
WebServer server(8080);
File frame,upload;
Meta saved[4];
uint16_t* cachedPixels=nullptr;
int cachedIndex=-1;
unsigned activeTicks=0;
int activeIndex=-1;
uint8_t sampleXY[240];
uint32_t cacheRevision=0;
void invalidateCache(){cachedIndex=-1;activeIndex=-1;activeTicks=0; ++cacheRevision;}
bool mounted=false,running=false,frameOk=false,uploadOk=false,uploadReady=false;
size_t received=0;
char token[33]={};
String uploadError;
bool allowedHost(){
  // Refuse unknown Host values (including common DNS-rebinding requests).
  const String host=server.hostHeader();const String ip=WiFi.localIP().toString();
  return host=="plane-radar.local" || host=="plane-radar.local:8080" || host==ip || host==ip+":8080";
}
bool requireHost(){if(allowedHost())return true;server.send(403,"text/plain","Use plane-radar.local:8080 or the local device IP");return false;}

void paths(int i,char* final,char* backup){snprintf(final,24,"/map%u.prm",kRanges[i]);snprintf(backup,24,"/map%u.bak",kRanges[i]);}
// Validate the full file before using it. Header is little-endian PRM1.
bool validate(const char* path,Meta& m){
  m=Meta{};File f=LittleFS.open(path,"r");if(!f||f.size()!=kFileBytes)return false;
  uint8_t h[kHeaderBytes];if(f.read(h,sizeof(h))!=sizeof(h)||!parseHeader(h,m)){m=Meta{};return false;}
  uint8_t bytes[1024];uint32_t crc=0xffffffffu;size_t left=kPixelsBytes;
  while(left){const size_t n=left>sizeof(bytes)?sizeof(bytes):left;if(f.read(bytes,n)!=n){m=Meta{};return false;}crc=crcUpdate(crc,bytes,n);left-=n;}
  if((crc^0xffffffffu)!=m.crc){m=Meta{};return false;}return true;
}
void removeIfExists(const char* path){if(LittleFS.exists(path))LittleFS.remove(path);}
void recover(){
  invalidateCache();
  // Incomplete temp uploads are never made active. Restore backup after interrupted rename.
  removeIfExists(kTemp);
  for(int i=0;i<4;++i){char p[24],b[24];paths(i,p,b);Meta m;
    if(validate(p,m)&&m.range==kRanges[i]){saved[i]=m;removeIfExists(b);continue;}
    saved[i]=Meta{};
    if(validate(b,m)&&m.range==kRanges[i]){removeIfExists(p);if(LittleFS.rename(b,p))saved[i]=m;}
    else{removeIfExists(p);removeIfExists(b);}
  }
}
bool mount(bool allowFormat){if(mounted)return true;mounted=LittleFS.begin(allowFormat,kMount,4,kPartition);if(mounted)recover();return mounted;}
void cleanup(){if(upload)upload.close();if(mounted)removeIfExists(kTemp);uploadOk=false;uploadReady=false;received=0;}
void fail(const char* why){uploadError=why;cleanup();}
void uploadChunk(){
  HTTPUpload& u=server.upload();
  switch(u.status){
    case UPLOAD_FILE_START:
      cleanup();uploadError="";
      if(!allowedHost()){uploadError="Invalid Host";break;}
      if(!mounted){uploadError="Map storage not mounted";break;}
      if(LittleFS.totalBytes()-LittleFS.usedBytes()<kFileBytes+8192u){uploadError="Not enough free map storage";break;}
      upload=LittleFS.open(kTemp,"w");uploadOk=bool(upload);if(!uploadOk)uploadError="Cannot create temporary map";break;
    case UPLOAD_FILE_WRITE:
      if(!uploadOk)break;
      if(u.currentSize>kFileBytes-received){fail("Map exceeds expected size");break;}
      if(upload.write(u.buf,u.currentSize)!=u.currentSize){fail("Flash write failed");break;}
      received+=u.currentSize;break;
    case UPLOAD_FILE_END:
      if(uploadOk){upload.close();if(received==kFileBytes)uploadReady=true;else fail("Wrong map length");}break;
    case UPLOAD_FILE_ABORTED: fail("Upload aborted");break;
    default:break;
  }
}
void finishUpload(){
  if(!requireHost()){cleanup();return;}
  if(!uploadReady){server.send(400,"text/plain",uploadError.length()?uploadError:String("No complete map uploaded"));cleanup();return;}
  Meta m;if(!validate(kTemp,m)){fail("Invalid map header or CRC");server.send(400,"text/plain",uploadError);return;}
  int i=indexOf(m.range);char p[24],b[24];paths(i,p,b);endFrame();invalidateCache();
  // Preserve the last valid map until the new one has been fully written and verified.
  if(LittleFS.exists(b)){fail("Backup exists; restart before retrying");server.send(500,"text/plain",uploadError);return;}
  const bool had=LittleFS.exists(p);
  if(had&&!LittleFS.rename(p,b)){fail("Cannot preserve old map");server.send(500,"text/plain",uploadError);return;}
  if(!LittleFS.rename(kTemp,p)){
    if(had&&!LittleFS.rename(b,p))saved[i]=Meta{};
    fail("Cannot activate new map; old map retained if possible");server.send(500,"text/plain",uploadError);return;
  }
  saved[i]=m;removeIfExists(b);cleanup();server.send(200,"text/plain","Map saved");
}
void sendStatus(){
  if(!requireHost())return;
  const double lat=location::lat(),lon=location::lon();
  String json="{\"mounted\":";json+=(mounted?"true":"false");json+=",\"lat\":";json+=String(lat,6);json+=",\"lon\":";json+=String(lon,6);json+=",\"total\":";json+=String(mounted?LittleFS.totalBytes():0u);json+=",\"used\":";json+=String(mounted?LittleFS.usedBytes():0u);json+=",\"token\":\"";json+=token;json+="\",\"maps\":[";
  for(int i=0;i<4;++i){if(i)json+=',';json+="{\"range\":";json+=String(kRanges[i]);json+=",\"saved\":";json+=(saved[i].valid?"true":"false");json+=",\"lat\":";json+=String(saved[i].lat/1000000.0,6);json+=",\"lon\":";json+=String(saved[i].lon/1000000.0,6);json+=",\"match\":";json+=(matches(saved[i],lat,lon)?"true":"false");json+=",\"source\":\"";json+=saved[i].source;json+="\"}";}json+="]}";
  server.sendHeader("Cache-Control","no-store");server.send(200,"application/json",json);
}
}
void init(){
  // Never format at boot; explicit local UI action required for an unformatted partition.
  mount(false);
  uint32_t r[4];esp_fill_random(r,sizeof(r));snprintf(token,sizeof(token),"%08lx%08lx%08lx%08lx",(unsigned long)r[0],(unsigned long)r[1],(unsigned long)r[2],(unsigned long)r[3]);
  server.on("/",HTTP_GET,[]{if(!requireHost())return;server.sendHeader("Cache-Control","no-store");server.send_P(200,"text/html; charset=utf-8",kPage);});
  server.on("/status",HTTP_GET,sendStatus);
  server.on("/menu",HTTP_GET,[]{if(requireHost())menu::home(server);});
  server.on("/time",HTTP_GET,[]{if(requireHost())menu::timePage(server,token);});
  server.on((String("/time-auto/")+token).c_str(),HTTP_POST,[]{if(requireHost())menu::saveTimeAuto(server);});
  server.on((String("/time-save/")+token).c_str(),HTTP_POST,[]{if(requireHost())menu::saveTime(server);});
  server.on("/radar",HTTP_GET,[]{if(requireHost())menu::radar(server,token);});
  server.on("/spotlight",HTTP_GET,[]{if(requireHost())menu::spotlightPage(server,token);});
  server.on((String("/spotlight-save/")+token).c_str(),HTTP_POST,[]{if(requireHost())menu::saveSpotlight(server);});
  server.on("/wifi",HTTP_GET,[]{if(requireHost())menu::wifi(server,token);});
  server.on((String("/radar-save/")+token).c_str(),HTTP_POST,[]{if(requireHost())menu::saveRadar(server);});
  server.on((String("/wifi-save/")+token).c_str(),HTTP_POST,[]{if(requireHost())menu::saveWifi(server);});
  // Unpredictable per-boot action URLs prevent blind cross-origin form submissions.
  // This is a trusted-LAN interface, not authentication. Never forward port 8080.
  server.on((String("/init/")+token).c_str(),HTTP_POST,[]{if(!requireHost())return;if(mount(true))server.send(200,"text/plain","Map storage ready");else server.send(500,"text/plain","Cannot mount/initialize map partition");});
  server.on((String("/upload/")+token).c_str(),HTTP_POST,finishUpload,uploadChunk);
  server.on((String("/location/")+token).c_str(),HTTP_POST,[]{
    if(!requireHost())return;
    if(!server.hasArg("lat")||!server.hasArg("lon")){server.send(400,"text/plain","Missing coordinates");return;}
    const String lat=server.arg("lat"),lon=server.arg("lon");
    if(!location::saveFromStrings(lat.c_str(),lon.c_str())){server.send(400,"text/plain","Invalid coordinates");return;}
    wifiRefreshMenuLegacyParams();
    server.send(200,"text/plain","Location saved");
  });
  server.on((String("/clear/")+token).c_str(),HTTP_POST,[]{
    if(!requireHost())return;
    if(!mounted){server.send(400,"text/plain","Map storage not mounted");return;}
    endFrame();invalidateCache();cleanup();bool ok=true;
    for(int i=0;i<4;i++){char p[24],b[24];paths(i,p,b);removeIfExists(p);removeIfExists(b);saved[i]=Meta{};if(LittleFS.exists(p)||LittleFS.exists(b))ok=false;}
    if(!ok){recover();server.send(500,"text/plain","Some maps could not be deleted");return;}
    server.send(200,"text/plain","All saved maps removed");
  });
  Serial.printf("Map storage: %s; manager http://plane-radar.local:8080/\n",mounted?"mounted":"not mounted");
}
void loop(){
  if(WiFi.status()==WL_CONNECTED){if(!running){server.begin();running=true;}server.handleClient();}
  else if(running){server.stop();running=false;cleanup();}
}
void beginFrame(unsigned ticks,double lat,double lon){
  endFrame(); if(!mounted||ticks<10||ticks>50)return;
  // Use the smallest matching source which covers the requested area.
  int i=-1;for(int j=0;j<4;++j)if(kRanges[j]*2>=ticks&&matches(saved[j],lat,lon)){i=j;break;}
  if(i<0)return; // never stretch a smaller map beyond its real coverage
  if(cachedIndex!=i||!cachedPixels){
    if(!cachedPixels)cachedPixels=static_cast<uint16_t*>(heap_caps_malloc(kPixelsBytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    char p[24],b[24];paths(i,p,b);frame=LittleFS.open(p,"r");
    frameOk=bool(frame)&&frame.size()==kFileBytes;
    if(!frameOk){endFrame();return;}
    if(cachedPixels){
      invalidateCache();
      if(!frame.seek(kHeaderBytes)||frame.read(reinterpret_cast<uint8_t*>(cachedPixels),kPixelsBytes)!=kPixelsBytes){endFrame();return;}
      frame.close();cachedIndex=i;
    }else if(ticks!=kRanges[i]*2){endFrame();return;} // exact-range file fallback only
  }
  if(activeTicks!=ticks||activeIndex!=i){
    for(unsigned p=0;p<240;++p)sampleXY[p]=uint8_t(ui::radar::zoomSample(p,ticks,kRanges[i]*2));
    activeTicks=ticks;activeIndex=i;++cacheRevision;
  }
  frameOk=true;
}
void endFrame(){if(frame)frame.close();frameOk=false;}
bool frameAvailable(){return frameOk;}
uint32_t frameRevision(){return cacheRevision;}
bool readRows(unsigned y,unsigned rows,uint16_t* out){
  if(!out||y>=kHeight||rows==0||rows>kHeight-y)return false;
  const size_t n=size_t(rows)*kWidth*2, pos=kHeaderBytes+size_t(y)*kWidth*2;
  if(frameOk && cachedIndex>=0 && cachedPixels && !frame){
    if(activeTicks==kRanges[cachedIndex]*2){memcpy(out,cachedPixels+y*kWidth,n);return true;}
    for(unsigned row=0;row<rows;++row){const uint16_t* src=cachedPixels+unsigned(sampleXY[y+row])*kWidth;
      for(unsigned x=0;x<kWidth;++x)*out++=src[sampleXY[x]];}
    return true;
  }
  if(!frameOk||(frame.position()!=pos&&!frame.seek(pos))||frame.read(reinterpret_cast<uint8_t*>(out),n)!=n){memset(out,0,n);endFrame();return false;}return true;
}
}
