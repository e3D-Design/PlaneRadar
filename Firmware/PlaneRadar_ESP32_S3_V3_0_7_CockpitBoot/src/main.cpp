/**
 * Plane Radar — WiFi setup, then radar UI on the round GC9A01 display.
 */

#include <Arduino.h>
#include <WiFi.h>
#include <algorithm>

#include "config.h"
#include "hardware/display.h"
#include "hardware/rotary_encoder.h"
#include "services/adsb_client.h"
#include "services/flight_history.h"
#include "services/spotlight.h"
#include "services/time_service.h"
#include "services/weather.h"
#include "services/radar_location.h"
#include "services/map_store.h"
#include "services/wifi_setup.h"
#include "ui/radar_display.h"
#include "ui/instrument_menu.h"
#include "ui/aviation_home.h"
#include "ui/radar_range.h"
#include "ui/radar_visual.h"
#include "ui/status_screens.h"

namespace {

unsigned long g_wifi_down_since=0, g_last_reconnect_ms=0;

void onRangeTap() {
  ui::radar::rangeNext();
  char range_label[12];
  ui::radar::formatCurrentRing3Label(range_label, sizeof(range_label));
  Serial.printf("Range: %s (outer ~%.0f km)\n", range_label,
                ui::radar::rangeCurrent().outer_km);


}

void handleBootButton() {
  bootButtonPollLongPress();
  if (bootButtonConsumeTap()) {
    if(ui::aviation::radarActive())onRangeTap();
  }
}

// Encoder inputs are consumed on the render/main task, never in the ISR.
void handleEncoder(){
  ui::aviation::input(controls::encoderTakeSteps(),controls::encoderPollButton(),WiFi.status()==WL_CONNECTED);
}

// ADS-B fetch runs on its own task: the HTTPS request blocks for ~1-2 s, and
// keeping it off the main loop lets the radar keep redrawing (dead-reckoned) at
// 4 Hz throughout. The task publishes into the shared aircraft buffer under a
// lock; the render loop reads a snapshot.
void adsbFetchTask(void*) {
  for (;;) {
    if (WiFi.status() == WL_CONNECTED) {
      services::adsb::fetchUpdate(services::location::lat(),
                                  services::location::lon(),
                                  ui::radar::fetchRadiusKm());
      services::spotlight::fetchPending();
      services::weather::fetchPending();
    }
    vTaskDelay(pdMS_TO_TICKS(config::kAdsbFetchIntervalMs));
  }
}

}  // namespace

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println();
  Serial.println("PlaneRadar S3 V3.0.7 Cockpit Boot");

  Serial.printf("PSRAM total=%u free=%u; SPI=%u MHz\n",unsigned(ESP.getPsramSize()),unsigned(ESP.getFreePsram()),unsigned(config::kDisplaySpiWriteHz/1000000));
  bootButtonInit();
  displayInit();
  services::location::init();
  ui::radar::rangeInit();
  ui::visual::init();
  services::adsb::init();
  services::history::init();
  services::spotlight::init();
  services::mapstore::init();
  controls::encoderInit();

  services::clocktime::init();
  services::weather::init();
  ui::aviation::init();
  const uint32_t boot=millis();
  while(ui::aviation::bootActive()&&millis()-boot<ui::aviation::kBootDurationMs){ui::radarDisplayRefreshAircraft();delay(1);}
  ui::aviation::finishBoot();
  ui::radarDisplayDraw();
  ui::radarDisplayWaitIdle();
  wifiSetConnectUiHook(ui::radarDisplayRefreshAircraft);
  wifiSetupConnect();
  services::clocktime::poll(WiFi.status()==WL_CONNECTED);
  ui::radarDisplayDraw();

  // Start the background ADS-B fetch (pinned to core 0, away from the render
  // loop on core 1). It checks Wi-Fi state each cycle.
  xTaskCreatePinnedToCore(adsbFetchTask, "adsb", 16384, nullptr, 1, nullptr, 0);
}

void loop() {
  handleBootButton();
  wifiLoop();
  services::clocktime::poll(WiFi.status()==WL_CONNECTED);
  services::mapstore::loop();
  services::weather::poll(WiFi.status()==WL_CONNECTED,services::location::lat(),services::location::lon());
  handleEncoder();
  ui::radar::rangeFlush();
  services::history::poll();
  ui::aviation::poll(WiFi.status()==WL_CONNECTED);
  services::spotlight::update(WiFi.status()==WL_CONNECTED&&ui::aviation::allowSpotlight());
  while(Serial.available()) {
    const char c=static_cast<char>(Serial.read());
    if(c=='e'||c=='E'){controls::encoderToggleDetent();}
    else if(c=='v'||c=='V'){controls::encoderToggleDirection();}
    else if(c=='?'){Serial.println("e: encoder 2/4 edges | v: encoder reverse");ui::radarDisplayDiagnostic(c);}
    else ui::radarDisplayDiagnostic(c);
  }

  if (WiFi.status()!=WL_CONNECTED) {
    if(!g_wifi_down_since)g_wifi_down_since=millis();
    if(millis()-g_wifi_down_since>=config::kWifiDownGraceMs && millis()-g_last_reconnect_ms>=config::kWifiReconnectIntervalMs){
      ui::radarDisplayWaitIdle();
      wifiReconnect();g_last_reconnect_ms=millis();
      ui::radarDisplayDraw();
    }
  }else g_wifi_down_since=0;
  ui::radarDisplayRefreshAircraft();

  delay(1);
}
