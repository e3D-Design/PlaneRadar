#pragma once
#include <cstddef>
#include <cstdint>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <algorithm>

namespace services::history::core {
constexpr size_t kTracks=96, kSamples=128;
constexpr uint32_t kRetention=600000, kMaxGap=30000;
constexpr int32_t kUnknownAltitude=INT32_MIN;
struct Point {float lat,lon;uint32_t time;int32_t altitude;};
struct Track {uint32_t id,lastSeen;uint16_t head,count;Point points[kSamples];};
inline uint32_t identity(const char* hex){
  if(!hex||strlen(hex)!=6)return 0;
  uint32_t id=0;
  for(int i=0;i<6;++i){const char c=hex[i];unsigned v;
    if(c>='0'&&c<='9')v=c-'0';else if(c>='a'&&c<='f')v=c-'a'+10;else if(c>='A'&&c<='F')v=c-'A'+10;else return 0;
    id=(id<<4)|v;
  }
  return id+1; // zero reserved for unused slot
}
inline int32_t altitude(const char* s){
  if(!s||!*s)return kUnknownAltitude;
  if(!strcmp(s,"GND"))return 0;
  char* end=nullptr;const long v=strtol(s,&end,10);
  return end!=s&&!strcmp(end," ft")&&v>=-2000&&v<=100000?int32_t(v):kUnknownAltitude;
}
inline const Point& at(const Track& t,size_t n){return t.points[(t.head+kSamples-t.count+n)%kSamples];}
inline bool validPoint(const Point& p){return std::isfinite(p.lat)&&std::isfinite(p.lon)&&fabsf(p.lat)<=90&&fabsf(p.lon)<=180;}
inline bool append(Track& t,const Point& p){
  if(!validPoint(p))return false;
  if(t.count){const auto& prev=at(t,t.count-1);
    if(int32_t(p.time-prev.time)<=0)return false; // duplicate/stale fix, wrap-safe
    if(p.lat==prev.lat&&p.lon==prev.lon&&p.altitude==prev.altitude)return false;
  }
  t.points[t.head]=p;t.head=(t.head+1)%kSamples;if(t.count<kSamples)++t.count;return true;
}
inline void prune(Track& t,uint32_t now){
  while(t.count&&uint32_t(now-at(t,0).time)>kRetention)--t.count;
  if(!t.count&&uint32_t(now-t.lastSeen)>kRetention)t.id=0;
}
inline Track& slot(Track* tracks,size_t n,uint32_t id,uint32_t now){
  size_t empty=n,old=0;
  for(size_t i=0;i<n;++i){
    if(tracks[i].id==id)return tracks[i];
    if(!tracks[i].id&&empty==n)empty=i;
    if(uint32_t(now-tracks[i].lastSeen)>uint32_t(now-tracks[old].lastSeen))old=i;
  }
  Track& t=tracks[empty<n?empty:old];t.id=id;t.lastSeen=now;t.head=t.count=0;return t;
}
inline uint16_t rgb(unsigned r,unsigned g,unsigned b){return uint16_t(((r>>3)<<11)|((g>>2)<<5)|(b>>3));}
inline uint16_t color(int32_t ft,bool colored){
  if(!colored)return rgb(86,239,130);
  if(ft==kUnknownAltitude)return rgb(170,170,170);
  if(ft<5000)return rgb(91,182,255);
  if(ft<10000)return rgb(86,216,160);
  if(ft<20000)return rgb(233,212,94);
  if(ft<30000)return rgb(244,155,79);
  return rgb(225,107,113);
}
inline uint16_t fade(uint16_t c,uint32_t age,uint32_t duration){
  if(!duration||age>duration)return 0;
  unsigned a=255u-unsigned(255ull*age/duration);
  return uint16_t((((((c>>11)&31u)*a+127)/255)<<11)|((((((c>>5)&63u)*a+127)/255))<<5)|((c&31u)*a+127)/255);
}
struct XY {float x,y;};
inline bool clipCircle(XY& a,XY& b,float radius){
  const float dx=b.x-a.x,dy=b.y-a.y;
  const float aa=dx*dx+dy*dy,rr=radius*radius;
  if(aa<1e-8f)return a.x*a.x+a.y*a.y<=rr;
  const float bb=a.x*dx+a.y*dy,cc=a.x*a.x+a.y*a.y-rr;
  const float disc=bb*bb-aa*cc;if(disc<0)return false;
  const float root=sqrtf(disc),lo=std::max(0.f,(-bb-root)/aa),hi=std::min(1.f,(-bb+root)/aa);
  if(lo>hi)return false;
  b={a.x+hi*dx,a.y+hi*dy};a={a.x+lo*dx,a.y+lo*dy};return true;
}
inline XY project(const Point& p,double lat,double lon,float scale,float cosLat){
  return {float(p.lon-lon)*111.f*cosLat*scale,-float(p.lat-lat)*111.f*scale};
}
// Clip before rasterization: even a geographically remote fix cannot create an unbounded line.
template<class Plot> void raster(XY a,XY b,int radius,Plot plot){
  if(!clipCircle(a,b,float(radius)))return;
  int x=int(lroundf(a.x)),y=int(lroundf(a.y)),ex=int(lroundf(b.x)),ey=int(lroundf(b.y));
  int dx=abs(ex-x),dy=-abs(ey-y),sx=x<ex?1:-1,sy=y<ey?1:-1,err=dx+dy;
  for(;;){if(x*x+y*y<=radius*radius)plot(x,y);if(x==ex&&y==ey)break;const int e=2*err;if(e>=dy){err+=dy;x+=sx;}if(e<=dx){err+=dx;y+=sy;}}
}
inline bool connected(const Point& a,const Point& b){const uint32_t dt=b.time-a.time;return dt>0&&dt<=kMaxGap;}
inline bool validMinutes(unsigned v){return v==0||v==1||v==3||v==5||v==10;}
}
