# AgriSense Web Dashboard

This server subscribes to ESP32 telemetry from the MQTT broker and exposes a live
dashboard on an HTTP web page.

## Configuration

Copy `.env.example` to `.env` and update credentials if needed. Environment
variables are read by the process before starting Node.js.

```bash
npm install
npm start
```

Open `http://localhost:3000`.

## MQTT data

The default telemetry topic is `esp32/data`. The server accepts the existing
`{"temp":24.5,"hum":55,"uptime":120}` format and also supports:

- Air: `temp`, `temperature`, `hum`, `humidity`
- Soil: `soil_temp`, `soil_hum`, `soil_pct`, `moisture`
- State: `state`, `status`, `rain`, `flood`, `fire`
- Extra metrics: `battery`, `light`, `lux`, `pressure`, `co2`, `wind_speed`
- Actuators: `pump`, `relay`, `led`

Commands are published to `esp32/cmd`: `LED_ON`, `LED_OFF`, `PUMP_ON`, and
`PUMP_OFF`.
