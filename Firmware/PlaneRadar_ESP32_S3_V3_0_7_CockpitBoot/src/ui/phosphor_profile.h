#pragma once
#include <stdint.h>

namespace ui::phosphor {
// 171 bearing bins out of 1024 = approximately 60 degrees. A bright
// leading core and long quadratic tail are one continuous alpha profile.
constexpr unsigned kSweepBins=171;
struct Glow { unsigned green, rb; };
inline Glow profile(unsigned age,unsigned intensity) {
  if(age>=kSweepBins)return {0,0};
  if(intensity>100)intensity=100;
  const unsigned remain=kSweepBins-age;
  const unsigned core=age<8?8-age:0;
  const unsigned green=(165u*remain*remain/(kSweepBins*kSweepBins)+90u*core*core/64u)*intensity/100u;
  const unsigned rb=green*(32u+128u*core/8u)/255u;
  return {green,rb};
}
// Monotonic channel lift, never darkens the satellite image.
inline unsigned lift(unsigned v,unsigned maxValue,unsigned alpha){
  return (v*(255u-alpha)+maxValue*alpha+127u)/255u;
}
inline unsigned legacyRB(unsigned v,unsigned alpha){
  return (v*(255u-alpha)+4u*alpha+127u)/255u;
}
}
