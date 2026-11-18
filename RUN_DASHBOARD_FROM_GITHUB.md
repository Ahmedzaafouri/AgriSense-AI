# Run the Web Dashboard from GitHub

## Requirements

- [Git](https://git-scm.com/)
- [Node.js](https://nodejs.org/) 18 or newer

## 1. Clone the repository

```bash
git clone https://github.com/<YOUR_GITHUB_USERNAME>/AgriSense-AI.git
cd AgriSense-AI
git switch webdashboard
```

Replace `<YOUR_GITHUB_USERNAME>` with the repository owner's GitHub username.

## 2. Install and configure

```bash
cd webdashboard
npm install
copy .env.example .env
```

On macOS or Linux, use `cp .env.example .env`.

Edit `.env` when the MQTT broker or credentials differ. The default settings use:

- Broker: `w771dd21.al.euc1.emqxsl.com`
- MQTT over TLS: port `8883`
- Telemetry topic: `esp32/data`
- Command topic: `esp32/cmd`

## 3. Start the server

```bash
npm start
```

Open <http://localhost:3000>.

The MQTT connection status appears in the dashboard header. Keep the server
running while viewing live ESP32 telemetry.

## Troubleshooting

- **Cannot connect to MQTT:** verify broker credentials and authorization rules.
- **No sensor values:** confirm the ESP32 publishes JSON to `esp32/data`.
- **Dashboard will not open:** verify Node.js is running and port `3000` is free.
