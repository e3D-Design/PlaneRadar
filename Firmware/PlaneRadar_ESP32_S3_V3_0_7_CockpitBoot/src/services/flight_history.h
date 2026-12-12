#pragma once
#include <cstddef>
#include <cstdint>
namespace services::history {
// All history/settings/cache operations are owned by the main/render task.
struct Pixel {uint16_t index,color;};
void init();
void poll();
unsigned minutes();
bool colored();
bool selectedOnly();
void setMinutes(unsigned v);
void setColored(bool v);
void setSelectedOnly(bool v);
void toggle();
// Rebuild only on new fixes, geometry/settings change, or age tick.
const Pixel* pixels(size_t& count);
void status();
}
