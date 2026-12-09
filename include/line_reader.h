#pragma once
#include <Arduino.h>

// Accumulates bytes from a Stream into one line; true when the line is ready.
// A line ends on '\n'/'\r', or after a 200 ms idle gap -- terminal apps often
// send no trailing newline, and the contract allows that.
struct LineReader {
  char buf[32];
  uint8_t n = 0;
  uint32_t lastChar = 0;

  bool feed(Stream& s) {
    bool ready = false;
    while (s.available()) {
      char c = s.read();
      if (c == '\n' || c == '\r') {
        if (n) { buf[n] = '\0'; n = 0; ready = true; break; }
      } else if (n < sizeof(buf) - 1) {
        buf[n++] = c;
        lastChar = millis();
      }
    }
    if (!ready && n && millis() - lastChar >= 200) {
      buf[n] = '\0'; n = 0; ready = true;
    }
    return ready;
  }

  const char* line() const { return buf; }
};
