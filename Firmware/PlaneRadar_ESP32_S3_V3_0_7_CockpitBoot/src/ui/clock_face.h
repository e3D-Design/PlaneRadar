#pragma once
#include "../hardware/display.h"
namespace ui::aviation { bool drawBootFace(LGFX_Sprite& f,uint32_t elapsed,bool night,bool dateOn,bool secondsHand); bool drawClockFace(LGFX_Sprite& f,bool night,bool dateOn,bool secondsHand); }
