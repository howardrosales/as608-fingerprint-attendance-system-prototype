#include "feedback.h"

static uint8_t greenPin = 255, redPin = 255;   // 255 = "not initialized"
static bool greenActive = false, redActive = false;
static uint32_t stepLedUntil = 0;              // minimum LED-on time for the step blip

static inline void writeLeds(bool g, bool r) {
  if (greenPin == 255) return;                 // begin() not called yet
  digitalWrite(greenPin, g ? HIGH : LOW);
  digitalWrite(redPin,  r ? HIGH : LOW);
}

static inline void ledsOff() {
  greenActive = redActive = false;
  stepLedUntil = 0;
  writeLeds(false, false);
}

void feedbackBegin(uint8_t g, uint8_t r) {
  greenPin = g; redPin = r;
  pinMode(greenPin, OUTPUT);
  pinMode(redPin, OUTPUT);
  ledsOff();
}

void feedbackSuccess() { ledsOff(); greenActive = true; writeLeds(true, false); playSuccess(); }
void feedbackFail()    { ledsOff(); redActive  = true; writeLeds(false, true); playFail(); }

void feedbackStep() {
  ledsOff(); greenActive = true; writeLeds(true, false);
  playStepSound();
  stepLedUntil = millis() + 200;               // keep the flash visible
}

void feedbackUpdate() {
  soundUpdate();                               // buzzer owned here -> one loop() call
  if ((greenActive || redActive) && !soundIsPlaying() && millis() >= stepLedUntil) {
    ledsOff();
  }
}
