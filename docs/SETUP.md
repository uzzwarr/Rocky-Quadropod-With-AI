# Setup Guide

Detailed instructions for getting Rocky up and running, from hardware assembly to voice control.

## Table of Contents

1. [Required hardware](#1-required-hardware)
2. [Arduino IDE setup](#2-arduino-ide-setup)
3. [Flashing the firmware](#3-flashing-the-firmware)
4. [WiFi and IP discovery](#4-wifi-and-ip-discovery)
5. [Servo calibration](#5-servo-calibration)
6. [Python companion app](#6-python-companion-app)
7. [Mobile hotspot scenario](#7-mobile-hotspot-scenario)
8. [Troubleshooting](#8-troubleshooting)

---

## 1. Required hardware

- ESP32-S3 dev board with PSRAM (Xiaozhi-style; any board with at least 8 MB PSRAM works)
- 8 × MG90S servo motors
- USB-C cable (for flashing — connect to the TTL port; for runtime — to the USB CDC port)
- 5V/3A BEC or buck converter for servo power
- LiPo battery or power bank for portable operation
- Computer with microphone and speakers (for Python companion)

> **Why two USB-C ports on the Xiaozhi-style board?**
> - **Right port (TTL)**: programs the chip via UART. Used for flashing.
> - **Left port (USB CDC)**: native USB. Used for power *and* Serial output once
>   `USB CDC On Boot` is enabled.

---

## 2. Arduino IDE setup

Install Arduino IDE 2.x and add the ESP32 board package:

1. **File → Preferences** → Additional boards URL:
   ```
   https://espressif.github.io/arduino-esp32/package_esp32_index.json
   ```
2. **Tools → Board Manager** → install `esp32` (version ≥ 3.0.0)
3. **Tools → Library Manager** → install:
   - `ESP32Servo` by Kevin Harrington
   - `ArduinoJson` by Benoit Blanchon (≥ 7.0)
   - `Adafruit NeoPixel`

Set these board options:

| Setting | Value |
|---|---|
| Board | `ESP32S3 Dev Module` |
| USB CDC On Boot | `Enabled` |
| Flash Mode | `QIO 80MHz` |
| Flash Size | `16MB (128Mb)` |
| Partition Scheme | `16M Flash (3MB APP/9.9MB FATFS)` |
| PSRAM | `OPI PSRAM` |
| Upload Mode | `UART0 / Hardware CDC` |
| Upload Speed | `115200` |
| USB Mode | `Hardware CDC and JTAG` |

---

## 3. Flashing the firmware

1. Open `firmware/rocky-firmware/rocky-firmware.ino` in Arduino IDE.
2. Set your WiFi credentials at the top:
   ```cpp
   const char* WIFI_SSID     = "YOUR_WIFI";
   const char* WIFI_PASSWORD = "YOUR_PASSWORD";
   ```
3. Plug USB-C into the **right** (TTL) port.
4. **Tools → Port** → select `cu.usbserial-*` (macOS) or `COM*` (Windows).
5. Click **Upload**.
6. Wait for `Hash of data verified` — flashing complete.

> If you see `undefined reference to setup() / loop()`, the `.ino` file is not
> inside a folder of the same name. Move the file into a matching folder
> (e.g. `rocky-firmware/rocky-firmware.ino`).

---

## 4. WiFi and IP discovery

After flashing:

1. Unplug USB from the right port.
2. Plug into the **left** USB-C port (USB CDC).
3. In Arduino IDE: **Tools → Port** → select `cu.usbmodem*` (a different port now appears).
4. Open Serial Monitor at 115200 baud.
5. Press RST on the board.

You should see:

```
===========================================
 ROCKY — Quadropod Demining Robot
 Firmware v1.0
===========================================
  Servo 0 -> GPIO 15
  Servo 1 -> GPIO 16
  ...
[OK] All servos centered (90 degrees)

Robot is calibrating... Place on the floor (3 seconds)
[..] Connecting to WiFi: YOUR_WIFI
.......
[OK] IP: 192.168.1.42       <-- Note this IP
```

**Status LED meanings:**

| Color | Meaning |
|:-:|---|
| 🟡 Yellow | Booting |
| 🔴 Red | No WiFi |
| 🟢 Green | Ready |
| 🔵 Blue | Walking |
| 🟠 Orange | Pose change in progress |

---

## 5. Servo calibration

Even with identical servos, mechanical assembly tolerances mean some legs
may be slightly off. Use the calibration sketch:

1. Flash `firmware/servo-calibration/servo-calibration.ino`.
2. Open Serial Monitor (115200).
3. Servos move to 90°. Mount horns so legs stand level.
4. For any joint still off, fine-tune via Serial:
   - `0`–`7` → select a servo
   - `]` / `[` → ±1°
   - `}` / `{` → ±5°
   - `p` → print current trims
   - `s` → print ready-to-copy code line
5. Copy the printed `servoTrim[8] = {...}` line into your firmware.

---

## 6. Python companion app

This adds natural-language voice control via OpenAI.

### Install

```bash
cd companion-app
pip install -r requirements.txt
```

### Get an OpenAI API key

1. Sign up at [platform.openai.com](https://platform.openai.com).
2. Add credit balance ($5 minimum) at **Billing**.
3. Create an API key at [api-keys](https://platform.openai.com/api-keys).

### Run

```bash
export OPENAI_API_KEY="sk-..."
export ROCKY_IP="192.168.1.42"   # your robot's IP

python rocky_companion.py
```

You will be prompted to pick a mode:
- **[1] Push-to-talk** — press Enter to start speaking; silence (~1s) ends recording
- **[2] Wake word** — continuously listens for trigger word (requires Vosk)

Example commands (Ukrainian by default):
- "Iди вперед" → walks forward
- "Поверни ліворуч" → turns left
- "Стоп" → emergency stop
- "Привіт!" → friendly reply

### Optional: wake word

For continuous listening, install Vosk and a language model:

```bash
pip install vosk

# Download a Ukrainian model (~50 MB)
curl -L -O https://alphacephei.com/vosk/models/vosk-model-small-uk-v3-small.zip
unzip vosk-model-small-uk-v3-small.zip
export VOSK_MODEL="./vosk-model-small-uk-v3-small"
```

Other languages are available at [alphacephei.com/vosk/models](https://alphacephei.com/vosk/models).

---

## 7. Mobile hotspot scenario

For demos away from a stable WiFi:

### iPhone hotspot
- Settings → Personal Hotspot → enable
- Keep Settings open (iPhone may disable hotspot in background)

### Android hotspot
- Settings → Network → Hotspot
- **Set AP band to 2.4 GHz** (ESP32 doesn't support 5 GHz)
- Set a memorable SSID and password

### Reflash the firmware
Update WiFi credentials in `rocky-firmware.ino` to match your hotspot
and reflash before the demo.

### Static IP tip
To avoid hunting for the robot's IP on demo day, add this to `setup()`
before `WiFi.begin()`:

```cpp
IPAddress staticIP(172, 20, 10, 5);    // iPhone hotspot default range
IPAddress gateway(172, 20, 10, 1);
IPAddress subnet(255, 255, 255, 240);
WiFi.config(staticIP, gateway, subnet);
```

---

## 8. Troubleshooting

### ESP32 won't connect to WiFi
- Must be a 2.4 GHz network (5 GHz is unsupported).
- Double-check SSID/password capitalization.
- Press RST after flashing (sometimes needed once).
- Watch Serial output for the exact error.

### Serial Monitor shows only `ESP-ROM:esp32s3-...` then nothing
- `USB CDC On Boot` is enabled, but cable is on the wrong port.
- Move USB to the **left** (USB CDC) port and pick the matching `cu.usbmodem*` port.

### Python can't reach the robot
- `ping <robot-ip>` must succeed first.
- Both devices must be on the same subnet (`ifconfig` to compare).
- Disable firewall on the computer during testing.

### Servos twitch / robot collapses
- Servo brownout: the power bank may not supply enough current under load.
- Try a beefier power bank (≥ 3A) or a dedicated LiPo.
- Reduce `walkStride` via `/tune`: `curl -X POST http://IP/tune -d '{"stride":20}'`.

### `BrownOut detector was triggered`
- Power supply is sagging under servo load. Same fix as above.

### Whisper not transcribing speech well
- Speak clearly, minimize background noise.
- For non-Ukrainian users, pass `--language en` (or other ISO 639-1 code).

### TTS audio doesn't play on macOS
- Verify `afplay /System/Library/Sounds/Glass.aiff` works.
- Check system volume / output device.
- The companion app saves a temp MP3 — you can inspect its size in the debug log.
