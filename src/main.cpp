// main.cpp
#include <Arduino.h>
#include <SoftwareSerial.h>
#include "feedback.h"
#include "protocol.h"
#include "sensor.h"
#include "line_reader.h"

// Pins 2/3 carry the fingerprint sensor (ZA620_M5 / AS608).
SoftwareSerial BTSerial(6, 9);

const uint8_t BUZZER_PIN    = 12;
const uint8_t GREEN_LED_PIN = 2;
const uint8_t RED_LED_PIN   = 3;

// Feedback is the LAST step: an outcome is sent to Python, and the LED/buzzer
// only fire once Python acknowledges it -- or the ACK timeout expires.
static const uint32_t ACK_TIMEOUT_MS = 2000;   // fallback if Python stays silent

static FpMessage pendingEvent;           // outcome sent, waiting for ACK
static bool     pendingValid = false;
static uint32_t pendingSince = 0;

// ---- events: firmware -> Python (USB Serial) ----
static void printEvent(const FpMessage& msg) {   // no prefix, no newline
  Serial.print(eventName(msg.event));
  if (msg.slot) { Serial.print(' '); Serial.print(msg.slot); }
}

static void fireFeedback(const FpMessage& msg) {
  switch (msg.event) {
    case FpEvent::MatchFound:
    case FpEvent::EnrollSuccess: feedbackSuccess(); break;
    case FpEvent::NoMatch:
    case FpEvent::EnrollFailed:  feedbackFail();    break;
    default: break;
  }
}

void handleEvent(const FpMessage& msg) {
  Serial.print("# [event] ");
  printEvent(msg);
  Serial.println();

  printEvent(msg);                 // contract line for Python
  Serial.print('\n');

  pendingEvent = msg;              // feedback waits for Python's ACK
  pendingValid = true;
  pendingSince = millis();
}

// ---- commands: Python -> firmware ----
static void handleCommand(FpCommand cmd, uint8_t slot) {
  switch (cmd) {
    case FpCommand::Enroll:
      if (sensor::enrolling()) { Serial.println("# busy: enrollment already running"); break; }
      sensor::startEnrollment(slot);
      break;
    case FpCommand::Ping: {
      FpMessage msg; msg.event = FpEvent::Pong; msg.slot = 0;
      printEvent(msg);
      Serial.print('\n');
      break;
    }
    case FpCommand::Ack:
      if (pendingValid) {
        Serial.println("# ack -> feedback");
        fireFeedback(pendingEvent);
        pendingValid = false;
      } else {
        Serial.println("# ack (nothing pending)");
      }
      break;
    case FpCommand::AckReject:               // app layer did not record it
      if (pendingValid) {
        Serial.println("# ack_reject -> fail feedback");
        feedbackFail();
        pendingValid = false;
      } else {
        Serial.println("# ack_reject (nothing pending)");
      }
      break;
    case FpCommand::AckSilent:               // recorded nowhere on purpose
      if (pendingValid) {                    // (e.g. the tap right after enrolling)
        Serial.println("# ack_silent -> no feedback");
        pendingValid = false;
      } else {
        Serial.println("# ack_silent (nothing pending)");
      }
      break;
    default: break;
  }
}

static void pumpCommands(Stream& s) {            // Python -> firmware (USB)
  static LineReader rd;
  if (!rd.feed(s)) return;
  FpCommand cmd; uint8_t slot;
  if (parseCommand(rd.line(), cmd, slot)) {
    Serial.print("# <- ");
    Serial.println(rd.line());
    handleCommand(cmd, slot);
  }
}

// Opening the USB port pulses DTR and resets the Nano once, so a single
// "firmware ready" per session is normal. Seeing it twice means the board
// rebooted on its own -- and the AVR keeps the reason in MCUSR. Worth logging:
// "external" is just DTR, "brownout"/"power-on" points at the supply sagging
// when the sensor's light draws current.
static void logResetCause() {
#if defined(__AVR__)
  uint8_t flags = MCUSR;
  MCUSR = 0;                       // read-and-clear, only valid early
  if (!flags) return;
  Serial.print("# last reset:");
  if (flags & _BV(PORF))  Serial.print(" power-on");
  if (flags & _BV(EXTRF)) Serial.print(" external(DTR)");
  if (flags & _BV(BORF))  Serial.print(" BROWNOUT");
  if (flags & _BV(WDRF))  Serial.print(" watchdog");
  Serial.println();
#endif
}

void setup() {
  Serial.begin(9600);                            // USB: contract + logs -> Python
  logResetCause();
  Serial.println("# firmware ready. USB = contract, pins 2/3 = sensor");
  soundBegin(BUZZER_PIN);
  feedbackBegin(GREEN_LED_PIN, RED_LED_PIN);
  sensor::begin();
  Serial.print("# sensor present: ");
  Serial.println(sensor::ready() ? "yes" : "no");
}

void loop() {
  feedbackUpdate();
  pumpCommands(Serial);

  // Do not poll the AS608 while the buzzer is playing: WaitLift's
  // image2Tz() probe blocks SoftwareSerial for hundreds of ms and stretches
  // the 120 ms success beeps into long ones when a finger stays on the glass.
  if (!soundIsPlaying()) {
    FpMessage m = sensor::poll();
    if (m.event != FpEvent::None) handleEvent(m);
  }

  if (pendingValid && millis() - pendingSince >= ACK_TIMEOUT_MS) {
    Serial.println("# ack timeout -> local feedback");
    fireFeedback(pendingEvent);
    pendingValid = false;
  }
}
