#pragma once
#include <stdint.h>
namespace ui::visual {
void init();
void save(const char* mode, const char* period, const char* brightness);
void saveTone(const char* contrast, const char* saturation, const char* intensity);
uint8_t contrast();
uint8_t saturation();
uint8_t intensity();
void saveLabels(uint8_t mode, const char* callsign, const char* type, const char* altitude);
uint8_t labels(uint8_t mode);
uint8_t mode();
uint8_t period();
uint8_t brightness();
bool sweep();
bool map();
}
