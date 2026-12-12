#pragma once
#include <stdint.h>
#include <stddef.h>
#include <math.h>
namespace services::mapstore {
constexpr unsigned kWidth=240, kHeight=240, kHeaderBytes=24, kPixelsBytes=kWidth*kHeight*2;
constexpr unsigned kFileBytes=kHeaderBytes+kPixelsBytes;
constexpr unsigned kRanges[4]={5,10,15,25};
struct Meta { int32_t lat=0, lon=0; unsigned range=0; uint32_t crc=0; bool valid=false; char source='M'; };
inline int indexOf(unsigned r){for(int i=0;i<4;i++)if(kRanges[i]==r)return i;return -1;}
inline uint32_t le32(const uint8_t* p){return uint32_t(p[0])|(uint32_t(p[1])<<8)|(uint32_t(p[2])<<16)|(uint32_t(p[3])<<24);}
inline bool parseHeader(const uint8_t* p,Meta& m){
  m=Meta{};
  if(p[0]!='P'||p[1]!='R'||(p[2]!='M'&&p[2]!='E'&&p[2]!='B')||p[3]!='1'||le32(p+16)!=kPixelsBytes)return false;
  m.source=static_cast<char>(p[2]);m.lat=static_cast<int32_t>(le32(p+4));m.lon=static_cast<int32_t>(le32(p+8));m.range=le32(p+12);m.crc=le32(p+20);
  m.valid=m.lat>-85000000 && m.lat<85000000 && m.lon>=-180000000 && m.lon<=180000000 && indexOf(m.range)>=0;
  return m.valid;
}
inline uint32_t crcUpdate(uint32_t c,const uint8_t* p,size_t n){while(n--){c^=*p++;for(int i=0;i<8;i++)c=(c>>1)^((0u-(c&1u))&0xEDB88320u);}return c;}
// Small location tolerance (~10 m, below one pixel even at 5 km). No recentering.
inline bool matches(const Meta& m,double lat,double lon){
  if(!m.valid||!isfinite(lat)||!isfinite(lon))return false;
  const double y=(lat-m.lat/1000000.0)*111000.0;
  double dl=lon-m.lon/1000000.0; if(dl>180)dl-=360; if(dl< -180)dl+=360;
  const double x=dl*111000.0*cos(lat*0.017453292519943295);
  return x*x+y*y<=100.0;
}
}
