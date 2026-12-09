#!/usr/bin/env python3
"""
Interceptor between the fingerprint firmware (Arduino Nano USB serial) and the
application/database layer.

  - Listens for contract events coming from the firmware (USB).
  - Acknowledges each event (ACK) -- only then does the firmware fire its
    LED/buzzer, so the user feedback is the last step of the chain.
  - Sends commands back to the firmware (e.g. ENROLL <slot>).

The HC-05 (Bluetooth) is only a sensor simulator: the phone sends "M <slot>",
"N", "E <slot>" or "F" to mimic the AS608 at the highest level.

Contract (one line each, '\n' terminated, over USB):
  firmware -> python : MATCH <slot> | NOMATCH | ENROLL_OK <slot> | ENROLL_FAIL | PONG
  python -> firmware : ENROLL <slot> | PING | ACK | ACK_REJECT | ACK_SILENT
  firmware logs     : lines starting with '#' (shown as [firmware] ...)

Usage:
  python main.py COM3                 # the Nano's USB port (Windows)
  python main.py /dev/ttyUSB0         # Linux
  python main.py fake                 # no hardware: built-in firmware simulator
"""
import argparse
import threading
import time

import db

try:
    import serial
except ImportError:
    serial = None


# ---------------------------------------------------------------- transport

class FirmwareLink:
    """Reads contract lines from the firmware over USB; sends commands back."""

    def __init__(self, port, baud=9600, on_event=None):
        if serial is None:
            raise SystemExit("pyserial is not installed. Run: pip install pyserial")
        self.ser = serial.Serial(port, baud, timeout=0.05)
        self._on_event = on_event or (lambda line: None)
        self._buf = ""
        self._running = True
        self._thread = threading.Thread(target=self._read_loop, daemon=True)
        self._thread.start()

    def _read_loop(self):
        while self._running:
            data = self.ser.read(256)
            if data:
                self._buf += data.decode("ascii", errors="replace")
                while "\n" in self._buf:
                    line, self._buf = self._buf.split("\n", 1)
                    line = line.strip()
                    if line:
                        self._on_event(line)
            time.sleep(0.01)

    def send(self, line):
        self.ser.write((line + "\n").encode("ascii"))

    def enroll(self, slot):
        self.send(f"ENROLL {slot}")

    def close(self):
        self._running = False
        self._thread.join(timeout=1.0)
        self.ser.close()


class FakeFirmware:
    """Stands in for the firmware so the listener can be tested with no hardware."""

    def __init__(self, on_event):
        self._on_event = on_event

    def send(self, line):
        parts = line.split()
        cmd = parts[0].upper()
        slot = int(parts[1]) if len(parts) > 1 else 1
        if cmd in ("ENROLL", "E"):
            def respond():
                time.sleep(1.2)                     # pretend to scan twice
                self._on_event(f"ENROLL_OK {slot}")
            threading.Thread(target=respond, daemon=True).start()
        elif cmd == "PING":
            self._on_event("PONG")
        # ACK is accepted silently

    def enroll(self, slot):
        self.send(f"ENROLL {slot}")

    def simulate(self, line):
        """Inject a raw event line as if the firmware sent it (fake mode only)."""
        self._on_event(line)

    def close(self):
        pass


# ---------------------------------------------------------------- event layer

def _slot(parts):
    return int(parts[1]) if len(parts) > 1 and parts[1].isdigit() else None


# What on_event() sends back after handle_event() has dealt with a line.
#   ACK        -> the firmware fires the event's own feedback
#   ACK_REJECT -> the app layer refused it -> firmware forces the fail feedback
#   ACK_SILENT -> swallowed on purpose -> firmware fires nothing at all
#   None       -> not a contract event (log/noise) -> nothing to answer
ACK = "ACK"
REJECT = "ACK_REJECT"
SILENT = "ACK_SILENT"

# Registering a finger is not clocking in: the operator's finger is often still
# on the sensor when ENROLL_OK arrives, and the very next touch must not become a
# timestamp. The firmware already holds the scanner until that finger lifts; this
# window covers the case where they lift and tap again straight away. It is
# attendance policy, so it lives here next to the DB cooldown, not in the sensor.
# A suppressed tap is ACKed silently: no row, and no second green flash.
ENROLL_QUIET_S = 4.0
_last_enroll = {"slot": None, "at": 0.0}


def watch_enrollment(link):
    """app.py asks for an enrollment by writing enrollment_state; forward it to the firmware.

    The DB is the handshake between the two processes: app.py writes the name,
    this watcher assigns the slot and sends ENROLL <slot>. When the firmware
    reports ENROLL_OK, store_event() registers the user and clears the state.
    """
    last = None
    while True:
        try:
            name = db.get_enrollment_state()
            if name is None:
                last = None
            elif name != last:
                last = name
                slot = db.generate_next_slot_id()
                print(f"[enroll] '{name}' -> slot {slot}")
                link.enroll(slot)
        except Exception as exc:
            print(f"[enroll] watcher error: {exc}")
        time.sleep(0.3)


def store_event(event, slot):
    """Application/database layer: record the event. Returns (message, accepted)."""
    stamp = time.strftime("%H:%M:%S")
    accepted = True
    try:
        if event == "MATCH":
            result = db.log_attendance(slot)          # SUCCESS_IN/OUT, UNKNOWN_USER, COOLDOWN_ACTIVE
            accepted = result in ("SUCCESS_IN", "SUCCESS_OUT")
        elif event == "ENROLL_OK":
            name = db.get_enrollment_state()          # who app.py said we are enrolling
            if name and slot is not None:
                db.register_user(slot, name)
                db.clear_enrollment_state()
                result = f"registered '{name}'"
            else:
                result = "no enrollment name set"
                accepted = False
        elif event == "ENROLL_FAIL":
            db.clear_enrollment_state()
            result = "enrollment cancelled"
        else:
            result = "not stored"
    except Exception as exc:                          # never let the DB kill the link
        result = f"DB ERROR: {exc}"
        accepted = False

    print(f"[{stamp}] [db] {event}" + (f" slot={slot}" if slot is not None else "") + f" -> {result}")
    return result, accepted


def handle_event(line):
    """Handle one line.

    Returns ACK / REJECT / SILENT for a contract event, or None for logs and
    unknown lines (nothing to answer).
    """
    parts = line.split()
    kind = parts[0].upper() if parts else ""

    if kind == "MATCH":
        slot = _slot(parts)
        if (slot is not None and slot == _last_enroll["slot"]
                and time.time() - _last_enroll["at"] < ENROLL_QUIET_S):
            print(f"[enroll] ignoring first tap of slot {slot} "
                  f"(within {ENROLL_QUIET_S:.0f}s of enrollment)")
            return SILENT                                    # no row, no feedback
        _, accepted = store_event("MATCH", slot)
        return ACK if accepted else REJECT
    if kind == "NOMATCH":
        store_event("NOMATCH", None);                          return ACK
    if kind == "ENROLL_OK":
        slot = _slot(parts)
        _, accepted = store_event("ENROLL_OK", slot)
        if accepted:
            _last_enroll["slot"] = slot
            _last_enroll["at"] = time.time()
        return ACK if accepted else REJECT
    if kind == "ENROLL_FAIL":
        store_event("ENROLL_FAIL", None);                      return ACK
    if kind == "PONG":
        print("[firmware] PONG (link ok)");                    return None

    # anything else is firmware log/noise -> show it immediately
    print(f"[firmware] {line.lstrip('#').strip()}")
    return None


# ---------------------------------------------------------------- cli

def main():
    ap = argparse.ArgumentParser(description="Firmware <-> app interceptor (listening + talkback).")
    ap.add_argument("port", nargs="?", default="fake",
                    help="USB serial port (e.g. COM3, /dev/ttyUSB0); 'fake' = built-in simulator")
    ap.add_argument("--baud", type=int, default=9600)
    args = ap.parse_args()

    db.init_db()                                      # create tables if needed

    link = None

    def on_event(line):
        # feedback is the last step: the app layer's verdict picks the ACK flavour
        verdict = handle_event(line)
        if verdict is None or link is None:
            return
        link.send(verdict)
        print("-> " + verdict)

    if args.port.lower() == "fake":
        link = FakeFirmware(on_event)
        print("FAKE firmware mode -- no hardware needed")
    else:
        link = FirmwareLink(args.port, args.baud, on_event=on_event)
        print(f"connected to {args.port} @ {args.baud}")

    threading.Thread(target=watch_enrollment, args=(link,), daemon=True).start()

    print("commands: enroll <name> | ping | sim <event> (fake only) | quit")

    try:
        while True:
            parts = input("> ").strip().split()
            if not parts:
                continue
            cmd = parts[0].lower()
            if cmd in ("quit", "exit", "q"):
                break
            if cmd == "enroll":
                name = " ".join(parts[1:]) or "Test User"
                db.enroll(name)                       # watcher assigns the slot + sends ENROLL
                print(f"enrollment requested for '{name}'")
            elif cmd == "ping":
                link.send("PING")
                print("-> PING")
            elif cmd == "sim" and hasattr(link, "simulate"):
                link.simulate(" ".join(parts[1:]))
            else:
                print("unknown command")
    except (KeyboardInterrupt, EOFError):
        pass
    finally:
        link.close()


if __name__ == "__main__":
    main()
