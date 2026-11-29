# AgriSense-AI

**Edge-AI smart-farm controller on the ESP32-S3** — sensor acquisition, on-device
image classification, flash logging and MQTT telemetry, with a web dashboard,
an Android app and a full hardware-in-the-loop test bench.

[![Hardware](https://img.shields.io/badge/Hardware-ESP32--S3--DevKitC--1%20N16R8-blue.svg)](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/hw-reference/esp32s3/user-guide-devkitc-1.html)
[![Framework](https://img.shields.io/badge/ESP--IDF-v5.4-green.svg)](https://github.com/espressif/esp-idf)
[![Edge AI](https://img.shields.io/badge/Edge%20AI-YOLOv8n--cls%20INT8%20(ESP--DL)-orange.svg)](https://github.com/espressif/esp-dl)
[![Protocol](https://img.shields.io/badge/Protocol-MQTT%203.1.1-purple.svg)](docs/mqtt-protocol.md)

---

## Contents

- [Overview](#overview)
- [Architecture](#architecture)
- [Repository layout](#repository-layout)
- [Hardware](#hardware)
- [Getting started](#getting-started)
- [MQTT interface](#mqtt-interface)
- [Edge AI](#edge-ai)
- [Storage](#storage)
- [Testing](#testing)
- [Documentation](#documentation)
- [Roadmap](#roadmap)

## Overview

AgriSense-AI watches a greenhouse or field and reacts on its own. It decides
whether the scene shows **fire, flood, rain or normal conditions**, runs the
pump accordingly, keeps a history in flash, and reports everything over MQTT
to the web dashboard and the Android app.

| Capability | Details |
|---|---|
| Sensor acquisition | Soil moisture on ADC1 (potentiometer), full sensor set streamed as JSON over UART (PC emulator) |
| On-device AI | 4-class farm-state classifier, int8 ESP-DL, **~45 ms per image**, from flash or uploaded photos |
| Control | Pump relay + RGB status LED, with priority *MQTT override > AI order > thresholds* |
| Storage | NVS for configuration, 10 MB SPIFFS for `history.csv` and images, power-cut tolerant |
| Connectivity | Wi-Fi STA, MQTT 3.1.1 telemetry, commands, replies and image upload |
| Power | Dynamic frequency scaling 80–240 MHz, deep sleep on critical battery |
| Clients | Node.js web dashboard (live data + command panel), Android app (Jetpack Compose) with voice commands |
| Voice | Microphone button in the Android app (fr-FR / en-US speech recognition) sent over MQTT: pump, LED, auto mode, sensors, AI, thresholds |
| Verification | `test_all.py` (10 stages incl. hardware-in-the-loop) and a web test console |

## Architecture

```text
            ┌────────────────────────── ESP32-S3 (N16R8) ──────────────────────────┐
 Potentiometer ─► ADC1 ─┐                                                            │
 PC emulator  ─► UART0 ─┼─► sensor_acq ─► g_state ─► control loop ─► pump / RGB LED  │
                        │                    ▲                                       │
                        │        ai_farm_cls (ESP-DL, own task) ◄── JPEG ◄── SPIFFS  │
                        │                    │                    or embedded demo    │
                        │   flash_storage: NVS config · SPIFFS history.csv + images   │
                        └──────────────── net_mqtt (Wi-Fi + MQTT) ────────────────────┘
                                                 │  ▲
                              status / ai / reply │  │ cmd / upload
                                                 ▼  │
                                     broker.emqx.io:1883  (elbahi-sd7x9/#)
                                       │            │              │
                              Web dashboard    Android app    Test console
                              (apps/web-…)     (apps/android) (tools/test-…)
```

The ML pipeline (`ml/`) trains the classifier on a PC, exports ONNX, and
quantizes to the `.espdl` file that the firmware embeds at build time.

## Repository layout

```text
AgriSense-AI/
├── firmware/                ESP-IDF application (the device)
│   ├── main/
│   │   ├── main.c           boot, power management, control loop, actuators
│   │   ├── sensor_acq.c     ADC + UART JSON sensor input
│   │   ├── net_mqtt.c       Wi-Fi, MQTT telemetry and command handling
│   │   ├── flash_storage.c  NVS config, SPIFFS history, image store
│   │   ├── ai_farm_cls.cpp  ESP-DL classifier task and AI actions
│   │   └── app_shared.h     shared state, topics and module API
│   ├── partitions.csv       6 MB app + 10 MB SPIFFS
│   └── sdkconfig.defaults
├── ml/                      dataset, models, training scripts, standalone demo
├── apps/
│   ├── web-dashboard/       Node.js + Express dashboard (SSE)
│   └── android/             Android app (Kotlin, Compose, Paho MQTT)
├── tools/
│   ├── simulators/          PC sensor emulator, dashboard state simulator
│   ├── test-console/        web test bench for the whole system
│   └── test_all.py          one-command test runner
└── docs/                    protocol and component guides
```

## Hardware

**Board:** ESP32-S3-DevKitC-1 **N16R8** (16 MB flash, 8 MB octal PSRAM).

| Signal | Pin | Notes |
|---|---|---|
| Soil moisture (potentiometer) | GPIO 4 / ADC1_CH3 | used until the serial emulator takes over |
| Pump / fan relay | GPIO 5 | active high |
| RGB status LED (WS2812) | GPIO 48 | `RGB_GPIO` in `main.c` (38 on some board revisions) |
| Sensor JSON input / console | UART0 (USB-UART port) | 115200 baud |

Use the board's **UART** USB port (CH343 / CP210x) for flashing, logs and the emulator.

## Getting started

### Prerequisites

| Tool | Used for |
|---|---|
| [ESP-IDF v5.4](https://docs.espressif.com/projects/esp-idf/en/v5.4/esp32s3/get-started/) | firmware |
| Python 3.10+ (`pip install paho-mqtt pyserial onnxruntime numpy pillow`) | simulators, tests, console |
| Node.js 18+ | web dashboard |
| Android Studio (SDK 36) | Android app (optional) |

### 1. Firmware

```sh
cd firmware
idf.py set-target esp32s3      # first time only
idf.py menuconfig              # AgriSense Wi-Fi → SSID / password
idf.py build
idf.py -p COM6 flash monitor   # your UART port (/dev/ttyUSB0 on Linux)
```

Managed components (`led_strip`, `esp-dl`) are downloaded on the first build.
Wi-Fi credentials live in the local, git-ignored `sdkconfig`.

### 2. Web dashboard

```sh
cd apps/web-dashboard
npm install
cp .env.example .env
npm start                       # http://localhost:3000
```

### 3. Android app

Open `apps/android` in Android Studio and run it. See
[apps/android/README.md](apps/android/README.md).

### 4. Without hardware

```sh
python tools/simulators/esp32_mqtt_dashboard_simulator.py   # fake ESP32: normal → rain → flood → fire
```

### 5. Drive a real board from the PC

```sh
python tools/simulators/pc_sensor_emulator.py --port COM6            # random readings every second
python tools/simulators/pc_sensor_emulator.py --port COM6 --manual   # type JSON readings
python tools/test-console/server.py --port COM6                     # full web test bench → http://localhost:8080
```

## MQTT interface

Broker `broker.emqx.io:1883` (public, no auth), MQTT 3.1.1, prefix `elbahi-sd7x9/`.
Full specification: [docs/mqtt-protocol.md](docs/mqtt-protocol.md).

| Topic | Direction | Payload |
|---|---|---|
| `device/status` | ESP32 → | telemetry JSON, every sample period (5 s) |
| `device/cmd` | → ESP32 | text command (below) |
| `device/reply` | ESP32 → | JSON reply to storage / config commands |
| `device/upload/<name>.jpg` | → ESP32 | raw JPEG ≤ 80 KB, stored in `/storage/images/` |
| `ai/result` | ESP32 → | classification result |
| `history/data` | ESP32 → | one `history.csv` row per message |

**Telemetry**

```json
{"temp":24.5,"hum":55,"soil_temp":21.8,"soil_hum":42,"battery":87,"light":620,
 "pressure":1013.2,"co2":480,"wind_speed":3.2,"uptime":120,"rain":false,"flood":false,
 "fire":false,"pump":false,"ai_class":"normal","ai_score":0.998,"ai_cmd":"NONE","state":"normal"}
```

**Commands** (`device/cmd`)

| Command | Effect |
|---|---|
| `PUMP_ON` · `PUMP_OFF` · `LED_ON` · `LED_OFF` | manual override |
| `AUTO` | return pump and LED to automatic control |
| `AI:<name>.jpg` | classify an image (SPIFFS first, then embedded demos) |
| `TELEMETRY` | publish telemetry now |
| `STORAGE_INFO` | SPIFFS usage, history rows, image count |
| `HISTORY:<n>` | last *n* (≤ 50) history rows |
| `IMAGES` · `DELETE_IMG:<name>.jpg` | list / delete stored images |
| `CFG?` · `CFG:{"soil_min":35,"temp_max":32,"period":5}` | read / validate + save config to NVS |

The sensor emulator line `{"ai":"fire.jpg"}` on UART0 also triggers a classification.

## Edge AI

The classifier ([ml/](ml/README.md)) is embedded in the firmware and runs in
its own FreeRTOS task, locking the CPU at 240 MHz during inference.

| Class | Order | Pump | LED |
|---|---|---|---|
| fire | `START_IRRIGATION` | on | red |
| flood | `EMERGENCY_STOP` | off | magenta |
| rain | `STOP_IRRIGATION` | off | cyan |
| normal | `NONE` | threshold rules | threshold rules |

Result on `ai/result`:

```json
{"image":"fire.jpg","source":"embedded","class":"fire","score":1.000,"ms":46,"executed_order":"START_IRRIGATION"}
```

Retrain with `python ml/scripts/train_and_convert.py`, then rebuild the firmware.

## Storage

| Area | Contents |
|---|---|
| NVS (`agrisense`) | Wi-Fi, MQTT URI, `soil_min`, `temp_max`, sample `period` |
| SPIFFS `/storage/history.csv` | `uptime_s,soil_pct,temp_c,hum_pct,pump_on` per sample; torn rows repaired at boot; logging stops at 70 % full |
| SPIFFS `/storage/images/` | uploaded JPEGs for the classifier |

| Partition | Offset | Size |
|---|---|---|
| nvs | 0x9000 | 24 KB |
| phy_init | 0xF000 | 4 KB |
| factory | 0x10000 | 6 MB (firmware ≈ 4.0 MB with the model) |
| storage (SPIFFS) | 0x610000 | ≈ 10 MB |

## Testing

```sh
cd apps/web-dashboard && npm install && cd ../..
python tools/test_all.py                 # every stage that can run here
python tools/test_all.py --port COM6     # + hardware-in-the-loop on a flashed board
python tools/test_all.py --only web,model --offline
```

| Stage | Checks |
|---|---|
| `contract` | JSON keys, topics, AI class order and wiring agree across firmware, simulators, web and Android |
| `emulator` · `simulator` | simulators produce valid payloads for every state |
| `web` | web dashboard normalizer on every payload |
| `partitions` | partition table is consistent and the firmware fits |
| `model` | ONNX accuracy on `ml/dataset/val` and on the firmware's demo images |
| `android` | Gradle unit tests (needs Java) |
| `firmware` | `idf.py build` (finds an exported ESP-IDF or the Windows installer) |
| `e2e` | simulator → broker → web server, on a private random topic |
| `hil` | real board: boot, serial states, AI on 4 images, uploads, storage, NVS config, pump commands |

The **test console** (`python tools/test-console/server.py --port COM6`) puts all
of this in one page: live telemetry, the sensor emulator with presets, AI on demo
or uploaded photos compared with the PC model, storage and config, raw MQTT and
serial logs, and a button for every test stage.

## Documentation

| Document | Topic |
|---|---|
| [docs/mqtt-protocol.md](docs/mqtt-protocol.md) | topics, payloads, broker settings |
| [docs/web-dashboard.md](docs/web-dashboard.md) | running and troubleshooting the dashboard |
| [docs/train-custom-yolo11n.md](docs/train-custom-yolo11n.md) | training a YOLO11n detector on real photos |
| [ml/README.md](ml/README.md) | dataset, models and training pipeline |
| [apps/android/README.md](apps/android/README.md) | Android app |

## Roadmap

- Camera capture (OV2640) instead of stored images
- Authenticated / TLS MQTT broker instead of the public test broker
- HTTP REST configuration endpoint
- Real sensors (DHT22 / BME280, soil probe) replacing the UART emulator
