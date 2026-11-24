# AgriSense Web Dashboard

Node server that subscribes to ESP32 telemetry over MQTT and streams it to the
browser (Server-Sent Events). Each state — normal, rain, flood, fire — has its own
full-page animation. Setup: see [RUN_DASHBOARD_FROM_GITHUB.md](../RUN_DASHBOARD_FROM_GITHUB.md).

Accepted JSON keys (aliases in `server.js`):

- Air: `temp`/`temperature`, `hum`/`humidity` · Soil: `soil_temp`, `soil_hum`/`moisture`
- State: `state` or the flags `rain`, `flood`, `fire`
- Extra: `battery`, `light`, `pressure`, `co2`, `wind_speed`, `uptime`
