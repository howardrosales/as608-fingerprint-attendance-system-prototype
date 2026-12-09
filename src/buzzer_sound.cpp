#include "buzzer_sound.h"

// Active buzzer = one fixed pitch, so patterns are pure rhythm.
static const Beep SEQ_SUCCESS[] = { {120, 120}, {120, 120}, {400,  0} };  // di-di-diiii
static const Beep SEQ_FAIL[]    = { {700,   0} };                        // one long buzz
static const Beep SEQ_STEP[]    = { { 80,   0} };                        // short blip

static const Beep* seq = nullptr;
static uint8_t seqLen = 0, seqIdx = 0;
static uint32_t stepStart = 0;
static bool onPhase = false;
static uint8_t buzzerPin = 255;          // 255 = "not initialized"

void soundBegin(uint8_t pin) {
  buzzerPin = pin;
  pinMode(buzzerPin, OUTPUT);
  digitalWrite(buzzerPin, LOW);
}

static inline void buzzOn()  { if (buzzerPin != 255) digitalWrite(buzzerPin, HIGH); }
static inline void buzzOff() { if (buzzerPin != 255) digitalWrite(buzzerPin, LOW); }

void play(const Beep* s, uint8_t len) {
  seq = s; seqLen = len; seqIdx = 0;
  stepStart = millis();
  onPhase = true;                        // first beep starts right now
  buzzOn();
}

void playSuccess()   { play(SEQ_SUCCESS, sizeof SEQ_SUCCESS / sizeof(Beep)); }
void playFail()      { play(SEQ_FAIL,    sizeof SEQ_FAIL    / sizeof(Beep)); }
void playStepSound() { play(SEQ_STEP,    sizeof SEQ_STEP    / sizeof(Beep)); }

void soundUpdate() {
  if (!seq) return;
  const Beep& b = seq[seqIdx];
  if (onPhase) {
    if (millis() - stepStart >= b.onMs) {
      buzzOff();
      if (seqIdx >= seqLen - 1) { seq = nullptr; return; }  // last beep: pattern done
      onPhase = false;
      stepStart = millis();
    }
  } else {
    if (millis() - stepStart >= b.offMs) {
      if (++seqIdx >= seqLen) { seq = nullptr; return; }  // finished
      buzzOn();
      onPhase = true;
      stepStart = millis();
    }
  }
}

bool soundIsPlaying() { return seq != nullptr; }
