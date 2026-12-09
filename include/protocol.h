#pragma once
#include <Arduino.h>

// ---- Channels ----
// USB Serial : the contract with the Python interceptor (both directions)
// pins 2/3  : the fingerprint sensor itself (ZA620_M5 / AS608)
//
// Contract (firmware -> Python):  "MATCH <slot>" | "NOMATCH" | "ENROLL_OK <slot>" | "ENROLL_FAIL" | "PONG"
// Commands  (Python -> firmware): "ENROLL <slot>" | "PING" | "ACK" | "ACK_REJECT" | "ACK_SILENT"
//   ACK         -> fire the event's own feedback (green for MATCH/ENROLL_OK, red otherwise)
//   ACK_REJECT  -> the app layer did NOT record it -> force the fail feedback
//   ACK_SILENT  -> the event was swallowed on purpose -> no LED/buzzer at all
//
// Feedback (LED/buzzer) is the LAST step: the firmware sends the outcome and
// only fires the hardware after Python's ACK (or the ACK timeout expires).
// Human logs go out over USB prefixed with '#' -- Python shows them as noise.

enum class FpEvent : uint8_t { None, MatchFound, NoMatch, EnrollSuccess, EnrollFailed, Pong };
enum class FpCommand : uint8_t { None, Enroll, Ping, Ack, AckReject, AckSilent };

struct FpMessage { FpEvent event = FpEvent::None; uint8_t slot = 0; };

bool parseCommand(const char* line, FpCommand& cmd, uint8_t& slot);   // Python -> firmware
const char* eventName(FpEvent ev);
