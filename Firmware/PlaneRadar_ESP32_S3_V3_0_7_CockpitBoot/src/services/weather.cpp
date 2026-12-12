#include "weather.h"
#include "weather_ca.h"
#include "time_service.h"
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <cstdio>
namespace services::weather {
namespace {
SemaphoreHandle_t lock=nullptr;
struct Guard {Guard(){xSemaphoreTake(lock,portMAX_DELAY);}~Guard(){xSemaphoreGive(lock);}};
struct Job {double lat=0,lon=0;uint32_t generation=0;};
View state;Job job;bool pending=false,running=false,attempted=false,success=false,located=false;uint32_t generation=0,last=0;double lat=0,lon=0;
struct Pressure {uint32_t ms=0;float value=NAN;};
Pressure samples[16];unsigned sampleIndex=0;
void resetSamples(){for(auto& x:samples)x=Pressure{};sampleIndex=0;}
class Sink:public Stream {public: uint8_t* p;size_t used=0;bool overflow=false;static constexpr size_t cap=16384; explicit Sink(uint8_t* b):p(b){}size_t write(uint8_t b)override{return write(&b,1);}size_t write(const uint8_t* b,size_t n)override{if(n>cap-used){overflow=true;return 0;}memcpy(p+used,b,n);used+=n;return n;}int available()override{return 0;}int read()override{return -1;}int peek()override{return -1;}void flush()override{}};
float value(JsonVariantConst v,float lo,float hi){if(v.isNull()||!v.is<float>())return NAN;float x=v.as<float>();return std::isfinite(x)&&x>=lo&&x<=hi?x:NAN;}
int code(JsonVariantConst v){float x=value(v,0,99);return std::isfinite(x)?int(x):-1;}
bool decode(const uint8_t* body,size_t length,Data& d){JsonDocument doc;if(deserializeJson(doc,body,length))return false;JsonObjectConst c=doc["current"].as<JsonObjectConst>();JsonObjectConst a=doc["daily"].as<JsonObjectConst>();if(c.isNull()||a.isNull())return false;
 const char* observed=c["time"]|"";if(strlen(observed)<16)return false;snprintf(d.observed,sizeof(d.observed),"%.16s",observed);
 d.temp=value(c["temperature_2m"],-100,70);d.humidity=value(c["relative_humidity_2m"],0,100);d.pressure=value(c["pressure_msl"],800,1200);d.wind=value(c["wind_speed_10m"],0,500);d.direction=value(c["wind_direction_10m"],0,360);d.gust=value(c["wind_gusts_10m"],0,500);d.code=code(c["weather_code"]);
 if(a["time"].size()!=7||!std::isfinite(d.temp))return false;
 for(int i=0;i<7;++i){auto& day=d.days[i];const char* date=a["time"][i]|"";if(strlen(date)!=10)return false;snprintf(day.date,sizeof(day.date),"%s",date);day.high=value(a["temperature_2m_max"][i],-100,70);day.low=value(a["temperature_2m_min"][i],-100,70);day.rain=value(a["precipitation_probability_max"][i],0,100);day.code=code(a["weather_code"][i]);}
 d.valid=true;return true;
}
bool request(const Job& j,Data& d){char url[700];snprintf(url,sizeof(url),"https://api.open-meteo.com/v1/forecast?latitude=%.5f&longitude=%.5f&current=temperature_2m,relative_humidity_2m,weather_code,pressure_msl,wind_speed_10m,wind_direction_10m,wind_gusts_10m&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max&timezone=auto&forecast_days=7&temperature_unit=celsius&wind_speed_unit=kmh",j.lat,j.lon);
 uint8_t* bytes=(uint8_t*)heap_caps_malloc(Sink::cap,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);if(!bytes)return false;
 WiFiClientSecure client;client.setCACert(kWeatherCA);client.setHandshakeTimeout(5);HTTPClient http;http.setConnectTimeout(3500);http.setTimeout(3500);http.setReuse(false);http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);bool ok=false;int status=-1;
 if(http.begin(client,url)){http.setUserAgent("PlaneRadar/3.0.5");http.addHeader("Accept","application/json");http.addHeader("Accept-Encoding","identity");status=http.GET();if(status==200&&(http.getSize()<0||size_t(http.getSize())<=Sink::cap)){int expected=http.getSize();Sink sink(bytes);int got=http.writeToStream(&sink);if(got>=0&&!sink.overflow&&sink.used&&(expected<0||size_t(expected)==sink.used))ok=decode(bytes,sink.used,d);}http.end();}
 heap_caps_free(bytes);Serial.printf("WEATHER: HTTP=%d parsed=%d\n",status,int(ok));return ok;
}
void pressureTrend(Data& d){if(!std::isfinite(d.pressure))return;uint32_t best=0xffffffffu;float prev=NAN;for(auto& s:samples){if(!std::isfinite(s.value))continue;uint32_t age=d.received-s.ms;uint32_t error=age>10800000u?age-10800000u:10800000u-age;if(error<best&&error<=900000u){best=error;prev=s.value;}}if(std::isfinite(prev))d.trend=d.pressure-prev;
 // Only retain one observation per ~15 minutes, even with manual refreshes.
 unsigned previous=(sampleIndex+15)%16;if(!std::isfinite(samples[previous].value)||d.received-samples[previous].ms>=840000u){samples[sampleIndex]={d.received,d.pressure};sampleIndex=(sampleIndex+1)%16;}}
}
void init(){lock=xSemaphoreCreateMutex();if(!lock)return;Preferences p;state.enabled=true;if(p.begin("weather",true)){state.enabled=p.getBool("enabled",true);p.end();}}
View snapshot(){if(!lock)return {};Guard g;return state;}
bool setEnabled(bool v){if(!lock)return false;Preferences p;if(!p.begin("weather",false))return false;bool ok=p.putBool("enabled",v)==1;p.end();if(!ok)return false;Guard g;if(state.enabled!=v){state.enabled=v;++generation;pending=false;attempted=false;state.loading=false;state.failed=false;if(!v){state.data=Data{};resetSamples();}}return true;}
void refresh(){if(!lock)return;Guard g;if(!running&&!pending&&(!attempted||uint32_t(millis()-last)>=retryMs)){attempted=false;state.failed=false;}}
void poll(bool connected,double la,double lo){if(!lock)return;Guard g;state.online=connected;if(!located||!sameLocation(la,lo,lat,lon)){located=true;lat=la;lon=lo;++generation;pending=false;attempted=false;state.data=Data{};state.failed=false;state.loading=false;resetSamples();}
 if(!state.enabled||!connected||!clocktime::valid()||running||pending||!due(millis(),last,attempted,success))return;
 if(!std::isfinite(la)||!std::isfinite(lo)||std::abs(la)>90||std::abs(lo)>180)return;
 job={la,lo,generation};pending=true;state.loading=true;}
void fetchPending(){if(!lock)return;Job j;{Guard g;if(!pending||!state.enabled||!state.online||!clocktime::valid())return;j=job;pending=false;running=true;}
 Data d;bool ok=request(j,d);d.lat=j.lat;d.lon=j.lon;d.received=millis();{Guard g;running=false;if(j.generation!=generation||!state.enabled)return;state.loading=false;state.failed=!ok;attempted=true;last=millis();success=ok;if(ok){pressureTrend(d);state.data=d;}}}
}
