#pragma once
#include <stddef.h>
#include <stdint.h>
#include "../hardware/display.h"
namespace ui::spotlightDisplay {
// Fit JPEG into a pre-cleared RGB565 sprite, preserving aspect ratio.
bool decodeExtraJpeg(LGFX_Sprite& dest,const uint8_t* data,size_t n,const char*& reason);
}
