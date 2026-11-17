# MQTT Connection Guide

Use the following EMQX Cloud deployment for the AgriSense-AI MQTT tests.

## Broker

- **Host:** `w771dd21.al.euc1.emqxsl.com`
- **MQTT port:** `8883`
- **Transport:** MQTT over TLS
- **Protocol:** MQTT 3.1.1
- **TLS certificate validation:** Enabled

Do not use the public IP addresses returned by DNS. Connect to the hostname so
TLS certificate verification works.

## Clients

Configure two users in **EMQX Cloud > Access Control > Authentication**:

| Client | Username | Password |
|---|---|---|
| ESP | `esp` | `esp1234` |
| Web | `web` | `web1234` |

Create a **Built-in Database** authentication source and add both users before
testing.

## Authorization

Add an allow rule for each client:

| Username | Publish | Subscribe |
|---|---|---|
| `esp` | `esp32/data` | `esp32/cmd` |
| `web` | `esp32/cmd` | `esp32/data` |

The test topics are:

- `esp32/data`: ESP publishes telemetry; the web client subscribes.
- `esp32/cmd`: The web client publishes `LED_ON` or `LED_OFF`; the ESP
  subscribes.

## ESP Connection

Use these MQTT settings:

- Username: `esp`
- Password: `esp1234`
- Client ID: A unique ESP32 client ID
- Clean session: `true`
- Keep-alive: `60` seconds
- QoS:
  - Telemetry: `1`
  - Commands: `1`

The ESP publishes JSON such as:

```json
{"temp":24.5,"hum":55,"uptime":120}
```

It subscribes to `esp32/cmd` and accepts:

- `LED_ON`
- `LED_OFF`

## Web Connection

Use these MQTT settings:

- Username: `web`
- Password: `web1234`
- Client ID: A unique browser/session client ID
- MQTT over WebSocket: `wss://w771dd21.al.euc1.emqxsl.com:8084/mqtt`

The web client should:

1. Subscribe to `esp32/data`.
2. Display JSON messages received from the ESP.
3. Publish `LED_ON` or `LED_OFF` to `esp32/cmd`.

If testing through MQTTX Desktop instead of a browser, connect directly with
host `w771dd21.al.euc1.emqxsl.com`, port `8883`, and protocol MQTT over TLS.
