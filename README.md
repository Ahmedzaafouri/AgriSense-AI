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
|   ├── 10k Potentiometer (GPIO 1 / ADC1_CH0) ──┐          ├── WS2812 RGB LED |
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

Web dashboard: see [RUN_DASHBOARD_FROM_GITHUB.md](RUN_DASHBOARD_FROM_GITHUB.md) · MQTT protocol: [communication.md](communication.md)
