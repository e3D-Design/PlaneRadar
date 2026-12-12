#include "weather_display.h"
#include "menu_surface.h"
#include "../services/weather.h"
#include "../services/time_service.h"
#include <Arduino.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
namespace ui::weatherDisplay {
namespace w=services::weather;
namespace {
struct C {LGFX_Sprite& f;int n;uint16_t bg,fg,dim,red,blue,gold;
 C(LGFX_Sprite& s):f(s),n(s.width()),bg(tft.color565(8,10,11)),fg(tft.color565(238,237,229)),dim(tft.color565(151,159,161)),red(tft.color565(185,48,42)),blue(tft.color565(118,174,214)),gold(tft.color565(224,190,103)){}
 int q(float x){return int(lroundf(x*n/360.f));}
 void text(const char* s,int x,int y,int size,int maxw,uint16_t color){menuSurface::text(f,s,x,y,size,maxw,color,bg);}
 void line(float x,float y,float a,float b,uint16_t col){f.drawLine(q(x),q(y),q(a),q(b),col);}
 void disc(float x,float y,float r,uint16_t col){f.fillCircle(q(x),q(y),std::max(1,q(r)),col);}
 void circle(float x,float y,float r,uint16_t col){f.drawCircle(q(x),q(y),q(r),col);}
 void rect(float x,float y,float a,float b,uint16_t col){f.fillRect(q(x),q(y),std::max(1,q(a)),std::max(1,q(b)),col);}
 void polar(float cx,float cy,float r,float a,float& x,float& y){float rad=a*0.01745329252f;x=cx+r*sinf(rad);y=cy-r*cosf(rad);}
 void tick(float cy,float r1,float r2,float a,uint16_t color){float x,y,u,v;polar(180,cy,r1,a,x,y);polar(180,cy,r2,a,u,v);line(x,y,u,v,color);}
 void needle(float cy,float r,float a){float x,y,l,m,p,z;polar(180,cy,r,a,x,y);polar(180,cy,6,a-90,l,m);polar(180,cy,6,a+90,p,z);f.fillTriangle(q(x),q(y),q(l),q(m),q(p),q(z),red);disc(180,cy,9,dim);disc(180,cy,5,bg);}
 void icon(int code,float x,float y,float s){int t=w::category(code);auto d=[&](float a,float b,float r,uint16_t col){disc(x+a*s,y+b*s,r*s,col);};auto l=[&](float a,float b,float p,float z,uint16_t col){line(x+a*s,y+b*s,x+p*s,y+z*s,col);};if(t<0){line(x-8*s,y,x+8*s,y,dim);return;}if(t==0||code==1||code==2){float sx=t==0?0:-7,sy=t==0?0:-6;d(sx,sy,7,gold);for(int i=0;i<8;++i){float a=i*.785398f;l(sx+9*sinf(a),sy+9*cosf(a),sx+13*sinf(a),sy+13*cosf(a),gold);}if(t==0)return;}if(t==2){for(int i=-1;i<=1;++i)l(-12,i*5,12,i*5,dim);return;}d(-8,0,6,dim);d(0,-5,9,dim);d(9,0,7,dim);rect(x-9*s,y,18*s,5*s,dim);if(t==3||t==5)for(int i=-1;i<=1;++i)l(i*7+1,8,i*7-2,13,blue);if(t==4)for(int i=-1;i<=1;++i){l(i*7-2,10,i*7+2,10,fg);l(i*7,8,i*7,12,fg);}if(t==5){l(2,-1,-2,7,gold);l(-2,7,3,7,gold);l(3,7,-1,15,gold);}}
};
// Full-size analogue instruments, using the same virtual 360 px canvas as the clock.
// Keep source attribution and stale-data warning inside the dial, never a footer panel.
void fullGauge(C& c,int page,const w::View& view){
 const auto& d=view.data;
 c.circle(180,180,164,c.dim);
 if(page==2){
  for(int i=0;i<36;++i){const float a=i*10.f;const bool major=i%3==0;c.tick(180,major?145:152,160,a,major?c.fg:c.dim);if(major)c.tick(180,145,160,a+.45f,c.fg);}
  static const char* dirs[]={"N","NO","O","SO","S","SW","W","NW"};
  for(int i=0;i<8;++i){float x,y;c.polar(180,180,126,i*45.f,x,y);c.text(dirs[i],int(x),int(y),i%2?1:2,58,c.fg);}
  c.text("WIND",180,108,1,100,c.dim);
  if(std::isfinite(d.direction)&&d.direction>=0&&d.direction<=360)c.needle(180,112,d.direction);
  else c.text("--",180,180,2,80,c.dim);
 }else{
  for(int i=0;i<=40;++i){const float a=-135+i*6.75f;const bool major=i%5==0;c.tick(180,major?140:151,160,a,major?c.fg:c.dim);if(major)c.tick(180,140,160,a+.45f,c.fg);}
  for(int i=0;i<5;++i){float x,y;char b[12];c.polar(180,180,119,-135+i*67.5f,x,y);snprintf(b,sizeof(b),"%d",960+i*20);c.text(b,int(x),int(y),1,78,c.fg);}
  c.text("BAROMETER",180,112,1,170,c.dim);
  c.text("hPa / MSL",180,240,1,140,c.fg);
  if(std::isfinite(d.pressure)&&d.pressure>=960&&d.pressure<=1040)c.needle(180,133,-135+(d.pressure-960)*3.375f);
  else if(std::isfinite(d.pressure))c.text("AUSSER SKALA",180,180,0,180,c.red);
  else c.text("--",180,180,2,80,c.dim);
 }
 const unsigned age=uint32_t(millis()-d.received)/60000u;
 if(!view.online||view.failed||age>=30)c.text("ALT",180,278,0,70,c.red);
 c.text("Open-Meteo",180,333,0,124,c.dim);
}
void number(char* out,size_t n,float v,const char* unit="",int precision=0){if(std::isfinite(v))snprintf(out,n,"%.*f%s",precision,v,unit);else snprintf(out,n,"--");}
}
void draw(LGFX_Sprite& f,int page,bool settings,int selection){C c(f);auto view=w::snapshot();const auto& d=view.data;
 if(settings){const char* labels[]={"Wetterabruf","Jetzt aktualisieren","Zurueck"};const char* vals[]={view.enabled?"EIN":"AUS",view.enabled?"Open-Meteo":"Wetter deaktiviert","Einstellungen"};menuSurface::draw(f,"WETTER",{labels[(selection+2)%3],""},{labels[selection],vals[selection]},{labels[(selection+1)%3],""},selection,3,false);return;}
 f.fillScreen(c.bg);c.circle(180,180,175,tft.color565(52,57,59));c.circle(180,180,169,tft.color565(25,29,30));
 if(d.valid&&(page==2||page==3)){fullGauge(c,page,view);return;}
 static const char* titles[]={"WETTER AKTUELL","7-TAGE-PROGNOSE","WIND","BAROMETER"};c.text(titles[page],180,42,1,190,c.fg);
 if(!d.valid){c.text(!view.enabled?"WETTER AUS":!view.online?"WLAN OFFLINE":!services::clocktime::valid()?"WARTE AUF UHRZEIT":view.failed?"ABRUF FEHLGESCHLAGEN":"WETTER WIRD GELADEN",180,165,1,270,c.fg);c.text("Klick: Hauptmenue",180,199,0,250,c.dim);}
 else {char a[48],b[48];if(page==0){c.icon(d.code,180,97,2.4f);number(a,sizeof(a),d.temp," C",1);c.text(a,180,151,2,260,c.fg);c.text(w::condition(d.code),180,190,1,275,c.dim);c.line(65,211,295,211,c.dim);number(a,sizeof(a),d.pressure," hPa");c.text(a,110,239,1,126,c.fg);number(b,sizeof(b),d.wind," km/h");c.text(b,250,239,1,126,c.fg);c.text("MSL",110,263,0,100,c.dim);c.text(w::compass(d.direction),250,263,0,80,c.dim);number(a,sizeof(a),d.humidity," % Feuchte");c.text(a,180,288,0,220,c.fg);}
 else if(page==1){c.text("TAG   MAX/MIN C   NS%",180,73,0,210,c.dim);for(int i=0;i<7;++i){const auto& v=d.days[i];int y=103+i*27;snprintf(a,sizeof(a),"%.2s.%.2s",v.date+8,v.date+5);c.text(a,91,y,0,65,c.fg);c.icon(v.code,139,y,0.65f);number(a,sizeof(a),v.high);number(b,sizeof(b),v.low);char pair[32];snprintf(pair,sizeof(pair),"%s/%s",a,b);c.text(pair,198,y,0,87,c.fg);number(a,sizeof(a),v.rain,"%");c.text(a,267,y,0,56,c.blue);} }
 }
 char status[48];if(d.valid){unsigned age=uint32_t(millis()-d.received)/60000u;snprintf(status,sizeof(status),"%s %s | %u min",d.observed+11,!view.online||view.failed||age>=30?"ALT":"",age);}else snprintf(status,sizeof(status),"Drehen: Seite");c.text(status,180,313,0,180,view.failed?c.red:c.dim);c.text("Open-Meteo",180,332,0,145,c.dim);for(int i=0;i<4;++i)c.rect(157+i*13,344,8,2,i==page?c.red:c.dim);
}
}
