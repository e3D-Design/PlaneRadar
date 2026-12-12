#pragma once
#include "../hardware/display.h"
namespace ui::instrumentMenu {
bool active();
void open(bool history=false);
void close();
void turn(int steps);
void click();
void back();
void poll();
void draw(LGFX_Sprite& frame);
}
