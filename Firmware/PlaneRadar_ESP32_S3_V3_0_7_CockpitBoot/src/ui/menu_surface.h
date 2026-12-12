#pragma once
#include "../hardware/display.h"
namespace ui::menuSurface {
// Positions use the same virtual 360 x 360 geometry as the clock.
void text(LGFX_Sprite& f,const char* s,int x,int y,int size,int maxWidth,uint16_t fg,uint16_t bg);
struct Row {const char* label;const char* value;};
void draw(LGFX_Sprite& f,const char* title,const Row& previous,const Row& focus,const Row& next,int index,int count,bool editing,const char* notice=nullptr,const char* action=nullptr);
}
