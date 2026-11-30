# ESP32 ↔ Dashboard MQTT

Public broker `broker.emqx.io`, MQTT 3.1.1, QoS 1, keep-alive 60 s. No account is
needed and usernames/passwords are ignored, so never publish sensitive data.

| Client | Endpoint |
|---|---|
| ESP32 | `broker.emqx.io:1883` (plain TCP — use `WiFiClient`, not `WiFiClientSecure`) |
| Dashboard server | same as ESP32 (see `apps/web-dashboard/.env.example`) |
| Browser (WebSocket) | `wss://broker.emqx.io:8084/mqtt` |

| Topic | Direction |
|---|---|
| `elbahi-sd7x9/device/status` | ESP32 → dashboard |
| `elbahi-sd7x9/device/cmd` | dashboard → ESP32 (`LED_ON`, `LED_OFF`, `PUMP_ON`, `PUMP_OFF`, `AUTO`, `AI:<fire|flood|normal|rain>.jpg`, `TELEMETRY`, `STORAGE_INFO`, `HISTORY:<n>`, `CFG?`, `CFG:{json}`, `RESET`) — see README |
| `elbahi-sd7x9/device/reply` | ESP32 → dashboard: JSON replies to storage/config commands |
| `elbahi-sd7x9/device/upload/<image>.jpg` | dashboard → ESP32: raw JPEG ≤ 80 KB, classified from PSRAM and freed (never stored); reply `{"cmd":"upload","ok":true,"stored":"ram"}`, then the result on `ai/result` with `"source":"ram"` |
| `elbahi-sd7x9/history/data` | ESP32 → dashboard: `history.csv` rows (`uptime_s,soil_pct,temp_c,hum_pct,pump_on`) |
| `elbahi-sd7x9/ai/result` | ESP32 → dashboard: on-device classifier result (`class`, `score`, `ms`, `executed_order`) |

The random `elbahi-sd7x9` prefix avoids collisions; change it on both sides together.

## Telemetry payload

Publish every 5 s (1–2 s during alerts). `state` is `normal`, `rain`, `flood` or `fire`.

```json
{"temp":24.5,"hum":55,"soil_temp":21.8,"soil_hum":42,"battery":87,"light":620,
 "pressure":1013.2,"co2":480,"wind_speed":3.2,"uptime":120,
 "rain":false,"flood":false,"fire":false,"state":"normal"}
```

## ESP32 snippet

```cpp
WiFiClient net;
PubSubClient mqtt(net);
mqtt.setServer("broker.emqx.io", 1883);
mqtt.connect("agrisense-esp32");
mqtt.subscribe("elbahi-sd7x9/device/cmd");
mqtt.publish("elbahi-sd7x9/device/status", json);
```
