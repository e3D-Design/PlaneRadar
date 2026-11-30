#ifndef WM_MDNS
#define WM_MDNS
#endif

#include "wifi_setup.h"

#include <WiFi.h>
#include <WiFiManager.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <Preferences.h>
#include <esp_system.h>
#include <esp_wifi.h>

#ifdef WM_MDNS
#include <ESPmDNS.h>
#endif

#include "../config.h"
#include "radar_location.h"
#include "../ui/radar_range.h"
#include "../ui/radar_visual.h"
#include "../ui/status_screens.h"

portMUX_TYPE s_boot_mux = portMUX_INITIALIZER_UNLOCKED;
volatile bool s_boot_tap_pending = false;
volatile bool s_boot_is_down = false;
volatile unsigned long s_boot_down_ms = 0;
bool s_long_press_handled = false;
bool s_boot_interrupt_attached = false;

void IRAM_ATTR onBootButtonIsr() {
  const bool down = digitalRead(config::kBootPin) == LOW;
  const unsigned long now = millis();
  portENTER_CRITICAL_ISR(&s_boot_mux);
  if (down) {
    s_boot_is_down = true;
    s_boot_down_ms = now;
  } else if (s_boot_is_down) {
    const unsigned long held = now - s_boot_down_ms;
    if (held >= config::kBootTapMinMs && held < config::kBootResetHoldMs) {
      s_boot_tap_pending = true;
    }
    s_boot_is_down = false;
  }
  portEXIT_CRITICAL_ISR(&s_boot_mux);
}

void initBootButton() {
  pinMode(config::kBootPin, INPUT_PULLUP);
  if (s_boot_interrupt_attached) {
    return;
  }
  attachInterrupt(digitalPinToInterrupt(static_cast<uint8_t>(config::kBootPin)),
                  onBootButtonIsr, CHANGE);
  s_boot_interrupt_attached = true;
}

namespace {

/** Separate from planeradar prefs (rangeInit) to avoid NVS handle conflicts. */
constexpr char kWifiPrefsNamespace[] = "wifi";
constexpr char kPrefsForcePortalKey[] = "portal";

bool s_force_config_portal = false;
WiFiManager s_wm;
bool s_wm_configured = false;

void ensureWifiManager();
void startLanWebPortal();
void stopLanWebPortal();
bool wifiLinkUp();

// A single NVS record makes profile updates atomic. Slot order is priority.
constexpr size_t kProfileCount = 5;
struct WifiProfile { char ssid[33]; char pass[65]; };
WifiProfile s_profiles[kProfileCount] = {};
bool s_profiles_loaded = false;
bool s_capture_portal_wifi = false;
char s_ap_password[13] = {};
unsigned long s_ap_started_ms = 0;
constexpr unsigned long kApGraceMs = 45000;
char s_profile_info[1800] = {};
WiFiManagerParameter s_profile_summary(s_profile_info);
#define PROFILE_FIELDS(N) \
  WiFiManagerParameter s_ssid##N("ssid" #N, "Slot " #N " SSID (blank = keep; - = delete)", "", 32); \
  WiFiManagerParameter s_pass##N("pass" #N, "Slot " #N " password (blank = keep / new open network)", "", 64, "type=\"password\" autocomplete=\"new-password\"");
PROFILE_FIELDS(1)
PROFILE_FIELDS(2)
PROFILE_FIELDS(3)
PROFILE_FIELDS(4)
PROFILE_FIELDS(5)
#undef PROFILE_FIELDS
WiFiManagerParameter* const s_ssid_fields[] = {&s_ssid1,&s_ssid2,&s_ssid3,&s_ssid4,&s_ssid5};
WiFiManagerParameter* const s_pass_fields[] = {&s_pass1,&s_pass2,&s_pass3,&s_pass4,&s_pass5};

bool saveProfiles(const WifiProfile (&profiles)[kProfileCount]) {
  Preferences prefs;
  if (!prefs.begin("wifi_multi", false)) return false;
  const bool ok = prefs.putBytes("profiles", profiles, sizeof(profiles)) == sizeof(profiles);
  prefs.end();
  if (ok) memcpy(s_profiles, profiles, sizeof(s_profiles));
  else Serial.println("Multi-WiFi: NVS save failed");
  return ok;
}

bool readDriverProfile(WifiProfile& profile) {
  WiFi.mode(WIFI_STA);
  wifi_config_t conf = {};
  if (esp_wifi_get_config(WIFI_IF_STA, &conf) != ESP_OK || !conf.sta.ssid[0]) return false;
  profile = WifiProfile{};
  memcpy(profile.ssid, conf.sta.ssid, 32);
  memcpy(profile.pass, conf.sta.password, 64);
  return true;
}

void loadProfiles() {
  if (s_profiles_loaded) return;
  s_profiles_loaded = true;
  Preferences prefs;
  bool exists = false;
  if (prefs.begin("wifi_multi", true)) {
    exists = prefs.getBytesLength("profiles") == sizeof(s_profiles) &&
             prefs.getBytes("profiles", s_profiles, sizeof(s_profiles)) == sizeof(s_profiles);
    prefs.end();
  }
  for (auto& p : s_profiles) { p.ssid[32] = 0; p.pass[64] = 0; }
  if (!exists) {
    WifiProfile initial[kProfileCount] = {};
    readDriverProfile(initial[0]);
    saveProfiles(initial);
  }
}

String htmlEscape(const char* value) {
  String out;
  for (; *value; ++value) {
    switch (*value) {
      case '&': out += F("&amp;"); break;
      case '<': out += F("&lt;"); break;
      case '>': out += F("&gt;"); break;
      case '"': out += F("&quot;"); break;
      case '\'': out += F("&#39;"); break;
      default: out += *value;
    }
  }
  return out;
}

void refreshProfileSummary() {
  String html = F("<h2>Saved Wi-Fi profiles</h2><p>Priority: slot 1 first. Enter SSID to add/change, '-' to delete. Password alone updates existing slot. Existing passwords are never displayed.</p><p>Connected: ");
  html += wifiLinkUp() ? htmlEscape(WiFi.SSID().c_str()) : String("offline");
  html += F("</p><ol>");
  for (const auto& p : s_profiles) {
    html += F("<li>");
    html += p.ssid[0] ? htmlEscape(p.ssid) : String("empty");
    html += F("</li>");
  }
  html += F("</ol><p>Changes apply on next reconnect or restart. Use Parameters to manage profiles.</p>");
  snprintf(s_profile_info, sizeof(s_profile_info), "%s", html.c_str());
}

void clearProfileFields() {
  for (size_t i = 0; i < kProfileCount; ++i) {
    s_ssid_fields[i]->setValue("", 32);
    s_pass_fields[i]->setValue("", 64);
  }
}

void saveProfileFields() {
  WifiProfile next[kProfileCount];
  memcpy(next, s_profiles, sizeof(next));
  bool changed = false;
  for (size_t i = 0; i < kProfileCount; ++i) {
    const char* ssid = s_ssid_fields[i]->getValue();
    const char* pass = s_pass_fields[i]->getValue();
    if (!ssid || !pass || (!*ssid && !*pass)) continue;
    if (!strcmp(ssid, "-")) { next[i] = WifiProfile{}; changed = true; continue; }
    if (!*ssid && !next[i].ssid[0]) continue;
    if (*pass && strlen(pass) < 8) { Serial.println("Multi-WiFi: invalid password length"); continue; }
    if (*ssid && strcmp(ssid, next[i].ssid)) {
      next[i] = WifiProfile{};
      snprintf(next[i].ssid, sizeof(next[i].ssid), "%s", ssid);
    }
    if (*pass) snprintf(next[i].pass, sizeof(next[i].pass), "%s", pass);
    changed = true;
  }
  if (changed) saveProfiles(next);
  clearProfileFields();
  refreshProfileSummary();
}

void captureConnectedProfile() {
  if (!wifiLinkUp()) return;
  WifiProfile current = {};
  // Do not change Wi-Fi mode while a configuration AP is running.
  wifi_config_t conf = {};
  if (esp_wifi_get_config(WIFI_IF_STA, &conf) != ESP_OK || !conf.sta.ssid[0]) return;
  memcpy(current.ssid, conf.sta.ssid, 32);
  memcpy(current.pass, conf.sta.password, 64);
  if (WiFi.SSID() != String(current.ssid)) return;
  WifiProfile next[kProfileCount];
  memcpy(next, s_profiles, sizeof(next));
  size_t slot = kProfileCount;
  for (size_t i = 0; i < kProfileCount; ++i) {
    if (!strcmp(next[i].ssid, current.ssid)) { slot = i; break; }
    if (slot == kProfileCount && !next[i].ssid[0]) slot = i;
  }
  if (slot == kProfileCount) {
    Serial.println("Multi-WiFi: slots full; new connection not saved in profiles");
    return;
  }
  next[slot] = current;
  saveProfiles(next);
  refreshProfileSummary();
}

constexpr int kCoordParamLen = 20;
constexpr char kCoordInputAttrs[] =
    " type=\"number\" step=\"0.000001\"";

WiFiManagerParameter s_param_lat("radar_lat", "Latitude (deg)", "0",
                                kCoordParamLen, kCoordInputAttrs);
WiFiManagerParameter s_param_lon("radar_lon", "Longitude (deg)", "0",
                                kCoordParamLen, kCoordInputAttrs);

// Configurable radar ring distance. Only these presets are supported by the UI.
// Use a normal WiFiManager form field so saved values reach the existing callback.
constexpr char kRangeAttrs[] = "type=\"number\" min=\"5\" max=\"25\" step=\"5\"";
WiFiManagerParameter s_param_range("radar_range_km",
    "Radar range (km: 5, 10, 15 or 25)", "10", 4, kRangeAttrs);


char s_miles_checkbox_attrs[32] = "type=\"checkbox\"";
WiFiManagerParameter s_param_miles("use_miles", "Display distances in miles", "T", 2,
                                   s_miles_checkbox_attrs, WFM_LABEL_AFTER);

char s_runways_checkbox_attrs[32] = "type=\"checkbox\"";
WiFiManagerParameter s_param_runways("show_runways", "Show airport runways", "T", 2,
                                     s_runways_checkbox_attrs, WFM_LABEL_AFTER);

WiFiManagerParameter s_visual_mode("visual_mode", "Display: 0 Standard, 1 Classic, 2 Satellite, 3 Hybrid", "0", 2, "type=\"number\" min=\"0\" max=\"3\"");
WiFiManagerParameter s_visual_period("visual_period", "Sweep period (seconds: 2-12)", "4", 3, "type=\"number\" min=\"2\" max=\"12\"");
WiFiManagerParameter s_visual_brightness("visual_brightness", "Map brightness (10-100 percent)", "40", 4, "type=\"number\" min=\"10\" max=\"100\"");
WiFiManagerParameter s_visual_contrast("vis_contrast", "Map contrast (50-150 percent)", "115", 4, "type=\"number\" min=\"50\" max=\"150\"");
WiFiManagerParameter s_visual_saturation("vis_saturation", "Map saturation (0-150 percent)", "110", 4, "type=\"number\" min=\"0\" max=\"150\"");
WiFiManagerParameter s_visual_intensity("vis_intensity", "Hybrid sweep intensity (10-100 percent)", "75", 4, "type=\"number\" min=\"10\" max=\"100\"");
WiFiManagerParameter s_visual_reset("vis_reset", "Reset map appearance on Save (1 = reset, 0 = keep)", "0", 2, "type=\"number\" min=\"0\" max=\"1\"");

WiFiManagerParameter s_label_0_0("lbl00", "Standard: Callsign (0 off, 1 on)", "1", 2, "type=\"number\" min=\"0\" max=\"1\"");
WiFiManagerParameter s_label_0_1("lbl01", "Standard: Aircraft type (0 off, 1 on)", "1", 2, "type=\"number\" min=\"0\" max=\"1\"");
WiFiManagerParameter s_label_0_2("lbl02", "Standard: Altitude (0 off, 1 on)", "1", 2, "type=\"number\" min=\"0\" max=\"1\"");
WiFiManagerParameter s_label_1_0("lbl10", "Classic: Callsign (0 off, 1 on)", "1", 2, "type=\"number\" min=\"0\" max=\"1\"");
WiFiManagerParameter s_label_1_1("lbl11", "Classic: Aircraft type (0 off, 1 on)", "0", 2, "type=\"number\" min=\"0\" max=\"1\"");
WiFiManagerParameter s_label_1_2("lbl12", "Classic: Altitude (0 off, 1 on)", "0", 2, "type=\"number\" min=\"0\" max=\"1\"");
WiFiManagerParameter s_label_2_0("lbl20", "Satellite: Callsign (0 off, 1 on)", "1", 2, "type=\"number\" min=\"0\" max=\"1\"");
WiFiManagerParameter s_label_2_1("lbl21", "Satellite: Aircraft type (0 off, 1 on)", "0", 2, "type=\"number\" min=\"0\" max=\"1\"");
WiFiManagerParameter s_label_2_2("lbl22", "Satellite: Altitude (0 off, 1 on)", "0", 2, "type=\"number\" min=\"0\" max=\"1\"");
WiFiManagerParameter s_label_3_0("lbl30", "Hybrid: Callsign (0 off, 1 on)", "1", 2, "type=\"number\" min=\"0\" max=\"1\"");
WiFiManagerParameter s_label_3_1("lbl31", "Hybrid: Aircraft type (0 off, 1 on)", "0", 2, "type=\"number\" min=\"0\" max=\"1\"");
WiFiManagerParameter s_label_3_2("lbl32", "Hybrid: Altitude (0 off, 1 on)", "0", 2, "type=\"number\" min=\"0\" max=\"1\"");
WiFiManagerParameter* s_label_fields[4][3] = { {&s_label_0_0,&s_label_0_1,&s_label_0_2}, {&s_label_1_0,&s_label_1_1,&s_label_1_2}, {&s_label_2_0,&s_label_2_1,&s_label_2_2}, {&s_label_3_0,&s_label_3_1,&s_label_3_2} };

void refreshPortalParamValues() {
  for(unsigned m=0;m<4;++m) for(unsigned b=0;b<3;++b)
    s_label_fields[m][b]->setValue((ui::visual::labels(m)&(1u<<b))?"1":"0",2);
  char visual_buf[5];
  snprintf(visual_buf,sizeof(visual_buf),"%u",(unsigned)ui::visual::mode()); s_visual_mode.setValue(visual_buf,2);
  snprintf(visual_buf,sizeof(visual_buf),"%u",(unsigned)ui::visual::period()); s_visual_period.setValue(visual_buf,3);
  snprintf(visual_buf,sizeof(visual_buf),"%u",(unsigned)ui::visual::brightness()); s_visual_brightness.setValue(visual_buf,4);
  snprintf(visual_buf,sizeof(visual_buf),"%u",(unsigned)ui::visual::contrast()); s_visual_contrast.setValue(visual_buf,4);
  snprintf(visual_buf,sizeof(visual_buf),"%u",(unsigned)ui::visual::saturation()); s_visual_saturation.setValue(visual_buf,4);
  snprintf(visual_buf,sizeof(visual_buf),"%u",(unsigned)ui::visual::intensity()); s_visual_intensity.setValue(visual_buf,4);
  s_visual_reset.setValue("0",2);
  char lat_buf[kCoordParamLen + 1];
  char lon_buf[kCoordParamLen + 1];
  snprintf(lat_buf, sizeof(lat_buf), "%.6f", services::location::lat());
  snprintf(lon_buf, sizeof(lon_buf), "%.6f", services::location::lon());
  s_param_lat.setValue(lat_buf, kCoordParamLen);
  s_param_lon.setValue(lon_buf, kCoordParamLen);
  char range_buf[5];
  snprintf(range_buf, sizeof(range_buf), "%u",
           static_cast<unsigned int>(ui::radar::rangeCurrent().ring3_km));
  s_param_range.setValue(range_buf, 4);
  snprintf(s_miles_checkbox_attrs, sizeof(s_miles_checkbox_attrs), "type=\"checkbox\"%s",
           ui::radar::useMiles() ? " checked" : "");
  s_param_miles.setValue("T", 2);
  snprintf(s_runways_checkbox_attrs, sizeof(s_runways_checkbox_attrs),
           "type=\"checkbox\"%s", ui::radar::showRunways() ? " checked" : "");
  s_param_runways.setValue("T", 2);
}

void onPortalParamsSaved() {
  if (!services::location::saveFromStrings(s_param_lat.getValue(),
                                           s_param_lon.getValue())) {
    Serial.println("Invalid lat/lon in portal — keeping previous location");
  }
  const char* raw_range = s_param_range.getValue();
  char* range_end = nullptr;
  const unsigned long requested_range = strtoul(raw_range ? raw_range : "", &range_end, 10);
  if (!raw_range || raw_range[0] == '\0' || !range_end || *range_end != '\0' ||
      !ui::radar::rangeSetKm(static_cast<unsigned int>(requested_range))) {
    Serial.println("Invalid radar range in portal; retaining previous range");
  } else {
    Serial.printf("Radar range saved: %lu km\n", requested_range);
  }
  ui::radar::saveMilesFromPortal(s_param_miles.getValue());
  ui::radar::saveRunwaysFromPortal(s_param_runways.getValue());

  const bool resetAppearance = strcmp(s_visual_reset.getValue(), "1") == 0;
  ui::visual::save(s_visual_mode.getValue(),s_visual_period.getValue(),resetAppearance?"40":s_visual_brightness.getValue());
  ui::visual::saveTone(resetAppearance?"115":s_visual_contrast.getValue(),resetAppearance?"110":s_visual_saturation.getValue(),resetAppearance?"75":s_visual_intensity.getValue());
  for(unsigned m=0;m<4;++m) ui::visual::saveLabels(m,s_label_fields[m][0]->getValue(),s_label_fields[m][1]->getValue(),s_label_fields[m][2]->getValue());
  saveProfileFields();
  refreshPortalParamValues();
}

// Presentation only: keep WiFiManager routes and form values unchanged.
#define PR_PORTAL_STYLE R"PRHEAD(<meta name="referrer" content="no-referrer"><style>html{color-scheme:dark;box-sizing:border-box}*,*:before,*:after{box-sizing:inherit}body{font:16px/1.5 system-ui,-apple-system,BlinkMacSystemFont,sans-serif;background:#0b1318;color:#e5edf0;margin:0 auto;padding:24px 18px 48px;max-width:760px;text-align:left}h1,h2,h3{line-height:1.25;color:#eff8f5;letter-spacing:-.025em}h1{font-size:clamp(25px,5vw,36px);margin:8px 0 4px}h2{font-size:18px;margin:26px 0 12px}p{margin:10px 0}a{color:#8ce5b5;text-underline-offset:3px}small{display:block;color:#a6bac3;line-height:1.5;font-size:13px}section,.pr-panel{background:#142129;border:1px solid #2b3d46;border-radius:16px;padding:20px;margin:16px 0}label{display:block;margin:12px 0;color:#d4e0e5;font-size:14px}input,select,button{font:inherit;max-width:100%;border-radius:9px;min-height:44px}input:not([type=checkbox]):not([type=radio]),select{background:#0d181f;color:#edf6f5;border:1px solid #40535d;padding:11px 12px;width:100%;margin:5px 0 8px}input[type=checkbox]{min-height:0;accent-color:#58d69a;width:18px;height:18px;vertical-align:middle}button,input[type=submit],.pr-link{background:#5ad49a!important;color:#071b13!important;border:1px solid #5ad49a!important;font-weight:650;padding:11px 16px;cursor:pointer;text-decoration:none;display:inline-block;text-align:center;border-radius:9px}button:disabled,input:disabled,select:disabled{opacity:.5;cursor:not-allowed}button:hover:not(:disabled),.pr-link:hover{filter:brightness(1.09)}:focus-visible{outline:2px solid #8ce5b5;outline-offset:3px}details{margin:18px 0;border:1px solid #2b3d46;border-radius:12px;padding:14px}summary{cursor:pointer;font-weight:600;color:#c3d6dc}pre{white-space:pre-wrap;overflow-wrap:anywhere;font-size:13px;color:#b9cdd5}canvas{width:160px;height:160px;max-width:100%;border-radius:50%;background:#000} [hidden]{display:none!important}.pr-kicker{font-size:12px;letter-spacing:.13em;text-transform:uppercase;color:#8ce5b5;font-weight:700}.pr-sub{color:#a6bac3;font-size:14px;margin:0 0 16px}.pr-nav{display:flex;gap:8px;flex-wrap:wrap;margin:18px 0}.pr-nav a{padding:9px 13px;border:1px solid #40535d;border-radius:9px;text-decoration:none;font-size:14px}.pr-nav .current{background:#203d32;color:#9beac0;border-color:#416d55}.pr-status{border-left:3px solid #5ad49a}.pr-status #active{font-size:22px;font-weight:650;font-variant-numeric:tabular-nums;overflow-wrap:anywhere}.pr-status #mapSummary{color:#9bc9b2}.pr-step{color:#8ce5b5;font-size:12px;font-weight:700;letter-spacing:.08em;text-transform:uppercase;display:block;margin-top:8px}.pr-search{display:grid;grid-template-columns:1fr auto;gap:10px;align-items:end}.pr-search label{margin:0}.pr-search button{margin-bottom:8px}#newLocation{width:100%;min-height:50px}#geoMsg,#onlineMsg,#msg,#target,#geoSelected{white-space:pre-wrap;overflow-wrap:anywhere;font-size:14px;color:#bcd3de}#onlineMsg:not(:empty),#geoMsg:not(:empty){padding:10px 12px;background:#0d181f;border-radius:8px;border-left:3px solid #8ce5b5}#credit{overflow-wrap:anywhere}hr{border:0;border-top:1px solid #2b3d46;margin:20px 0}.wrap{max-width:700px!important;margin:auto!important;text-align:left!important}.msg{background:#142129!important;color:#d4e0e5!important;border-color:#40535d!important}form{max-width:100%}form button{width:100%;margin:8px 0}.pr-group{margin:24px 0 12px;padding-top:16px;border-top:1px solid #40535d;color:#8ce5b5;font-size:17px} @media(max-width:480px){body{padding:16px 12px 32px}section,.pr-panel{padding:15px}.pr-search{grid-template-columns:1fr}.pr-search button{width:100%;margin:0}.pr-nav a{flex:1;text-align:center}button{max-width:100%;white-space:normal}}</style>)PRHEAD"
static const char kPortalHead[] = PR_PORTAL_STYLE;
static const char kLanPortalHead[] = PR_PORTAL_STYLE R"PRNAV(<script>if(location.pathname==='/'&&!location.search)location.replace('http://'+location.hostname+':8080/menu');</script>)PRNAV";
#undef PR_PORTAL_STYLE
WiFiManagerParameter s_ui_intro("<div class='pr-kicker'>PlaneRadar / V1.13</div><h2 class='pr-group'>Radar settings / Radar-Einstellungen</h2>");
WiFiManagerParameter s_ui_display("<h2 class='pr-group'>Display / Darstellung</h2>");
WiFiManagerParameter s_ui_labels("<h2 class='pr-group'>Aircraft labels / Flugzeugbeschriftung</h2>");
WiFiManagerParameter s_ui_units("<h2 class='pr-group'>Units &amp; runways / Einheiten &amp; Landebahnen</h2>");
WiFiManagerParameter s_ui_wifi("<h2 class='pr-group'>Wi-Fi profiles / WLAN-Profile</h2>");
WiFiManagerParameter s_map_manager_link("<p><a class='pr-link' href='http://plane-radar.local:8080/' onclick=\"this.href='http://'+location.hostname+':8080/'\">Location / Standort</a></p>");

void attachPortalParams(WiFiManager& wm) {
  refreshPortalParamValues();
  wm.addParameter(&s_map_manager_link);
  wm.addParameter(&s_ui_intro);
  wm.addParameter(&s_param_lat);
  wm.addParameter(&s_param_lon);
  wm.addParameter(&s_param_range);
  wm.addParameter(&s_ui_display);
  wm.addParameter(&s_visual_mode);
  wm.addParameter(&s_visual_period);
  wm.addParameter(&s_visual_brightness);
  wm.addParameter(&s_visual_contrast);
  wm.addParameter(&s_visual_saturation);
  wm.addParameter(&s_visual_intensity);
  wm.addParameter(&s_visual_reset);
  wm.addParameter(&s_ui_labels);
  for(unsigned m=0;m<4;++m) for(unsigned b=0;b<3;++b) wm.addParameter(s_label_fields[m][b]);
  wm.addParameter(&s_ui_units);
  wm.addParameter(&s_param_miles);
  wm.addParameter(&s_param_runways);
  wm.addParameter(&s_ui_wifi);
  wm.addParameter(&s_profile_summary);
  for (size_t i = 0; i < kProfileCount; ++i) {
    wm.addParameter(s_ssid_fields[i]);
    wm.addParameter(s_pass_fields[i]);
  }
  wm.setSaveParamsCallback(onPortalParamsSaved);
  wm.setSaveConfigCallback([]() { s_capture_portal_wifi = true; });
}

void markForceConfigPortal() {
  s_force_config_portal = true;
  Preferences prefs;
  if (!prefs.begin(kWifiPrefsNamespace, false)) {
    return;
  }
  prefs.putBool(kPrefsForcePortalKey, true);
  prefs.end();
}

bool consumeForceConfigPortal() {
  if (s_force_config_portal) {
    s_force_config_portal = false;
    Preferences prefs;
    if (prefs.begin(kWifiPrefsNamespace, false)) {
      prefs.remove(kPrefsForcePortalKey);
      prefs.end();
    }
    return true;
  }

  Preferences prefs;
  if (!prefs.begin(kWifiPrefsNamespace, true)) {
    return false;
  }
  const bool pending = prefs.getBool(kPrefsForcePortalKey, false);
  prefs.end();
  if (!pending) {
    return false;
  }

  if (prefs.begin(kWifiPrefsNamespace, false)) {
    prefs.remove(kPrefsForcePortalKey);
    prefs.end();
  }
  return true;
}

void eraseWifiCredentials() {
  if (s_wm.getConfigPortalActive()) s_wm.stopConfigPortal();
  stopLanWebPortal();
  WifiProfile empty[kProfileCount] = {};
  saveProfiles(empty);
  WiFi.setAutoReconnect(false);
  WiFi.mode(WIFI_OFF);
  delay(100);

  ensureWifiManager();
  WiFi.persistent(true);
  s_wm.resetSettings();
  s_wm.erase();
  WiFi.disconnect(true, true);
  WiFi.persistent(false);

  WiFi.mode(WIFI_OFF);
  delay(100);
}

void resetWifiCredentials() {
  markForceConfigPortal();
  eraseWifiCredentials();
  services::location::clear();
  ui::radar::unitsReset();
  Serial.println("WiFi credentials, location, and units cleared");
}

void onConfigPortalApStarted(WiFiManager*) {
  WiFi.setTxPower(WIFI_POWER_8_5dBm);
  statusScreenPortal();
#ifdef WM_MDNS
  if (MDNS.begin(config::kPortalHostname)) {
    MDNS.addService("http", "tcp", 80);
    Serial.printf("Setup portal: http://%s.local (or http://%s)\n",
                  config::kPortalHostname, config::kPortalIp);
  } else {
    Serial.printf("Setup portal: http://%s (mDNS unavailable)\n", config::kPortalIp);
  }
#else
  Serial.printf("Setup portal: http://%s\n", config::kPortalIp);
#endif
}

bool wifiLinkUp() {
  return WiFi.status() == WL_CONNECTED &&
         WiFi.localIP() != IPAddress(0, 0, 0, 0);
}

void ensureWifiManager() {
  if (s_wm_configured) {
    return;
  }
  s_wm.setConfigPortalTimeout(config::kWifiPortalTimeoutSec);
  s_wm.setAPStaticIPConfig(IPAddress(192, 168, 4, 1), IPAddress(192, 168, 4, 1),
                           IPAddress(255, 255, 255, 0));
  s_wm.setHostname(config::kPortalHostname);
  s_wm.setTitle("PlaneRadar V1.13");
  s_wm.setCustomHeadElement(kPortalHead);
  s_wm.setAPCallback(onConfigPortalApStarted);
  attachPortalParams(s_wm);
  refreshProfileSummary();
  s_wm_configured = true;
}

void startLanWebPortal() {
  if (!wifiLinkUp() || s_wm.getWebPortalActive() ||
      s_wm.getConfigPortalActive()) {
    return;
  }
  refreshPortalParamValues();
  refreshProfileSummary();
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);
  s_wm.setConfigPortalBlocking(false);
#ifdef WM_MDNS
  MDNS.end();
  if (MDNS.begin(config::kPortalHostname)) {
    MDNS.addService("http", "tcp", 80);
  }
#endif
  s_wm.setCustomHeadElement(kLanPortalHead);
  s_wm.startWebPortal();
  Serial.printf("LAN config: http://%s.local or http://%s\n",
                config::kPortalHostname, WiFi.localIP().toString().c_str());
}

void stopLanWebPortal() {
  if (!s_wm.getWebPortalActive()) {
    return;
  }
  s_wm.stopWebPortal();
#ifdef WM_MDNS
  MDNS.end();
#endif
}

void prepareSta() {
  WiFi.mode(WIFI_STA);
  WiFi.setTxPower(WIFI_POWER_8_5dBm);
  WiFi.setSleep(WIFI_PS_NONE);
  WiFi.setAutoReconnect(false);
  WiFi.persistent(false);
}

void startStaConnect(const String& ssid, const String& pass) {
  prepareSta();
  if (ssid.length() > 0) {
    WiFi.begin(ssid.c_str(), pass.c_str());
  } else {
    WiFi.begin();
  }
}

bool waitForLinkWithUi(unsigned long attempt_ms) {
  const unsigned long started = millis();
  while (millis() - started < attempt_ms) {
    if (wifiLinkUp()) {
      return true;
    }
    bootButtonPollLongPress();
    statusScreenConnectingTick();
    delay(config::kWifiConnectingFrameMs);
  }
  return wifiLinkUp();
}

bool anySavedProfile() {
  for (const auto& p : s_profiles) if (p.ssid[0]) return true;
  return false;
}

int scanSavedProfiles(bool (&visible)[kProfileCount]) {
  const int count = WiFi.scanNetworks(false, true);
  for (int n = 0; n < count; ++n) {
    const String found = WiFi.SSID(n);
    for (size_t i = 0; i < kProfileCount; ++i)
      if (s_profiles[i].ssid[0] && found == String(s_profiles[i].ssid)) visible[i] = true;
  }
  WiFi.scanDelete();
  return count;
}

bool connectSavedNetwork(bool show_ui) {
  if (wifiLinkUp()) return true;
  if (!anySavedProfile()) return false;
  prepareSta();
  WiFi.disconnect(false, false);
  bool visible[kProfileCount] = {};
  const int count = scanSavedProfiles(visible);
  // Scan first; try only visible profiles (or all if scan failed).
  for (size_t i = 0; i < kProfileCount; ++i) {
    const auto& p = s_profiles[i];
    if (!p.ssid[0] || (count >= 0 && !visible[i])) continue;
    WiFi.disconnect(false, false);
    if (show_ui) statusScreenConnectingBegin(p.ssid);
    startStaConnect(String(p.ssid), String(p.pass));
    if (waitForLinkWithUi(config::kWifiConnectAttemptMs)) return true;
  }
  WiFi.disconnect(false, false);
  return false;
}

bool openConfigPortal() {
  if (s_wm.getConfigPortalActive()) return false;
  stopLanWebPortal();
  WiFi.disconnect(false, false);
  WiFi.mode(WIFI_STA);
  refreshProfileSummary();
  statusScreenPortal();
  s_wm.setConfigPortalBlocking(false);
  s_ap_started_ms = millis();
  s_wm.setCustomHeadElement(kPortalHead);
  s_wm.startConfigPortal(config::kPortalApName, s_ap_password);
  return wifiLinkUp();
}

}  // namespace

bool wifiShowsSetupScreenOnBoot() {
  if (s_force_config_portal) {
    return true;
  }
  Preferences prefs;
  if (!prefs.begin(kWifiPrefsNamespace, true)) {
    return false;
  }
  const bool pending = prefs.getBool(kPrefsForcePortalKey, false);
  prefs.end();
  return pending;
}

bool wifiBootButtonPressed() {
  return digitalRead(config::kBootPin) == LOW;
}

void bootButtonInit() { initBootButton(); }

bool bootButtonConsumeTap() {
  portENTER_CRITICAL(&s_boot_mux);
  const bool tap = s_boot_tap_pending;
  if (tap) {
    s_boot_tap_pending = false;
  }
  portEXIT_CRITICAL(&s_boot_mux);
  return tap;
}

void bootButtonPollLongPress() {
  if (wifiBootButtonPressed()) {
    portENTER_CRITICAL(&s_boot_mux);
    if (!s_boot_is_down) {
      s_boot_is_down = true;
      s_boot_down_ms = millis();
    }
    const unsigned long down_ms = s_boot_down_ms;
    portEXIT_CRITICAL(&s_boot_mux);

    if (!s_long_press_handled &&
        millis() - down_ms >= config::kBootResetHoldMs) {
      s_long_press_handled = true;
      Serial.println("BOOT held — resetting WiFi");
      wifiResetCredentialsAndReboot();
    }
  } else {
    portENTER_CRITICAL(&s_boot_mux);
    s_boot_is_down = false;
    portEXIT_CRITICAL(&s_boot_mux);
    s_long_press_handled = false;
  }
}

void wifiResetCredentialsAndReboot() {
  resetWifiCredentials();
  statusScreenWifiReset();
  delay(800);
  esp_restart();
}

const char* wifiSetupPassword() { return s_ap_password; }

bool wifiReconnect() {
  initBootButton();
  // Avoid interrupting a phone that is actively configuring the AP.
  if (s_wm.getConfigPortalActive()) {
    if (!anySavedProfile() || millis() - s_ap_started_ms < kApGraceMs ||
        WiFi.softAPgetStationNum() > 0) return false;
    // Scan with the AP still up; do not tear down the setup network unless
    // a known SSID has actually appeared. Recheck clients after the scan.
    WiFi.mode(WIFI_AP_STA);
    bool visible[kProfileCount] = {};
    const int count = scanSavedProfiles(visible);
    bool found = false;
    for (bool v : visible) if (v) found = true;
    if ((count >= 0 && !found) || WiFi.softAPgetStationNum() > 0) return false;
    s_wm.stopConfigPortal();
  }
  stopLanWebPortal();
  Serial.println("Multi-WiFi: searching saved networks");
  if (connectSavedNetwork(true)) return true;
  return openConfigPortal();
}

void wifiLoop() {
  ensureWifiManager();
  if (s_wm.getConfigPortalActive() || s_wm.getWebPortalActive()) {
    s_wm.process();
    if (s_capture_portal_wifi && wifiLinkUp()) {
      captureConnectedProfile();
      s_capture_portal_wifi = false;
    }
  }
  if (wifiLinkUp()) {
    if (!s_wm.getWebPortalActive() && !s_wm.getConfigPortalActive()) startLanWebPortal();
  } else if (!s_wm.getConfigPortalActive()) {
    stopLanWebPortal();
  }
}

bool wifiSetupConnect() {
  initBootButton();
  WiFi.mode(WIFI_STA);
  // Enable Wi-Fi before generating a per-boot random setup password.
  snprintf(s_ap_password, sizeof(s_ap_password), "%08lX%04lX",
           (unsigned long)esp_random(), (unsigned long)(esp_random() & 0xffff));
  WiFi.setAutoReconnect(false);
  loadProfiles();
  ensureWifiManager();
  const bool force_portal = consumeForceConfigPortal();
  if (force_portal) eraseWifiCredentials();
  if (!force_portal && connectSavedNetwork(true)) {
    Serial.printf("Connected: %s  IP %s\n", WiFi.SSID().c_str(), WiFi.localIP().toString().c_str());
    return true;
  }
  return openConfigPortal();
}

// LAN menu: expose SSIDs only, never stored passwords.
const char* wifiProfileSsid(unsigned slot) {
  return slot < kProfileCount ? s_profiles[slot].ssid : "";
}
bool wifiSaveMenuProfiles(const String (&ssid)[5], const String (&pass)[5],
                          const bool (&remove)[5], String& error) {
  WifiProfile next[kProfileCount];
  memcpy(next, s_profiles, sizeof(next));
  for (size_t i=0; i<kProfileCount; ++i) {
    if (remove[i]) { next[i]=WifiProfile{}; continue; }
    if (ssid[i].length()>32 || pass[i].length()>64 ||
        (pass[i].length() && pass[i].length()<8)) {
      error = String("Ungueltige SSID oder Passwortlaenge in Profil ") + String(i+1); return false;
    }
    if (!ssid[i].length() && !pass[i].length()) continue;
    if (!ssid[i].length() && !next[i].ssid[0]) { error="SSID fehlt"; return false; }
    if (ssid[i].length() && strcmp(ssid[i].c_str(),next[i].ssid)) {
      next[i]=WifiProfile{};
      snprintf(next[i].ssid,sizeof(next[i].ssid),"%s",ssid[i].c_str());
    }
    if (pass[i].length()) snprintf(next[i].pass,sizeof(next[i].pass),"%s",pass[i].c_str());
  }
  if (memcmp(next,s_profiles,sizeof(next)) && !saveProfiles(next)) { error="Speichern fehlgeschlagen"; return false; }
  clearProfileFields(); refreshProfileSummary();
  return true;
}
void wifiRefreshMenuLegacyParams() { refreshPortalParamValues(); }
