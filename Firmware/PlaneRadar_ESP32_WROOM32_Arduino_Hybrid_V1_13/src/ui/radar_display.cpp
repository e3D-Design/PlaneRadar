#include "radar_display.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <lgfx/v1/lgfx_fonts.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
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


class DrawScope {
 public:
  explicit DrawScope(lgfx::LovyanGFX& gfx) : prev_(s_draw) { s_draw = &gfx; }
  ~DrawScope() { s_draw = prev_; }

 private:
  lgfx::LovyanGFX* prev_;
};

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
  for (size_t i = 0; i < radar::kRangePresetCount; ++i) {
    for (bool miles : {false, true}) {
      radar::formatRing3Label(label, sizeof(label), radar::kRangePresets[i].ring3_km,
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

void drawBeyondRingDot(int x, int y) {
  s_draw->fillSmoothCircle(x, localY(y), radar::kBeyondRingDotRadiusPx,
                           radar::kColorAircraft);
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
  s_draw->drawWideLine(tip_x, localY(tip_y), ex, localY(ey), radar::kAircraftTrackLineHalfWidth,
                       color);
}

void applyTagStyle() {
  if (s_tag_use_vlw) {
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
    dots[dot_count].x = dot_x;
    dots[dot_count].y = dot_y;
    dots[dot_count].dist_sq = distSqFromCenter(dot_x, dot_y);
    ++dot_count;
  }

  sortBeyondDotsFarFirst(dots, dot_count);
  for (size_t d = 0; d < dot_count; ++d) {
    drawBeyondRingDot(dots[d].x, dots[d].y);
  }

  sortDrawItemsFarFirst(items, draw_count);
  for (size_t d = 0; d < draw_count; ++d) {
    const size_t i = items[d].index;
    const int x = items[d].x;
    const int y = items[d].y;
    drawSpeedVector(x, y, planes[i].nose_deg, planes[i].track_deg,
                    planes[i].gs_knots, radar::kColorTrackVector);
    uint16_t targetColor=radar::kColorAircraft;
    if(visual::sweep()) {
      float bearing=atan2f(float(x-radar::kCenterX),float(radar::kCenterY-y));
      float age=fmodf(sweepAngle()-bearing+12.5663706f,6.2831853f);
      unsigned g=120+unsigned(135*fmaxf(0.0f,1.0f-age/1.04719755f));
      targetColor=tft.color565(g/3,g,g/3);
    }
    drawHeadingTriangle(x, y, planes[i].nose_deg, targetColor);
  }
  occupiedCount=0;
  reserveRect({110,0,20,19});reserveRect({110,220,20,20});
  reserveRect({0,108,19,24});reserveRect({220,108,20,24});
  reserveRect({radar::kCenterX+radar::kGridOuterRadius-radar::kScaleGapFromOuterRing-s_scale_label_max_w-4,radar::kCenterY-s_scale_label_h/2-3,s_scale_label_max_w+8,s_scale_label_h+6});
  reserveRect({116,116,8,8});
  if(visual::map()&&!mapMatches())reserveRect({76,22,88,13});
  if(visual::map()&&!s_frame_hd)reserveRect({90,204,60,10});
  for(size_t i=0;i<s_airport_count;++i){const auto& a=s_airport_rects[i];reserveRect({a.x,a.y,a.w,a.h});}
  for(size_t d=0;d<draw_count;++d){int r=noseLength()+1;reserveRect({items[d].x-r,items[d].y-r,2*r+1,2*r+1});}
  for(size_t d=draw_count;d>0;--d){const auto& item=items[d-1];drawAircraftTag(item.x,item.y,planes[item.index]);}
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
void drawStripBackdrop(int index, unsigned head, unsigned brightness, bool sweeping) {
  const bool hasMap=index>=0 && services::mapstore::readRows(s_strip_y,kStripHeight,s_strip_pixels);
  // Contrast LUT, then saturation in logical RGB and brightness before packing.
  const unsigned contrast=visual::contrast(), saturation=visual::saturation();
  const unsigned intensity=visual::intensity();
  uint8_t scaled5[32],scaled6[64], dim[256];
  for(unsigned i=0;i<32;++i)scaled5[i]=maptone::contrastChannel((i*255u+15u)/31u,contrast);
  for(unsigned i=0;i<64;++i)scaled6[i]=maptone::contrastChannel((i*255u+31u)/63u,contrast);
  for(unsigned i=0;i<256;++i)dim[i]=maptone::brightnessChannel(i,brightness);
  uint8_t glow[171];
  for(unsigned a=0;a<171;++a){unsigned remain=171-a;glow[a]=uint8_t(154u*remain*remain*intensity/(171u*171u*100u));}
  for(int row=0;row<kStripHeight;++row){
    const int y=s_strip_y+row,dy=y-120;
    for(int x=0;x<240;++x){
      const uint16_t v=hasMap?s_strip_pixels[row*240+x]:0;
      unsigned r=scaled5[(v>>11)&31],g=scaled6[(v>>5)&63],b=scaled5[v&31];
      if(hasMap){maptone::saturate(r,g,b,saturation);r=dim[r];g=dim[g];b=dim[b];}
      else{r=g=b=0;}
      if(s_map_swap_rb)std::swap(r,b);
      const int dx=x-120;
      if(sweeping&&dx*dx+dy*dy<=radar::kGridOuterRadius*radar::kGridOuterRadius){
        const unsigned age=(head+1024u-pgm_read_word(&visual::kBearing[y*240+x]))&1023u;
        const unsigned boost=age<171u?glow[age]:0u;
        // Blend towards green rather than clipping the bright background.
        r=(r*(255u-boost)+32u*boost+127u)/255u;
        g=(g*(255u-boost)+255u*boost+127u)/255u;
        b=(b*(255u-boost)+32u*boost+127u)/255u;
      }
      s_strip_pixels[row*240+x]=uint16_t(((r>>3)<<11)|((g>>2)<<5)|(b>>3));
    }
  }
  s_draw->pushImage(0,0,240,kStripHeight,reinterpret_cast<const lgfx::rgb565_t*>(s_strip_pixels));
}

void drawBackdrop() {
  const int index=visual::map()?mapIndex():-1;
  const bool hasMap=index>=0;
  const bool sweeping=visual::sweep();
  if(!hasMap&&!sweeping){s_draw->fillScreen(radar::kColorBackground);return;}
  const unsigned head=static_cast<unsigned>(sweepAngle()*1024.0f/6.2831853f)&1023u;
  const unsigned brightness=visual::brightness();
  if(s_strip_render){drawStripBackdrop(index,head,brightness,sweeping);return;}
  uint16_t mapRow[240];
  uint8_t scanline[240];
  uint16_t rgbLine[240];
  uint8_t* frame=(s_draw==&s_frame && s_frame.bufferLength()==240u*240u)
      ?static_cast<uint8_t*>(s_frame.getBuffer()):nullptr;
  // Full 8-bit brightness before output quantization. Fine angular LUT
  // avoids coarse radial sectors. Stable spatial noise avoids aligned dither stripes.
  uint8_t scaled5[32],scaled6[64];
  for(unsigned i=0;i<32;++i)scaled5[i]=i*255u*brightness/(31u*100u);
  for(unsigned i=0;i<64;++i)scaled6[i]=i*255u*brightness/(63u*100u);
  // 171 angular bins = approximately 60 degrees. Store only nonzero bins.
  uint8_t glow[171];
  for(unsigned a=0;a<171;++a){unsigned remain=171-a;glow[a]=uint8_t(154u*remain*remain/(171u*171u));}
  if(hasMap)s_draw->startWrite();
  for(int y=0;y<240;++y){
    const int dy=y-radar::kCenterY;
    uint8_t* row=frame?frame+y*240:scanline;
    const uint16_t* source=hasMap&&services::mapstore::readRows(y,1,mapRow)?mapRow:nullptr;
    unsigned mapR=0,mapG=0,mapB=0;
    for(int x=0;x<240;++x){
      if(source){
        uint16_t v=source[x];
        mapR=scaled5[(v>>11)&31];mapG=scaled6[(v>>5)&63];mapB=scaled5[v&31];
        // Match the existing GC9A01 software R/B compensation for aircraft.
        if(s_map_swap_rb)std::swap(mapR,mapB);
      }
      unsigned r=mapR,g=mapG,b=mapB;
      const int dx=x-radar::kCenterX;
      if(sweeping&&dx*dx+dy*dy<=radar::kGridOuterRadius*radar::kGridOuterRadius){
        const unsigned age=(head+1024u-pgm_read_word(&visual::kBearing[y*240+x]))&1023u;
        const unsigned boost=age<171u?glow[age]:0u;
        g=std::min(255u,g+boost);r=std::min(255u,r+boost/9u);b=std::min(255u,b+boost/9u);
      }
      // Explicit native-endian RGB565; the typed image API handles byte order.
      if(hasMap){
        rgbLine[x]=uint16_t(((r>>3)<<11)|((g>>2)<<5)|(b>>3));
        continue;
      }
      // A 16-bit sprite can also render a black/sweep-only fallback.
      if(s_frame_hd && s_draw==&s_frame){
        rgbLine[x]=uint16_t(((r>>3)<<11)|((g>>2)<<5)|(b>>3));
        continue;
      }
      // Integer spatial hash: static per pixel, no temporal flicker or radial stripes.
      unsigned h=unsigned(x+y*240)*0x9e3779b9u; h^=h>>16; h*=0x85ebca6bu; h^=h>>13;
      const unsigned d=(h&255u)*255u/256u;
      const unsigned rr=std::min(7u,(r*7u+d)/255u);
      const unsigned gg=std::min(7u,(g*7u+d)/255u);
      const unsigned bb=std::min(3u,(b*3u+d)/255u);
      row[x]=uint8_t((rr<<5)|(gg<<2)|bb);
    }
    if(hasMap || (s_frame_hd && s_draw==&s_frame))
      s_draw->pushImage(0,y,240,1,reinterpret_cast<const lgfx::rgb565_t*>(rgbLine));
    else if(!frame)s_draw->pushImage(0,y,240,1,reinterpret_cast<const lgfx::rgb332_t*>(scanline));
  }
  if(hasMap)s_draw->endWrite();
}
void drawSweepHead(){
  if(!visual::sweep())return;
  const float a=sweepAngle();const int r=radar::kGridOuterRadius;
  s_draw->drawLine(120,localY(120),120+lroundf(r*sinf(a)),localY(120-lroundf(r*cosf(a))),tft.color565(135,255,135));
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
  drawBackdrop();
  drawRings(cx, cy, grid_r);
  drawCrosshairs(cx, cy, grid_r, radar::kColorGrid);
  drawSweepHead();
  s_airport_count=0;
  runway::drawLargeAirportRunways(gfx,s_strip_y,s_strip_render && s_strip_y!=0,s_strip_render,rememberAirportRect);
  drawCenterDot(cx, cy);
  drawCardinalLabels();
  drawScaleLabel(cx, cy, grid_r);
  gfx.setTextDatum(textdatum_t::top_left);
}

bool ensureFrameSprite() {
  const bool wantHD = visual::map();
  if (s_frame_ready && s_frame_wants_hd == wantHD) return true;
  if (s_frame_ready) {tft.waitDMA();s_frame.deleteSprite();s_frame_ready=false;}
  s_frame_wants_hd=wantHD;
  s_frame_hd=false;
  if(wantHD){
    s_frame.setColorDepth(16);
    if(s_frame.createSprite(240,kStripHeight)){s_frame_hd=s_frame_ready=true;}
    else{s_frame.deleteSprite();Serial.println("radar: 16-bit strip allocation failed; trying 8-bit fallback");}
  }
  if(!s_frame_ready){
    s_frame.setColorDepth(lgfx::color_depth_t::rgb332_1Byte);
    if(!s_frame.createSprite(240,240)){Serial.println("radar: sprite allocation failed");return false;}
    s_frame_ready=true;
  }
  s_frame.setRotation(0);
  s_frame.setTextWrap(false);
  s_color_dirty=true;
  Serial.printf("radar: %s; free heap=%u largest=%u\n",s_frame_hd?"RGB565 strip 240x16":"RGB332 full frame",(unsigned)ESP.getFreeHeap(),(unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL));
  return true;
}

// Diagnostic uses exactly the same typed RGB565 path as the map. The lower
// row is drawn directly on the panel for comparison, outside the sprite.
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
  gfx.drawString(&gfx==&tft?"DIRECT PANEL":(s_frame_hd?"STRIP 16 BIT":"SPRITE 8 BIT"),120,localY(62));
  gfx.drawString("R   G   B   W  GR  K",120,localY(110));
  gfx.drawString("DIRECT PANEL",120,localY(140));
  gfx.drawString(s_map_swap_rb?"RB SWAP ON":"RB SWAP OFF",120,localY(194));
  drawColorBars(gfx,72);
}

// Map modes compose one complete strip at a time; standard/classic use the full sprite.
void renderFrame() {
  if(s_color_test && !s_color_dirty)return;
  if(s_frame_hd){
    s_strip_render=true;
    for(s_strip_y=0;s_strip_y<240;s_strip_y+=kStripHeight){
      if(s_color_test)drawColorTest(s_frame);
      else{
        drawStaticGrid(s_frame);
        const DrawScope scope(s_frame);
        drawAircraft();drawMapNotice();

      }
      s_frame.pushSprite(0,s_strip_y);
      tft.waitDMA(); // sprite reused only after transfer completes
    }
    s_strip_y=0;s_strip_render=false;
    if(s_color_test){drawColorBars(tft,150);s_color_dirty=false;}
    return;
  }
  if(s_color_test){drawColorTest(s_frame);s_frame.pushSprite(0,0);tft.waitDMA();drawColorBars(tft,150);s_color_dirty=false;return;}
  drawStaticGrid(s_frame);
  {
    const DrawScope scope(s_frame);
    drawAircraft();drawMapNotice();
    if(visual::map()){
      s_frame.setFont(&fonts::Font0);s_frame.setTextSize(1);s_frame.setTextDatum(textdatum_t::middle_center);
      s_frame.setTextColor(uint16_t(0xFFFF),uint16_t(0));s_frame.fillRect(90,204,60,10,uint16_t(0));s_frame.drawString("8 BIT",120,209);
    }
  }
  s_frame.pushSprite(0,0);
  tft.setTextDatum(textdatum_t::top_left);
}

}  // namespace

void radarDisplayDraw() {
  initPalette();
  initLabelMetrics();

  struct MapFrameScope {
    MapFrameScope(){if(visual::map()&&!s_color_test)services::mapstore::beginFrame(static_cast<unsigned>(radar::rangeCurrent().ring3_km),services::location::lat(),services::location::lon());}
    ~MapFrameScope(){services::mapstore::endFrame();}
  } mapFrameScope;
  const bool direct = visual::map() && s_force_direct_map;
  if (direct && s_frame_ready) {
    tft.waitDMA(); s_frame.deleteSprite(); s_frame_ready=false; s_frame_hd=false;
  }
  if (!direct && ensureFrameSprite()) {
    const unsigned long started=millis();
    renderFrame();
    if(!s_color_test)s_last_render_ms=millis()-started;
    return;
  }

  // Fallback when the sprite can't be allocated: draw straight to the panel.
  if(s_color_test){if(s_color_dirty){drawColorTest(tft);drawColorBars(tft,150);s_color_dirty=false;}return;}
  const DrawScope scope(tft);
  drawStaticGrid(tft);
  drawAircraft();
  drawMapNotice();
  tft.setTextDatum(textdatum_t::top_left);
}

void radarDisplayRefreshAircraft() {
  radarDisplayDraw();
}

void radarDisplayDiagnostic(char command) {
  if(command=='c' || command=='C') s_color_test=!s_color_test;
  else if(command=='b' || command=='B') s_map_swap_rb=!s_map_swap_rb;
  else if(command=='d' || command=='D') s_force_direct_map=!s_force_direct_map;
  else if(command!='m' && command!='M') return;
  if(command!='m' && command!='M')s_color_dirty=true;
  Serial.printf("radar: color test=%u swap RB=%u direct=%u free=%u largest=%u frame_ms=%lu\n",unsigned(s_color_test),unsigned(s_map_swap_rb),unsigned(s_force_direct_map),(unsigned)ESP.getFreeHeap(),(unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT|MALLOC_CAP_INTERNAL),s_last_render_ms);
}

}  // namespace ui
