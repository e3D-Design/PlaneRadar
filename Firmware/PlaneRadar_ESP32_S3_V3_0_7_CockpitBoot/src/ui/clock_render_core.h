#pragma once
#include <cstdint>
#include <cstddef>
#include <cmath>
#include <algorithm>
namespace ui::aviation::clockRender {
struct Point {float x,y;};
inline uint16_t rgb(int r,int g,int b){return uint16_t(((r>>3)<<11)|((g>>2)<<5)|(b>>3));}
inline uint16_t blend(uint16_t bg,uint16_t fg,unsigned a){
 if(!a)return bg;
 if(a>=255)return fg;
 unsigned b=255-a;
 return uint16_t(((((bg>>11)*b+(fg>>11)*a+127)/255)<<11)|(((((bg>>5)&63)*b+((fg>>5)&63)*a+127)/255)<<5)|(((bg&31)*b+(fg&31)*a+127)/255));
}
inline bool decode(const uint16_t* rle,size_t words,uint16_t* dst,size_t count){
 size_t pos=0;if(words%2)return false;for(size_t i=0;i<words;i+=2){size_t run=rle[i];if(!run||run>count-pos)return false;std::fill_n(dst+pos,run,rle[i+1]);pos+=run;}return pos==count;
}
// Convex polygons: analytically estimate edge coverage; no intermediate 4x frame.
inline void polygon(uint16_t* dst,int n,const Point* p,int count,uint16_t color){
 if(count<3||count>8)return;
 float minx=p[0].x,maxx=minx,miny=p[0].y,maxy=miny,area=0;
 struct Edge {float a,b,c;};Edge edges[8];
 for(int i=0;i<count;++i){const Point a=p[i],b=p[(i+1)%count];minx=std::min(minx,a.x);maxx=std::max(maxx,a.x);miny=std::min(miny,a.y);maxy=std::max(maxy,a.y);area+=a.x*b.y-b.x*a.y;}
 if(std::fabs(area)<.001f)return;
 const float sign=area>0?1.f:-1.f;
 for(int i=0;i<count;++i){const Point a=p[i],b=p[(i+1)%count];float dx=b.x-a.x,dy=b.y-a.y,len=std::sqrt(dx*dx+dy*dy);if(len<.001f)return;float u=-dy*sign/len,v=dx*sign/len;edges[i]={u,v,-u*a.x-v*a.y};}
 const int x0=std::max(0,int(std::floor(minx-1))),x1=std::min(n-1,int(std::ceil(maxx+1))),y0=std::max(0,int(std::floor(miny-1))),y1=std::min(n-1,int(std::ceil(maxy+1)));
 for(int y=y0;y<=y1;++y){float v[8];for(int i=0;i<count;++i)v[i]=edges[i].a*(x0+.5f)+edges[i].b*(y+.5f)+edges[i].c;
  for(int x=x0;x<=x1;++x){float d=1.f;for(int i=0;i<count;++i){d=std::min(d,v[i]);v[i]+=edges[i].a;}if(d>=.5f)dst[y*n+x]=color;else if(d>-.5f)dst[y*n+x]=blend(dst[y*n+x],color,unsigned((d+.5f)*255+.5f));}
 }
}
inline void hand(uint16_t* dst,int n,float angle,float length,float width,float tail,float tip,uint16_t color,float shadow=0){
 const float rad=angle*.017453292519943295f,s=std::sin(rad),c=std::cos(rad),scale=n/360.f;
 const float cx=n*.5f+shadow*scale,cy=cx;
 const float shape[5][2]={{length,0},{length-tip,width},{-tail,width*.65f},{-tail,-width*.65f},{length-tip,-width}};
 Point p[5];for(int i=0;i<5;++i){float a=shape[i][0]*scale,b=shape[i][1]*scale;p[i]={cx+s*a+c*b,cy-c*a+s*b};}polygon(dst,n,p,5,color);
}
inline void disc(uint16_t* dst,int n,float cx,float cy,float radius,uint16_t color){
 for(int y=std::max(0,int(std::floor(cy-radius-1)));y<=std::min(n-1,int(std::ceil(cy+radius+1)));++y)for(int x=std::max(0,int(std::floor(cx-radius-1)));x<=std::min(n-1,int(std::ceil(cx+radius+1)));++x){float dx=x+.5f-cx,dy=y+.5f-cy;float a=radius+.5f-std::sqrt(dx*dx+dy*dy);if(a>0)dst[y*n+x]=blend(dst[y*n+x],color,unsigned(std::min(1.f,a)*255+.5f));}
}
inline void glyphText(uint16_t* dst,int n,const uint8_t* atlas,const char* chars,int w,int h,const char* text,float vx,float vy,uint16_t color){
 size_t len=0;while(text[len])++len;int x0=int(vx*n/360.f)-int(len*w)/2,y0=int(vy*n/360.f)-h/2;
 for(size_t i=0;i<len;++i){size_t k=0;while(chars[k]&&chars[k]!=text[i])++k;if(!chars[k])continue;const uint8_t* g=atlas+k*w*h;for(int y=0;y<h;++y)for(int x=0;x<w;++x){int px=x0+int(i)*w+x,py=y0+y;if(px>=0&&px<n&&py>=0&&py<n&&g[y*w+x])dst[py*n+px]=blend(dst[py*n+px],color,g[y*w+x]);}}
}
}
