# AgriSense Web Dashboard

Node server that subscribes to ESP32 telemetry over MQTT and streams it to the
browser (Server-Sent Events). Each state — normal, rain, flood, fire — has its own
full-page animation. Setup: see [docs/web-dashboard.md](../../docs/web-dashboard.md).

Accepted JSON keys (aliases in `server.js`):

- Air: `temp`/`temperature`, `hum`/`humidity` · Soil: `soil_temp`, `soil_hum`/`moisture`
- State: `state` or the flags `rain`, `flood`, `fire`
- Extra: `battery`, `light`, `pressure`, `co2`, `wind_speed`, `uptime`

## Sending commands

The **Remote control** panel publishes to `elbahi-sd7x9/device/cmd`: pump, LED, automatic
mode, AI image analysis, storage/history/config queries, the soil moisture threshold, or any
custom command. The server checks each command against the set the firmware understands
before publishing it. Replies from `device/reply` and `ai/result` appear in the panel's log.

```bash
curl -X POST http://localhost:3000/api/command -H "Content-Type: application/json" -d '{"command":"PUMP_ON"}'
```
