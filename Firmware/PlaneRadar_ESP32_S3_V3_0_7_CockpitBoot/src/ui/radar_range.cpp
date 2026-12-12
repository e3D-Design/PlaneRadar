#include "radar_range.h"

#include "radar_theme.h"
#include "zoom_math.h"
#include <atomic>
#include <cstdlib>

#include <Preferences.h>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace ui::radar {

namespace {

constexpr char kPrefsNamespace[] = "planeradar";
constexpr char kPrefsRangeKey[] = "rangeIdx";
constexpr char kPrefsMilesKey[] = "useMiles";
constexpr char kPrefsRunwaysKey[] = "showRwys";
constexpr uint8_t kDefaultRangeIndex = 1;  // 10 km ring
constexpr float kKmPerMile = 1.609344f;

Preferences s_prefs;
std::atomic<uint32_t> s_zoomTicks{20};
uint8_t s_savedTicks=20;
uint32_t s_lastZoom=0;
bool s_use_miles = false;
bool s_show_runways = true;

void saveZoom() {
  const uint8_t ticks=s_zoomTicks.load();
  if(ticks==s_savedTicks)return;
  s_lastZoom=millis(); // retry no faster than the normal write delay
  if (!s_prefs.begin(kPrefsNamespace, false)) return;
  if(s_prefs.putUChar("zoomHalf",ticks)==1)s_savedTicks=ticks;
  s_prefs.end();
}

void saveUseMiles() {
  if (!s_prefs.begin(kPrefsNamespace, false)) {
    return;
  }
  s_prefs.putBool(kPrefsMilesKey, s_use_miles);
  s_prefs.end();
}

void saveShowRunways() {
  if (!s_prefs.begin(kPrefsNamespace, false)) {
    return;
  }
  s_prefs.putBool(kPrefsRunwaysKey, s_show_runways);
  s_prefs.end();
}

bool portalCheckboxChecked(const char* value) {
  if (value == nullptr || value[0] == '\0') {
    return false;
  }
  // WiFiManager checkbox submits its value= attribute ("T", or "F" if we prefilled F).
  if ((value[0] == 'T' || value[0] == 't' || value[0] == 'F' || value[0] == 'f') &&
      value[1] == '\0') {
    return true;
  }
  return strcmp(value, "on") == 0;
}

}  // namespace

void rangeInit() {
  if (!s_prefs.begin(kPrefsNamespace, true)) {
    return;
  }
  const uint8_t saved = s_prefs.getUChar(kPrefsRangeKey, kDefaultRangeIndex);
  const uint8_t oldIndex=saved<kRangePresetCount?saved:kDefaultRangeIndex;
  const uint8_t ticks=s_prefs.getUChar("zoomHalf",uint8_t(kRangePresets[oldIndex].ring3_km*2));
  s_savedTicks=uint8_t(zoomClamp(ticks));s_zoomTicks.store(s_savedTicks);
  s_use_miles = s_prefs.getBool(kPrefsMilesKey, false);
  s_show_runways = s_prefs.getBool(kPrefsRunwaysKey, true);
  s_prefs.end();
}

void rangeNext() {
  const float old=rangeCurrent().ring3_km;
  for(const auto& p:kRangePresets)if(p.ring3_km>old){rangeSetKm(p.ring3_km);return;}
  rangeSetKm(5.0f);
}
bool rangeParseKm(const char* text,float& km){
  if(!text||!*text||strlen(text)>4)return false;
  char* end=nullptr;float v=strtof(text,&end);
  if(end==text||*end||!std::isfinite(v)||v<5.0f||v>25.0f||v*2!=floorf(v*2))return false;
  km=v;return true;
}
bool rangeSetKm(float km){
  if(!std::isfinite(km)||km<5.0f||km>25.0f||km*2!=floorf(km*2))return false;
  s_zoomTicks.store(uint8_t(km*2));saveZoom();return true;
}
void rangeAdjust(int detents){
  const int old=s_zoomTicks.load(),next=zoomClamp(old+detents);
  if(next!=old){s_zoomTicks.store(uint8_t(next));s_lastZoom=millis();}
}
void rangeFlush(){if(s_zoomTicks.load()!=s_savedTicks&&uint32_t(millis()-s_lastZoom)>=750)saveZoom();}
RangePreset rangeCurrent(){const float km=s_zoomTicks.load()*0.5f;return {km,km*kRing3ToOuterKm};}
uint8_t rangeTicks(){return s_zoomTicks.load();}

float fetchRadiusKm() {
  const float outer_km = rangeCurrent().outer_km;
  const float screen_r_px =
      static_cast<float>(kCenterX - kBeyondRingScreenMarginPx);
  return outer_km * (screen_r_px / static_cast<float>(kGridOuterRadius));
}

bool useMiles() { return s_use_miles; }

bool showRunways() { return s_show_runways; }

void saveMilesFromPortal(const char* checkbox_value) {
  s_use_miles = portalCheckboxChecked(checkbox_value);
  saveUseMiles();
  Serial.printf("Distance units: %s\n", s_use_miles ? "miles" : "km");
}

void saveRunwaysFromPortal(const char* checkbox_value) {
  s_show_runways = portalCheckboxChecked(checkbox_value);
  saveShowRunways();
  Serial.printf("Runway overlay: %s\n", s_show_runways ? "on" : "off");
}

void formatRing3Label(char* buf, size_t len, float ring3_km, bool use_miles) {
  if(use_miles)snprintf(buf,len,"%.1fmi",ring3_km/kKmPerMile);
  else if(ring3_km==floorf(ring3_km))snprintf(buf,len,"%.0fkm",ring3_km);
  else snprintf(buf,len,"%.1fkm",ring3_km);
}

void formatCurrentRing3Label(char* buf, size_t len) {
  formatRing3Label(buf, len, rangeCurrent().ring3_km, s_use_miles);
}

void unitsReset() {
  s_use_miles = false;
  s_show_runways = true;
  if (s_prefs.begin(kPrefsNamespace, false)) {
    s_prefs.remove(kPrefsMilesKey);
    s_prefs.remove(kPrefsRunwaysKey);
    s_prefs.end();
  }
}

}  // namespace ui::radar
