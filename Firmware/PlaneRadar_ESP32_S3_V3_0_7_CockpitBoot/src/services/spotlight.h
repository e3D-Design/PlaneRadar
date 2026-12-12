#pragma once
#include <Arduino.h>
#include "adsb_client.h"
namespace services::spotlight {
struct Settings { bool enabled=true, photos=false; uint8_t radarSeconds=10, portraitSeconds=8, selection=0; char contact[161]={}; };
struct Photo { uint8_t* jpeg=nullptr; size_t length=0; uint16_t width=0,height=0; uint8_t sof=0; char author[128]={}, link[384]={}; uint32_t generation=0; };
void init();
const Settings& settings();
bool save(const Settings& settings);
bool validContact(const char* contact);
void update(bool connected); // producer only
void toggle();
void returnToRadar(); // end current portrait, restart normal cycle
// Manual mode is runtime-only; automatic settings remain untouched.
void enterManual();
void exitManual();
void manualTurn(int steps);
void manualClick();
bool manual();
bool hasTarget();
bool active();
bool live();
bool highlight(const char* hex);
const adsb::Aircraft& selected();
float distanceKm();
uint32_t remainingMs();
uint32_t durationMs();
uint32_t generation();
const char* photoStatus();
const char* photoDiagnostic();
void recordDecodeFailed(const char* reason);
const char* originalLink();
const char* photographer();
const char* lastPhotographer();
void recordDisplayed(const char* decoder);
Photo takePhoto(); // producer takes ownership; free after decode
void fetchPending(); // existing ADS-B worker, never concurrent TLS sessions
}
