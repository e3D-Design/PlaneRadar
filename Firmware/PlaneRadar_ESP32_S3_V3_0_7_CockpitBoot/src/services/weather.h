#pragma once
#include "weather_core.h"
namespace services::weather {
struct View {Data data;bool enabled=false,loading=false,failed=false,online=false;};
void init();
void poll(bool connected,double lat,double lon); // main task
void fetchPending(); // existing network worker, serial TLS requests
View snapshot();
bool setEnabled(bool value);
void refresh();
}
