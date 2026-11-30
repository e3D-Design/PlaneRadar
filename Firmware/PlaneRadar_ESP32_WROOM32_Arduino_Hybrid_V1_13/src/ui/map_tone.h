#pragma once
#include <stdint.h>
namespace ui::maptone {
inline unsigned clamp(int v) { return v < 0 ? 0u : (v > 255 ? 255u : unsigned(v)); }
inline unsigned contrastChannel(unsigned v, unsigned contrast) {
  return clamp(128 + (int(v)-128)*int(contrast)/100);
}
inline void saturate(unsigned& r, unsigned& g, unsigned& b, unsigned saturation) {
  if (saturation == 100) return;
  const int luma = int((77*r+150*g+29*b+128)>>8);
  r=clamp(luma+(int(r)-luma)*int(saturation)/100);
  g=clamp(luma+(int(g)-luma)*int(saturation)/100);
  b=clamp(luma+(int(b)-luma)*int(saturation)/100);
}
inline unsigned brightnessChannel(unsigned v, unsigned brightness) { return (v*brightness+50)/100; }
}
