#include "radar_visual.h"
#include <Preferences.h>
#include <cstdlib>

namespace ui::visual {
namespace {
constexpr char kNamespace[] = "radarvisual";
const char* const kMaskKeys[4] = {"labels0", "labels1", "labels2", "labels3"};
constexpr uint8_t kDefaultMasks[4] = {7, 1, 1, 1};
uint8_t s_mode = 0;
uint8_t s_period = 4;
uint8_t s_brightness = 40;
uint8_t s_contrast = 115, s_saturation = 110, s_intensity = 75;
uint8_t s_masks[4] = {7, 1, 1, 1};

uint8_t parse(const char* s, int lo, int hi, uint8_t old) {
  if (!s || !*s) return old;
  char* end = nullptr;
  const long v = strtol(s, &end, 10);
  return (end == s || *end || v < lo || v > hi) ? old : static_cast<uint8_t>(v);
}
}  // namespace

void init() {
  Preferences prefs;
  if (prefs.begin(kNamespace, true)) {
    s_mode = prefs.getUChar("mode", 0);
    s_period = prefs.getUChar("period", 4);
    s_brightness = prefs.getUChar("bright", 40);
    s_contrast = prefs.getUChar("contrast", 115);
    s_saturation = prefs.getUChar("saturation", 110);
    s_intensity = prefs.getUChar("intensity", 75);
    for (unsigned i = 0; i < 4; ++i) {
      const uint8_t value = prefs.getUChar(kMaskKeys[i], kDefaultMasks[i]);
      s_masks[i] = value <= 7 ? value : kDefaultMasks[i];
    }
    prefs.end();
  }
  if (s_mode > 3) s_mode = 0;
  if (s_period < 2 || s_period > 12) s_period = 4;
  if (s_brightness < 10 || s_brightness > 100) s_brightness = 40;
  if (s_contrast < 50 || s_contrast > 150) s_contrast = 115;
  if (s_saturation > 150) s_saturation = 110;
  if (s_intensity < 10 || s_intensity > 100) s_intensity = 75;
}

void save(const char* mode, const char* period, const char* brightness) {
  const uint8_t nm = parse(mode, 0, 3, s_mode);
  const uint8_t np = parse(period, 2, 12, s_period);
  const uint8_t nb = parse(brightness, 10, 100, s_brightness);
  if (nm == s_mode && np == s_period && nb == s_brightness) return;
  Preferences prefs;
  if (!prefs.begin(kNamespace, false)) return;
  if (nm != s_mode && prefs.putUChar("mode", nm) == 1) s_mode = nm;
  if (np != s_period && prefs.putUChar("period", np) == 1) s_period = np;
  if (nb != s_brightness && prefs.putUChar("bright", nb) == 1) s_brightness = nb;
  prefs.end();
}

void saveTone(const char* contrast, const char* saturation, const char* intensity) {
  const uint8_t c = parse(contrast, 50, 150, s_contrast);
  const uint8_t s = parse(saturation, 0, 150, s_saturation);
  const uint8_t i = parse(intensity, 10, 100, s_intensity);
  if (c == s_contrast && s == s_saturation && i == s_intensity) return;
  Preferences prefs;
  if (!prefs.begin(kNamespace, false)) return;
  if (c != s_contrast && prefs.putUChar("contrast", c) == 1) s_contrast = c;
  if (s != s_saturation && prefs.putUChar("saturation", s) == 1) s_saturation = s;
  if (i != s_intensity && prefs.putUChar("intensity", i) == 1) s_intensity = i;
  prefs.end();
}
uint8_t contrast() { return s_contrast; }
uint8_t saturation() { return s_saturation; }
uint8_t intensity() { return s_intensity; }

uint8_t labels(uint8_t mode) { return s_masks[mode < 4 ? mode : 0]; }

void saveLabels(uint8_t mode, const char* callsign, const char* type,
                const char* altitude) {
  if (mode >= 4) return;
  const uint8_t old = s_masks[mode];
  const uint8_t value = parse(callsign, 0, 1, old & 1) |
      (parse(type, 0, 1, (old >> 1) & 1) << 1) |
      (parse(altitude, 0, 1, (old >> 2) & 1) << 2);
  if (value == old) return;
  Preferences prefs;
  if (!prefs.begin(kNamespace, false)) return;
  if (prefs.putUChar(kMaskKeys[mode], value) == 1) s_masks[mode] = value;
  prefs.end();
}

uint8_t mode() { return s_mode; }
uint8_t period() { return s_period; }
uint8_t brightness() { return s_brightness; }
bool sweep() { return s_mode == 1 || s_mode == 3; }
bool map() { return s_mode == 2 || s_mode == 3; }
}  // namespace ui::visual
