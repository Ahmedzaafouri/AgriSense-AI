# Run the Web Dashboard

Requires [Git](https://git-scm.com/) and [Node.js](https://nodejs.org/) 18+.

```bash
git clone -b webdashboard https://github.com/Ahmedzaafouri/AgriSense-AI.git
cd AgriSense-AI/webdashboard
npm install
cp .env.example .env   # Windows cmd: copy .env.example .env
npm start              # then open http://localhost:3000
```

Defaults: broker `broker.emqx.io:1883`, topic `elbahi-sd7x9/device/status`
(see [communication.md](communication.md)). Edit `.env` to change them.

## Test without an ESP32

```bash
pip install paho-mqtt
python tools/esp32_mqtt_dashboard_simulator.py   # cycles normal → rain → flood → fire
```

## Troubleshooting

- **Header shows "MQTT disconnected":** port 1883 may be blocked by your network.
- **No values:** check the ESP32 publishes JSON to the status topic.
- **Page won't open:** make sure port 3000 is free (or set `PORT` in `.env`).
