# AgriSense-AI — Edge-AI Smart Greenhouse & Cold-Chain Controller

[![Target](https://img.shields.io/badge/Hardware-ESP32--S3--DevKitC--1--N16R8-blue.svg)](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/hw-reference/esp32s3/user-guide-devkitc-1.html)
[![Framework](https://img.shields.io/badge/Framework-ESP--IDF%20v5.3%2B-green.svg)](https://github.com/espressif/esp-idf)
[![Edge AI](https://img.shields.io/badge/AI%20Model-YOLO11n%20INT8%20(ESP--DL)-orange.svg)](https://github.com/espressif/esp-dl)
[![Voice](https://img.shields.io/badge/Smart%20Home-Amazon%20Alexa%20(MQTT)-00CAFF.svg)](https://developer.amazon.com/en-US/alexa)

**AgriSense-AI** is an autonomous, low-power IoT Smart Device built with **ESP-IDF** onthe **ESP32-S3-DevKitC-1-N16R8** (16 MB Quad SPI Flash + 8 MB Octal PSRAM).
Designed for precision greenhouse and cold-storage automation, it combines real-time analog/serial sensor acquisition, persistent Flash logging,
remote MQTT/HTTP telemetry and reconfiguration, Amazon Alexa voice control, dynamic power management, and on-device **YOLO11n** computer-vision command execution.

---

## 1. System Architecture

```text
+-----------------------------------------------------------------------------+
|                        ESP32-S3-DevKitC-1-N16R8                             |
|       Dual-Core Xtensa LX7 @ 240 MHz | 16 MB Flash | 8 MB Octal PSRAM       |
|                                                                             |
|  [Sensors]                                              [Actuators]         |
|   ├── 10k Potentiometer (GPIO 4 / ADC1_CH3) ──┐          ├── WS2812 RGB LED |
|   └── PC Serial JSON Stream (UART0 / USB) ────┤          │   (GPIO 38/48)   |
|                                               v          └── Pump/Fan Relay |
|                                      [Sensor & Control]      (GPIO 2)       |
|                                               |                             |
|              +--------------------------------+----------------+            |
|              v                                v                v            |
|      [Flash Storage]                  [Comms & Alexa]   [Edge-AI Engine]    |
|       ├── NVS (Wi-Fi, MQTT,            ├── Wi-Fi STA     ├── SPIFFS JPEG    |
|       │   Thresholds, Sleep)           ├── MQTT Client   ├── PSRAM RGB888   |
|       └── SPIFFS (/storage)            ├── HTTP REST     └── ESP-DL YOLO11n |
|           ├── history.csv              └── Alexa Bridge      (INT8 SIMD)    |
|           └── images/*.jpg                                                  |
|                                                                             |
|  [Power Management]: DFS (240MHz <-> 80MHz) + Auto Light-Sleep + Deep-Sleep |
+-----------------------------------------------------------------------------+
```

## MQTT telemetry and serial simulation

The ESP32 connects to `broker.emqx.io:1883` using MQTT 3.1.1 and a 60-second
keepalive. Set Wi-Fi credentials under **AgriSense Wi-Fi** in `menuconfig`;
runtime values in `g_cfg` take precedence. Credentials are kept in the local
ignored `sdkconfig`, not in tracked source.

Telemetry is published to `elbahi-sd7x9/device/status` as JSON with the
temperature, humidity, soil, battery, light, pressure, CO2, wind, uptime, alert,
and state fields. The ESP32 subscribes to `elbahi-sd7x9/device/cmd` for
`LED_ON`, `LED_OFF`, `PUMP_ON`, and `PUMP_OFF`.

Run the serial simulator with:

```sh
python -m pip install pyserial
python tools/pc_sensor_emulator.py --port /dev/ttyACM0
```

By default, it sends a reading every second with a random temperature between
18 and 35 °C; other sensor metrics keep their default values and uptime updates
automatically. Use `--interval`, `--min-temp`, and `--max-temp` to adjust the
generated readings. Press Ctrl+C to stop it.

To enter readings manually instead, run with `--manual`:

```sh
python tools/pc_sensor_emulator.py --port /dev/ttyACM0 --manual
```

Then enter a full or partial metrics JSON object, for example:

```json
{"temp":24.5,"hum":55,"soil_temp":21.8,"soil_hum":42,"battery":87,"light":620,"pressure":1013.2,"co2":480,"wind_speed":3.2,"uptime":120,"rain":false,"flood":false,"fire":false,"state":"normal"}
```

Manual mode accepts full or partial JSON objects, fills omitted fields with
their previous values, and calculates uptime. The `<temp> <hum>` input format
is also supported in manual mode.

Web dashboard: see [RUN_DASHBOARD_FROM_GITHUB.md](RUN_DASHBOARD_FROM_GITHUB.md) · MQTT protocol: [communication.md](communication.md)

## Edge-AI model (farm-state classifier)

The firmware embeds the trained `fire / flood / normal / rain` classifier
([smart_farm_yolo_esp32s3/farm_cls.espdl](smart_farm_yolo_esp32s3/README.md),
YOLOv8n-cls, int8 ESP-DL, 96x96 input) and runs it on-device in
[main/ai_farm_cls.cpp](main/ai_farm_cls.cpp). Retrain with
`smart_farm_yolo_esp32s3/train_and_convert.py` and rebuild: the new model is
picked up automatically.

Request a classification with either:

| Channel | Message |
|---|---|
| MQTT `elbahi-sd7x9/device/cmd` | `AI:fire.jpg` |
| Serial (emulator line) | `{"ai":"fire.jpg"}` |

The image is read from `/storage/images/<name>` on SPIFFS, otherwise from the
demo images built into the firmware (`fire.jpg`, `flood.jpg`, `normal.jpg`,
`rain.jpg`). The result goes to `elbahi-sd7x9/ai/result`:

```json
{"image":"fire.jpg","source":"embedded","class":"fire","score":0.998,"ms":45,"executed_order":"START_IRRIGATION"}
```

| Class | Order | Pump | RGB LED |
|---|---|---|---|
| fire | `START_IRRIGATION` | on | red |
| flood | `EMERGENCY_STOP` | off | magenta |
| rain | `STOP_IRRIGATION` | off | cyan |
| normal | `NONE` | sensor rules | sensor rules |

Pump priority: MQTT `PUMP_ON`/`PUMP_OFF` > AI order > soil/temperature
thresholds. Telemetry also carries `ai_class`, `ai_score` and `ai_cmd`, and
the device `state` / alert flags follow the latest AI result (until the next
serial reading changes them).

Because the model is embedded, the app partition is 6 MB (`partitions.csv`);
the rest of the 16 MB flash is the SPIFFS `storage` partition.

To train a custom YOLO11n detector on your own photos, see
[TRAIN_CUSTOM_YOLO11N.md](smart_farm_yolo_esp32s3/TRAIN_CUSTOM_YOLO11N.md).

### Build and flash

```sh
idf.py set-target esp32s3     # first time only
idf.py build
idf.py -p COM6 flash monitor  # use the UART (CH343/CP210x) USB port
```

## Test console (web interface)

One page to drive and watch the whole system: serial log, the PC sensor
emulator, live MQTT telemetry, on-device AI (demo images or your own photo,
compared with the PC model), SPIFFS/NVS storage and the test suite.

```sh
pip install paho-mqtt pyserial onnxruntime numpy pillow
python tools/test_console/server.py --port COM6    # then open http://localhost:8080
```

| Panel | What you can do |
|---|---|
| Device | pick/connect the serial port, reset the board, pump/LED commands, `AUTO` |
| Live telemetry | every field of `device/status`, state badge, pump, AI result, temp/humidity chart |
| Sensor emulator | `pc_sensor_emulator` from the page: edit any metric, Normal/Rain/Flood/Fire presets, random temperature stream |
| AI vision | classify the 4 demo images (MQTT or serial) or upload a photo to `/storage/images` and classify it on the ESP32, side by side with the PC ONNX model |
| Storage | SPIFFS usage, last N rows of `history.csv`, list/delete images, read/save the NVS config (survives a reset) |
| MQTT / Serial | raw logs of `elbahi-sd7x9/#` and the serial port, send any command or line |
| Test suite | run any `test_all.py` stage; `hil` borrows the serial port and gives it back |

The server only listens on `127.0.0.1`.

### Device commands (`elbahi-sd7x9/device/cmd`)

| Command | Reply |
|---|---|
| `LED_ON`, `LED_OFF`, `PUMP_ON`, `PUMP_OFF` | override the automatic rules |
| `AUTO` | give pump and LED back to the automatic rules |
| `AI:<name>.jpg` | result on `elbahi-sd7x9/ai/result` |
| `TELEMETRY` | publish `device/status` now |
| `STORAGE_INFO` | `{"cmd":"storage_info","total":…,"used":…,"history_rows":…,"images":…}` on `device/reply` |
| `HISTORY:<n>` | last n (≤ 50) `history.csv` rows, one per message on `elbahi-sd7x9/history/data` |
| `IMAGES`, `DELETE_IMG:<name>.jpg` | image list / delete result on `device/reply` |
| `CFG?`, `CFG:{"soil_min":35,"temp_max":32,"period":5}` | config read / validated, saved to NVS, echoed on `device/reply` |

Upload a JPEG (≤ 80 KB, name ≤ 20 chars) by publishing its bytes to
`elbahi-sd7x9/device/upload/<name>.jpg`; the ESP32 stores it in
`/storage/images/` and answers `{"cmd":"upload","ok":true,…}` on `device/reply`.

## Testing everything

`tools/test_all.py` runs every check in one go and prints PASS / FAIL / SKIP
per stage (exit code 1 if anything fails):

```sh
pip install paho-mqtt pyserial onnxruntime numpy pillow
(cd webdashboard && npm install)
python tools/test_all.py                # all stages that can run on this PC
python tools/test_all.py --offline      # no MQTT broker needed
python tools/test_all.py --port COM5    # + hardware-in-the-loop on a flashed ESP32-S3
python tools/test_all.py --only web,e2e # selected stages
```

| Stage | What it checks |
|---|---|
| `contract` | JSON keys, MQTT topics, AI class order and AI wiring match across firmware, emulator, web and Android |
| `emulator` / `simulator` | the two Python simulators produce valid payloads for every state |
| `web` | `webdashboard/server.js` `normalize()` on every simulated payload |
| `partitions` | `partitions.csv` + `sdkconfig.defaults` are consistent and the built firmware fits |
| `model` | `farm_cls.onnx` accuracy on `dataset/val` and the firmware test images |
| `android` | Gradle unit tests (skipped without Java) |
| `firmware` | `idf.py build` (uses an exported ESP-IDF, or finds the Windows installer's profile) |
| `e2e` | simulator → `broker.emqx.io` → web server → `/api/status`, on a private random topic |
| `hil` | on a flashed board: boot log (SPIFFS + model load), serial emulator → ESP32 → MQTT for all 4 states, on-device AI on the 4 demo images (serial and MQTT, bad input), storage (info, history, upload → AI from SPIFFS → delete, NVS config), `PUMP_ON`/`PUMP_OFF` |
