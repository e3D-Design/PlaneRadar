#include "menu_surface.h"
#include "menu_assets.h"
#include "clock_render_core.h"
#include <esp_heap_caps.h>
#include <lgfx/v1/lgfx_fonts.hpp>
#include <algorithm>
#include <cstring>
#include <cstdio>
namespace ui::menuSurface {
namespace {
using namespace menuAssets;
using aviation::clockRender::blend;
uint16_t* buffer=nullptr;
int q(int v,int n){return (v*n+180)/360;}
const Font& font(int n,int size){if(n==240)return size==2?f240_2:size==1?f240_1:f240_0;return size==2?f360_2:size==1?f360_1:f360_0;}
unsigned glyph(char c){unsigned k=static_cast<unsigned char>(c);return k>=32&&k<=126?k-32:unsigned('?' - 32);}
int width(const Font& ft,const char* s){int w=0;for(;*s;++s)w+=ft.widths[glyph(*s)];return w;}
uint16_t bg(){return tft.color565(8,10,11);}uint16_t fg(){return tft.color565(238,237,229);}uint16_t dim(){return tft.color565(151,159,161);}uint16_t red(){return tft.color565(185,48,42);}uint16_t panel(){return tft.color565(32,36,39);}
}
void text(LGFX_Sprite& f,const char* s,int x,int y,int size,int maxWidth,uint16_t color,uint16_t background){
 const int n=f.width();if(!s||!*s)return;
 if(!buffer)buffer=static_cast<uint16_t*>(heap_caps_malloc(360u*40u*2,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
 if(!buffer||(n!=240&&n!=360)||f.height()!=n){f.setFont(&fonts::Font0);f.setTextSize(size==2?2:1);f.setTextDatum(textdatum_t::middle_center);f.setTextColor(color,background);f.drawString(s,q(x,n),q(y,n));return;}
 char b[96];snprintf(b,sizeof(b),"%s",s);size=std::max(0,std::min(2,size));int maxw=q(maxWidth,n);
 while(size>0&&width(font(n,size),b)>maxw)--size;
 const Font& ft=font(n,size);size_t len=strlen(b);
 if(width(ft,b)>maxw){while(len>0&&width(ft,b)+width(ft,"...")>maxw)b[--len]=0;if(len+3<sizeof(b))strcat(b,"...");}
 int w=width(ft,b),h=ft.height;if(w<=0||w>maxw||w>360||h>40)return;
 std::fill_n(buffer,w*h,background);int start=0;
 for(const char* p=b;*p;++p){unsigned k=glyph(*p);int gw=ft.widths[k];const uint8_t* mask=ft.data+ft.offsets[k];for(int gy=0;gy<h;++gy)for(int gx=0;gx<gw;++gx){int a=gy*gw+gx;unsigned alpha=(a&1)?mask[a/2]&15:mask[a/2]>>4;if(alpha)buffer[gy*w+start+gx]=blend(background,color,alpha*17); }start+=gw;}
 f.pushImage(q(x,n)-w/2,q(y,n)-h/2,w,h,reinterpret_cast<const lgfx::rgb565_t*>(buffer));f.waitDMA();
}
void draw(LGFX_Sprite& f,const char* title,const Row& previous,const Row& focus,const Row& next,int index,int count,bool editing,const char* notice,const char* action){
 const int n=f.width();const auto X=[&](int a){return q(a,n);};const uint16_t b=bg(),p=panel();f.fillScreen(b);f.drawCircle(X(180),X(180),X(175),tft.color565(52,57,59));f.drawCircle(X(180),X(180),X(169),tft.color565(25,29,30));
 text(f,"e-3D INSTRUMENTS",180,42,0,180,dim(),b);text(f,editing?"WERT AENDERN":title,180,68,1,245,fg(),b);
 text(f,previous.label,180,111,1,278,dim(),b);text(f,next.label,180,249,1,278,dim(),b);
 f.fillRoundRect(X(25),X(140),X(310),X(80),X(7),p);
 f.fillRect(X(39),X(151),std::max(1,X(3)),X(58),red());
 text(f,focus.label,180,166,2,270,fg(),p);text(f,focus.value,180,198,1,264,editing? tft.color565(255,154,117):dim(),p);
 char pos[24];snprintf(pos,sizeof(pos),"%d / %d",index+1,count);text(f,pos,180,278,0,120,dim(),b);
 text(f,notice?notice:action?action:editing?"KLICK: SPEICHERN":"DREHEN / KLICK",180,301,0,225,notice?red():fg(),b);
 text(f,editing?"HALTEN: ABBRUCH":"HALTEN: ZURUECK",180,320,0,190,dim(),b);f.setTextDatum(textdatum_t::top_left);
}
}
