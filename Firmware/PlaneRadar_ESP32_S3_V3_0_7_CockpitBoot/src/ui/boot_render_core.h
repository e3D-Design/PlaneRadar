#pragma once
#include "clock_render_core.h"
#include "boot_logo_assets.h"
namespace ui::aviation::bootRender {
using namespace clockRender;
constexpr uint32_t kDurationMs=4200;
constexpr uint32_t kDialStartMs=2700;
constexpr uint32_t kLiveStartMs=4000;
inline float unit(float x){return std::max(0.f,std::min(1.f,x));}
inline float smooth(float x){x=unit(x);return x*x*(3.f-2.f*x);}
inline float window(uint32_t t,uint32_t a,uint32_t b){return unit((float(t)-float(a))/float(b-a));}
inline uint16_t tone(int r,int g,int b,float f){f=unit(f);return rgb(int(r*f+.5f),int(g*f+.5f),int(b*f+.5f));}
inline void segment(uint16_t* dst,int n,float angle,float r1,float r2,float halfWidth,uint16_t color){
 const float s=std::sin(angle*.01745329252f),c=std::cos(angle*.01745329252f),k=n/360.f,cx=n*.5f;
 Point p[]={{cx+k*(s*r1+c*halfWidth),cx+k*(-c*r1+s*halfWidth)}, {cx+k*(s*r2+c*halfWidth),cx+k*(-c*r2+s*halfWidth)}, {cx+k*(s*r2-c*halfWidth),cx+k*(-c*r2-s*halfWidth)}, {cx+k*(s*r1-c*halfWidth),cx+k*(-c*r1-s*halfWidth)}};
 polygon(dst,n,p,4,color);
}
inline void rect(uint16_t* dst,int n,float x,float y,float w,float h,uint16_t color){
 if(w<=0||h<=0)return;float k=n/360.f;Point p[]={{x*k,y*k},{(x+w)*k,y*k},{(x+w)*k,(y+h)*k},{x*k,(y+h)*k}};polygon(dst,n,p,4,color);
}
inline void logo(uint16_t* dst,int n,uint32_t t){
 const auto& a=n==240?bootAssets::logo240:bootAssets::logo360;
 const int x0=(n-a.w)/2,y0=int(n*176.f/360.f)-a.h/2;
 const float reveal=smooth(window(t,780,1500)),fade=smooth(window(t,780,1120))*(1-smooth(window(t,2390,2700)));
 for(int y=0;y<a.h;++y)for(int x=0;x<a.w;++x){int px=x0+x,py=y0+y;if(px<0||py<0||px>=n||py>=n)continue;uint32_t v=a.pixels[y*a.w+x];float cover=unit((reveal*(a.w+14)-x)/14.f)*fade;unsigned alpha=unsigned((v>>16)*cover+.5f);if(alpha)dst[py*n+px]=blend(dst[py*n+px],uint16_t(v),alpha);}
}
inline void brand(uint16_t* dst,int n,uint32_t t){
 std::fill_n(dst,size_t(n)*n,rgb(5,7,9));
 const float rise=smooth(window(t,70,380)),out=1-smooth(window(t,2430,2700)),reveal=window(t,100,1000),sweep=std::fmod(t*.30f,360.f);
 // Four outer rings, drawn as short antialiased tangential blocks.
 for(int i=0;i<120;++i){float a=i*3.f;float d=std::fmod(sweep-a+360.f,360.f);float glow=std::max(0.f,1.f-d/74.f);float appear=unit(reveal*123.f-i);float v=rise*out*appear;
   if(v<=0)continue;segment(dst,n,a,165,168,4.2f,tone(48+int(137*glow),55+int(0*glow),56,v));
   if(i%2==0){const bool major=i%10==0;segment(dst,n,a,major?145:154,161,major?1.8f:.8f,tone(major?225:112,major?224:128,major?216:130,v*(.55f+.45f*glow)));}
 }
 // Short inner radar sweep, kept outside the brand area. No actual status implied.
 for(int i=0;i<24;++i){float v=(1-i/24.f);segment(dst,n,sweep-i*2.7f,129,138,1.3f,tone(185,48,42,v*v*rise*out));}
 logo(dst,n,t);
 const float pf=smooth(window(t,350,690))*out;
 rect(dst,n,104,271,152,3,tone(52,58,60,pf));
 rect(dst,n,104,271,152*window(t,350,kDialStartMs),3,tone(185,48,42,pf));
 for(int i=0;i<3;++i)rect(dst,n,168+9*i,289,5,3,tone(185,48,42,pf*unit(window(t,300,2300)*3-i)));
}
inline float testAngle(uint32_t t){float p=window(t,kDialStartMs,kLiveStartMs);return p<.62f?360.f*smooth(p/.62f):360.f;}
inline void dial(uint16_t* dst,const uint16_t* original,int n,uint32_t t,bool night){
 const float appear=smooth(window(t,kDialStartMs,kDialStartMs+330));
 if(appear>=1)std::copy_n(original,size_t(n)*n,dst);else{unsigned alpha=unsigned(appear*255+.5f);for(size_t i=0;i<size_t(n)*n;++i)dst[i]=blend(rgb(5,7,9),original[i],alpha);}
 const float a=testAngle(t),fade=(1-smooth(window(t,3730,kLiveStartMs)))*appear;
 const uint16_t fg=night?rgb(184,91,78):rgb(231,229,219),r=rgb(181,46,46);
 // The needle sweep is deliberately a visual self-test, not a time reading.
 if(fade>0){hand(dst,n,-a,92,10,14,24,blend(rgb(5,7,9),fg,unsigned(255*fade)));hand(dst,n,a,140,5.3f,18,18,blend(rgb(5,7,9),fg,unsigned(255*fade)));hand(dst,n,a*2,149,1.35f,25,5,blend(rgb(5,7,9),r,unsigned(255*fade)));}
 disc(dst,n,n*.5f,n*.5f,13*n/360.f,tone(3,4,4,appear));disc(dst,n,n*.5f,n*.5f,10*n/360.f,tone(53,57,58,appear));
}
}
