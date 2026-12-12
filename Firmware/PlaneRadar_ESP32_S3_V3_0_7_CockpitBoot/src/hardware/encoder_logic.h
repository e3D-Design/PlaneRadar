#pragma once
#include <stdint.h>

namespace controls {
// A = bit 1, B = bit 0. Valid clockwise sequence: 3,1,0,2,3.
// Contact bounce on a single edge cancels in the signed accumulator.
struct Quadrature {
  uint8_t previous=3;
  int8_t partial=0;
  void reset(uint8_t state){previous=state&3;partial=0;}
  inline __attribute__((always_inline)) int8_t update(uint8_t state, uint8_t edgesPerDetent){
    const uint8_t old=previous;
    state &= 3;
    previous=state;
    const uint8_t changed=old^state;
    if(!changed)return 0;
    if(changed==3){partial=0;return 0;} // missed/invalid transition
    partial += ((old&1)^((state>>1)&1)) ? 1 : -1;
    if(partial>=edgesPerDetent){partial=0;return 1;}
    if(partial<=-int(edgesPerDetent)){partial=0;return -1;}
    return 0;
  }
};
enum class Press : uint8_t { None, Short, Long };
struct Button {
  bool sample=false, stable=false, armed=false;
  uint32_t changedAt=0, pressedAt=0;
  void reset(bool pressed,uint32_t now){sample=stable=pressed;armed=!pressed;changedAt=pressedAt=now;}
  Press update(bool pressed,uint32_t now){
    if(pressed!=sample){sample=pressed;changedAt=now;}
    if(sample==stable||uint32_t(now-changedAt)<25)return Press::None;
    stable=sample;
    if(stable){pressedAt=changedAt;return Press::None;}
    if(!armed){armed=true;return Press::None;}
    return uint32_t(changedAt-pressedAt)>=800?Press::Long:Press::Short;
  }
};
}
