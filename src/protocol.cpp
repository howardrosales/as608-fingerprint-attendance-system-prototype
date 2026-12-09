#include "protocol.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

// Pull the first token (upper-cased) and an optional numeric parameter.
static bool nextToken(const char*& line, char* tok, uint8_t tokSize, uint8_t& slot) {
  while (*line && isspace((unsigned char)*line)) line++;
  if (!*line) return false;

  uint8_t n = 0;
  while (*line && !isspace((unsigned char)*line) && n < tokSize - 1) {
    tok[n++] = (char)toupper((unsigned char)*line++);
  }
  tok[n] = '\0';

  while (*line && isspace((unsigned char)*line)) line++;
  slot = (*line) ? (uint8_t)atoi(line) : 0;
  return true;
}

bool parseCommand(const char* line, FpCommand& cmd, uint8_t& slot) {
  cmd = FpCommand::None; slot = 0;
  char tok[16];
  if (!nextToken(line, tok, sizeof(tok), slot)) return false;

  if (!strcmp(tok, "ENROLL") || !strcmp(tok, "E")) { cmd = FpCommand::Enroll; return true; }
  if (!strcmp(tok, "PING"))                        { cmd = FpCommand::Ping;   return true; }
  if (!strcmp(tok, "ACK"))                         { cmd = FpCommand::Ack;    return true; }
  if (!strcmp(tok, "ACK_REJECT") || !strcmp(tok, "REJECT")) { cmd = FpCommand::AckReject; return true; }
  if (!strcmp(tok, "ACK_SILENT") || !strcmp(tok, "SILENT"))   { cmd = FpCommand::AckSilent; return true; }
  return false;
}

const char* eventName(FpEvent ev) {
  switch (ev) {
    case FpEvent::MatchFound:    return "MATCH";
    case FpEvent::NoMatch:       return "NOMATCH";
    case FpEvent::EnrollSuccess: return "ENROLL_OK";
    case FpEvent::EnrollFailed:  return "ENROLL_FAIL";
    case FpEvent::Pong:          return "PONG";
    default:                     return "NONE";
  }
}
