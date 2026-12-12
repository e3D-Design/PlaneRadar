#include "rotary_encoder.h"
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include "../config.h"
namespace controls {
namespace {
portMUX_TYPE mux=portMUX_INITIALIZER_UNLOCKED;
Quadrature decoder;
Button button;
int pending=0;
uint8_t edges=config::kEncoderEdgesPerDetent;
bool reverse=config::kEncoderReverse;
inline __attribute__((always_inline)) uint8_t readAB(){
  return (digitalRead(config::kEncoderPinA)?2u:0u)|(digitalRead(config::kEncoderPinB)?1u:0u);
}
void ARDUINO_ISR_ATTR onEdge(){
  portENTER_CRITICAL_ISR(&mux);
  int step=decoder.update(readAB(),edges);
  if(reverse)step=-step;
  // Bounded queue, no logging, allocation, or NVS writes in the ISR.
  if(step>0&&pending<64)++pending;
  if(step<0&&pending>-64)--pending;
  portEXIT_CRITICAL_ISR(&mux);
}
}
void encoderInit(){
  pinMode(config::kEncoderPinA,INPUT_PULLUP);
  pinMode(config::kEncoderPinB,INPUT_PULLUP);
  pinMode(config::kEncoderPinSwitch,INPUT_PULLUP);
  decoder.reset(readAB());
  button.reset(digitalRead(config::kEncoderPinSwitch)==LOW,millis());
  attachInterrupt(digitalPinToInterrupt(config::kEncoderPinA),onEdge,CHANGE);
  attachInterrupt(digitalPinToInterrupt(config::kEncoderPinB),onEdge,CHANGE);
  Serial.printf("ENCODER ready | A=%d B=%d SW=%d | edges=%u reverse=%u\n",int(config::kEncoderPinA),int(config::kEncoderPinB),int(config::kEncoderPinSwitch),unsigned(edges),unsigned(reverse));
}
int encoderTakeSteps(){
  portENTER_CRITICAL(&mux);int n=pending;pending=0;portEXIT_CRITICAL(&mux);return n;
}
Press encoderPollButton(){return button.update(digitalRead(config::kEncoderPinSwitch)==LOW,millis());}
void encoderToggleDirection(){
  portENTER_CRITICAL(&mux);reverse=!reverse;pending=0;decoder.reset(readAB());bool r=reverse;portEXIT_CRITICAL(&mux);
  Serial.printf("ENCODER reverse=%u (runtime only)\n",unsigned(r));
}
void encoderToggleDetent(){
  portENTER_CRITICAL(&mux);edges=edges==4?2:4;pending=0;decoder.reset(readAB());uint8_t e=edges;portEXIT_CRITICAL(&mux);
  Serial.printf("ENCODER edges/detent=%u (runtime only)\n",unsigned(e));
}
}
