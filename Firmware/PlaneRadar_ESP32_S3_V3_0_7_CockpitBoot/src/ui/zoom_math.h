#pragma once
#include <stdint.h>
namespace ui::radar {
constexpr int kZoomMin=10, kZoomMax=50; // half-kilometre ticks
inline int zoomClamp(int n){return n<kZoomMin?kZoomMin:n>kZoomMax?kZoomMax:n;}
// Nearest-neighbour sample at the destination pixel centre; centred square crop.
// sourceTicks >= destTicks, both in half-km units.
inline unsigned zoomSample(unsigned p,unsigned destTicks,unsigned sourceTicks){
  const int num=240*int(sourceTicks)+(2*int(p)+1-240)*int(destTicks);
  return unsigned(num/(2*int(sourceTicks)));
}
}
