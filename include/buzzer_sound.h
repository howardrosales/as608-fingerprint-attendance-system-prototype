#pragma once
#include <Arduino.h>

// One beep: onMs = sound duration, offMs = gap AFTER the beep.
struct Beep { uint16_t onMs; uint16_t offMs; };

void soundBegin(uint8_t pin);            // call once in setup()
void soundUpdate();                      // call every loop() (feedback module does this for you)
bool soundIsPlaying();                   // true while a pattern is playing

void play(const Beep* s, uint8_t len);   // optional: play a custom pattern
void playSuccess();                      // di-di-diiii
void playFail();                         // one long buzz
void playStepSound();                    // short blip (enrollment capture)
