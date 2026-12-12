#pragma once
#include "encoder_logic.h"
namespace controls {
void encoderInit();
int encoderTakeSteps();
Press encoderPollButton();
void encoderToggleDirection();
void encoderToggleDetent();
}
