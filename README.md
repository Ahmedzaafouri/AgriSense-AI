# AgriSense-AI

**Edge-AI smart-farm controller on the ESP32-S3** — sensor acquisition, on-device
image classification, flash logging and MQTT telemetry, with a web dashboard,
an Android app and a full hardware-in-the-loop test bench.

[![Hardware](https://img.shields.io/badge/Hardware-ESP32--S3--DevKitC--1%20N16R8-blue.svg)](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/hw-reference/esp32s3/user-guide-devkitc-1.html)
[![Framework](https://img.shields.io/badge/ESP--IDF-v5.4-green.svg)](https://github.com/espressif/esp-idf)
[![Edge AI](https://img.shields.io/badge/Edge%20AI-YOLOv8n--cls%20INT8%20(ESP--DL)-orange.svg)](https://github.com/espressif/esp-dl)
[![Protocol](https://img.shields.io/badge/Protocol-MQTT%203.1.1-purple.svg)](docs/mqtt-protocol.md)

---

<p align="center">
  <img src="docs/media/test-console-demo.gif" alt="Test console driving a real ESP32-S3: sensor presets, on-device AI on four images, storage and live logs" width="900">
</p>

<p align="center"><em>The test console driving a flashed ESP32-S3 on COM6:
serial sensor presets → MQTT telemetry, on-device AI on the four demo images (~44 ms each),
SPIFFS storage, history and NVS config. Full-resolution video:
<a href="docs/media/test-console-demo.mp4">docs/media/test-console-demo.mp4</a>.</em></p>

## Contents

- [Demo](#demo)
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

## Demo

### Web dashboard

The Node.js dashboard (`apps/web-dashboard`, `npm start`) showing live telemetry from a real
ESP32-S3. Each state was triggered by an `AI:<image>.jpg` command: the board classified the
image on-device and published the new state, and the whole page re-themes to match.

| Normal | Fire |
|---|---|
| [![Dashboard in normal state](docs/media/dashboard-normal.png)](docs/media/dashboard-normal.png) | [![Dashboard in fire state: 48 °C, fire alert, pump on](docs/media/dashboard-fire.png)](docs/media/dashboard-fire.png) |
| **Flood** | **Rain** |
| [![Dashboard in flood state: soil moisture 96 %, rain detected](docs/media/dashboard-flood.png)](docs/media/dashboard-flood.png) | [![Dashboard in rain state: humidity 85 %, rain detected](docs/media/dashboard-rain.png)](docs/media/dashboard-rain.png) |

<table>
  <tr>
    <td width="68%"><a href="docs/media/dashboard-commands.png"><img src="docs/media/dashboard-commands.png" alt="Command panel with ESP32 AI replies and the temperature history chart"></a></td>
    <td width="32%"><a href="docs/media/dashboard-mobile.png"><img src="docs/media/dashboard-mobile.png" alt="Dashboard on a phone-sized screen"></a></td>
  </tr>
  <tr>
    <td>Remote control: pump, LED and soil threshold, any custom command, and the ESP32's replies (AI in ~52 ms per image), with the temperature history that spiked during the fire state</td>
    <td>Responsive layout on a phone</td>
  </tr>
</table>

[![Flash storage panel: SPIFFS usage, NVS configuration and the latest history.csv rows read from the ESP32](docs/media/dashboard-storage.png)](docs/media/dashboard-storage.png)

*Flash storage panel: SPIFFS usage, the configuration saved in NVS and the latest
`history.csv` rows, each read from the ESP32 in one request (the fire period shows the pump ON).*

### Test console

Screenshots from the [test console](#testing) connected to a real board (ESP32-S3-DevKitC-1 N16R8).

| Live telemetry — fire alert | On-device AI results |
|---|---|
| [![Live telemetry showing a fire state with the pump on](docs/media/console-telemetry-fire.png)](docs/media/console-telemetry-fire.png) | [![AI results table: fire, flood, rain and normal classified on the ESP32 in 44 ms](docs/media/console-ai-results.png)](docs/media/console-ai-results.png) |
| Sensor preset *Fire* sent over serial → ESP32 publishes `state: fire`, pump ON | The four demo images classified on the ESP32 (int8, 44 ms) and on the PC model |

| Storage, history and config | MQTT and serial logs |
|---|---|
| [![SPIFFS usage, history.csv rows and NVS config read from the device](docs/media/console-storage.png)](docs/media/console-storage.png) | [![Raw MQTT traffic and ESP32 serial log side by side](docs/media/console-logs.png)](docs/media/console-logs.png) |
| `STORAGE_INFO`, `HISTORY:10` and `CFG?` answered by the device | Every `elbahi-sd7x9/#` message next to the ESP32's own log |

## Overview

AgriSense-AI watches a greenhouse or field and reacts on its own. It decides
whether the scene shows **fire, flood, rain or normal conditions**, runs the
pump accordingly, keeps a history in flash, and reports everything over MQTT
to the web dashboard and the Android app.

| Capability | Details |
|---|---|
| Sensor acquisition | Soil moisture on ADC1 (potentiometer), full sensor set streamed as JSON over UART (PC emulator) |
| On-device AI | 4-class farm-state classifier, int8 ESP-DL, **~52 ms per image**, on the embedded demo images or an uploaded photo held in RAM only |
| Control | Pump relay + RGB status LED, with priority *MQTT override > AI order > thresholds* |
| Storage | NVS for configuration, 10 MB SPIFFS for `history.csv` and images, power-cut tolerant |
| Connectivity | Wi-Fi STA, MQTT 3.1.1 telemetry, commands, replies and image upload (RAM only) |
| Power | Dynamic frequency scaling 80–240 MHz, deep sleep on critical battery |
| Clients | Node.js web dashboard (live data + command panel), Android app (Jetpack Compose) with voice commands |
| Voice | Microphone button in the Android app (fr-FR / en-US speech recognition) sent over MQTT: pump, LED, auto mode, soil threshold, reset the board |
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
                     status / ai / reply / history │  │ cmd / upload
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
    └── media/               README screenshots, demo GIF and video
```

## Hardware

<table>
  <tr>
    <td width="38%" valign="top">
      <a href="docs/media/hardware-board.jpg"><img src="docs/media/hardware-board.jpg" alt="ESP32-S3-DevKitC-1 on a perfboard with a potentiometer and wiring; the onboard RGB LED glows cyan" width="100%"></a>
      <p align="center"><sub>The prototype running AgriSense-AI. The onboard RGB LED glows <b>cyan</b>,
      the colour for the <i>rain</i> state; the potentiometer at the bottom acts as the soil-moisture sensor.</sub></p>
    </td>
    <td width="62%" valign="top">

**Board:** ESP32-S3-DevKitC-1 **N16R8** (16 MB flash, 8 MB octal PSRAM), mounted on a perfboard.

| Signal | Pin | Notes |
|---|---|---|
| Soil moisture (potentiometer) | GPIO 4 / ADC1_CH3 | used until the serial emulator takes over |
| Pump / fan relay | GPIO 5 | active high |
| RGB status LED (WS2812) | GPIO 48 | `RGB_GPIO` in `main.c` (38 on some board revisions) |
| Sensor JSON input / console | UART0 (USB-UART port) | 115200 baud |

**Status LED colours**

| Colour | Meaning |
|---|---|
| 🔴 red | fire alert, or air temperature above `temp_max` |
| 🟣 magenta | flood: emergency stop |
| 🩵 cyan | rain: irrigation stopped |
| 🔵 blue | soil moisture below `soil_min` |
| 🟢 green | all normal |
| ⚪ white / off | manual `LED_ON` / `LED_OFF` override |

Use the board's **UART** USB port (CH343 / CP210x) for flashing, logs and the emulator.

</td>
  </tr>
</table>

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
| `device/reply` | ESP32 → | JSON reply to storage / config / upload |
| `device/upload/<name>.jpg` | → ESP32 | raw JPEG ≤ 80 KB: held in PSRAM, classified at once, then freed. **Never written to flash.** |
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
| `AI:<name>.jpg` | classify an embedded demo image: `fire`, `flood`, `normal` or `rain.jpg` |
| `TELEMETRY` | publish telemetry now |
| `STORAGE_INFO` | SPIFFS usage and history rows |
| `HISTORY:<n>` | last *n* (≤ 50) history rows |
| `CFG?` · `CFG:{"soil_min":35,"temp_max":32,"period":5}` | read / validate + save config to NVS |
| `RESET` | reply `{"cmd":"reset","ok":true}`, then reboot the board |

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
{"image":"fire.jpg","source":"embedded","class":"fire","score":1.000,"ms":52,"executed_order":"START_IRRIGATION"}
```

**Preprocessing.** The decoded JPEG is shrunk to the 96×96 model input with a
box filter (`area_resize_rgb888`), not with ESP-DL's built-in resize, which is
nearest-neighbour only. Nearest-neighbour skips most pixels and loses the thin
rain streaks the model looks for: rain accuracy fell to 64 % even with the
float model, and a rain photo could come back as *normal* and switch the board
back to normal. With the box filter the board gets 80/80 dataset images right
in int8, and the `model` test stage checks the same resize on all 200 images.

Retrain with `python ml/scripts/train_and_convert.py`, then rebuild the firmware.

## Storage

| Area | Contents |
|---|---|
| NVS (`agrisense`) | Wi-Fi, MQTT URI, `soil_min`, `temp_max`, sample `period` |
| SPIFFS `/storage/history.csv` | `uptime_s,soil_pct,temp_c,hum_pct,pump_on` per sample; torn rows repaired at boot; logging stops at 70 % full |
| SPIFFS `/storage/history.corrupt.csv` | only after a recovery: a `history.csv` that could no longer be written is moved here and a new one is started |

SPIFFS holds nothing else: uploaded images live in PSRAM for one inference only. Leftover image files from older firmware are deleted at boot.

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
| `model` | ONNX accuracy on `ml/dataset/val`, on the firmware's demo images, and with the firmware's box-filter resize |
| `android` | Gradle unit tests (needs Java) |
| `firmware` | `idf.py build` (finds an exported ESP-IDF or the Windows installer) |
| `e2e` | simulator → broker → web server, on a private random topic |
| `hil` | real board: boot, serial states, AI on 4 images, RAM-only upload, storage, NVS config, pump commands, `RESET` reboot |

The **test console** (`python tools/test-console/server.py --port COM6`) puts all
of this in one page: live telemetry, the sensor emulator with presets, AI on the
demo images or your own photo (ESP32 from RAM, or the PC model, side by side), storage and config, raw MQTT and serial logs, and
a button for every test stage.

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
