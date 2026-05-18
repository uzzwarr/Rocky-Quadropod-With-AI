# 🤖 Rocky — Quadropod Demining Robot

An affordable, open-source four-legged robot for mine-field reconnaissance and STEM education.
Built around the ESP32-S3 microcontroller and 8 MG90S servos, controlled by voice through OpenAI Whisper + GPT + TTS.

> **Mission:** Help with the humanitarian challenge of demining post-conflict territories
> by providing a low-cost (≈ $60–70 in parts), 3D-printed alternative to industrial demining robots
> (which typically cost $500K – $2M per unit).

---

## ✨ Features

- 🦿 **Quadruped locomotion** — smooth 4-phase diagonal trot gait with adaptive smoothstep interpolation
- 🏃 **Multiple gaits** — walk, run (bound), turn in place, stand, rest
- 📡 **WiFi REST API** — full remote control over local network
- 🎙️ **Voice control** — speak commands in any language supported by Whisper (Ukrainian, English, etc.)
- 🧠 **AI-powered** — OpenAI GPT-4o-mini understands natural commands like "go forward a bit" or "turn around and come back"
- 🔊 **Voice replies** — robot responds with natural speech via OpenAI TTS
- 🛠️ **Easy calibration** — interactive Serial-based servo trim tool
- 🟢 **Status LED** — built-in WS2812B indicates boot / ready / walking / error

---

## 📐 Hardware

| Component | Quantity | Approx. cost |
|---|---:|---:|
| ESP32-S3 dev board (Xiaozhi-style with PSRAM) | 1 | $20 |
| MG90S servo motor | 8 | $20 |
| LiPo battery / power bank | 1 | $10 |
| BEC / buck converter (5V/3A) | 1 | $3 |
| PLA filament (3D-printed frame) | ~200g | $5 |
| Wires, screws, JST connectors | — | $5 |
| **Total** | | **~$63** |

### Servo Pinout (ESP32-S3)

| Index | GPIO | Joint |
|:-:|:-:|:--|
| 0 | 15 | R1 — Right Front Hip |
| 1 | 16 | R2 — Right Back Hip |
| 2 | 8 | L1 — Left Front Hip |
| 3 | 6 | L2 — Left Back Hip |
| 4 | 17 | R4 — Right Front Knee |
| 5 | 4 | R3 — Right Back Knee |
| 6 | 5 | L3 — Left Front Knee |
| 7 | 7 | L4 — Left Back Knee |

Status LED: **GPIO 48** (onboard WS2812B)

---

## 🗂️ Repository structure

```
rocky/
├── firmware/
│   ├── rocky-firmware/         # Main firmware: servo + WiFi REST API
│   ├── walk-test/              # Standalone walking demo (no WiFi)
│   └── servo-calibration/      # Interactive servo trim calibration
├── companion-app/
│   └── rocky_companion.py      # Python voice-control app (OpenAI)
├── docs/
│   └── SETUP.md                # Detailed setup instructions
├── LICENSE
└── README.md
```

---

## 🚀 Quick start

### 1. Build the robot

The frame is 3D-printed from PLA. Models are based on the
[Sesame Robot](https://github.com/dorianborian/sesame-robot) project,
adapted for the ESP32-S3 board.

### 2. Flash firmware

Install [Arduino IDE](https://www.arduino.cc/en/software) with the ESP32 board package (≥ 3.0.0).

Required libraries (Library Manager):
- `ESP32Servo` by Kevin Harrington
- `ArduinoJson` by Benoit Blanchon (≥ 7.0)
- `Adafruit NeoPixel`

Recommended Arduino IDE settings for Xiaozhi-style ESP32-S3 boards:
- Board: `ESP32S3 Dev Module`
- USB CDC On Boot: `Enabled`
- Flash Size: `16MB`
- PSRAM: `OPI PSRAM`
- Partition Scheme: `16M Flash (3MB APP/9.9MB FATFS)`

Open `firmware/rocky-firmware/rocky-firmware.ino`, set your WiFi credentials:

```cpp
const char* WIFI_SSID     = "YOUR_WIFI_SSID";
const char* WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";
```

Flash through the right USB-C port (TTL). After flashing, plug into the left USB-C
port to see Serial output via USB CDC. The robot will print its IP address on boot.

### 3. Calibrate servos (one-time)

Flash `firmware/servo-calibration/servo-calibration.ino`, then use Serial Monitor
(115200 baud) to fine-tune each servo's neutral position.
Press `s` to print a ready-to-copy `servoTrim[]` array.

### 4. Test movement

Use `curl` or any HTTP client:

```bash
# Status check
curl http://<robot-ip>/

# Walk forward 4 cycles
curl -X POST http://<robot-ip>/walk -d '{"cycles":4}'

# Turn right 3 cycles
curl -X POST http://<robot-ip>/right -d '{"cycles":3}'

# Emergency stop
curl -X POST http://<robot-ip>/stop
```

### 5. Voice control (optional)

Set up the Python companion:

```bash
cd companion-app
pip install openai sounddevice numpy requests

export OPENAI_API_KEY="sk-..."
export ROCKY_IP="<robot-ip>"
python rocky_companion.py
```

Get an OpenAI API key at [platform.openai.com/api-keys](https://platform.openai.com/api-keys).
Costs are minimal — roughly $0.001 per voice command with the default models.

---

## 🌐 REST API reference

All endpoints accept POST with optional JSON body `{"cycles": N}`.

| Endpoint | Description | Default cycles |
|---|---|:-:|
| `GET /` | Robot status (JSON) | — |
| `POST /walk` | Walk forward | 4 |
| `POST /back` | Walk backward | 4 |
| `POST /left` | Turn left in place | 3 |
| `POST /right` | Turn right in place | 3 |
| `POST /run` | Run (bound gait) | 6 |
| `POST /stand` | Standing pose | — |
| `POST /rest` | Sitting / rest pose | — |
| `POST /stop` | Emergency stop (sets stop flag) | — |
| `POST /tune` | Adjust gait params `{stride, lift, stand}` | — |
| `POST /cmd` | Universal command `{action, cycles}` (for AI integration) | — |

The `/cmd` endpoint accepts any of the above action names (e.g. `walk_forward`, `turn_left`, `rest`)
and is the recommended interface for AI tool/function calling integrations.


## 📄 License

MIT — see [LICENSE](LICENSE).

You are free to use, modify, and distribute this project, including for commercial purposes.
We hope this work helps build more affordable solutions for global humanitarian challenges.

---

## ⚠️ Disclaimer

This is an educational prototype. It is **not** a certified demining device.
The current version demonstrates locomotion only; actual mine detection requires
specialized sensors and certified procedures by trained professionals.
Never use this robot in a real mine field.
