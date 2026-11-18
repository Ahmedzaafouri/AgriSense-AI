# AgriSense ESP32 MQTT Communication

## Public broker

The public broker requires no account:

- ESP32 host: `broker.emqx.io`
- ESP32 port: `1883`
- ESP32 transport: MQTT TCP without TLS
- WebSocket URL: `wss://broker.emqx.io:8084/mqtt`
- Protocol: MQTT 3.1.1
- QoS: `1`
- Keep-alive: `60` seconds

Broker usernames and passwords are ignored. Do not publish sensitive data.
The public topic prefix protects against accidental topic collisions.

## Topics

| Topic | Direction |
|---|---|
| `elbahi-sd7x9/device/status` | ESP32 -> Dashboard |
| `elbahi-sd7x9/device/cmd` | Dashboard -> ESP32 |

The random prefix may be changed in both ESP32 and server configuration.

## ESP32 code settings

```cpp
const char* MQTT_HOST = "broker.emqx.io";
const int MQTT_PORT = 1883;
const char* MQTT_USER = "esp";
const char* MQTT_PASS = "esp1234";

WiFiClient net;
PubSubClient mqtt(net);

const char* MQTT_STATUS_TOPIC = "elbahi-sd7x9/device/status";
const char* MQTT_CMD_TOPIC = "elbahi-sd7x9/device/cmd";
```

Do not use `WiFiClientSecure` or `net.setInsecure()` on this plain MQTT port.

## ESP32 telemetry

Publish this JSON to `elbahi-sd7x9/device/status`:

```json
{
  "temp": 24.5,
  "hum": 55,
  "soil_temp": 21.8,
  "soil_hum": 42,
  "battery": 87,
  "light": 620,
  "pressure": 1013.2,
  "co2": 480,
  "wind_speed": 3.2,
  "uptime": 120,
  "rain": false,
  "flood": false,
  "fire": false,
  "state": "normal"
}
```

The `state` value must be one of:

- `normal`
- `rain`
- `flood`
- `fire`

Publish every 5 seconds. Publish 1-2 seconds during alerts.

## ESP32 publish example

```cpp
const char* json =
  "{\"temp\":24.5,\"hum\":55,\"uptime\":120,\"state\":\"normal\"}";

mqtt.publish(MQTT_STATUS_TOPIC, json);
```

## ESP32 command subscription

```cpp
mqtt.subscribe("elbahi-sd7x9/device/cmd");
```

Expected command values:

- `LED_ON`
- `LED_OFF`
- `PUMP_ON`
- `PUMP_OFF`
