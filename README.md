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

The trained `fire / flood / normal / rain` classifier, its dataset, training
scripts and a standalone ESP-IDF test project live in
[smart_farm_yolo_esp32s3/](smart_farm_yolo_esp32s3/README.md). For training a
custom YOLO11n detector on your own photos, see
[TRAIN_CUSTOM_YOLO11N.md](smart_farm_yolo_esp32s3/TRAIN_CUSTOM_YOLO11N.md).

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
| `contract` | JSON keys and MQTT topics match across firmware, emulator, web and Android |
| `emulator` / `simulator` | the two Python simulators produce valid payloads for every state |
| `web` | `webdashboard/server.js` `normalize()` on every simulated payload |
| `partitions` | `partitions.csv` + `sdkconfig.defaults` give the app its SPIFFS `storage` |
| `model` | `farm_cls.onnx` accuracy on `dataset/val` and the firmware test images |
| `android` | Gradle unit tests (skipped without Java) |
| `firmware` | `idf.py build` (skipped unless ESP-IDF is exported) |
| `e2e` | simulator → `broker.emqx.io` → web server → `/api/status`, on a private random topic |
| `hil` | PC serial emulator → ESP32 → MQTT telemetry for all 4 states, `PUMP_ON`/`PUMP_OFF`, SPIFFS mount at boot |
