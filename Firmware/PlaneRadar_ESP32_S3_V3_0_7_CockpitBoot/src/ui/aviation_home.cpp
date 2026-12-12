#include "weather_display.h"
#include "../services/weather.h"
#include "../services/time_service.h"
#include "aviation_home.h"
#include "clock_face.h"
#include "instrument_menu.h"
#include "menu_surface.h"
#include "radar_range.h"
#include "../services/spotlight.h"
#include "../services/adsb_client.h"
#include "../services/flight_history.h"
#include "../services/wifi_setup.h"
#include <Arduino.h>
#include <WiFi.h>
#include <Preferences.h>
#include <lgfx/v1/lgfx_fonts.hpp>
#include <time.h>
#include <sys/time.h>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <algorithm>
namespace ui::aviation {
namespace sp=services::spotlight;
namespace {
Screen screen=Screen::Boot;
int mainIndex=0, settingsIndex=0,statsPage=0,weatherPage=0,weatherSelection=0;
int instrumentPage=0, groupIndex=0, carouselIndex=0, carouselDraft=0;
uint8_t rotationMode=0, rotationInterval=1; // manual / automatic / return to clock
bool carouselEditing=false;
uint32_t instrumentAt=0;
bool secondsHand=true, dateOn=true, night=false, startup=true;
uint32_t bootStart=0, warningAt=0;
bool warning=false;
const char* names[]={"Instrumente","Radar","Spotlight","Flugspuren","Statistik","Einstellungen"};
const char* details[]={"Uhr und Wetter","Live-Flugverkehr","Flugzeug auswaehlen","Historische Positionen","Seit dem Einschalten","Uhr / Wetter / System"};
const char* groupNames[]={"Uhr","Wetter","Instrumentenwechsel","System","Zurueck"};
const char* groupDetails[]={"Anzeige und Start","Abruf und Aktualisierung","Manuell / Automatisch","WLAN / Zeit / Info","Zum Hauptmenue"};
const char* rotationNames[]={"Manuell","Automatisch","Nur Uhr"};
const char* carouselNames[]={"Wechselmodus","Intervall","Zurueck"};
const char* settingNames[]={"Sekundenzeiger","Datum","Nachtmodus","Startanimation","Zurueck"};
constexpr float pi=3.14159265358979323846f;
struct SessionStats {unsigned count=0,peak=0;float maxSpeed=0;unsigned fixes=0;unsigned long lastBase=0;uint32_t lastPoll=0;} stats;
void save(){Preferences p;if(p.begin("aviationui",false)){p.putBool("seconds",secondsHand);p.putBool("date",dateOn);p.putBool("night",night);p.putBool("boot",startup);p.putUChar("rotation",rotationMode);p.putUChar("rotinterval",rotationInterval);p.end();}}
void leaveRadar(){instrumentMenu::close();sp::update(false);}
void enter(Screen s){if(radarScreen(screen))leaveRadar();screen=s;warning=false;if(s==Screen::ClockSettings)settingsIndex=0;if(s==Screen::WeatherSettings)weatherSelection=0;if(s==Screen::Settings)groupIndex=0;if(s==Screen::CarouselSettings){carouselIndex=0;carouselEditing=false;}if(s==Screen::Spotlight)sp::enterManual();}
void showInstrument(int page){instrumentPage=wrap(0,page,instrumentCount);weatherPage=std::max(0,instrumentPage-1);enter(instrumentPage==0?Screen::Clock:Screen::Weather);instrumentAt=millis();}
// All new screens use a virtual 360x360 coordinate system. Legacy radar remains 240 native.
struct Canvas {
 LGFX_Sprite& f;float scale;int ox,oy;
 explicit Canvas(LGFX_Sprite& sprite):f(sprite),scale(float(std::min(sprite.width(),sprite.height()))/360.f),ox((sprite.width()-std::min(sprite.width(),sprite.height()))/2),oy((sprite.height()-std::min(sprite.width(),sprite.height()))/2){}
 int q(float v){return int(lroundf(v*scale));} int x(float v){return ox+q(v);} int y(float v){return oy+q(v);}
 void circle(float r,uint16_t c){f.drawCircle(x(180),y(180),q(r),c);}
 void disc(float r,uint16_t c){f.fillCircle(x(180),y(180),q(r),c);}
 void line(float a,float b,float c,float d,uint16_t col){f.drawLine(x(a),y(b),x(c),y(d),col);}
 void rect(float a,float b,float w,float h,uint16_t c){f.fillRect(x(a),y(b),q(w),q(h),c);}
 void box(float a,float b,float w,float h,uint16_t c){f.fillRoundRect(x(a),y(b),q(w),q(h),std::max(1,q(5)),c);}
 void text(const char* txt,float a,float b,float size,uint16_t col,uint16_t bg){f.setFont(&fonts::Font0);f.setTextSize(std::max(1.f,size*scale));f.setTextDatum(textdatum_t::middle_center);f.setTextColor(col,bg);f.drawString(txt,x(a),y(b));}
 void polar(float r,float angle,float& a,float& b){float rad=angle*pi/180;a=180+r*sinf(rad);b=180-r*cosf(rad);}
 void tick(float r1,float r2,float angle,uint16_t c,int thick=1){float a,b,d,e;polar(r1,angle,a,b);polar(r2,angle,d,e);for(int i=0;i<thick;++i){float offset=(i-(thick-1)/2.f)/scale;float rad=angle*pi/180;line(a+offset*cosf(rad),b+offset*sinf(rad),d+offset*cosf(rad),e+offset*sinf(rad),c);}}
 void hand(float angle,float length,float width,float tail,uint16_t c,int shadow=0){float rad=angle*pi/180;float dx=sinf(rad),dy=-cosf(rad),px=cosf(rad),py=sinf(rad);float ax=180+shadow,ay=180+shadow;
  auto X=[&](float a,float b){return x(ax+dx*a+px*b);};auto Y=[&](float a,float b){return y(ay+dy*a+py*b);};
  f.fillTriangle(X(length,0),Y(length,0),X(length-21,width),Y(length-21,width),X(length-21,-width),Y(length-21,-width),c);
  f.fillTriangle(X(length-21,width),Y(length-21,width),X(length-21,-width),Y(length-21,-width),X(-tail,-width*.65f),Y(-tail,-width*.65f),c);
  f.fillTriangle(X(length-21,width),Y(length-21,width),X(-tail,-width*.65f),Y(-tail,-width*.65f),X(-tail,width*.65f),Y(-tail,width*.65f),c);
 }
};
uint16_t col(int r,int g,int b){return tft.color565(r,g,b);}
uint16_t black(){return col(8,10,11);} uint16_t white(){return col(238,237,229);} uint16_t red(){return col(185,48,42);} uint16_t muted(){return col(142,151,154);} uint16_t panel(){return col(30,34,37);}
void base(Canvas& c){c.f.fillScreen(black());c.circle(175,col(52,57,59));c.circle(169,col(25,29,30));}
void boot(Canvas& c){
 const uint32_t elapsed=millis()-bootStart;
 if(drawBootFace(c.f,elapsed,night,dateOn,secondsHand))return;
 base(c);menuSurface::text(c.f,"e-3D",180,166,2,210,white(),black());menuSurface::text(c.f,"AVIATION INSTRUMENTS",180,207,0,240,muted(),black());
 c.rect(104,271,152,3,panel());c.rect(104,271,152*std::min(1.f,elapsed/float(kBootDurationMs)),3,red());
}
void clock(Canvas& c){
 if(drawClockFace(c.f,night,dateOn,secondsHand))return;
 // Legacy fallback if the PSRAM allocation fails.
 c.f.fillScreen(black());c.disc(177,col(35,38,40));c.disc(170,col(5,6,7));c.disc(164,black());c.circle(163,col(42,45,46));
 const uint16_t fg=night?col(181,83,70):white(),dim=night?col(131,60,52):muted();
 for(int i=0;i<60;++i)c.tick(i%5==0?145:153,160,i*6.f,i%15==0?red():fg,i%5==0?std::max(2,c.q(4)):std::max(1,c.q(2)));
 for(int i=0;i<12;++i){float a,b;c.polar(124,i*30.f,a,b);char num[4];snprintf(num,sizeof(num),"%d",i?i:12);c.text(num,a,b,4.0f,fg,black());}
 c.text("LOCAL TIME",180,91,1.45f,dim,black());c.text("ALTIMETER",180,112,2.4f,fg,black());c.text("e-3D",180,284,2,red(),black());
 timeval tv{};gettimeofday(&tv,nullptr);tm local{};bool valid=services::clocktime::validEpoch(tv.tv_sec)&&localtime_r(&tv.tv_sec,&local)!=nullptr;
 if(!valid){c.text("TIME NOT SET",180,171,2.4f,fg,black());c.text("Web: /time",180,196,2.0f,dim,black());return;}
 if(dateOn){static const char* days[]={"SUN","MON","TUE","WED","THU","FRI","SAT"};char date[16];snprintf(date,sizeof(date),"%s %02d",days[local.tm_wday],local.tm_mday);c.box(143,234,74,27,panel());c.text(date,180,247,1.8f,fg,panel());}
 float ha=hourAngle(local.tm_hour,local.tm_min,local.tm_sec),ma=minuteAngle(local.tm_min,local.tm_sec);
 c.hand(ha,90,10,14,0,3);c.hand(ma,139,5.5f,18,0,3);c.hand(ha,90,10,14,fg);c.hand(ma,139,5.5f,18,fg);
 if(secondsHand){float a,b,d,e;float angle=(local.tm_sec+tv.tv_usec/1000000.f)*6;c.polar(147,angle,a,b);c.polar(-25,angle,d,e);c.line(a,b,d,e,red());}
 c.f.fillCircle(c.x(180),c.y(180),c.q(13),0);c.f.fillCircle(c.x(180),c.y(180),c.q(10),col(53,57,58));
}
void menu(Canvas& c){
 int a=wrap(mainIndex,-1,entryCount),b=wrap(mainIndex,1,entryCount);
 menuSurface::draw(c.f,"HAUPTMENUE",{names[a],details[a]},{names[mainIndex],details[mainIndex]},{names[b],details[b]},mainIndex,entryCount,false,warning&&millis()-warningAt<3000?"WLAN ERFORDERLICH":nullptr);
}
void settings(Canvas& c){
 const bool vals[]={secondsHand,dateOn,night,startup};int a=wrap(settingsIndex,-1,5),b=wrap(settingsIndex,1,5);
 const char* v=settingsIndex==4?"Einstellungen":vals[settingsIndex]?"EIN":"AUS";
 menuSurface::draw(c.f,"UHR EINSTELLEN",{settingNames[a],""},{settingNames[settingsIndex],v},{settingNames[b],""},settingsIndex,5,false,nullptr,settingsIndex==4?"KLICK: ZURUECK":"KLICK: UMSCHALTEN");
}
void groupMenu(Canvas& c){
 int a=wrap(groupIndex,-1,5),b=wrap(groupIndex,1,5);
 menuSurface::draw(c.f,"EINSTELLUNGEN",{groupNames[a],""},{groupNames[groupIndex],groupDetails[groupIndex]},{groupNames[b],""},groupIndex,5,false);
}
void carouselMenu(Canvas& c){
 int a=wrap(carouselIndex,-1,3),b=wrap(carouselIndex,1,3);char v[40];
 if(carouselIndex==0)snprintf(v,sizeof(v),"%s",rotationNames[carouselEditing?carouselDraft:rotationMode]);
 else if(carouselIndex==1)snprintf(v,sizeof(v),"%u s",rotationSeconds[carouselEditing?carouselDraft:rotationInterval]);
 else snprintf(v,sizeof(v),"Einstellungen");
 menuSurface::draw(c.f,"INSTRUMENTE",{carouselNames[a],""},{carouselNames[carouselIndex],v},{carouselNames[b],""},carouselIndex,3,carouselEditing,nullptr,carouselEditing?"KLICK: SPEICHERN":carouselIndex==2?"KLICK: ZURUECK":"KLICK: AENDERN");
}
void system(Canvas& c){
 base(c);auto line=[&](const char* t,int y,int size,uint16_t fg){menuSurface::text(c.f,t,180,y,size, y>290?190:260,fg,black());};
 bool connected=WiFi.status()==WL_CONNECTED;line("SYSTEM",48,2,white());line(connected?"WLAN VERBUNDEN":"WLAN OFFLINE",94,1,connected?white():red());
 if(connected){String ip=WiFi.localIP().toString();line(ip.c_str(),125,1,white());line("plane-radar.local:8080",160,0,muted());line("/time",181,1,white());}
 else if(wifiConfigPortalActive()){line("PlaneRadar-Setup",126,1,white());line("AP-Passwort:",154,0,muted());line(wifiSetupPassword(),182,1,white());line("192.168.4.1",207,1,muted());}else line("Suche gespeicherte WLANs",155,0,muted());
 line(services::clocktime::valid()?"ZEIT GUELTIG":"ZEIT NICHT GESETZT",242,1,services::clocktime::valid()?white():red());line("V3.0.7 BOOT",273,0,muted());line("KLICK / HALTEN: ZURUECK",310,0,muted());
}
void statistics(Canvas& c){
 base(c);auto line=[&](const char* t,int y,int size,uint16_t fg){menuSurface::text(c.f,t,180,y,size,y>290?190:260,fg,black());};line("STATISTIK",48,2,white());char b[32];
 if(!statsPage){snprintf(b,sizeof(b),"%u",stats.count);line(b,114,2,white());line("AKTUELLE FLUGZEUGE",148,1,muted());snprintf(b,sizeof(b),"%u",stats.peak);line(b,213,2,white());line("MAX. GLEICHZEITIG",247,1,muted());}
 else{snprintf(b,sizeof(b),"%.0f km/h",stats.maxSpeed);line(b,114,2,white());line("HOECHSTE GESCHWINDIGKEIT",148,0,muted());snprintf(b,sizeof(b),"%u",stats.fixes);line(b,213,2,white());line("DATENAKTUALISIERUNGEN",247,0,muted());}
 line(statsPage?"2 / 2  SEIT START":"1 / 2  SEIT START",279,0,muted());line("DREHEN: SEITE",302,0,muted());line("KLICK / HALTEN: ZURUECK",320,0,muted());
}
}
void init(){setenv("TZ","CET-1CEST,M3.5.0,M10.5.0/3",1);tzset();Preferences p;if(p.begin("aviationui",true)){secondsHand=p.getBool("seconds",true);dateOn=p.getBool("date",true);night=p.getBool("night",false);startup=p.getBool("boot",true);rotationMode=p.getUChar("rotation",0);rotationInterval=p.getUChar("rotinterval",1);if(rotationMode>2)rotationMode=0;if(rotationInterval>3)rotationInterval=1;p.end();}bootStart=millis();instrumentAt=bootStart;instrumentPage=0;weatherPage=0;screen=startup?Screen::Boot:Screen::Clock;}
void finishBoot(){showInstrument(0);}
bool bootActive(){return screen==Screen::Boot;}
bool ownFrame(){return !radarScreen(screen);}
bool radarActive(){return radarScreen(screen);}
bool historyOnly(){return screen==Screen::History;}
bool allowSpotlight(){return (screen==Screen::Radar||screen==Screen::Spotlight||(screen==Screen::History&&sp::manual()))&&!instrumentMenu::active();}
unsigned frameIntervalUs(){return screen==Screen::Boot?40000u:screen==Screen::Clock?(secondsHand?50000u:200000u):(screen==Screen::Main||screen==Screen::ClockSettings||screen==Screen::Settings||screen==Screen::WeatherSettings||screen==Screen::CarouselSettings)?40000u:100000u;}
void goHome(){showInstrument(0);}
void input(int n,controls::Press press,bool connected){using controls::Press;
 if(screen==Screen::Boot)return;
 if(instrumentScreen(screen)){
   if(n)showInstrument(wrap(instrumentPage,n,instrumentCount));
   if(press==Press::Short)enter(Screen::Main);else if(press==Press::Long)goHome();return;
 }
 if(screen==Screen::Main){if(n)mainIndex=wrap(mainIndex,n,entryCount);if(press==Press::Long){showInstrument(instrumentPage);return;}if(press==Press::Short){Screen next=entries[mainIndex];if(radarScreen(next)&&!connected){warning=true;warningAt=millis();return;}if(next==Screen::Clock)showInstrument(instrumentPage);else enter(next);}return;}
 if(screen==Screen::Settings){if(n)groupIndex=wrap(groupIndex,n,5);if(press==Press::Long||(press==Press::Short&&groupIndex==4)){enter(Screen::Main);return;}if(press==Press::Short)enter(settingsEntries[groupIndex]);return;}
 // Return to the group with the same item focused.
 if(screen==Screen::ClockSettings){if(n)settingsIndex=wrap(settingsIndex,n,5);if(press==Press::Long||(press==Press::Short&&settingsIndex==4)){enter(Screen::Settings);groupIndex=0;return;}if(press==Press::Short){switch(settingsIndex){case 0:secondsHand=!secondsHand;break;case 1:dateOn=!dateOn;break;case 2:night=!night;break;case 3:startup=!startup;break;}save();}return;}
 if(screen==Screen::WeatherSettings){if(n)weatherSelection=wrap(weatherSelection,n,3);if(press==Press::Long||(press==Press::Short&&weatherSelection==2)){enter(Screen::Settings);groupIndex=1;return;}if(press==Press::Short){if(weatherSelection==0)services::weather::setEnabled(!services::weather::snapshot().enabled);else services::weather::refresh();}return;}
 if(screen==Screen::CarouselSettings){
   if(carouselEditing){if(n)carouselDraft=wrap(carouselDraft,n,carouselIndex==0?3:4);if(press==Press::Long)carouselEditing=false;else if(press==Press::Short){if(carouselIndex==0)rotationMode=carouselDraft;else rotationInterval=carouselDraft;save();carouselEditing=false;}return;}
   if(n)carouselIndex=wrap(carouselIndex,n,3);
   if(press==Press::Long||(press==Press::Short&&carouselIndex==2)){enter(Screen::Settings);groupIndex=2;return;}
   if(press==Press::Short){carouselDraft=carouselIndex==0?rotationMode:rotationInterval;carouselEditing=true;}return;
 }
 if(screen==Screen::System){if(press!=Press::None){enter(Screen::Settings);groupIndex=3;}return;}
 if(screen==Screen::Stats){if(n)statsPage=wrap(statsPage,n,2);if(press!=Press::None)enter(Screen::Main);return;}
 if(!connected){enter(Screen::Main);warning=true;warningAt=millis();return;}
 if(instrumentMenu::active()){if(n)instrumentMenu::turn(n);if(press==Press::Short)instrumentMenu::click();else if(press==Press::Long)instrumentMenu::back();instrumentMenu::poll();return;}
 if(sp::manual()){if(press==Press::Long){if(sp::active())sp::returnToRadar();else if(screen==Screen::Spotlight)enter(Screen::Main);else sp::exitManual();return;}if(n)sp::manualTurn(n);if(press==Press::Short)sp::manualClick();return;}
 if(press==Press::Long){enter(Screen::Main);return;}
 if(n){sp::returnToRadar();radar::rangeAdjust(n);}
 if(press==Press::Short){instrumentMenu::open(screen==Screen::History);}
}
void poll(bool connected){if(!connected&&radarActive()){enter(Screen::Main);warning=true;warningAt=millis();}uint32_t now=millis();if(instrumentScreen(screen)&&rotationMode&&uint32_t(now-instrumentAt)>=rotationSeconds[rotationInterval]*1000u){if(rotationMode==1)showInstrument(wrap(instrumentPage,1,instrumentCount));else if(instrumentPage!=0)goHome();else instrumentAt=now;}if(now-stats.lastPoll<500)return;stats.lastPoll=now;static services::adsb::Aircraft planes[services::adsb::kMaxAircraft];unsigned long base=0;unsigned n=services::adsb::snapshotAircraft(planes,services::adsb::kMaxAircraft,&base);stats.count=connected&&base&&now-base<30000?n:0;if(base&&base!=stats.lastBase&&connected){stats.lastBase=base;++stats.fixes;stats.peak=std::max(stats.peak,n);for(unsigned i=0;i<n;++i)if(std::isfinite(planes[i].gs_knots))stats.maxSpeed=std::max(stats.maxSpeed,planes[i].gs_knots*1.852f);}}
void draw(LGFX_Sprite& f){Canvas c(f);switch(screen){case Screen::Boot:boot(c);break;case Screen::Clock:clock(c);break;case Screen::Main:menu(c);break;case Screen::ClockSettings:settings(c);break;case Screen::System:system(c);break;case Screen::Stats:statistics(c);break;case Screen::Weather:weatherDisplay::draw(f,weatherPage,false,0);break;case Screen::Settings:groupMenu(c);break;case Screen::WeatherSettings:weatherDisplay::draw(f,0,true,weatherSelection);break;case Screen::CarouselSettings:carouselMenu(c);break;default:break;}f.setTextDatum(textdatum_t::top_left);}
}
