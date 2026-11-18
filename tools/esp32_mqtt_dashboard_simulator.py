#!/usr/bin/env python3
"""Publish simulated ESP32 telemetry to test every dashboard state."""

import json
import signal
import sys
import time

import paho.mqtt.client as mqtt

BROKER = "w771dd21.al.euc1.emqxsl.com"
PORT = 8883
USERNAME = "esp"
PASSWORD = "esp1234"
TOPIC = "esp32/data"
CLIENT_ID = "agrisense-python-state-test"

RUNNING = True
STATES = ("normal", "rain", "flood", "fire")


def stop(_signum=None, _frame=None):
    global RUNNING
    RUNNING = False


def on_connect(client, _userdata, flags, reason_code, properties=None):
    if reason_code == 0:
        print("Connected to MQTT broker")
        print("Publishing test states: normal -> rain -> flood -> fire")
    else:
        print(f"MQTT connection failed: {reason_code}", file=sys.stderr)


def on_disconnect(_client, _userdata, reason_code, properties=None):
    if reason_code != 0:
        print(f"MQTT disconnected unexpectedly: {reason_code}", file=sys.stderr)


def state_payload(state, uptime):
    payload = {
        "temp": 24.5,
        "hum": 55.0,
        "soil_temp": 21.8,
        "soil_hum": 42,
        "rain": state == "rain",
        "flood": state == "flood",
        "fire": state == "fire",
        "battery": 87,
        "light": 620,
        "pressure": 1013.2,
        "co2": 480,
        "wind_speed": 3.2,
        "uptime": uptime,
        "state": state,
    }

    if state == "rain":
        payload.update({"hum": 88.0, "rain": True, "rain_mm": 12.5, "wind_speed": 18.4})
    elif state == "flood":
        payload.update({"hum": 92.0, "soil_hum": 96, "flood": True, "water_level": 85})
    elif state == "fire":
        payload.update({"temp": 58.0, "fire": True, "smoke_ppm": 220, "battery": 72})

    return payload


def main():
    signal.signal(signal.SIGINT, stop)
    signal.signal(signal.SIGTERM, stop)

    client = mqtt.Client(
        mqtt.CallbackAPIVersion.VERSION2,
        client_id=CLIENT_ID,
        protocol=mqtt.MQTTv311,
    )
    client.username_pw_set(USERNAME, PASSWORD)
    client.tls_set()
    client.on_connect = on_connect
    client.on_disconnect = on_disconnect

    try:
        client.connect(BROKER, PORT, keepalive=60)
        client.loop_start()
    except Exception as error:
        print(f"Unable to connect: {error}", file=sys.stderr)
        return 1

    uptime = 0
    try:
        while RUNNING:
            for state in STATES:
                if not RUNNING:
                    break
                uptime += 5
                payload = state_payload(state, uptime)
                encoded = json.dumps(payload, separators=(",", ":"))
                result = client.publish(TOPIC, encoded, qos=1, retain=False)
                result.wait_for_publish(timeout=5)
                print(f"{state.upper():7} -> {encoded}")
                time.sleep(5)
    finally:
        client.loop_stop()
        client.disconnect()

    print("Simulator stopped")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
