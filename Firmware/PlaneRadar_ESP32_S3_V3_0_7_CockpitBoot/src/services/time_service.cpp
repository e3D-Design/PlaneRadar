#include "time_service.h"
#include <Arduino.h>
#include <Preferences.h>
#include <esp_sntp.h>
#include <time.h>
namespace services::clocktime {
namespace {
constexpr char kTZ[]="CET-1CEST,M3.5.0,M10.5.0/3";
constexpr char kServer[]="2.europe.pool.ntp.org";
bool autoSync=true,running=false,reported=false;
}
void init(){Preferences p;if(p.begin("clocktime",true)){autoSync=p.getBool("ntp",true);p.end();}}
bool enabled(){return autoSync;}
bool setEnabled(bool value){Preferences p;if(!p.begin("clocktime",false))return false;bool ok=p.putBool("ntp",value)==1;p.end();if(ok)autoSync=value;return ok;}
void poll(bool connected){
 // Main task only. SNTP client handles retries and periodic sync asynchronously.
 if(!autoSync||!connected){if(running){esp_sntp_stop();running=false;reported=false;}return;}
 if(!running){configTzTime(kTZ,kServer);running=true;reported=false;Serial.println("CLOCK: automatic NTP started");}
 if(!reported&&valid()){reported=true;Serial.println("CLOCK: valid device time available");}
}
}
