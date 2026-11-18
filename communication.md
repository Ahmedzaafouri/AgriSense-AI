# AgriSense ESP32 MQTT Communication

## Broker

- **Host:** `w771dd21.al.euc1.emqxsl.com`
- **Port:** `8883`
- **Security:** MQTT over TLS
- **Protocol:** MQTT 3.1.1
- **Keep-alive:** `60` seconds
- **Clean session:** `true`
- **Publish/subscribe QoS:** `1`

Use the hostname, not an IP address.

## ESP32 account

| Field | Value |
|---|---|
| Username | `esp` |
| Password | `esp1234` |
| Client ID | A unique ID, for example `agrisense-esp32-01` |

Use a different client ID for every ESP32.

## Topics

| Topic | Direction | Use |
|---|---|---|
| `esp32/data` | ESP32 -> Server | Publish sensor JSON |
| `esp32/cmd` | Server -> ESP32 | Optional actuator commands |

## State payload

Publish the state as one of these exact values:

```json
{"state":"normal"}
{"state":"rain"}
{"state":"flood"}
{"state":"fire"}
```

The server is case-insensitive. Use lowercase values for the ESP32 to keep
the payload simple and predictable.

## Complete telemetry example

```json
{
  "temp": 24.5,
  "hum": 55,
  "soil_temp": 21.8,
  "soil_hum": 42,
  "rain": false,
  "flood": false,
  "fire": false,
  "battery": 87,
  "light": 620,
  "pressure": 1013.2,
  "co2": 480,
  "wind_speed": 3.2,
  "uptime": 120,
  "state": "normal"
}
```

Publish valid JSON to `esp32/data` without adding the topic inside the JSON.
The ESP32 should publish every 5 seconds; use 1-2 seconds during alerts.

## Field names

| Field | Unit |
|---|---|
| `temp` | °C, air temperature |
| `hum` | %, air humidity |
| `soil_temp` | °C, soil temperature |
| `soil_hum` or `soil_pct` | %, soil moisture |
| `rain`, `flood`, `fire` | Boolean |
| `battery` | %, battery charge |
| `light` or `lux` | lux |
| `pressure` | hPa |
| `co2` | ppm |
| `wind_speed` | km/h |
| `uptime` | seconds |

The `state` field is authoritative. The legacy boolean fields are optional
fallback values if no valid state is received.

## ESP-IDF settings

```c
#define MQTT_BROKER_URI "mqtts://w771dd21.al.euc1.emqxsl.com:8883"
#define MQTT_USERNAME   "esp"
#define MQTT_PASSWORD   "esp1234"
#define MQTT_DATA_TOPIC "esp32/data"
```

Example publish call:

```c
const char *json =
    "{\"temp\":24.5,\"hum\":55,\"soil_hum\":42,"
    "\"uptime\":120,\"state\":\"normal\"}";

esp_mqtt_client_publish(client, "esp32/data", json, 0, 1, false);
```

For a full dashboard test, a Python simulator is available at
`tools/esp32_mqtt_dashboard_simulator.py`. Install Paho MQTT and run:

```bash
python -m pip install paho-mqtt
python tools/esp32_mqtt_dashboard_simulator.py
```

Subscribe to `esp32/cmd` only if actuator commands are used.

## EMQX permissions

The `esp` account must:

- Publish to `esp32/data`
- Subscribe to `esp32/cmd`

The `web` account must:

- Subscribe to `esp32/data`
- Publish to `esp32/cmd`

## Simulator troubleshooting

If the direct port test times out, verify that TCP port `8883` is allowed by
Windows Firewall, antivirus software, VPN, and the local network.

Use different broker settings only for a listener that is known to be enabled:

```bash
python tools/esp32_mqtt_dashboard_simulator.py --host localhost --port 1883 --username esp --password esp1234
python tools/esp32_mqtt_dashboard_simulator.py --host broker.example.com --port 8084 --websockets
```
