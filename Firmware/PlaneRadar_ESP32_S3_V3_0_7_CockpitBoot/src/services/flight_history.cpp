#include "flight_history.h"
#include "flight_history_core.h"
#include "adsb_client.h"
#include "radar_location.h"
#include "spotlight.h"
#include "../ui/radar_range.h"
#include "../ui/radar_theme.h"
#include <Arduino.h>
#include <Preferences.h>
#include <esp_heap_caps.h>
namespace services::history {
namespace {
using namespace core;
constexpr unsigned kSize=ui::radar::kSize,kRadius=ui::radar::kGridOuterRadius,kArea=kSize*kSize;
static_assert(kArea<=65536,"Pixel indices need 16 bits");
constexpr unsigned kPixelCapacity=kArea;
Track* tracks=nullptr;uint16_t* rasterImage=nullptr;Pixel* cached=nullptr;
size_t cachedCount=0;
unsigned duration=3,lastDuration=3;
bool useColors=true,onlySelected=false,dirty=true;
uint32_t lastPoll=0,lastBase=0,lastBuild=0,lastSelection=0;
unsigned lastZoom=0;double lastLat=0,lastLon=0;
void save(){Preferences p;if(p.begin("flighthistory",false)){p.putUChar("mins",duration);p.putBool("color",useColors);p.putBool("target",onlySelected);p.end();}}
void* alloc(size_t bytes){return heap_caps_calloc(1,bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);}
}
void init(){
  Preferences p;if(p.begin("flighthistory",true)){duration=p.getUChar("mins",3);useColors=p.getBool("color",true);onlySelected=p.getBool("target",false);p.end();}
  if(!validMinutes(duration))duration=3;
  if(duration)lastDuration=duration;
  tracks=static_cast<Track*>(alloc(sizeof(Track)*kTracks));
  rasterImage=static_cast<uint16_t*>(alloc(sizeof(uint16_t)*kArea));
  cached=static_cast<Pixel*>(alloc(sizeof(Pixel)*kPixelCapacity));
  if(!tracks||!rasterImage||!cached){if(tracks)heap_caps_free(tracks);if(rasterImage)heap_caps_free(rasterImage);if(cached)heap_caps_free(cached);tracks=nullptr;rasterImage=nullptr;cached=nullptr;Serial.println("HISTORY: PSRAM allocation failed; radar unaffected");return;}
  Serial.printf("HISTORY ready | PSRAM=%u bytes | %u tracks x %u fixes\n",unsigned(sizeof(Track)*kTracks+sizeof(uint16_t)*kArea+sizeof(Pixel)*kPixelCapacity),unsigned(kTracks),unsigned(kSamples));
}
unsigned minutes(){return duration;}bool colored(){return useColors;}bool selectedOnly(){return onlySelected;}
void setMinutes(unsigned v){if(!validMinutes(v)||v==duration)return;duration=v;if(v)lastDuration=v;dirty=true;save();}
void setColored(bool v){if(v==useColors)return;useColors=v;dirty=true;save();}
void setSelectedOnly(bool v){if(v==onlySelected)return;onlySelected=v;dirty=true;save();}
void toggle(){setMinutes(duration?0:lastDuration);status();}
void poll(){
  if(!tracks)return;
  const uint32_t now=millis();if(uint32_t(now-lastPoll)<250)return;lastPoll=now;
  static adsb::Aircraft planes[adsb::kMaxAircraft];unsigned long base=0;
  const size_t count=adsb::snapshotAircraft(planes,adsb::kMaxAircraft,&base);
  for(size_t j=0;j<kTracks;++j)if(tracks[j].id)prune(tracks[j],now);
  if(!base||uint32_t(base)==lastBase)return;
  lastBase=uint32_t(base);
  for(size_t i=0;i<count;++i){const auto& a=planes[i];const uint32_t id=identity(a.hex);
    if(!id||a.pos_age_ms>=kMaxGap)continue;
    Point p{a.lat,a.lon,uint32_t(base)-a.pos_age_ms,altitude(a.alt)};
    if(!validPoint(p))continue;
    auto& t=slot(tracks,kTracks,id,now);t.lastSeen=now;
    if(append(t,p))dirty=true;
  }
}
const Pixel* pixels(size_t& count){
  count=0;if(!tracks||!duration){cachedCount=0;dirty=true;return nullptr;}
  const uint32_t now=millis();const unsigned zoom=ui::radar::rangeTicks();
  const double lat=location::lat(),lon=location::lon();
  const uint32_t selection=onlySelected&&spotlight::manual()&&spotlight::hasTarget()?identity(spotlight::selected().hex):0;
  if(onlySelected&&!selection){cachedCount=0;dirty=true;return nullptr;}
  if(!dirty&&zoom==lastZoom&&lat==lastLat&&lon==lastLon&&selection==lastSelection&&uint32_t(now-lastBuild)<1000){count=cachedCount;return cached;}
  dirty=false;lastZoom=zoom;lastLat=lat;lastLon=lon;lastSelection=selection;lastBuild=now;
  memset(rasterImage,0,kArea*sizeof(uint16_t));
  const uint32_t limit=duration*60000u;
  const float scale=float(kRadius)/ui::radar::rangeCurrent().outer_km,cosLat=cosf(float(lat)*0.01745329252f);
  for(size_t j=0;j<kTracks;++j){auto& t=tracks[j];if(!t.id||(onlySelected&&t.id!=selection))continue;prune(t,now);
    for(size_t i=0;i<t.count;++i){const Point& b=at(t,i);const uint32_t age=now-b.time;if(age>limit)continue;
      const uint16_t c=fade(color(b.altitude,useColors),age,limit);if(!c)continue;
      XY end=project(b,lat,lon,scale,cosLat),start=end;
      if(i){const Point& a=at(t,i-1);if(uint32_t(now-a.time)<=limit&&connected(a,b))start=project(a,lat,lon,scale,cosLat);}
      raster(start,end,kRadius,[c](int x,int y){rasterImage[(y+ui::radar::kCenterY)*kSize+x+ui::radar::kCenterX]=c;});
    }
  }
  cachedCount=0;for(unsigned i=0;i<kArea;++i)if(rasterImage[i])cached[cachedCount++]={uint16_t(i),rasterImage[i]};
  count=cachedCount;return cached;
}
void status(){unsigned n=0,p=0;if(tracks){for(size_t i=0;i<kTracks;++i){if(!tracks[i].id)continue;prune(tracks[i],millis());if(tracks[i].count){++n;p+=tracks[i].count;}}}
  Serial.printf("HISTORY | minutes=%u | colors=%u | selected=%u | tracks=%u | fixes=%u | pixels=%u | ready=%u\n",duration,unsigned(useColors),unsigned(onlySelected),n,p,unsigned(cachedCount),unsigned(tracks!=nullptr));}
}
