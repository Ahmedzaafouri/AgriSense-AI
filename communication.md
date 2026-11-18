# AgriSense MQTT Communication Guide

This document contains everything needed to connect the ESP32 to the
AgriSense web dashboard.

## 1. MQTT Broker

| Setting | Value |
|---|---|
| Broker hostname | `w771dd21.al.euc1.emqxsl.com` |
| MQTT TLS port | `8883` |
| MQTT protocol | MQTT 3.1.1 |
| Transport | TLS |
| Certificate validation | Enabled |
| Keep-alive | `60` seconds |
| Clean session | `true` |
| QoS for telemetry | `1` |

Use the hostname, not an IP address, so TLS certificate validation works.

The ESP must use the `esp` account:

| Field | Value |
|---|---|
| Username | `esp` |
| Password | `esp1234` |
| Client ID | Unique ESP32 ID, for example `agrisense-esp32-01` |

The ESP client ID must be unique for every physical ESP32.

## 2. MQTT Topics

| Topic | Direction | Purpose |
|---|---|---|
| `esp32/data` | ESP32 -> Web server | Sensor telemetry |
| `esp32/cmd` | Web server -> ESP32 | Optional actuator commands |

The ESP32 must publish JSON to `esp32/data`.

Optional command subscription:

- `LED_ON`
- `LED_OFF`
- `PUMP_ON`
- `PUMP_OFF`

The command topic is not required for dashboard telemetry, but the ESP32 may
subscribe to it for future actuator support.

## 3. Required Telemetry Format

At minimum, publish a JSON object containing air temperature and air humidity:

```json
{
  "temp": 24.5,
  "hum": 55,
  "uptime": 120
}
```

Recommended complete payload:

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
  "pump": false,
  "relay": false,
  "led": "OFF"
}
```

Publish valid JSON only. Do not include the MQTT topic inside the payload.

## 4. Field Names and Units

| Field | Type | Unit | Description |
|---|---|---:|---|
| `temp` | number | °C | Air temperature |
| `hum` | number | % | Air humidity |
| `soil_temp` | number | °C | Soil/earth temperature |
| `soil_hum` or `soil_pct` | number | % | Soil moisture |
| `rain` | boolean | - | Rain detected |
| `flood` | boolean | - | Flood detected |
| `fire` | boolean | - | Fire/flame detected |
| `battery` | number | % | Battery charge |
| `light` or `lux` | number | lux | Light level |
| `pressure` | number | hPa | Atmospheric pressure |
| `co2` | number | ppm | Carbon dioxide level |
| `wind_speed` | number | km/h | Wind speed |
| `uptime` | number | seconds | ESP32 uptime |
| `pump` | boolean | - | Pump state |
| `relay` | boolean | - | Relay state |
| `led` | string or boolean | - | LED state |

Boolean values may be JSON booleans or strings such as `"true"`, `"false"`,
`"on"`, or `"off"`.

The dashboard also accepts these aliases:

- Temperature: `temperature`, `air_temperature`, `airTemp`
- Air humidity: `humidity`, `air_humidity`, `airHum`
- Soil temperature: `earth_temp`
- Soil humidity: `earth_hum`, `moisture`
- Flood: `flooding`, `flood_detected`, `water_flood`
- Rain: `raining`, `rain_detected`, `rain_mm`
- Fire: `flame`, `fire_detected`
- Smoke: `smoke` or `smoke_ppm`
- Battery: `battery_pct`, `batteryPercent`, `voltage`
- Wind: `wind`

## 5. Automatic Dashboard States

The ESP32 may send `state` or `status`, or the dashboard can calculate one.

Priority order:

1. `state` or `status` reported by the ESP32
2. `Fire`
3. `Flood`
4. `Raining`
5. `Extreme Heat`
6. `Dry Soil`
7. `Cold`
8. `High Humidity`
9. `Normal`

If `state` is supplied, use exact meaningful values such as `"Fire"`,
`"Flood"`, `"Raining"`, or `"Normal"`.

Automatic thresholds:

| State | Condition |
|---|---|
| Fire | `fire=true`, or `smoke > 100 ppm` |
| Flood | `flood=true`, or `water_level/flood_level >= 80` |
| Raining | `rain=true`, or `rain_mm/rainfall > 0` |
| Extreme Heat | Air temperature `>= 40 °C` |
| Dry Soil | Soil humidity `< 20 %` |
| Cold | Air temperature `< 5 °C` |
| High Humidity | Air humidity `> 90 %` |
| Normal | No alert condition is active |

## 6. ESP-IDF MQTT Configuration

Set these values in the ESP32 application:

```c
#define MQTT_BROKER_URI "mqtts://w771dd21.al.euc1.emqxsl.com:8883"
#define MQTT_USERNAME   "esp"
#define MQTT_PASSWORD   "esp1234"
#define MQTT_DATA_TOPIC "esp32/data"
#define MQTT_COMMAND_TOPIC "esp32/cmd"
```

Recommended ESP-MQTT settings:

- MQTT protocol: 3.1.1
- TLS certificate validation: enabled
- Reconnect automatically after Wi-Fi or broker loss
- Clean session: `true`
- Keep-alive: `60`
- Publish QoS: `1`
- Command subscribe QoS: `1`
- Retain telemetry: `false`
- Retain command: `false`

Enable MQTT over TLS and provide the ESP32 with an appropriate CA certificate
for EMQX if the selected ESP-IDF example uses explicit CA configuration.

## 7. ESP Publish Example

Using ESP-IDF cJSON:

```c
cJSON *root = cJSON_CreateObject();
cJSON_AddNumberToObject(root, "temp", 24.5);
cJSON_AddNumberToObject(root, "hum", 55);
cJSON_AddNumberToObject(root, "soil_temp", 21.8);
cJSON_AddNumberToObject(root, "soil_hum", 42);
cJSON_AddBoolToObject(root, "rain", false);
cJSON_AddBoolToObject(root, "flood", false);
cJSON_AddBoolToObject(root, "fire", false);
cJSON_AddNumberToObject(root, "uptime", 120);
cJSON_AddStringToObject(root, "state", "Normal");

char *json = cJSON_PrintUnformatted(root);
esp_mqtt_client_publish(client, "esp32/data", json, 0, 1, false);

free(json);
cJSON_Delete(root);
```

Suggested publishing interval:

- Normal operation: every `5` seconds
- Alarm conditions: every `1` to `2` seconds
- Do not publish faster than once per second unless specifically required

## 8. ESP-MQTT Connection Sequence

1. Connect to Wi-Fi.
2. Initialize the ESP-MQTT client with the TLS broker URI.
3. Configure username `esp` and password `esp1234`.
4. Set a unique client ID.
5. Connect to the broker.
6. Subscribe to `esp32/cmd` if actuator commands are needed.
7. Publish telemetry to `esp32/data` with QoS `1`.
8. Parse command messages only after checking MQTT connection state.

Example command handling:

```text
LED_ON  -> turn LED on
LED_OFF -> turn LED off
PUMP_ON -> turn pump on
PUMP_OFF -> turn pump off
```

## 9. MQTTX Test Setup

For independent testing:

| Setting | Value |
|---|---|
| Host | `w771dd21.al.euc1.emqxsl.com` |
| Port | `8883` |
| Protocol | MQTT over TLS |
| Username | `esp` |
| Password | `esp1234` |
| Subscribe topic | `esp32/data` |
| Publish topic | `esp32/data` |

Use MQTTX to publish this test payload:

```json
{"temp":24.5,"hum":55,"soil_temp":21.8,"soil_hum":42,"rain":false,"flood":false,"fire":false,"uptime":120,"state":"Normal"}
```

Then open the dashboard and verify:

- Air temperature appears
- Air humidity appears
- Soil values appear
- State becomes `Normal`
- Rain, Flood, and Fire badges update correctly

## 10. EMQX Authorization Rules

The ESP account must have these permissions:

| Username | Publish | Subscribe |
|---|---|---|
| `esp` | `esp32/data` | `esp32/cmd` |

The web server account must have these permissions:

| Username | Publish | Subscribe |
|---|---|---|
| `web` | `esp32/cmd` | `esp32/data` |

If the ESP cannot connect, verify both Authentication and Authorization
settings in the EMQX Cloud dashboard.
