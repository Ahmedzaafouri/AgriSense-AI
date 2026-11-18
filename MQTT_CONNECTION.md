# MQTT Public Broker Connection

AgriSense uses the public `broker.emqx.io` broker.

## ESP32

- Host: `broker.emqx.io`
- Port: `1883`
- Transport: plain MQTT TCP
- Username: `esp` (ignored)
- Password: `esp1234` (ignored)
- Status topic: `elbahi-sd7x9/device/status`
- Command topic: `elbahi-sd7x9/device/cmd`

The ESP32 does not require TLS on port `1883`. Use `WiFiClient`, not
`WiFiClientSecure`.

## Web dashboard

- WebSocket URL: `wss://broker.emqx.io:8084/mqtt`
- Username: `web` (ignored)
- Password: `web1234` (ignored)
- Subscribe to: `elbahi-sd7x9/device/status`
- Publish commands to: `elbahi-sd7x9/device/cmd`
