#include "sensor.h"

// Real sensor: ZA620_M5 (AS608 chip) on pins 2/3 -- the place the HC-05 used.
// Polling stays non-blocking so PING keeps answering and the buzzer/LED never
// stall, whatever the sensor does.
//
// Adafruit's begin() sleeps 1 s for the sensor to boot, so it runs inside
// sensor::begin() from setup() and never in loop().
#include <SoftwareSerial.h>
#include <Adafruit_Fingerprint.h>
#include "feedback.h"

extern SoftwareSerial BTSerial;      // defined in main.cpp -- pins 2/3 carry the sensor

static Adafruit_Fingerprint finger(&BTSerial);
static bool fingerReady = false;

// One state machine for both jobs. Scan/WaitLift are the idle (matching) states,
// the rest belong to an enrollment -- enrolling() is true only for those.
//   enroll -> press 1 -> LIFT (real) -> press 2 -> ENROLL_OK -> hold.
// The lift IS required, but it is verified by whether a readable fingerprint can
// still be extracted, not by getImage(): measured on this unit, getImage()
// answers NOFINGER in only ~2% of polls with the finger well off, so trusting it
// dead-ends the enrollment. During the wait the window is refreshed and a
// character file is attempted; with a finger on the glass that succeeds within
// a few tries, with the glass empty it never does. After press 2 nothing waits --
// the template is in flash, so ENROLL_OK goes out at once, and waitForLift()
// keeps the finger that just enrolled from producing a MATCH (a timestamp).
//
// The idle path uses the SAME oracle. Waiting for getImage()==NOFINGER there
// looked right but is not usable on this module: it answers NOFINGER in only a
// few percent of polls with the finger well off, so after one match the scanner
// could sit in WaitLift indefinitely -- one tap worked, the next did nothing.
enum class Step { Scan, WaitLift, Press1, Lift1, Press2, Commit };
static Step     step = Step::Scan;
static uint8_t  enrollSlot = 0;
static uint32_t stageStart = 0;
static uint32_t lastPoll = 0;
static uint32_t outcomeAt = 0;          // when the last result was produced
static uint16_t idleSamples = 0;        // probes during the idle lift wait
static uint16_t idleReadable = 0;       // of those, how many yielded a character file
static uint8_t  idleAbsent = 0;         // consecutive probes that read nothing

static uint16_t liftSamples = 0;        // probes during the enrollment lift wait
static uint16_t liftEmptySamples = 0;   // of those, how many read NOFINGER
static uint16_t liftReadable = 0;       // of those, how many yielded a character file
static uint32_t lastProbe = 0;
static uint32_t lastReadable = 0;       // last probe that found a usable fingerprint
static uint32_t lastLiftReport = 0;

static uint8_t shownCode = 0xFF;        // same code repeating: say it once

// A person needs 10-20 s for two presses; the wait is generous on purpose.
static const uint32_t ENROLL_TIMEOUT_MS = 30000;
// Enrollment lift gate. All three matter:
//   LIFT_HOLD_MS    shortest allowed time between the pictures
//   LIFT_QUIET_MS   how long no readable fingerprint may be extracted before the
//                   lift is believed -- the real "finger came off" test
//   LIFT_MAX_MS     backstop: a sensor that never stops reading a finger must
//                   not be able to wedge the enrollment forever
static const uint32_t LIFT_HOLD_MS = 1000;
static const uint32_t LIFT_QUIET_MS = 3000;
static const uint32_t LIFT_MAX_MS = 15000;
// How often the window is probed while waiting, and how often it reports.
static const uint32_t PROBE_INTERVAL_MS = 250;
static const uint32_t LIFT_REPORT_MS = 2000;
// Character-file buffer used for probing. Press 2 fills it again afterwards;
// the idle wait uses it too, because matching only ever reads slot 1.
static const uint8_t  PROBE_SLOT = 2;
// Idle re-arm, for modules that cannot report "finger gone". A genuine NOFINGER
// still re-arms at once; otherwise the scanner comes back once nothing readable
// has been extracted for IDLE_ABSENT_POLLS probes, and never sooner than
// IDLE_MIN_GAP_MS after the last result (so a touch cannot echo itself).
static const uint8_t  IDLE_ABSENT_POLLS = 3;
static const uint32_t IDLE_MIN_GAP_MS = 400;
// getImage() costs a command round trip and lights the window, so do not spin
// on it -- but keep it brisk: a marginal reader needs many frames to get one
// usable one.
static const uint32_t POLL_INTERVAL_MS = 100;

static uint32_t pollInterval(Step s) {
  (void)s;
  return POLL_INTERVAL_MS;
}

static FpMessage none() { return FpMessage(); }

// After ANY outcome -- success, failure or a bad read -- wait for the finger
// to come off. One touch, one result; otherwise a resting finger produces an
// endless NOMATCH stream and an endless red beep.
static void waitForLift() {
  shownCode = 0xFF;
  outcomeAt = millis();
  idleSamples = 0; idleReadable = 0; idleAbsent = 0;
  step = Step::WaitLift;
}

static FpMessage enrollFail() {
  waitForLift();
  FpMessage m; m.event = FpEvent::EnrollFailed; m.slot = enrollSlot;
  return m;
}

// ---- readable diagnostics -------------------------------------------------
// Sensor chatter is human-only ('#' over USB); it never becomes a contract
// event. Naming the code matters: 0x07 FEATUREFAIL means "clean the window /
// hold the finger flat", 0x01 PACKETRECIEVEERR means "check wiring and power".
static const char* codeText(uint8_t c) {
  switch (c) {
    case FINGERPRINT_OK:               return "OK";
    case FINGERPRINT_PACKETRECIEVEERR: return "PACKETRECIEVEERR - no/bad reply";
    case FINGERPRINT_NOFINGER:         return "NOFINGER";
    case FINGERPRINT_IMAGEFAIL:        return "IMAGEFAIL";
    case FINGERPRINT_IMAGEMESS:        return "IMAGEMESS - image too messy";
    case FINGERPRINT_FEATUREFAIL:      return "FEATUREFAIL - poor image";
    case FINGERPRINT_NOMATCH:          return "NOMATCH";
    case FINGERPRINT_NOTFOUND:         return "NOTFOUND";
    case FINGERPRINT_ENROLLMISMATCH:   return "ENROLLMISMATCH";
    case FINGERPRINT_FLASHERR:         return "FLASHERR";
    case FINGERPRINT_BADPACKET:        return "BADPACKET";
    case FINGERPRINT_TIMEOUT:          return "TIMEOUT";
    default:                           return "unknown";
  }
}

static void logCode(const char* what, uint8_t code) {
  if (code == shownCode) return;
  shownCode = code;
  Serial.print("# [as608] ");
  Serial.print(what);
  Serial.print(": ");
  Serial.print(code);
  Serial.print(" ");
  Serial.println(codeText(code));
}

static uint8_t commErrors = 0;
static const uint8_t COMM_ERROR_LIMIT = 5;

// Lost/corrupt replies are a wiring or power problem, not a finger problem.
static void commError(const char* what, uint8_t code) {
  logCode(what, code);
  if (++commErrors >= COMM_ERROR_LIMIT) {
    commErrors = 0;
    Serial.println("# [as608] replies keep failing -- check wiring, 5V power and baud");
  }
}

// ---- the seam -------------------------------------------------------------
namespace sensor {

void begin() {
  step = Step::Scan;
  commErrors = 0;
  shownCode = 0xFF;

  finger.begin(57600);             // AS608 default baud (not 38400)
  fingerReady = finger.verifyPassword();
  if (!fingerReady) {
    Serial.println("# [as608] not found -- check wiring, 5V power and baud");
    return;
  }
  finger.getTemplateCount();
  Serial.print("# [as608] ready, ");
  Serial.print(finger.templateCount);
  Serial.println(" templates stored");
}

bool ready() { return fingerReady; }

void startEnrollment(uint8_t slot) {
  enrollSlot = slot;
  step = Step::Press1;
  stageStart = millis();
  shownCode = 0xFF;
  Serial.print("# [as608] enroll slot ");
  Serial.print(slot);
  Serial.println(" started");
}

bool enrolling() {
  return step == Step::Press1 || step == Step::Lift1 ||
         step == Step::Press2 || step == Step::Commit;
}

FpMessage poll() {
  if (!fingerReady) return none();
  if (millis() - lastPoll < pollInterval(step)) return none();
  lastPoll = millis();

  switch (step) {
    // ---- idle: matching ----
    case Step::Scan: {
      uint8_t p = finger.getImage();
      if (p == FINGERPRINT_NOFINGER) { commErrors = 0; return none(); }
      if (p != FINGERPRINT_OK) { commError("getImage", p); return none(); }

      // As patient as enrollment: while the finger stays down, keep taking
      // frames. Only a usable frame can produce an outcome, and once one
      // arrives waitForLift() takes over -- so a resting finger yields at most
      // one result however long it stays, yet a marginal reader gets every
      // chance instead of being dropped after a few bad frames.
      uint8_t q = finger.image2Tz();
      if (q != FINGERPRINT_OK) {
        logCode("image2Tz", q);      // not an outcome; reported once per code
        return none();
      }

      if (finger.fingerFastSearch() != FINGERPRINT_OK) {
        waitForLift();
        FpMessage m; m.event = FpEvent::NoMatch; m.slot = 0;
        return m;
      }
      {
        FpMessage m; m.event = FpEvent::MatchFound; m.slot = (uint8_t)finger.fingerID;
        waitForLift();
        return m;
      }
    }

    // ---- idle: waiting for the finger to leave ----
    case Step::WaitLift: {
      uint32_t now = millis();
      uint8_t p = finger.getImage();

      // An explicit NOFINGER still wins immediately -- when the module does
      // tell the truth, there is no reason to make the visitor wait.
      if (p == FINGERPRINT_NOFINGER) {
        Serial.println("# [as608] finger off -- scanner live");
        shownCode = 0xFF;
        step = Step::Scan;
        return none();
      }

      // Otherwise ask what actually works here: can a fingerprint still be
      // extracted? A readable character file means the finger is (still) on the
      // glass; blank glass never converts. Without this fallback the scanner
      // froze whenever the module failed to report the lift.
      ++idleSamples;
      bool present = (p == FINGERPRINT_OK &&
                      finger.image2Tz(PROBE_SLOT) == FINGERPRINT_OK);
      if (present) ++idleReadable;

      if (present) { idleAbsent = 0; return none(); }

      if (++idleAbsent >= IDLE_ABSENT_POLLS && now - outcomeAt >= IDLE_MIN_GAP_MS) {
        Serial.print("# [as608] nothing readable for ");
        Serial.print(idleAbsent);
        Serial.print('/');
        Serial.print(idleSamples);
        Serial.println(" probes -- scanner live");
        shownCode = 0xFF;
        step = Step::Scan;
      }
      return none();
    }

    // ---- enrollment: press, lift, press again ----
    case Step::Press1:
    case Step::Press2: {
      if (millis() - stageStart >= ENROLL_TIMEOUT_MS) {
        Serial.println("# [as608] enroll timed out");
        return enrollFail();
      }
      uint8_t p = finger.getImage();
      if (p == FINGERPRINT_NOFINGER) return none();
      if (p != FINGERPRINT_OK) { commError("getImage", p); return none(); }

      uint8_t buffer = (step == Step::Press1) ? 1 : 2;
      p = finger.image2Tz(buffer);
      if (p != FINGERPRINT_OK) {    // poor print -- ask for the same press again
        logCode("image2Tz", p);
        return none();
      }
      shownCode = 0xFF;
      if (buffer == 1) {           // picture 1 done -- now the finger must come off
        feedbackStep();            // "lift now" cue; local, not part of the contract
        liftSamples = 0; liftEmptySamples = 0; liftReadable = 0;
        lastProbe = 0;
        lastReadable = millis();      // the finger is on the glass right now
        lastLiftReport = millis();
        step = Step::Lift1;
      } else {
        // Picture 2 gets no blip of its own: the success/fail jingle that
        // follows the commit is the acknowledgement. A blip here ran straight
        // into it and made success sound like four beeps instead of three.
        step = Step::Commit;
      }
      stageStart = millis();       // restart the watchdog for the next stage
      return none();
    }

    case Step::Lift1: {
      uint32_t now = millis();
      if (now - stageStart < LIFT_HOLD_MS) return none();   // fixed beat, always

      if (now - lastProbe >= PROBE_INTERVAL_MS) {
        lastProbe = now;
        ++liftSamples;
        bool readable = false;
        uint8_t p = finger.getImage();          // refresh the frame
        if (p == FINGERPRINT_NOFINGER) {
          ++liftEmptySamples;                   // the honest signal, when it comes
        } else if (p == FINGERPRINT_OK) {
          // A character file means a real, readable fingerprint: the finger is
          // (still) there. Blank glass never converts.
          if (finger.image2Tz(PROBE_SLOT) == FINGERPRINT_OK) readable = true;
        }
        if (readable) { lastReadable = now; ++liftReadable; }
      }

      bool lifted = (lastReadable == 0 || now - lastReadable >= LIFT_QUIET_MS);
      bool wedged = (now - stageStart >= LIFT_MAX_MS);

      if (wedged) {
        Serial.print("# [as608] ");
        Serial.print(liftEmptySamples);
        Serial.print('/');
        Serial.print(liftSamples);
        Serial.print(" polls saw no finger, ");
        Serial.print(liftReadable);
        Serial.println(" readable -- no lift seen, failing enrollment");
        return enrollFail();
      }

      if (lifted) {
        Serial.print("# [as608] ");
        Serial.print(liftEmptySamples);
        Serial.print('/');
        Serial.print(liftSamples);
        Serial.print(" polls saw no finger, ");
        Serial.print(liftReadable);
        Serial.println(" readable -- place your finger again");
        feedbackStep();           // audible cue: put the finger back
        shownCode = 0xFF;
        step = Step::Press2;       // the 30 s watchdog now belongs to press 2
        stageStart = millis();
        return none();
      }

      if (now - lastLiftReport >= LIFT_REPORT_MS) {
        lastLiftReport = now;
        Serial.print("# [as608] waiting for lift: ");
        Serial.print(liftEmptySamples);
        Serial.print('/');
        Serial.print(liftSamples);
        Serial.print(" no finger, ");
        Serial.print(liftReadable);
        Serial.println(" readable");
      }
      return none();
    }

    case Step::Commit:
      if (finger.createModel() != FINGERPRINT_OK) {
        logCode("createModel", FINGERPRINT_ENROLLMISMATCH);
        return enrollFail();
      }
      if (finger.storeModel(enrollSlot) != FINGERPRINT_OK) {
        logCode("storeModel", FINGERPRINT_FLASHERR);
        return enrollFail();
      }
      {
        // The template is in flash, so success is decided right here -- emit
        // now and let waitForLift() keep the same finger from matching.
        FpMessage m; m.event = FpEvent::EnrollSuccess; m.slot = enrollSlot;
        waitForLift();
        return m;
      }
  }
  return none();
}

}   // namespace sensor
