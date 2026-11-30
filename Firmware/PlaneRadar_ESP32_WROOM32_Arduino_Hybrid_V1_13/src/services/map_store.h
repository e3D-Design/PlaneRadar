#pragma once
#include <stdint.h>
namespace services::mapstore {
void init();
void loop();
void beginFrame(unsigned range,double lat,double lon);
void endFrame();
bool frameAvailable();
bool readRows(unsigned y,unsigned rows,uint16_t* out);
}
