#include "aviation_home.h"
#include "radar_display.h"
#include "spotlight_display.h"
#include "instrument_menu.h"
#include "zoom_math.h"
#include "../services/spotlight.h"
#include "../services/flight_history.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>
#include <lgfx/v1/lgfx_fonts.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

#include "../config.h"
#include "../hardware/display.h"
#include "../hardware/display_font.h"
#include "../services/adsb_client.h"
#include "../services/radar_location.h"
#include "radar_range.h"
#include "radar_theme.h"
#include "radar_visual.h"
#include "map_tone.h"
#include "../services/map_store.h"
#include "radar_angle_data.h"
#include "runway_overlay.h"
#include "phosphor_profile.h"

namespace ui {
namespace radar {

uint16_t kColorBackground = 0x0000;
uint16_t kColorGrid = 0x0320;
uint16_t kColorLabel = 0xFFFF;
uint16_t kColorCenter = 0xFFFF;
uint16_t kColorAircraft = 0x001F;
uint16_t kColorTrackVector = 0xFFFF;
uint16_t kColorTagType = 0x5DFF;
uint16_t kColorTagAltitude = 0xFFE0;
uint16_t kColorRunway = 0x4D5F;
uint16_t kColorRunwayLabel = 0x7DFF;

}  // namespace radar

namespace {

bool s_label_metrics_ready = false;
bool s_cardinal_use_vlw = false;
bool s_scale_use_vlw = false;
float s_cardinal_vlw_size = 0.56f;
float s_scale_vlw_size = 0.50f;
float s_tag_vlw_size = 0.56f;
const lgfx::GFXfont* s_cardinal_gfx = &fonts::FreeSansBold12pt7b;
const lgfx::GFXfont* s_scale_gfx = &fonts::FreeSansBold9pt7b;
const lgfx::GFXfont* s_tag_gfx = &fonts::FreeSansBold12pt7b;

bool s_tag_label_metrics_ready = false;
bool s_tag_use_vlw = false;

int s_scale_label_max_w = 0;
int s_scale_label_h = 0;

lgfx::LovyanGFX* s_draw = &tft;
LGFX_Sprite s_frame(&tft);
// Both sprites have identical format. Only the producer changes ownership.
LGFX_Sprite s_transfer(&tft);
LGFX_Sprite* s_renderTarget=&s_frame;
LGFX_Sprite* s_submitted=nullptr;
// Producer-only timing, in microseconds. Sweep is a subset of backdrop work.
enum Stage { Background, Sweep, Grid, Overlay, Aircraft, Labels, Notice, MapPrep, History, StageCount };
uint32_t s_stage[StageCount]={},s_stageSum[StageCount]={};
struct StageTimer {
  Stage stage; uint32_t start;
  explicit StageTimer(Stage st):stage(st),start(micros()){}
  ~StageTimer(){s_stage[stage]+=micros()-start;}
};
SemaphoreHandle_t s_transferDone=nullptr;
TaskHandle_t s_transferTask=nullptr;
bool s_parallel=true, s_inFlight=false, s_workerAttempted=false;
uint32_t s_workerSendUs=0;
unsigned s_fpsLimit=60;
uint32_t s_lastStartUs=0;

void transferTask(void*) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
    const uint32_t started=micros();
    // Notification publishes the pointer; semaphore returns ownership after DMA.
    LGFX_Sprite* const submitted=s_submitted;
    submitted->pushSprite(0,0);
    tft.waitDMA();
    s_workerSendUs=micros()-started;
    xSemaphoreGive(s_transferDone);
  }
}
// Producer-only. The semaphore establishes ownership and memory visibility.
void drainTransfer() {
  if(s_inFlight){xSemaphoreTake(s_transferDone,portMAX_DELAY);s_inFlight=false;}
}
bool ensureTransferWorker(){
  if(s_transferTask)return true;
  if(s_workerAttempted)return false;
  s_workerAttempted=true;
  s_transfer.setColorDepth(16);s_transfer.setPsram(true);
  if(!s_transfer.createSprite(240,240))return false;
  s_transfer.setRotation(0);s_transfer.setTextWrap(false);
  displayFontEnsureLoaded(s_transfer);
  s_transferDone=xSemaphoreCreateBinary();
  if(!s_transferDone){s_transfer.deleteSprite();return false;}
  if(xTaskCreatePinnedToCore(transferTask,"radar-spi",6144,nullptr,1,&s_transferTask,0)!=pdPASS){
    s_transferTask=nullptr;vSemaphoreDelete(s_transferDone);s_transferDone=nullptr;s_transfer.deleteSprite();return false;
  }
  Serial.println("radar: ping-pong display worker on core 0, render on core 1");
  return true;
}
bool s_frame_ready = false;
bool s_frame_hd = false;
constexpr int kStripHeight = 16;
int s_strip_y = 0;
bool s_strip_render = false;
unsigned long s_render_ms = 0;
static uint16_t s_strip_pixels[240 * kStripHeight];
static_assert(sizeof(s_strip_pixels)==7680, "Strip buffer size");
int localY(int y) { return y - s_strip_y; }
struct AirportRect { int x,y,w,h; };
static AirportRect s_airport_rects[32];
static size_t s_airport_count=0;

void rememberAirportRect(int x,int y,int w,int h) {
  if(s_airport_count<32) s_airport_rects[s_airport_count++]={x,y,w,h};
}
bool s_frame_wants_hd = false;
bool s_color_test = false;
bool s_color_dirty = true;
unsigned long s_last_render_ms=0;
bool s_force_direct_map = false;
bool s_map_swap_rb = config::kDisplayRgbOrder;
bool s_graphics_burst = false;
bool s_bezel_fx = true;
bool s_phosphor_fx = true;


class DrawScope {
 public:
  explicit DrawScope(lgfx::LovyanGFX& gfx) : prev_(s_draw) { s_draw = &gfx; }
  ~DrawScope() { s_draw = prev_; }

 private:
  lgfx::LovyanGFX* prev_;
};

uint16_t scale565(uint16_t c, uint8_t scale) {
  const uint16_t r = (((c >> 11) & 31u) * scale + 127u) / 255u;
  const uint16_t g = (((c >> 5) & 63u) * scale + 127u) / 255u;
  const uint16_t b = ((c & 31u) * scale + 127u) / 255u;
  return uint16_t((r << 11) | (g << 5) | b);
}

int absDiff(int a, int b) { return std::abs(a - b); }

int measureGfxHeight(const lgfx::GFXfont& font) {
  tft.setFont(&font);
  tft.setTextSize(1);
  return tft.fontHeight();
}

int measureVlwHeight(float size) {
  tft.setTextSize(size);
  return tft.fontHeight();
}

float findVlwSizeForHeight(int target_px) {
  float lo = 0.25f;
  float hi = 1.2f;
  for (int i = 0; i < 16; ++i) {
    const float mid = (lo + hi) * 0.5f;
    if (measureVlwHeight(mid) < target_px) {
      lo = mid;
    } else {
      hi = mid;
    }
  }
  return hi;
}

void applyScaleStyle();

const lgfx::GFXfont* pickGfxFontClosest(
    int target_px, const lgfx::GFXfont* const* candidates, size_t count) {
  const lgfx::GFXfont* best = candidates[0];
  int best_diff = absDiff(measureGfxHeight(*best), target_px);

  for (size_t i = 1; i < count; ++i) {
    const int diff = absDiff(measureGfxHeight(*candidates[i]), target_px);
    if (diff < best_diff) {
      best_diff = diff;
      best = candidates[i];
    }
  }
  return best;
}

void initLabelMetrics() {
  if (s_label_metrics_ready) {
    return;
  }

  const int cardinal_target = radar::kCardinalLabelHeightPx;

  if (displayFontIsSmooth()) {
    s_cardinal_use_vlw = true;
    s_cardinal_vlw_size = findVlwSizeForHeight(cardinal_target);
    const int cardinal_h = measureVlwHeight(s_cardinal_vlw_size);
    const int scale_target = cardinal_h - radar::kScaleBelowCardinalPx;
    s_scale_use_vlw = true;
    s_scale_vlw_size = findVlwSizeForHeight(scale_target);
  } else {
    const lgfx::GFXfont* cardinal_candidates[] = {&fonts::FreeSansBold12pt7b,
                                                  &fonts::FreeSansBold9pt7b};
    s_cardinal_gfx =
        pickGfxFontClosest(cardinal_target, cardinal_candidates, 2);
    s_cardinal_use_vlw = false;

    const int cardinal_h = measureGfxHeight(*s_cardinal_gfx);
    const int scale_target = cardinal_h - radar::kScaleBelowCardinalPx;
    const lgfx::GFXfont* scale_candidates[] = {&fonts::FreeSansBold9pt7b,
                                               &fonts::FreeSansBold12pt7b};
    s_scale_gfx = pickGfxFontClosest(scale_target, scale_candidates, 2);
    s_scale_use_vlw = false;
  }

  applyScaleStyle();
  s_scale_label_h = tft.fontHeight();
  s_scale_label_max_w = 0;
  char label[12];
  for (int i = radar::kZoomMin; i <= radar::kZoomMax; ++i) {
    for (bool miles : {false, true}) {
      radar::formatRing3Label(label, sizeof(label), i*0.5f,
                              miles);
      const int w = tft.textWidth(label);
      if (w > s_scale_label_max_w) {
        s_scale_label_max_w = w;
      }
    }
  }

  s_label_metrics_ready = true;
}

void initTagLabelMetrics() {
  if (s_tag_label_metrics_ready) {
    return;
  }

  const int target = radar::kAircraftTagLabelHeightPx;
  if (displayFontIsSmooth()) {
    s_tag_use_vlw = true;
    s_tag_vlw_size = findVlwSizeForHeight(target);
  } else {
    const lgfx::GFXfont* tag_candidates[] = {&fonts::FreeSansBold12pt7b,
                                               &fonts::FreeSansBold9pt7b};
    s_tag_gfx = pickGfxFontClosest(target, tag_candidates, 2);
    s_tag_use_vlw = false;
  }

  s_tag_label_metrics_ready = true;
}

void initPalette() {
  radar::kColorBackground = tft.color565(radar::kBgR, radar::kBgG, radar::kBgB);
  radar::kColorGrid = tft.color565(radar::kGridR, radar::kGridG, radar::kGridB);
  radar::kColorLabel = tft.color565(255, 255, 255);
  radar::kColorCenter = tft.color565(255, 255, 255);
  // GC9A01 BGR panel: swap R/B in color565 so logical red renders red on screen.
  if (config::kDisplayRgbOrder) {
    radar::kColorAircraft =
        tft.color565(radar::kAircraftB, radar::kAircraftG, radar::kAircraftR);
  } else {
    radar::kColorAircraft =
        tft.color565(radar::kAircraftR, radar::kAircraftG, radar::kAircraftB);
  }
  radar::kColorTrackVector =
      tft.color565(radar::kTrackR, radar::kTrackG, radar::kTrackB);
  radar::kColorTagType =
      tft.color565(radar::kTagTypeR, radar::kTagTypeG, radar::kTagTypeB);
  radar::kColorTagAltitude =
      tft.color565(radar::kTagAltR, radar::kTagAltG, radar::kTagAltB);
  radar::kColorRunway =
      tft.color565(radar::kRunwayR, radar::kRunwayG, radar::kRunwayB);
  radar::kColorRunwayLabel = tft.color565(radar::kRunwayLabelR, radar::kRunwayLabelG,
                                          radar::kRunwayLabelB);
  if (visual::mode()!=0) {
    radar::kColorBackground=tft.color565(0,0,0);
    radar::kColorGrid=tft.color565(0,65,0);
    radar::kColorLabel=tft.color565(140,255,140);
    radar::kColorCenter=tft.color565(100,255,100);
    radar::kColorAircraft=tft.color565(110,255,110);
    radar::kColorTrackVector=tft.color565(30,120,30);
    radar::kColorRunway=tft.color565(70,105,70);
    radar::kColorRunwayLabel=tft.color565(145,190,145);
    radar::kColorTagType=radar::kColorLabel;
    radar::kColorTagAltitude=radar::kColorLabel;
  }

}

constexpr float kKmPerDeg = 111.0f;
constexpr float kDegToRad = 3.14159265f / 180.0f;

void offsetKmFromCenter(float lat, float lon, float* dx_km, float* dy_km,
                        float* dist_km) {
  // Longitude degrees shrink toward the poles; scale by cos(latitude) so
  // east-west distance isn't overstated away from the equator.
  const float center_lat_rad =
      static_cast<float>(services::location::lat()) * kDegToRad;
  *dx_km = static_cast<float>(lon - services::location::lon()) * kKmPerDeg *
           cosf(center_lat_rad);
  *dy_km =
      static_cast<float>(lat - services::location::lat()) * kKmPerDeg;
  *dist_km = sqrtf((*dx_km) * (*dx_km) + (*dy_km) * (*dy_km));
}

/**
 * Dead-reckon an aircraft's position from its last-fetched fix along its ground
 * track, so it moves smoothly between ADS-B updates. Uses the same flat
 * 1° ≈ 111 km projection as offsetKmFromCenter(), so it round-trips exactly.
 */
void extrapolatedLatLon(const services::adsb::Aircraft& plane,
                        unsigned long base_ms, float* lat, float* lon) {
  *lat = plane.lat;
  *lon = plane.lon;
  if (base_ms == 0 || plane.gs_knots <= 0.0f) {
    return;
  }
  // Elapsed since the fix was measured = time since fetch + the fix's own age.
  const unsigned long elapsed_ms = (s_render_ms - base_ms) + plane.pos_age_ms;
  const float elapsed_h = static_cast<float>(elapsed_ms) / 3600000.0f;
  const float dist_km = plane.gs_knots * 1.852f * elapsed_h;  // knots -> km
  if (dist_km <= 0.0f) {
    return;
  }
  constexpr float kDegToRad = 0.01745329252f;
  const float rad = plane.track_deg * kDegToRad;  // track: 0 = N, 90 = E
  *lat = plane.lat + (dist_km * cosf(rad)) / kKmPerDeg;
  *lon = plane.lon + (dist_km * sinf(rad)) / kKmPerDeg;
}

float innerRingMaxKm() {
  const float outer_km = radar::rangeCurrent().outer_km;
  return outer_km * (static_cast<float>(radar::kGridOuterRadius -
                                       radar::kAircraftInsideRingInsetPx) /
                     static_cast<float>(radar::kGridOuterRadius));
}

/** Flat lat/lon as x/y: 1° ≈ 111 km, north = screen up. */
void latLonToScreen(float lat, float lon, int* out_x, int* out_y) {
  const float outer_km = radar::rangeCurrent().outer_km;
  const float px_per_km = static_cast<float>(radar::kGridOuterRadius) / outer_km;

  float dx_km = 0.0f;
  float dy_km = 0.0f;
  float dist_km = 0.0f;
  offsetKmFromCenter(lat, lon, &dx_km, &dy_km, &dist_km);

  *out_x = radar::kCenterX + static_cast<int>(lroundf(dx_km * px_per_km));
  *out_y = radar::kCenterY - static_cast<int>(lroundf(dy_km * px_per_km));
}

bool isInsideOuterRingKm(float dist_km) { return dist_km <= innerRingMaxKm(); }

int distSqFromCenter(int x, int y) {
  const int dx = x - radar::kCenterX;
  const int dy = y - radar::kCenterY;
  return dx * dx + dy * dy;
}

bool isInsideOuterRing(int x, int y) {
  const int max_r = radar::kGridOuterRadius - radar::kAircraftInsideRingInsetPx;
  return distSqFromCenter(x, y) <= max_r * max_r;
}

/** Rim dot from true bearing; always on screen edge (even if target is 50+ km away). */
bool beyondRingEdgeDotFromLatLon(float lat, float lon, int* out_x, int* out_y) {
  float dx_km = 0.0f;
  float dy_km = 0.0f;
  float dist_km = 0.0f;
  offsetKmFromCenter(lat, lon, &dx_km, &dy_km, &dist_km);
  if (dist_km < 0.01f) {
    return false;
  }
  if (isInsideOuterRingKm(dist_km)) {
    return false;
  }

  const int cx = radar::kCenterX;
  const int cy = radar::kCenterY;
  const int rim_r = radar::kCenterX - radar::kBeyondRingScreenMarginPx;
  const float angle_rad = atan2f(dx_km, dy_km);

  *out_x = cx + static_cast<int>(lroundf(sinf(angle_rad) * rim_r));
  *out_y = cy - static_cast<int>(lroundf(cosf(angle_rad) * rim_r));
  return true;
}

float sweepAngle();
// Display effect only: a contact brightens as the sweep passes, then decays
// with sweep phase (not frame count). This does not invent historic positions.
float phosphorPulse(int x,int y){
  const float bearing=atan2f(float(x-radar::kCenterX),float(radar::kCenterY-y));
  const float age=fmodf(sweepAngle()-bearing+12.5663706f,6.2831853f);
  const float remain=fmaxf(0.0f,1.0f-age/2.0943951f);
  return remain*remain;
}
uint16_t phosphorContact(float pulse){
  const unsigned green=125u+unsigned(130.0f*pulse);
  const unsigned rb=35u+unsigned(145.0f*pulse);
  return tft.color565(rb,green,rb);
}
void drawBeyondRingDot(int x,int y){
  const bool phosphorOn=s_phosphor_fx&&visual::sweep();
  const float pulse=phosphorOn?phosphorPulse(x,y):0.0f;
  const uint16_t color=phosphorOn?phosphorContact(pulse):radar::kColorAircraft;
  if(s_graphics_burst||(phosphorOn&&pulse>0.15f))
    s_draw->drawCircle(x,localY(y),radar::kBeyondRingDotRadiusPx+1,scale565(color,145));
  s_draw->fillSmoothCircle(x,localY(y),radar::kBeyondRingDotRadiusPx,color);
}

void clipPointToOuterRing(int x0, int y0, int* x1, int* y1) {
  const int max_r = radar::kGridOuterRadius;
  const int max_r_sq = max_r * max_r;
  if (distSqFromCenter(*x1, *y1) <= max_r_sq) {
    return;
  }

  const int dx = *x1 - x0;
  const int dy = *y1 - y0;
  float t = 1.0f;
  for (int step = 0; step < 20; ++step) {
    const int px = x0 + static_cast<int>(lroundf(dx * t));
    const int py = y0 + static_cast<int>(lroundf(dy * t));
    if (distSqFromCenter(px, py) <= max_r_sq) {
      *x1 = px;
      *y1 = py;
      return;
    }
    t -= 0.05f;
    if (t <= 0.0f) {
      *x1 = x0;
      *y1 = y0;
      return;
    }
  }
}

int speedLineLengthPx(float gs_knots) {
  if (gs_knots <= 0.0f) {
    return 0;
  }

  // Fixed screen scale: 60 s horizon at gs, not tied to current range zoom.
  constexpr float kKmPerKnotPerHorizon =
      1.852f * radar::kAircraftTrackHorizonSec / 3600.0f;
  const float px =
      gs_knots * kKmPerKnotPerHorizon * radar::kGridOuterRadius /
      radar::kAircraftTrackRefOuterKm * radar::kAircraftTrackLengthScale;

  const int len = static_cast<int>(px + 0.5f);
  if (len < radar::kAircraftSpeedLineMinPx) {
    return radar::kAircraftSpeedLineMinPx;
  }
  return len;
}

int noseLength(){return visual::mode()==0?radar::kAircraftNoseLenPx:5;}
int tailLength(){return visual::mode()==0?radar::kAircraftTailLenPx:2;}
int tailHalf(){return visual::mode()==0?radar::kAircraftTailHalfPx:3;}
void noseTip(int cx, int cy, float heading_deg, int* tip_x, int* tip_y) {
  constexpr float kDegToRad = 0.01745329252f;
  const float rad = heading_deg * kDegToRad;
  *tip_x = cx + static_cast<int>(lroundf(sinf(rad) * noseLength()));
  *tip_y = cy - static_cast<int>(lroundf(cosf(rad) * noseLength()));
}

void drawHeadingTriangle(int cx, int cy, float heading_deg, uint16_t color) {
  constexpr float kDegToRad = 0.01745329252f;
  const float rad = heading_deg * kDegToRad;
  const float sin_h = sinf(rad);
  const float cos_h = cosf(rad);

  int tip_x = 0;
  int tip_y = 0;
  noseTip(cx, cy, heading_deg, &tip_x, &tip_y);

  const int base_x =
      cx - static_cast<int>(lroundf(sin_h * static_cast<float>(tailLength())));
  const int base_y =
      cy + static_cast<int>(lroundf(cos_h * static_cast<float>(tailLength())));

  const int wing_x = static_cast<int>(lroundf(cos_h * tailHalf()));
  const int wing_y = static_cast<int>(lroundf(sin_h * tailHalf()));

  s_draw->fillTriangle(tip_x, localY(tip_y), base_x + wing_x, localY(base_y + wing_y),
                       base_x - wing_x, localY(base_y - wing_y), color);
  const uint16_t edge = s_graphics_burst?uint16_t(0xFFFF):color;
  s_draw->drawWideLine(tip_x,localY(tip_y),base_x+wing_x,localY(base_y+wing_y),0.5f,edge);
  s_draw->drawWideLine(tip_x,localY(tip_y),base_x-wing_x,localY(base_y-wing_y),0.5f,edge);
  s_draw->drawWideLine(base_x-wing_x,localY(base_y-wing_y),base_x+wing_x,localY(base_y+wing_y),0.5f,edge);
  if (s_graphics_burst) {
    s_draw->drawPixel(cx, localY(cy), 0xFFFF);
  }
}

void drawSpeedVector(int cx, int cy, float heading_deg, float track_deg,
                     float gs_knots, uint16_t color) {
  const int len = speedLineLengthPx(gs_knots);
  if (len <= 0) {
    return;
  }

  int tip_x = 0;
  int tip_y = 0;
  noseTip(cx, cy, heading_deg, &tip_x, &tip_y);

  constexpr float kDegToRad = 0.01745329252f;
  const float rad = track_deg * kDegToRad;
  int ex = tip_x + static_cast<int>(lroundf(sinf(rad) * len));
  int ey = tip_y - static_cast<int>(lroundf(cosf(rad) * len));
  clipPointToOuterRing(tip_x, tip_y, &ex, &ey);
  if (ex == tip_x && ey == tip_y) {
    return;
  }
  s_draw->drawWideLine(tip_x, localY(tip_y), ex, localY(ey), radar::kAircraftTrackLineHalfWidth, color);
}

void applyTagStyle() {
  if (s_tag_use_vlw && displayFontEnsureLoaded(*s_draw)) {
    displayFontSetSmoothSize(*s_draw, s_tag_vlw_size);
  } else {
    displayFontSetBitmap(*s_draw, s_tag_gfx);
  }
}

// Keep symbol and text rectangles apart; bounded static storage, no heap use.
struct TagRect { int x,y,w,h; };
static TagRect occupied[2*services::adsb::kMaxAircraft+40];
static size_t occupiedCount=0;
void reserveRect(TagRect r){if(occupiedCount<sizeof(occupied)/sizeof(occupied[0]))occupied[occupiedCount++]=r;}
bool fitsTag(TagRect r){
  // Entire rectangle must lie on the visible circular display.
  for(int x:{r.x,r.x+r.w-1}) for(int y:{r.y,r.y+r.h-1})
    if(distSqFromCenter(x,y)>116*116)return false;
  for(size_t i=0;i<occupiedCount;++i){const auto& q=occupied[i];
    if(r.x<q.x+q.w+1 && r.x+r.w+1>q.x && r.y<q.y+q.h+1 && r.y+r.h+1>q.y)return false;
  }
  return true;
}
void drawAircraftTag(int x,int y,const services::adsb::Aircraft& plane){
  const uint8_t mask=visual::labels(visual::mode());
  const char* lines[]={plane.callsign,plane.type,plane.alt};
  const uint16_t colors[]={radar::kColorLabel,radar::kColorTagType,radar::kColorTagAltitude};
  if(!mask)return;
  if(visual::mode()==0){initTagLabelMetrics();applyTagStyle();}
  else {s_draw->setFont(&fonts::Font0);s_draw->setTextSize(1);}
  int count=0,w=0;
  for(int i=0;i<3;++i)if((mask&(1<<i))&&lines[i][0]){++count;w=std::max(w,(int)s_draw->textWidth(lines[i]));}
  if(!count)return;
  const int lh=s_draw->fontHeight(),h=count*lh+2;w+=4;
  const int gap=noseLength()+3;
  const int side=x<radar::kCenterX?1:-1;
  TagRect chosen{};bool found=false;
  for(int dy:{0,-lh,lh,-2*lh,2*lh}){
    for(int dir:{side,-side}){
      TagRect r{dir>0?x+gap:x-gap-w,y-h/2+dy,w,h};
      if(fitsTag(r)){chosen=r;found=true;break;}
    }if(found)break;
  }
  if(!found)for(int dir:{-1,1}){
    TagRect r{x-w/2,dir<0?y-gap-h:y+gap,w,h};if(fitsTag(r)){chosen=r;found=true;break;}
  }
  if(!found)return; // symbol remains visible; nearest targets get first choice
  reserveRect(chosen);
  s_draw->fillRect(chosen.x,localY(chosen.y),chosen.w,chosen.h,radar::kColorBackground);
  s_draw->setTextDatum(textdatum_t::top_left);
  int ly=chosen.y+1;
  for(int i=0;i<3;++i)if((mask&(1<<i))&&lines[i][0]){
    s_draw->setTextColor(colors[i],radar::kColorBackground);
    s_draw->drawString(lines[i],chosen.x+2,localY(ly));ly+=lh;
  }
}

struct AircraftDrawItem {
  size_t index = 0;
  int x = 0;
  int y = 0;
  int dist_sq = 0;
};

struct BeyondDotDrawItem {
  size_t index = 0;
  int x = 0;
  int y = 0;
  int dist_sq = 0;
};

void sortDrawItemsFarFirst(AircraftDrawItem* items, size_t count) {
  for (size_t i = 1; i < count; ++i) {
    const AircraftDrawItem key = items[i];
    size_t j = i;
    while (j > 0 && items[j - 1].dist_sq < key.dist_sq) {
      items[j] = items[j - 1];
      --j;
    }
    items[j] = key;
  }
}

void sortBeyondDotsFarFirst(BeyondDotDrawItem* items, size_t count) {
  for (size_t i = 1; i < count; ++i) {
    const BeyondDotDrawItem key = items[i];
    size_t j = i;
    while (j > 0 && items[j - 1].dist_sq < key.dist_sq) {
      items[j] = items[j - 1];
      --j;
    }
    items[j] = key;
  }
}

float s_frameAngle=0;
float sweepAngle();
bool mapMatches();

void drawAircraft() {
  uint32_t aircraftStart=micros();
  initLabelMetrics();

  // Snapshot under the adsb lock (the fetch may run on another thread).
  static services::adsb::Aircraft planes[services::adsb::kMaxAircraft];
  unsigned long base_ms = 0;
  static unsigned long cached_base_ms=0;
  static size_t n=0;
  if(!s_strip_render || s_strip_y==0) {
    n=services::adsb::snapshotAircraft(planes,services::adsb::kMaxAircraft,&cached_base_ms);
    s_render_ms=millis();
  }
  base_ms=cached_base_ms;

  AircraftDrawItem items[services::adsb::kMaxAircraft];
  BeyondDotDrawItem dots[services::adsb::kMaxAircraft];
  size_t draw_count = 0;
  size_t dot_count = 0;
  bool marked=false;int markX=0,markY=0;
  const bool manual=services::spotlight::manual();

  for (size_t i = 0; i < n; ++i) {
    // Dead-reckoned position for smooth motion between fetches.
    float lat = 0.0f;
    float lon = 0.0f;
    extrapolatedLatLon(planes[i], base_ms, &lat, &lon);

    float dx_km = 0.0f;
    float dy_km = 0.0f;
    float dist_km = 0.0f;
    offsetKmFromCenter(lat, lon, &dx_km, &dy_km, &dist_km);

    if (isInsideOuterRingKm(dist_km)) {
      int x = 0;
      int y = 0;
      latLonToScreen(lat, lon, &x, &y);
      items[draw_count].index = i;
      items[draw_count].x = x;
      items[draw_count].y = y;
      items[draw_count].dist_sq = distSqFromCenter(x, y);
      ++draw_count;
      continue;
    }

    int dot_x = 0;
    int dot_y = 0;
    if (!beyondRingEdgeDotFromLatLon(lat, lon, &dot_x, &dot_y)) {
      continue;
    }
    dots[dot_count].index = i;
    dots[dot_count].x = dot_x;
    dots[dot_count].y = dot_y;
    dots[dot_count].dist_sq = distSqFromCenter(dot_x, dot_y);
    ++dot_count;
  }

  sortBeyondDotsFarFirst(dots, dot_count);
  for (size_t d = 0; d < dot_count; ++d) {
    drawBeyondRingDot(dots[d].x, dots[d].y);
    if(manual&&services::spotlight::highlight(planes[dots[d].index].hex)){
      marked=true;markX=dots[d].x;markY=dots[d].y;
    }
  }

  sortDrawItemsFarFirst(items, draw_count);
  for (size_t d = 0; d < draw_count; ++d) {
    const size_t i = items[d].index;
    const int x = items[d].x;
    const int y = items[d].y;
    drawSpeedVector(x, y, planes[i].nose_deg, planes[i].track_deg,
                    planes[i].gs_knots, radar::kColorTrackVector);
    uint16_t targetColor=radar::kColorAircraft;
    if(s_phosphor_fx&&visual::sweep()){
      const float pulse=phosphorPulse(x,y);
      targetColor=phosphorContact(pulse);
      if(pulse>0.15f)s_draw->drawCircle(x,localY(y),noseLength()+1,scale565(targetColor,145));
    }else if(visual::sweep()) {
      float bearing=atan2f(float(x-radar::kCenterX),float(radar::kCenterY-y));
      float age=fmodf(sweepAngle()-bearing+12.5663706f,6.2831853f);
      unsigned g=120+unsigned(135*fmaxf(0.0f,1.0f-age/1.04719755f));
      targetColor=tft.color565(g/3,g,g/3);
    }
    drawHeadingTriangle(x, y, planes[i].nose_deg, targetColor);
    if(services::spotlight::highlight(planes[i].hex)){
      if(manual){marked=true;markX=x;markY=y;}
      else s_draw->drawCircle(x,localY(y),10,tft.color565(255,230,110));
    }
  }
  s_stage[Aircraft]+=micros()-aircraftStart;
  StageTimer labelTimer(Labels);
  occupiedCount=0;
  // Avoid covering the selected symbol with the HUD; keep the rectangular
  // text within the safe circular region and reserve it from normal tags.
  const int hudY=marked&&markY>161?38:174;
  if(manual){reserveRect({43,hudY,154,32});if(marked)reserveRect({markX-11,markY-11,23,23});}
  reserveRect({110,0,20,19});reserveRect({110,220,20,20});
  reserveRect({0,108,19,24});reserveRect({220,108,20,24});
  reserveRect({radar::kCenterX+radar::kGridOuterRadius-radar::kScaleGapFromOuterRing-s_scale_label_max_w-4,radar::kCenterY-s_scale_label_h/2-3,s_scale_label_max_w+8,s_scale_label_h+6});
  reserveRect({116,116,8,8});
  if(visual::map()&&!mapMatches())reserveRect({76,22,88,13});
  if(visual::map()&&!s_frame_hd)reserveRect({90,204,60,10});
  for(size_t i=0;i<s_airport_count;++i){const auto& a=s_airport_rects[i];reserveRect({a.x,a.y,a.w,a.h});}
  for(size_t d=0;d<draw_count;++d){int r=noseLength()+1;reserveRect({items[d].x-r,items[d].y-r,2*r+1,2*r+1});}
  for(size_t d=draw_count;d>0;--d){const auto& item=items[d-1];drawAircraftTag(item.x,item.y,planes[item.index]);}
  if(manual){
    const uint16_t gold=tft.color565(255,218,87),bg=tft.color565(9,24,29);
    if(marked){s_draw->drawCircle(markX,localY(markY),10,0);s_draw->drawCircle(markX,localY(markY),11,gold);}
    // Safe-circle geometry: x=43..196, y=174..205 or 38..69.
    s_draw->fillRoundRect(43,localY(hudY),154,32,5,bg);
    s_draw->drawRoundRect(43,localY(hudY),154,32,5,gold);
    s_draw->setFont(&fonts::Font0);s_draw->setTextSize(1);s_draw->setTextDatum(textdatum_t::middle_center);
    s_draw->setTextColor(gold,bg);
    const auto& a=services::spotlight::selected();
    char title[25];
    if(services::spotlight::hasTarget())snprintf(title,sizeof(title),"%.8s  %.4s",*a.callsign?a.callsign:a.hex,a.type);
    else snprintf(title,sizeof(title),"KEIN FLUGZEUG");
    s_draw->drawString(title,120,localY(hudY+8));
    s_draw->setTextColor(0xFFFF,bg);
    s_draw->drawString(!services::spotlight::hasTarget()?"Warte auf ADS-B":!services::spotlight::live()?"ZIEL VERLOREN":"Drehen: Flugzeug",120,localY(hudY+18));
    s_draw->drawString(services::spotlight::live()?"Klick: Foto / Details":"Lang: Zurueck",120,localY(hudY+26));
    s_draw->setTextDatum(textdatum_t::top_left);
  }
}

void applyCardinalStyle() {
  if(s_strip_render){s_draw->setFont(&fonts::Font0);s_draw->setTextSize(2);return;}
  if (s_cardinal_use_vlw) {
    displayFontSetSmoothSize(*s_draw, s_cardinal_vlw_size);
  } else {
    displayFontSetBitmap(*s_draw, s_cardinal_gfx);
  }
}

void applyScaleStyle() {
  if(s_strip_render){s_draw->setFont(&fonts::Font0);s_draw->setTextSize(1);return;}
  if (s_scale_use_vlw) {
    displayFontSetSmoothSize(*s_draw, s_scale_vlw_size);
  } else {
    displayFontSetBitmap(*s_draw, s_scale_gfx);
  }
}

void drawCardinalLabel(const char* text, int x, int y, textdatum_t datum) {
  applyCardinalStyle();
  s_draw->setTextDatum(datum);
  s_draw->setTextColor(radar::kColorLabel, radar::kColorBackground);
  s_draw->drawString(text, x, localY(y));
}

void drawScaleLabelWithBackground(const char* text, int x, int y) {
  applyScaleStyle();
  s_draw->setTextDatum(textdatum_t::middle_right);

  const int tw = s_draw->textWidth(text);
  const int th = s_draw->fontHeight();
  constexpr int kPadX = 3;
  constexpr int kPadY = 2;

  const int left = x - tw - kPadX;
  const int top = y - th / 2 - kPadY;

  s_draw->fillRect(left, localY(top), tw + kPadX * 2, th + kPadY * 2,
                   radar::kColorBackground);
  s_draw->setTextColor(visual::mode()==0?radar::kColorGrid:radar::kColorLabel, radar::kColorBackground);
  s_draw->drawString(text, x, localY(y));
}

void drawGridRing(int cx, int cy, int r, uint16_t color) {
  if (r <= 0) {
    return;
  }
  const int thickness = visual::mode()==0 ?
      std::max(1, static_cast<int>(radar::kGridStrokeHalfWidth * 2.0f)) : 1;
  for (int i = 0; i < thickness && r - i > 0; ++i) {
    s_draw->drawCircle(cx, localY(cy), r - i, color);
  }
}

void drawRings(int cx, int cy, int outer_radius) {
  for (int i = 1; i <= radar::kRingCount; ++i) {
    const int r = (outer_radius * i) / radar::kRingCount;
    drawGridRing(cx, cy, r, radar::kColorGrid);
  }
}

void drawCrosshairs(int cx, int cy, int radius, uint16_t color) {
  if(visual::mode()!=0){s_draw->drawFastVLine(cx,localY(cy-radius),2*radius+1,color);s_draw->drawFastHLine(cx-radius,localY(cy),2*radius+1,color);return;}
  s_draw->drawWideLine(cx, localY(cy - radius), cx, localY(cy + radius),
                       radar::kGridStrokeHalfWidth, color);
  s_draw->drawWideLine(cx - radius, localY(cy), cx + radius, localY(cy),
                       radar::kGridStrokeHalfWidth, color);
}

void drawCenterDot(int cx, int cy) {
  s_draw->fillSmoothCircle(cx, localY(cy), radar::kCenterDotRadius, radar::kColorCenter);
}

void drawCardinalLabels() {
  const int cx = radar::kCenterX;
  const int cy = radar::kCenterY;
  const int edge = radar::kSize - 1;

  drawCardinalLabel("N", cx, radar::kCardinalNorthOffsetY, textdatum_t::top_center);
  drawCardinalLabel("S", cx, edge + radar::kCardinalSouthOffsetY,
                    textdatum_t::bottom_center);
  drawCardinalLabel("W", 0, cy, textdatum_t::middle_left);
  drawCardinalLabel("E", edge, cy, textdatum_t::middle_right);
}

int scaleLabelAnchorX(int cx, int outer_radius) {
  return cx + outer_radius - radar::kScaleGapFromOuterRing;
}

void drawScaleLabel(int cx, int cy, int outer_radius) {
  char scale_label[12];
  radar::formatCurrentRing3Label(scale_label, sizeof(scale_label));
  drawScaleLabelWithBackground(scale_label,
                               scaleLabelAnchorX(cx, outer_radius), cy);
}

// Map files live in LittleFS and are opened once per rendered frame.
int mapIndex() { return services::mapstore::frameAvailable()?0:-1; }
bool mapMatches(){return mapIndex()>=0;}
float sweepAngle() {return s_frameAngle;}
// Map: typed RGB565 scanlines, full display resolution. Classic: original RGB332 path.
// Tone correction is cached in native RGB565; sweep uses integer blending.
uint16_t* s_tonedMap=nullptr;
uint32_t s_toneRevision=0;
unsigned s_toneKey=0;
bool s_toneValid=false;
// Native map cache in the exact byte order of the active sprite.
uint16_t* s_rawMap=nullptr;
uint32_t s_rawMapRevision=0;
unsigned s_rawMapKey=0;
bool s_rawMapValid=false, s_rawMapSwapped=false;
bool s_fastBackdrop=true;
bool s_nativeBackdropUsed=false;
LGFX_Sprite* s_backdropTarget=nullptr;
// Probe both sprites independently using the existing typed pushImage API.
// A mismatch in storage layout automatically selects the known V2.4 path.
struct RawLayout { bool checked=false, valid=false, swapped=false; };
RawLayout s_layoutA, s_layoutB;
inline uint16_t swapBytes(uint16_t v){return uint16_t((v<<8)|(v>>8));}
RawLayout& rawLayout(LGFX_Sprite& frame){
  RawLayout& layout=(&frame==&s_frame)?s_layoutA:s_layoutB;
  if(layout.checked)return layout;
  layout.checked=true;
  if(frame.width()!=240||frame.height()!=240||!frame.getBuffer())return layout;
  const uint16_t probe[4]={0x1234,0xF81F,0x07E0,0xABCD};
  frame.pushImage(0,0,2,2,reinterpret_cast<const lgfx::rgb565_t*>(probe));
  const auto* raw=static_cast<const uint16_t*>(frame.getBuffer());
  for(bool swapped:{false,true}){
    const auto enc=[swapped](uint16_t v){return swapped?swapBytes(v):v;};
    if(raw[0]==enc(probe[0])&&raw[1]==enc(probe[1])&&raw[240]==enc(probe[2])&&raw[241]==enc(probe[3])){
      layout.valid=true;layout.swapped=swapped;break;
    }
  }
  Serial.printf("radar: native backdrop buffer=%c valid=%u swapped=%u\n",&frame==&s_frame?'A':'B',unsigned(layout.valid),unsigned(layout.swapped));
  return layout;
}

// Native RGB565 working image, and compact per-bearing list of pixels inside the radar.
constexpr unsigned kPixels=240u*240u;
uint16_t* s_backdrop=nullptr;
uint16_t* s_bearingPixels=nullptr;
uint32_t s_bearingOffsets[1025]{};
bool s_bearingsReady=false;
bool ensureBackdrop(){
  if(!s_backdrop)s_backdrop=static_cast<uint16_t*>(heap_caps_malloc(kPixels*2,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
  return s_backdrop!=nullptr;
}
bool ensureBearings(){
  if(s_bearingsReady)return true;
  if(!s_bearingPixels)s_bearingPixels=static_cast<uint16_t*>(heap_caps_malloc(kPixels*2,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
  if(!s_bearingPixels)return false;
  static uint32_t counts[1024];
  memset(counts,0,sizeof(counts));
  constexpr int r=radar::kGridOuterRadius;
  for(int y=0;y<240;++y)for(int x=0;x<240;++x){int dx=x-120,dy=y-120;if(dx*dx+dy*dy<=r*r)++counts[pgm_read_word(&visual::kBearing[y*240+x])&1023u];}
  for(unsigned i=0;i<1024;++i){s_bearingOffsets[i+1]=s_bearingOffsets[i]+counts[i];counts[i]=s_bearingOffsets[i];}
  for(int y=0;y<240;++y)for(int x=0;x<240;++x){int dx=x-120,dy=y-120;if(dx*dx+dy*dy<=r*r){unsigned i=y*240+x;unsigned a=pgm_read_word(&visual::kBearing[i])&1023u;s_bearingPixels[counts[a]++]=static_cast<uint16_t>(i);}}
  s_bearingsReady=true;return true;
}
uint16_t tonePixel(uint16_t v,unsigned contrast,unsigned saturation,unsigned brightness){
  unsigned r=maptone::contrastChannel(((v>>11)&31)*255u/31u,contrast);
  unsigned g=maptone::contrastChannel(((v>>5)&63)*255u/63u,contrast);
  unsigned b=maptone::contrastChannel((v&31)*255u/31u,contrast);
  maptone::saturate(r,g,b,saturation);
  r=maptone::brightnessChannel(r,brightness);g=maptone::brightnessChannel(g,brightness);b=maptone::brightnessChannel(b,brightness);
  if(s_map_swap_rb)std::swap(r,b);
  return uint16_t(((r>>3)<<11)|((g>>2)<<5)|(b>>3));
}
void drawBackdrop(){
  bool hasMap=visual::map()&&mapMatches();
  const bool sweeping=visual::sweep();
  const unsigned contrast=visual::contrast(), saturation=visual::saturation(), brightness=visual::brightness();
  const unsigned key=contrast|(saturation<<8)|(brightness<<16)|(unsigned(s_map_swap_rb)<<24);
  const uint32_t rev=services::mapstore::frameRevision();
  if(hasMap&&!s_tonedMap)s_tonedMap=static_cast<uint16_t*>(heap_caps_malloc(240u*240u*2u,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
  if(hasMap&&s_tonedMap&&(!s_toneValid||s_toneRevision!=rev||s_toneKey!=key)){
    s_toneValid=false;s_rawMapValid=false;
    if(services::mapstore::readRows(0,240,s_tonedMap)){
      for(unsigned i=0;i<240u*240u;++i)s_tonedMap[i]=tonePixel(s_tonedMap[i],contrast,saturation,brightness);
      s_toneRevision=rev;s_toneKey=key;s_toneValid=true;
    }else hasMap=false;
  }
  if(!hasMap&&!sweeping){s_draw->fillScreen(radar::kColorBackground);return;}
  if(hasMap&&s_toneValid&&!sweeping){s_draw->pushImage(0,0,240,240,reinterpret_cast<const lgfx::rgb565_t*>(s_tonedMap));return;}
  const unsigned head=static_cast<unsigned>(sweepAngle()*1024.0f/6.2831853f)&1023u;
  uint8_t glow[171], rbGlow[171];
  const unsigned intensity=visual::intensity();
  const bool phosphorOn=s_phosphor_fx;
  for(unsigned a=0;a<171;++a){
    if(phosphorOn){const auto g=phosphor::profile(a,intensity);glow[a]=uint8_t(g.green);rbGlow[a]=uint8_t(g.rb);}
    else{unsigned remain=171-a;glow[a]=uint8_t(154u*remain*remain*intensity/(171u*171u*100u));rbGlow[a]=glow[a];}
  }
  // Fast path: one bulk blit, only visit the illuminated sector (~1/6 of disc).
  uint16_t* target=nullptr;
  bool direct=false, swapped=false;
  if(sweeping&&s_fastBackdrop&&s_backdropTarget&&(!hasMap||s_toneValid)){
    const auto& layout=rawLayout(*s_backdropTarget);
    if(layout.valid){
      swapped=layout.swapped;
      if(!hasMap||!swapped)direct=true;
      else{
        if(!s_rawMap)s_rawMap=static_cast<uint16_t*>(heap_caps_malloc(kPixels*2,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
        if(s_rawMap){
          if(!s_rawMapValid||s_rawMapRevision!=s_toneRevision||s_rawMapKey!=s_toneKey||s_rawMapSwapped!=swapped){
            for(unsigned i=0;i<kPixels;++i)s_rawMap[i]=swapBytes(s_tonedMap[i]);
            s_rawMapRevision=s_toneRevision;s_rawMapKey=s_toneKey;s_rawMapSwapped=swapped;s_rawMapValid=true;
          }
          direct=true;
        }
      }
      if(direct)target=static_cast<uint16_t*>(s_backdropTarget->getBuffer());
    }
  }
  if(sweeping&&(direct||ensureBackdrop())&&ensureBearings()&&(!hasMap||s_toneValid)){
    s_nativeBackdropUsed=direct;
    if(!direct){target=s_backdrop;swapped=false;}
    if(hasMap)memcpy(target,(direct&&swapped)?s_rawMap:s_tonedMap,kPixels*2);else memset(target,0,kPixels*2);
    // Per-angle channel lookup replaces three divisions per affected pixel.
    struct Blend {uint16_t red[32],green[64],blue[32];};
    static Blend* lut=nullptr;
    static unsigned lutIntensity=0;
    const unsigned lutKey=intensity|(unsigned(phosphorOn)<<8);
    if(!lut)lut=static_cast<Blend*>(heap_caps_malloc(171*sizeof(Blend),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    if(lut&&lutIntensity!=lutKey){
      for(unsigned age=0;age<171;++age){const unsigned a=glow[age],inv=255-a;auto& b=lut[age];
        for(unsigned i=0;i<32;++i){unsigned v=phosphorOn?phosphor::lift(i,31,rbGlow[age]):phosphor::legacyRB(i,a);b.red[i]=uint16_t(v<<11);b.blue[i]=uint16_t(v);}
        for(unsigned i=0;i<64;++i)b.green[i]=uint16_t(((i*inv+63*a+127)/255)<<5);
      }lutIntensity=lutKey;
    }
    { StageTimer sweepTimer(Sweep);
    for(unsigned age=0;age<171;++age){
      const unsigned a=glow[age];if(!a)continue;
      const unsigned inv=255-a, bearing=(head+1024u-age)&1023u;
      const uint32_t begin=s_bearingOffsets[bearing],end=s_bearingOffsets[bearing+1];
      if(!hasMap){
        const unsigned rb=phosphorOn?phosphor::lift(0,31,rbGlow[age]):phosphor::legacyRB(0,a),g=(63*a+127)/255;
        const uint16_t native=uint16_t((rb<<11)|(g<<5)|rb);
        const uint16_t color=swapped?swapBytes(native):native;
        for(uint32_t j=begin;j<end;++j)target[s_bearingPixels[j]]=color;
      }else if(lut){
        Blend b;memcpy(&b,&lut[age],sizeof(b));
        for(uint32_t j=begin;j<end;++j){const unsigned pos=s_bearingPixels[j],v=swapped?swapBytes(target[pos]):target[pos];const uint16_t out=b.red[(v>>11)&31]|b.green[(v>>5)&63]|b.blue[v&31];target[pos]=swapped?swapBytes(out):out;}
      }else{
        for(uint32_t j=begin;j<end;++j){const unsigned pos=s_bearingPixels[j],v=swapped?swapBytes(target[pos]):target[pos];const unsigned r=phosphorOn?phosphor::lift((v>>11)&31,31,rbGlow[age]):phosphor::legacyRB((v>>11)&31,a),g=(((v>>5)&63)*inv+63*a+127)/255,b=phosphorOn?phosphor::lift(v&31,31,rbGlow[age]):phosphor::legacyRB(v&31,a);const uint16_t out=uint16_t((r<<11)|(g<<5)|b);target[pos]=swapped?swapBytes(out):out;}
      }
    }
    } // sweep timer
    if(!direct)s_draw->pushImage(0,0,240,240,reinterpret_cast<const lgfx::rgb565_t*>(s_backdrop));
    return;
  }
  uint16_t row[240];
  for(int y=0;y<240;++y){
    if(hasMap&&s_toneValid)memcpy(row,s_tonedMap+y*240,sizeof(row));
    else if(hasMap&&services::mapstore::readRows(y,1,row))for(auto& v:row)v=tonePixel(v,contrast,saturation,brightness);
    else memset(row,0,sizeof(row));
    if(sweeping){
      StageTimer sweepTimer(Sweep);
      const int dy=y-120;
      for(int x=0;x<240;++x){
        const int dx=x-120;
        if(dx*dx+dy*dy>radar::kGridOuterRadius*radar::kGridOuterRadius)continue;
        const unsigned age=(head+1024u-pgm_read_word(&visual::kBearing[y*240+x]))&1023u;
        if(age>=171)continue;
        const unsigned a=glow[age], inv=255-a, v=row[x];
        const unsigned r=phosphorOn?phosphor::lift((v>>11)&31,31,rbGlow[age]):phosphor::legacyRB((v>>11)&31,a);
        const unsigned g=(((v>>5)&63)*inv+63*a+127)/255;
        const unsigned b=phosphorOn?phosphor::lift(v&31,31,rbGlow[age]):phosphor::legacyRB(v&31,a);
        row[x]=uint16_t((r<<11)|(g<<5)|b);
      }
    }
    s_draw->pushImage(0,y,240,1,reinterpret_cast<const lgfx::rgb565_t*>(row));
  }
}
void drawSweepHead(){
  // In phosphor mode the bright head is part of the continuous backdrop.
  // No dark solid strokes may overwrite the already illuminated sector.
  if(!visual::sweep()||s_phosphor_fx)return;
  const float a=sweepAngle();const int r=radar::kGridOuterRadius;
  s_draw->drawWideLine(120,localY(120),120+r*sinf(a-0.012f),localY(120)-r*cosf(a-0.012f),0.65f,tft.color565(35,145,55));
  s_draw->drawWideLine(120,localY(120),120+r*sinf(a),localY(120)-r*cosf(a),0.55f,tft.color565(135,255,135));
}
void drawMapNotice() {
  if(!visual::map() || mapMatches()) return;
  s_draw->setFont(&fonts::Font0); s_draw->setTextSize(1);
  s_draw->setTextDatum(textdatum_t::middle_center);
  s_draw->setTextColor(tft.color565(255,230,100),0);
  s_draw->fillRect(76,localY(22),88,13,radar::kColorBackground);
  s_draw->drawString("MAP NOT SET",120,localY(28));
  s_draw->setTextDatum(textdatum_t::top_left);
}

void drawInstrumentBezel() {
  if (!s_bezel_fx) return;
  const uint16_t ringOuter = tft.color565(12, 34, 24);
  const uint16_t ringInner = tft.color565(36, 120, 52);
  s_draw->drawCircle(120, localY(120), 118, ringOuter);
  s_draw->drawCircle(120, localY(120), 117, ringOuter);
  s_draw->drawCircle(120, localY(120), 114, ringInner);
  for (int i = 0; i < 60; ++i) {
    const float a = 6.2831853f * float(i) / 60.0f;
    const int r0 = (i % 5 == 0) ? 108 : 111;
    const int r1 = 114;
    const uint16_t c = (i % 5 == 0) ? tft.color565(80, 170, 100) : tft.color565(24, 80, 40);
    const int x0 = 120 + int(lroundf(sinf(a) * r0));
    const int y0 = 120 - int(lroundf(cosf(a) * r0));
    const int x1 = 120 + int(lroundf(sinf(a) * r1));
    const int y1 = 120 - int(lroundf(cosf(a) * r1));
    s_draw->drawLine(x0, localY(y0), x1, localY(y1), c);
  }
}

template <typename Gfx>
void drawStaticGrid(Gfx& gfx) {
  initLabelMetrics();
  const DrawScope scope(gfx);
  if(!s_strip_render)displayFontEnsureLoaded(gfx);
  const int cx = radar::kCenterX;
  const int cy = radar::kCenterY;
  const int grid_r = radar::kGridOuterRadius;

  const unsigned long period=1000UL*visual::period();
  if(!s_strip_render || s_strip_y==0) s_frameAngle=6.2831853f*float(millis()%period)/float(period);
  { StageTimer timer(Background); drawBackdrop(); }
  s_stage[Background]-=s_stage[Sweep];
  if (s_graphics_burst) { StageTimer timer(Grid); drawInstrumentBezel(); }
  { StageTimer timer(Grid); drawRings(cx, cy, grid_r);
    drawCrosshairs(cx, cy, grid_r, radar::kColorGrid); }
  { StageTimer timer(Sweep); drawSweepHead(); }
  { StageTimer timer(Overlay); s_airport_count=0;
    runway::drawLargeAirportRunways(gfx,s_strip_y,s_strip_render && s_strip_y!=0,s_strip_render,rememberAirportRect); }
  { StageTimer timer(Grid); drawCenterDot(cx, cy);
    drawCardinalLabels(); drawScaleLabel(cx, cy, grid_r); }
  gfx.setTextDatum(textdatum_t::top_left);
}

bool ensureFrameSprite(){
  if(s_frame_ready)return true;
  s_frame.setColorDepth(16);s_frame.setPsram(true);
  if(!s_frame.createSprite(240,240)){Serial.println("radar: RGB565 PSRAM allocation failed");return false;}
  s_frame_hd=s_frame_ready=true;
  s_frame.setRotation(0);s_frame.setTextWrap(false);s_color_dirty=true;
  Serial.printf("radar: RGB565 full frame; PSRAM free=%u\n",unsigned(ESP.getFreePsram()));
  return true;
}

void drawColorBars(lgfx::LovyanGFX& gfx, int top) {
  constexpr uint16_t colors[]={0xF800,0x07E0,0x001F,0xFFFF,0x8410,0x0000};
  uint16_t line[144];
  for(int x=0;x<144;++x){
    uint16_t v=colors[x/24];
    if(s_map_swap_rb)v=uint16_t(((v&31u)<<11)|(v&0x07E0u)|((v>>11)&31u));
    line[x]=v;
  }
  for(int y=top;y<top+32;++y)
    gfx.pushImage(48,localY(y),144,1,reinterpret_cast<const lgfx::rgb565_t*>(line));
}
void drawColorTest(lgfx::LovyanGFX& gfx) {
  gfx.fillScreen(0);
  gfx.setFont(&fonts::Font0); gfx.setTextSize(1);
  gfx.setTextDatum(textdatum_t::middle_center); gfx.setTextColor(uint16_t(0xFFFF),uint16_t(0));
  gfx.drawString(&gfx==&tft?"DIRECT PANEL":(s_frame_hd?"FULL 16 BIT":"SPRITE 8 BIT"),120,localY(62));
  gfx.drawString("R   G   B   W  GR  K",120,localY(110));
  gfx.drawString("DIRECT PANEL",120,localY(140));
  gfx.drawString(s_map_swap_rb?"RB SWAP ON":"RB SWAP OFF",120,localY(194));
  drawColorBars(gfx,72);
}

// Full-frame rendering, with cached static backgrounds in non-sweeping modes.
uint32_t s_renderUs=0,s_sendUs=0;
uint32_t s_frames=0,s_sumRender=0,s_sumSend=0,s_reportMs=0,s_sumWait=0,s_sumCopy=0,s_sendSamples=0;
void resetStats(){s_frames=s_sumRender=s_sumSend=s_sumWait=s_sumCopy=s_sendSamples=0;memset(s_stageSum,0,sizeof(s_stageSum));s_reportMs=millis();}
struct StaticKey {
  double lat,lon; uint32_t rev,tone; unsigned mode,range; bool miles,runways,map;
  bool operator==(const StaticKey& k)const{return lat==k.lat&&lon==k.lon&&rev==k.rev&&tone==k.tone&&mode==k.mode&&range==k.range&&miles==k.miles&&runways==k.runways&&map==k.map;}
};
StaticKey s_staticKey{};
bool s_staticValid=false;
uint8_t* s_staticPixels=nullptr;
void drawCachedGrid(LGFX_Sprite& frame){
  if(visual::sweep()){s_staticValid=false;s_backdropTarget=&frame;drawStaticGrid(frame);s_backdropTarget=nullptr;return;}
  const StaticKey key{services::location::lat(),services::location::lon(),services::mapstore::frameRevision(),unsigned(visual::contrast())|(unsigned(visual::saturation())<<8)|(unsigned(visual::brightness())<<16)|(unsigned(s_map_swap_rb)<<24),visual::mode(),radar::rangeTicks(),radar::useMiles(),radar::showRunways(),mapMatches()};
  if(!s_staticPixels)s_staticPixels=static_cast<uint8_t*>(heap_caps_malloc(kPixels*2,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
  if(s_staticPixels&&s_staticValid&&s_staticKey==key){StageTimer timer(Background);memcpy(frame.getBuffer(),s_staticPixels,kPixels*2);return;}
  drawStaticGrid(frame);
  if(s_staticPixels&&(!key.map||(mapMatches()&&s_toneValid))){StageTimer timer(Background);memcpy(s_staticPixels,frame.getBuffer(),kPixels*2);s_staticKey=key;s_staticValid=true;}else s_staticValid=false;
}
void drawHistory(LGFX_Sprite& frame){
  StageTimer timer(History);
  size_t count=0;const auto* pixels=services::history::pixels(count);
  if(!pixels||!count)return;
  const auto& layout=rawLayout(frame);
  if(layout.valid){auto* dest=static_cast<uint16_t*>(frame.getBuffer());
    if(layout.swapped){for(size_t i=0;i<count;++i)dest[pixels[i].index]=swapBytes(pixels[i].color);}
    else{for(size_t i=0;i<count;++i)dest[pixels[i].index]=pixels[i].color;}
  }else for(size_t i=0;i<count;++i)frame.drawPixel(pixels[i].index%240,pixels[i].index/240,pixels[i].color);
}
void renderFrame(){
  if(s_color_test&&!s_color_dirty)return;
  const bool parallel=s_parallel&&!s_color_test&&ensureTransferWorker();
  // In diagnostics or sequential fallback, the producer owns the panel again.
  if(!parallel)drainTransfer();
  LGFX_Sprite& frame=*s_renderTarget;
  uint32_t t=micros();
  s_nativeBackdropUsed=false;
  const bool home=!s_color_test&&aviation::ownFrame();
  const bool menu=!s_color_test&&!home&&instrumentMenu::active();
  const bool portrait=!s_color_test&&!home&&!menu&&services::spotlight::active();
  if(s_color_test){s_staticValid=false;drawColorTest(frame);}
  else if(home){aviation::draw(frame);}
  else if(menu){instrumentMenu::draw(frame);}
  else if(portrait){spotlightDisplay::draw(frame);}
  else{drawCachedGrid(frame);drawHistory(frame);const DrawScope scope(frame);drawAircraft();{StageTimer timer(Notice);drawMapNotice();}if(aviation::historyOnly()){char h[28];snprintf(h,sizeof(h),"HISTORY %u min",services::history::minutes());frame.setFont(&fonts::Font0);frame.setTextSize(1);frame.setTextDatum(textdatum_t::middle_center);frame.setTextColor(0xFFFF,0);frame.drawString(h,120,207);frame.setTextDatum(textdatum_t::top_left);}}
  s_renderUs=micros()-t;
  uint32_t waitUs=0,copyUs=0;bool sendSample=false;
  if(parallel){
    const bool hadFrame=s_inFlight;
    t=micros();drainTransfer();waitUs=micros()-t;
    if(hadFrame){s_sendUs=s_workerSendUs;sendSample=true;}
    t=micros();
    s_submitted=&frame;
    s_renderTarget=(&frame==&s_frame)?&s_transfer:&s_frame;
    copyUs=micros()-t; // pointer swap only, no frame memcpy
    s_inFlight=true;xTaskNotifyGive(s_transferTask);
  }else{
    t=micros();frame.pushSprite(0,0);tft.waitDMA();s_sendUs=micros()-t;sendSample=true;
  }
  if(s_color_test){drawColorBars(tft,150);s_color_dirty=false;return;}
  if(portrait||menu||home){resetStats();return;}
  static unsigned lastMode=255;
  static bool lastParallel=false;
  if(lastMode!=visual::mode()||lastParallel!=parallel){lastMode=visual::mode();lastParallel=parallel;resetStats();sendSample=false;}
  ++s_frames;s_sumRender+=s_renderUs;s_sumWait+=waitUs;s_sumCopy+=copyUs;
  for(unsigned i=0;i<StageCount;++i)s_stageSum[i]+=s_stage[i];
  if(sendSample){s_sumSend+=s_sendUs;++s_sendSamples;}
  const uint32_t now=millis();
  if(now-s_reportMs>=2000){
    Serial.printf("RADAR | mode=%u | PAR=%u | NATIVE=%u | PHOS=%u | BURST=%u | TRAIL=%u | HIST=%u min | cap=%u | FPS=%.1f | render=%.2f ms | send=%.2f ms | wait=%.2f ms | swap=%.3f ms | heap=%u | PSRAM=%u\n",unsigned(visual::mode()),unsigned(parallel),unsigned(s_nativeBackdropUsed),unsigned(s_phosphor_fx),unsigned(s_graphics_burst),unsigned(services::history::minutes()!=0),services::history::minutes(),s_fpsLimit,1000.0*s_frames/(now-s_reportMs),s_sumRender/(1000.0*s_frames),s_sendSamples?s_sumSend/(1000.0*s_sendSamples):0.0,s_sumWait/(1000.0*s_frames),s_sumCopy/(1000.0*s_frames),unsigned(ESP.getFreeHeap()),unsigned(ESP.getFreePsram()));
    const double denom=1000.0*s_frames;
    Serial.printf("PROFILE | background=%.2f | sweep=%.2f | grid=%.2f | overlay=%.2f | aircraft=%.2f | labels=%.2f | notice=%.2f | mapPrep=%.2f | history=%.2f ms\n",
      s_stageSum[Background]/denom,s_stageSum[Sweep]/denom,s_stageSum[Grid]/denom,s_stageSum[Overlay]/denom,
      s_stageSum[Aircraft]/denom,s_stageSum[Labels]/denom,s_stageSum[Notice]/denom,s_stageSum[MapPrep]/denom,s_stageSum[History]/denom);
    resetStats();
  }
}

}  // namespace

void radarDisplayWaitIdle(){drainTransfer();spotlightDisplay::clear();}

void radarDisplayDraw() {
  s_lastStartUs=micros();
  memset(s_stage,0,sizeof(s_stage));
  initPalette();
  initLabelMetrics();
  initTagLabelMetrics();

  struct MapFrameScope {
    MapFrameScope(){StageTimer timer(MapPrep);if(visual::map()&&!s_color_test&&!aviation::ownFrame()&&!services::spotlight::active()&&!instrumentMenu::active())services::mapstore::beginFrame(radar::rangeTicks(),services::location::lat(),services::location::lon());}
    ~MapFrameScope(){services::mapstore::endFrame();}
  } mapFrameScope;
  const bool direct = false; // S3 uses full frame only
  if (direct && s_frame_ready) {
    drainTransfer();tft.waitDMA(); s_frame.deleteSprite(); s_frame_ready=false; s_frame_hd=false;
  }
  if (!direct && ensureFrameSprite()) {
    const unsigned long started=millis();
    renderFrame();
    if(!s_color_test)s_last_render_ms=millis()-started;
    return;
  }

  // Do not repeatedly draw directly if PSRAM is missing.
  if(!s_frame_ready){delay(250);return;}
  drainTransfer();
  // Legacy direct diagnostics (not used in S3 full-frame mode).
  if(s_color_test){if(s_color_dirty){drawColorTest(tft);drawColorBars(tft,150);s_color_dirty=false;}return;}
  const DrawScope scope(tft);
  drawStaticGrid(tft);
  drawAircraft();
  drawMapNotice();
  tft.setTextDatum(textdatum_t::top_left);
}

void radarDisplayRefreshAircraft() {
  static int lastScreen=-1;
  const int screen=s_color_test?0:aviation::ownFrame()?3:instrumentMenu::active()?2:services::spotlight::active()?1:0;
  if(screen!=lastScreen){if(lastScreen==1)spotlightDisplay::clear();resetStats();lastScreen=screen;}
  else{
    const uint32_t elapsed=micros()-s_lastStartUs;
    if(screen==3&&elapsed<aviation::frameIntervalUs())return;
    if(screen==2&&elapsed<40000u)return;
    if(screen==1&&elapsed<250000u)return;
    if(screen==0&&s_fpsLimit&&elapsed<1000000u/s_fpsLimit)return;
  }
  radarDisplayDraw();
}

void radarDisplayDiagnostic(char command) {
  if(command=='p'||command=='P'){
    drainTransfer();s_parallel=!s_parallel;resetStats();Serial.printf("Parallel requested: %u (PAR in benchmark is actual)\n",unsigned(s_parallel));return;
  }
  if(command=='3'||command=='4'||command=='6'||command=='0'){
    drainTransfer();s_fpsLimit=command=='3'?30:command=='4'?45:command=='6'?60:0;resetStats();Serial.printf("FPS cap: %u (0 = unlimited)\n",s_fpsLimit);return;
  }
  if(command=='k'||command=='K'){
    drainTransfer();s_fastBackdrop=!s_fastBackdrop;resetStats();Serial.printf("Native backdrop requested: %u (runtime layout check applies)\n",unsigned(s_fastBackdrop));return;
  }
  if(command=='g' || command=='G'){s_graphics_burst=!s_graphics_burst;resetStats();s_staticValid=false;Serial.printf("Graphics burst: %u\n", unsigned(s_graphics_burst));return;}
  if(command=='t' || command=='T'){services::history::toggle();resetStats();return;}
  if(command=='h' || command=='H'){s_phosphor_fx=!s_phosphor_fx;resetStats();Serial.printf("Phosphor FX: %u\n", unsigned(s_phosphor_fx));return;}
  if(command=='j'||command=='J'){services::history::status();return;}
  if(command=='s'||command=='S'){services::spotlight::toggle();resetStats();return;}
  if(command=='?'){Serial.println("s: spotlight | k: native backdrop | p: parallel | g: graphics burst | t: real flight history | j: history status | h: phosphor fx | 3: 30 FPS | 4: 45 FPS | 6: 60 FPS | 0: unlimited | c: color test | b: RB swap | m: status");return;}
  if(command=='c' || command=='C') s_color_test=!s_color_test;
  else if(command=='b' || command=='B') s_map_swap_rb=!s_map_swap_rb;
  else if(command=='d' || command=='D') {Serial.println("S3 full-frame mode; direct mode disabled");return;}
  else if(command!='m' && command!='M') return;
  if(command!='m' && command!='M'){drainTransfer();s_color_dirty=true;}
  Serial.printf("radar: color test=%u swap RB=%u burst=%u trails=%u phosphor=%u direct=%u free=%u largest=%u frame_ms=%lu\n",unsigned(s_color_test),unsigned(s_map_swap_rb),unsigned(s_graphics_burst),unsigned(services::history::minutes()!=0),unsigned(s_phosphor_fx),unsigned(s_force_direct_map),(unsigned)ESP.getFreeHeap(),(unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT|MALLOC_CAP_INTERNAL),s_last_render_ms);
}

}  // namespace ui
