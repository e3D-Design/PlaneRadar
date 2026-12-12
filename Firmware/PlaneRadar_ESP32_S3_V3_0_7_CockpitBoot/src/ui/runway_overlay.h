#pragma once

#include <LovyanGFX.hpp>

namespace ui::runway {

using LabelRectFn = void (*)(int,int,int,int);
void drawLargeAirportRunways(lgfx::LGFXBase& gfx, int yOffset=0, bool reuse=false, bool strip=false, LabelRectFn reserve=nullptr);

}  // namespace ui::runway
