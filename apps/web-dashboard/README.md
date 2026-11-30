# AgriSense Web Dashboard

Node server that subscribes to ESP32 telemetry over MQTT and streams it to the
browser (Server-Sent Events). Each state — normal, rain, flood, fire — has its own
full-page animation. Setup: see [docs/web-dashboard.md](../../docs/web-dashboard.md).

Accepted JSON keys (aliases in `server.js`):

- Air: `temp`/`temperature`, `hum`/`humidity` · Soil: `soil_temp`, `soil_hum`/`moisture`
- State: `state` or the flags `rain`, `flood`, `fire`
- Extra: `battery`, `light`, `pressure`, `co2`, `wind_speed`, `uptime`

## Sending commands

The **Remote control** panel publishes to `elbahi-sd7x9/device/cmd`: pump, LED, the soil
moisture threshold, or any custom command (`AUTO`, `RESET`, `AI:fire.jpg`, …). The server
checks each command against the set the firmware understands before publishing it.
Replies from `device/reply` and `ai/result` appear in the panel's log.

## Reading the device's flash storage

The **Flash storage** panel shows SPIFFS usage, the configuration saved in NVS and the
latest rows of `history.csv`. Each read is a single HTTP request: the server publishes
the command, waits for the ESP32's answer and returns it as JSON, so the live telemetry
stream cannot interleave with it. Requests are queued one at a time on the server.

| Endpoint | Device command | Answer |
|---|---|---|
| `GET /api/storage/info` | `STORAGE_INFO` | `{"info":{"used":…,"total":…,"history_rows":…,"logging_stopped":…}}` |
| `GET /api/storage/config` | `CFG?` | `{"config":{"soil_min":35,"temp_max":32,"period":5}}` |
| `GET /api/storage/history?n=20` | `HISTORY:20` (1–50) | `{"requested":20,"rows":[{"uptime_s":…,"soil_pct":…,"temp_c":…,"hum_pct":…,"pump_on":…}]}`, oldest first |

`history/data` has no end marker: the server stops collecting after *n* rows, or 1.5 s
after the last row when the file holds fewer. It answers `504` if the ESP32 does not reply.

```bash
curl -X POST http://localhost:3000/api/command -H "Content-Type: application/json" -d '{"command":"PUMP_ON"}'
```
