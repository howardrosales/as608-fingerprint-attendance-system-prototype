#pragma once
#include <Arduino.h>
#include "protocol.h"

// The fingerprint sensor on pins 2/3 (ZA620_M5 / AS608), polled once per
// loop(). sensor_as608.cpp is the implementation; no simulator build exists.
//
// Non-blocking throughout, and it owns the enrollment process, so main.cpp only
// ever sees finished outcomes: MATCH / NOMATCH / ENROLL_OK / ENROLL_FAIL.
namespace sensor {

  void begin();                    // called from setup()
  bool ready();                    // device answered?
  void startEnrollment(uint8_t slot);
  bool enrolling();
  FpMessage poll();                // one new outcome, or FpEvent::None

}
