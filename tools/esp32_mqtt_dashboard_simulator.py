#!/usr/bin/env python3
"""Publish simulated ESP32 telemetry to test every dashboard state."""

import json
import argparse
import socket
import signal
import sys
import threading
import time
import os

import paho.mqtt.client as mqtt

BROKER = os.getenv("MQTT_HOST", "broker.emqx.io")
PORT = int(os.getenv("MQTT_PORT", "1883"))
USERNAME = os.getenv("MQTT_USERNAME", "esp")
PASSWORD = os.getenv("MQTT_PASSWORD", "esp1234")
TOPIC = os.getenv("MQTT_TOPIC", "elbahi-sd7x9/device/status")
CLIENT_ID = os.getenv("MQTT_CLIENT_ID", "agrisense-python-state-test")

RUNNING = True
STATES = ("normal", "rain", "flood", "fire")
CONNECTED = threading.Event()


def stop(_signum=None, _frame=None):
    global RUNNING
    RUNNING = False


def on_connect(client, _userdata, flags, reason_code, properties=None):
    if reason_code == 0:
        CONNECTED.set()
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
    parser = argparse.ArgumentParser(description="Publish dashboard test telemetry")
    parser.add_argument("--host", default=BROKER)
    parser.add_argument("--port", type=int, default=PORT)
    parser.add_argument("--username", default=USERNAME)
    parser.add_argument("--password", default=PASSWORD)
    parser.add_argument("--topic", default=TOPIC)
    parser.add_argument("--websockets", action="store_true",
                        help="Use MQTT over secure WebSockets (WSS)")
    args = parser.parse_args()

    signal.signal(signal.SIGINT, stop)
    signal.signal(signal.SIGTERM, stop)

    try:
        with socket.create_connection((args.host, args.port), timeout=8):
            pass
    except socket.timeout:
        print(
            f"Unable to reach {args.host}:{args.port}: connection timed out.\n"
            "Check that this port is allowed by your firewall/network and that "
            "the EMQX broker listener is enabled.",
            file=sys.stderr,
        )
        return 2
    except OSError as error:
        print(f"Unable to reach {args.host}:{args.port}: {error}", file=sys.stderr)
        return 2

    client = mqtt.Client(
        mqtt.CallbackAPIVersion.VERSION2,
        client_id=CLIENT_ID,
        protocol=mqtt.MQTTv311,
        transport="websockets" if args.websockets else "tcp",
    )
    client.username_pw_set(args.username, args.password)
    client.tls_set() if args.port != 1883 else None
    if args.websockets:
        client.ws_set_options(path="/mqtt")
    client.on_connect = on_connect
    client.on_disconnect = on_disconnect

    try:
        client.connect_async(args.host, args.port, keepalive=60)
        client.loop_start()
    except Exception as error:
        print(f"Unable to connect: {error}", file=sys.stderr)
        return 1

    if not CONNECTED.wait(timeout=10):
        print(
            "Broker TCP connection succeeded, but MQTT authentication or protocol "
            "handshake timed out.",
            file=sys.stderr,
        )
        client.loop_stop()
        client.disconnect()
        return 3

    uptime = 0
    try:
        while RUNNING:
            for state in STATES:
                if not RUNNING:
                    break
                uptime += 5
                payload = state_payload(state, uptime)
                encoded = json.dumps(payload, separators=(",", ":"))
                result = client.publish(args.topic, encoded, qos=1, retain=False)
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
