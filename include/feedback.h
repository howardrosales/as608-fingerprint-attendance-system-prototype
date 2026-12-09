#pragma once
#include <Arduino.h>
#include "buzzer_sound.h"

void feedbackBegin(uint8_t greenPin, uint8_t redPin);  // call once in setup()
void feedbackUpdate();   // call every loop(); advances buzzer + LEDs

void feedbackSuccess();  // green LED + success jingle
void feedbackFail();     // red LED + long buzz
void feedbackStep();     // green LED flash (200 ms) + short blip
