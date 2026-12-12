#include "clock_face.h"
#include "clock_assets.h"
#include "clock_render_core.h"
#include "boot_render_core.h"
#include "aviation_nav.h"
#include "../services/time_service.h"
#include <esp_heap_caps.h>
#include <sys/time.h>
#include <time.h>
#include <cstdio>
#include <cstring>
namespace ui::aviation {
namespace {
using namespace clockRender;
using namespace clockAssets;
uint16_t *dial=nullptr,*work=nullptr;int cachedN=0;bool cachedNight=false,ready=false;
template<size_t N> bool unpack(const uint16_t (&a)[N],int n){return decode(a,N,dial,size_t(n)*n);}
bool prepare(int n,bool night){
 if(n!=240&&n!=360)return false;
 if(n!=cachedN||!dial||!work){if(dial)heap_caps_free(dial);if(work)heap_caps_free(work);dial=work=nullptr;cachedN=0;ready=false;
  dial=static_cast<uint16_t*>(heap_caps_malloc(size_t(n)*n*2,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));work=static_cast<uint16_t*>(heap_caps_malloc(size_t(n)*n*2,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
  if(!dial||!work){if(dial)heap_caps_free(dial);if(work)heap_caps_free(work);dial=work=nullptr;return false;}cachedN=n;}
 if(!ready||cachedNight!=night){ready=n==240?(night?unpack(dial240Night,n):unpack(dial240Day,n)):(night?unpack(dial360Night,n):unpack(dial360Day,n));cachedNight=night;}
 return ready;
}
void label(int n,const char* s,float x,float y,uint16_t color){if(n==240)glyphText(work,n,glyph240,chars,glyphW240,glyphH240,s,x,y,color);else glyphText(work,n,glyph360,chars,glyphW360,glyphH360,s,x,y,color);}
}
bool drawClockFace(LGFX_Sprite& f,bool night,bool dateOn,bool secondsHand){
 int n=f.width();if(f.height()!=n||!prepare(n,night))return false;
 memcpy(work,dial,size_t(n)*n*2);const uint16_t fg=night?rgb(184,91,78):rgb(231,229,219),dim=night?rgb(135,66,59):rgb(155,160,157),red=rgb(181,46,46);
 timeval tv{};gettimeofday(&tv,nullptr);tm local{};
 bool valid=services::clocktime::validEpoch(tv.tv_sec)&&localtime_r(&tv.tv_sec,&local)!=nullptr;
 if(valid){
  if(dateOn){static const char* days[]={"SUN","MON","TUE","WED","THU","FRI","SAT"};char b[16];snprintf(b,sizeof(b),"%s %02d",days[local.tm_wday],local.tm_mday);label(n,b,180,268,fg);}
  float fraction=tv.tv_usec/1000000.f,ha=hourAngle(local.tm_hour,local.tm_min,local.tm_sec)+fraction/120.f,ma=minuteAngle(local.tm_min,local.tm_sec)+fraction*.1f;
  hand(work,n,ha,92,10,14,24,0,3);hand(work,n,ma,140,5.3f,18,18,0,3);
  hand(work,n,ha,92,10,14,24,fg);hand(work,n,ma,140,5.3f,18,18,fg);
  if(secondsHand)hand(work,n,(local.tm_sec+fraction)*6.f,149,1.35f,25,5,red);
  disc(work,n,n*.5f,n*.5f,13*n/360.f,rgb(3,4,4));disc(work,n,n*.5f,n*.5f,10*n/360.f,rgb(53,57,58));
 }else{label(n,services::clocktime::enabled()?"TIME SYNC":"TIME NOT SET",180,171,fg);label(n,services::clocktime::enabled()?"WAITING FOR TIME":"WEB: /TIME",180,193,dim);}
 f.pushImage(0,0,n,n,reinterpret_cast<const lgfx::rgb565_t*>(work));f.waitDMA();return true;
}
bool drawBootFace(LGFX_Sprite& f,uint32_t elapsed,bool night,bool dateOn,bool secondsHand){
 if(elapsed>=bootRender::kLiveStartMs)return drawClockFace(f,night,dateOn,secondsHand);
 int n=f.width();if(f.height()!=n||!prepare(n,night))return false;
 if(elapsed<bootRender::kDialStartMs)bootRender::brand(work,n,elapsed);
 else{bootRender::dial(work,dial,n,elapsed,night);label(n,"SELF TEST",180,207,bootRender::tone(155,160,157,bootRender::smooth(bootRender::window(elapsed,2700,2980))*(1-bootRender::smooth(bootRender::window(elapsed,3730,4000)))));}
 f.pushImage(0,0,n,n,reinterpret_cast<const lgfx::rgb565_t*>(work));f.waitDMA();return true;
}

}
