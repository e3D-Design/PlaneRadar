#include "spotlight_display.h"
#include "spotlight_jpeg.h"
#include "../services/spotlight.h"
#include "radar_range.h"
#include <lgfx/v1/lgfx_fonts.hpp>
#include <esp_heap_caps.h>
#include <algorithm>
#include <cstring>
#include <cmath>
namespace ui::spotlightDisplay {
namespace sp=services::spotlight;
namespace {
LGFX_Sprite photo(&tft);
bool allocated=false, hasPhoto=false;
uint32_t imageGeneration=0;
constexpr int W=216,H=216;
constexpr int PX=12,PY=12;
uint16_t bg(){return tft.color565(8,19,27);}
uint16_t mint(){return tft.color565(111,225,182);}
uint16_t dim(){return tft.color565(135,167,182);}
uint16_t panel(){return tft.color565(10,20,29);}
uint16_t linec(){return tft.color565(41,70,78);}
void text(LGFX_Sprite& f,const char* s,int x,int y,int maxw,uint16_t color,int size=1){
 char b[160];snprintf(b,sizeof(b),"%s",s&&*s?s:"--");f.setFont(&fonts::Font0);f.setTextSize(size);f.setTextDatum(textdatum_t::middle_center);f.setTextColor(color,panel());size_t n=strlen(b);if(f.textWidth(b)>maxw){while(n>3&&f.textWidth(b)>maxw-18)b[--n]=0;strcat(b,"...");}f.drawString(b,x,y);
}
void drawBand(LGFX_Sprite& f,int x,int y,int w,int h,uint16_t color){ f.fillRoundRect(x,y,w,h,8,color); }
const char* modelName(const char* type){
  struct Model{const char* code;const char* name;};
  static const Model models[]={
    {"A319","Airbus A319"},{"A320","Airbus A320"},{"A321","Airbus A321"},
    {"A19N","Airbus A319neo"},{"A20N","Airbus A320neo"},{"A21N","Airbus A321neo"},
    {"A332","Airbus A330-200"},{"A333","Airbus A330-300"},{"A339","Airbus A330-900"},
    {"A359","Airbus A350-900"},{"A35K","Airbus A350-1000"},{"A388","Airbus A380-800"},
    {"BCS1","Airbus A220-100"},{"BCS3","Airbus A220-300"},
    {"B737","Boeing 737-700"},{"B738","Boeing 737-800"},{"B739","Boeing 737-900"},
    {"B38M","Boeing 737 MAX 8"},{"B39M","Boeing 737 MAX 9"},
    {"B744","Boeing 747-400"},{"B748","Boeing 747-8"},{"B763","Boeing 767-300"},
    {"B772","Boeing 777-200"},{"B77L","Boeing 777-200LR"},{"B77W","Boeing 777-300ER"},
    {"B788","Boeing 787-8"},{"B789","Boeing 787-9"},{"B78X","Boeing 787-10"},
    {"E170","Embraer 170"},{"E175","Embraer 175"},{"E190","Embraer 190"},
    {"E195","Embraer 195"},{"E290","Embraer E190-E2"},{"E295","Embraer E195-E2"},
    {"CRJ9","Bombardier CRJ900"},{"CRJ7","Bombardier CRJ700"},
    {"AT76","ATR 72-600"},{"AT75","ATR 72-500"},{"DH8D","Dash 8 Q400"},
    {"C172","Cessna 172"},{"C182","Cessna 182"},{"PC12","Pilatus PC-12"},{"PC24","Pilatus PC-24"}
  };
  for(const auto& m:models)if(!strcmp(type,m.code))return m.name;
  return nullptr;
}
void silhouette(LGFX_Sprite& f){const auto c=tft.color565(58,103,116),bright=tft.color565(131,194,200);f.fillRoundRect(PX,PY,W,H,12,tft.color565(12,31,42));f.drawFastHLine(52,110,136,c);f.drawFastVLine(120,62,96,c);f.drawCircle(120,110,40,c);f.fillTriangle(120,74,111,136,129,136,bright);f.fillTriangle(120,98,62,120,178,120,bright);f.fillTriangle(120,132,99,148,141,148,bright);f.fillSmoothCircle(120,102,4,0xFFFF);}
}
void clear(){hasPhoto=false;imageGeneration=0;if(allocated){photo.deleteSprite();allocated=false;}}
void draw(LGFX_Sprite& f){
 if(imageGeneration!=sp::generation()){imageGeneration=sp::generation();hasPhoto=false;if(allocated)photo.fillScreen(bg());}
 auto p=sp::takePhoto();if(p.jpeg){if(p.generation==imageGeneration){if(!allocated){photo.setColorDepth(16);photo.setPsram(true);allocated=photo.createSprite(W,H)!=nullptr;}
 if(allocated){
   photo.fillScreen(bg());const char* reason="LovyanGFX baseline decode failed";
   if(p.sof==0xc0){float scale=std::max(float(W)/p.width,float(H)/p.height);int x=(W-int(p.width*scale))/2,y=(H-int(p.height*scale))/2;hasPhoto=photo.drawJpg(p.jpeg,p.length,x,y,W,H,0,0,scale,scale);if(hasPhoto)reason="LovyanGFX baseline";}
   if(!hasPhoto){photo.fillScreen(bg());hasPhoto=decodeExtraJpeg(photo,p.jpeg,p.length,reason);}
   if(hasPhoto)sp::recordDisplayed(reason);else sp::recordDecodeFailed(reason);
 }else sp::recordDecodeFailed("photo sprite allocation failed");}heap_caps_free(p.jpeg);}

 const auto& a=sp::selected();
 f.fillScreen(bg());
 f.drawCircle(120,120,117,tft.color565(34,68,75));
 f.drawCircle(120,120,115,tft.color565(18,38,47));
 if(hasPhoto){photo.pushSprite(&f,PX,PY);f.waitDMA();}else silhouette(f);
 
 // No title or callsign at the top: the photograph stays unobstructed.
 // Footer positions are inside the round display's conservative 112 px radius.
 if(hasPhoto){
   char credit[144];snprintf(credit,sizeof(credit),"(C) %s",sp::photographer());
   drawBand(f,24,135,192,16,panel());
   text(f,credit,120,143,180,dim());
 }else{
   drawBand(f,24,135,192,16,panel());
   text(f,!strcmp(sp::photoStatus(),"PHOTO READY")?"PHOTO DECODE FAILED":sp::photoStatus(),120,143,180,dim());
 }
 const char* model=*a.description?a.description:modelName(a.type);
 char aircraft[64];if(model)snprintf(aircraft,sizeof(aircraft),"%s",model);else snprintf(aircraft,sizeof(aircraft),"Type %s",*a.type?a.type:"--");
 drawBand(f,24,153,192,49,panel());
 text(f,aircraft,120,159,180,0xFFFF);
 char reg[48];snprintf(reg,sizeof(reg),"%s  |  %s",*a.registration?a.registration:"REG --",*a.type?a.type:a.hex);
 text(f,sp::live()?reg:"LAST SEEN / NOT LIVE",120,170,164,dim());
 f.drawFastHLine(46,176,148,linec());
 text(f,"ALT",68,183,42,dim());
 text(f,"SPD km/h",120,183,48,dim());
 text(f,"DIST",172,183,42,dim());
 char speed[20];if(a.gs_knots>0&&std::isfinite(a.gs_knots))snprintf(speed,sizeof(speed),"%.0f",a.gs_knots*1.852f);else snprintf(speed,sizeof(speed),"--");
 char dist[24];const bool mi=radar::useMiles();snprintf(dist,sizeof(dist),"%.1f%s",sp::distanceKm()*(mi?0.621371f:1.0f),mi?"mi":"km");
 text(f,a.alt,68,194,48,0xFFFF);
 text(f,speed,120,194,48,0xFFFF);
 text(f,dist,172,194,48,mint());
 if(sp::manual()){
   drawBand(f,68,205,104,14,panel());
   text(f,"Klick: Radar",120,212,98,mint());
 }else{
   const unsigned w=88u*std::min(sp::remainingMs(),sp::durationMs())/std::max<uint32_t>(1,sp::durationMs());
   f.fillRoundRect(76,210,88,3,1,tft.color565(40,66,74));if(w)f.fillRect(76,210,w,3,mint());
 }
}
}
