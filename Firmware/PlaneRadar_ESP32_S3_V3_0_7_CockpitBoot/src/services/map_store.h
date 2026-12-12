#pragma once
#include <stdint.h>
namespace services::mapstore {
void init();
void loop();
void beginFrame(unsigned rangeTicks,double lat,double lon);
void endFrame();
bool frameAvailable();
uint32_t frameRevision();
bool readRows(unsigned y,unsigned rows,uint16_t* out);
}
