#pragma once
#include <ctime>
namespace services::clocktime {
// Shared system UTC clock, independent of the displayed timezone.
inline bool validEpoch(std::time_t now){return now>=1704067200LL&&now<=4102444800LL;}
inline bool valid(){return validEpoch(std::time(nullptr));}
void init();
void poll(bool connected);
bool enabled();
bool setEnabled(bool value);
}
