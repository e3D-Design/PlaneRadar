#pragma once
#include "aviation_nav.h"
#include "../hardware/display.h"
#include "../hardware/encoder_logic.h"
namespace ui::aviation {
void init();
void finishBoot();
constexpr uint32_t kBootDurationMs=4200;
bool bootActive();
bool ownFrame();
bool radarActive();
bool historyOnly();
bool allowSpotlight();
unsigned frameIntervalUs();
void input(int steps,controls::Press press,bool connected);
void goHome();
void poll(bool connected);
void draw(LGFX_Sprite& f);
}
