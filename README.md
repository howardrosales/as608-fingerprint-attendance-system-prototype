# AS608 Fingerprint Attendance System Prototype

**Live Interactive 3D Walkthrough:** https://howardrosales.github.io/as608-fingerprint-attendance-system-prototype/

A hardware-to-web biometric attendance prototype bridging an Arduino Nano and AS608 optical fingerprint sensor with a Python serial interceptor, SQLite database, and Streamlit web interface.

![Breadboard Wiring Diagram](diagram.png)

## System Architecture

- **Firmware (`src/`, `include/`):** C++ on Arduino Nano (PlatformIO) implementing a non-blocking `millis()` state machine for fingerprint enrollment/verification (`sensor_as608.cpp`), custom USB UART serial framing (`protocol.cpp`, `line_reader.h`), and LED/buzzer audio feedback (`feedback.cpp`, `buzzer_sound.cpp`).
- **Serial Interceptor (`python/main.py`):** Background Python service listening to USB UART packets from the Arduino Nano, enforcing scan cooldowns, and logging attendance events to SQLite (`python/db.py`).
- **Web Interface (`python/app.py`, `python/app2.py`):** Streamlit dashboard for student enrollment, live scan status monitoring, and attendance log inspection.
- **Interactive 3D Walkthrough (`docs/`):** Standalone WebGL simulation built as a visual exhibit fallback to demonstrate the enrollment and verification workflow without physical hardware.

## Hardware Configuration

- **Microcontroller:** Arduino Nano
- **Biometric Sensor:** AS608 Optical Fingerprint Sensor (`5V` supply rail, UART serial)
- **Feedback:** Status LEDs + Passive Buzzer

## Repository Structure

```text
├── include/            # C++ firmware headers (sensor, protocol, feedback, buzzer)
├── lib/                # Local firmware libraries
├── src/                # C++ firmware implementation (main.cpp, sensor_as608.cpp, etc.)
├── test/               # PlatformIO unit test directory
├── python/             # Host serial interceptor (main.py), DB layer (db.py), & Streamlit UI (app.py)
├── docs/               # Standalone 3D interactive WebGL walkthrough (index.html)
├── commands.txt        # Serial protocol command reference
├── diagram.png         # Breadboard wiring diagram (Arduino Nano, AS608, LEDs, buzzer)
├── SYSTEM_SPEC.pdf     # Full technical system specification
└── platformio.ini      # PlatformIO build & board configuration
```

## Quick Start

### 1. Firmware (PlatformIO)
```bash
pio run --target upload
```

### 2. Host Interceptor & Streamlit UI (`uv`)
```bash
cd python
uv sync
uv run python main.py
uv run streamlit run app.py
```

## Documentation
See [`SYSTEM_SPEC.pdf`](SYSTEM_SPEC.pdf) for full wiring notes, baud rates, serial command formats, and state machine behavior.

