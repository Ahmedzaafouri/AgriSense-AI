import argparse
import json
import math
import random
import threading
import time
from typing import Any


DEFAULT_METRICS: dict[str, Any] = {
    "temp": 24.5,
    "hum": 55,
    "soil_temp": 21.8,
    "soil_hum": 42,
    "battery": 87,
    "light": 620,
    "pressure": 1013.2,
    "co2": 480,
    "wind_speed": 3.2,
    "uptime": 120,
    "rain": False,
    "flood": False,
    "fire": False,
    "state": "normal",
}
NUMERIC_FIELDS = {
    "temp",
    "hum",
    "soil_temp",
    "soil_hum",
    "battery",
    "light",
    "pressure",
    "co2",
    "wind_speed",
}
INTEGER_FIELDS = {"soil_hum", "battery", "light", "co2", "uptime"}
BOOLEAN_FIELDS = {"rain", "flood", "fire"}
VALID_STATES = {"normal", "rain", "flood", "fire"}


def generate_metrics(
    started_at: float, min_temp: float, max_temp: float
) -> dict[str, Any]:
    metrics = DEFAULT_METRICS.copy()
    metrics["temp"] = round(random.uniform(min_temp, max_temp), 1)
    metrics["uptime"] = int(time.monotonic() - started_at)
    return metrics


def parse_metrics(value: str, current: dict[str, Any]) -> dict[str, Any]:
    if value.startswith("{"):
        update = json.loads(value)
        if not isinstance(update, dict) or not update:
            raise ValueError("Provide a non-empty JSON object")
        unknown = set(update) - set(DEFAULT_METRICS)
        if unknown:
            raise ValueError(f"Unknown metric(s): {', '.join(sorted(unknown))}")
    else:
        parts = value.split()
        if len(parts) != 2:
            raise ValueError("Enter a JSON object or '<temp> <hum>'")
        update = {"temp": float(parts[0]), "hum": float(parts[1])}

    metrics = current.copy()
    for key, metric in update.items():
        if key in NUMERIC_FIELDS:
            if isinstance(metric, bool) or not isinstance(metric, (int, float)):
                raise ValueError(f"{key} must be a number")
            if not math.isfinite(metric):
                raise ValueError(f"{key} must be finite")
            if key in INTEGER_FIELDS and not isinstance(metric, int):
                raise ValueError(f"{key} must be an integer")
        elif key in BOOLEAN_FIELDS:
            if not isinstance(metric, bool):
                raise ValueError(f"{key} must be true or false")
        elif key == "state":
            if not isinstance(metric, str) or metric not in VALID_STATES:
                raise ValueError(f"state must be one of: {', '.join(sorted(VALID_STATES))}")
        elif key == "uptime" and (isinstance(metric, bool) or not isinstance(metric, int)):
            raise ValueError("uptime must be an integer")
        metrics[key] = metric
    return metrics


def read_logs(ser: Any, stop_event: threading.Event, manual: bool) -> None:
    while not stop_event.is_set():
        line = ser.readline().decode(errors="ignore").strip()
        if line:
            prompt = "\n> " if manual else "\n"
            print(f"\r[ESP32] {line}{prompt}", end="", flush=True)


def send_metrics(ser: Any, metrics: dict[str, Any]) -> None:
    payload = json.dumps(metrics, separators=(",", ":"))
    ser.write((payload + "\n").encode())


def main() -> None:
    parser = argparse.ArgumentParser(
        description="Send simulated sensor metrics to an ESP32 over serial."
    )
    parser.add_argument("--port", required=True, help="e.g. /dev/ttyACM0 or /dev/ttyUSB0")
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument(
        "--interval", type=float, default=1.0, help="reading interval in seconds"
    )
    parser.add_argument(
        "--min-temp", type=float, default=18.0, help="minimum random temperature"
    )
    parser.add_argument(
        "--max-temp", type=float, default=35.0, help="maximum random temperature"
    )
    parser.add_argument(
        "--manual",
        action="store_true",
        help="enter readings instead of randomizing temperature",
    )
    args = parser.parse_args()
    if not math.isfinite(args.interval) or args.interval <= 0:
        parser.error("--interval must be a finite number greater than 0")
    if (
        not math.isfinite(args.min_temp)
        or not math.isfinite(args.max_temp)
        or args.min_temp >= args.max_temp
    ):
        parser.error("--min-temp and --max-temp must be finite, with min less than max")

    import serial

    ser = serial.Serial(args.port, args.baud, timeout=0.5)
    stop_event = threading.Event()
    reader = threading.Thread(
        target=read_logs, args=(ser, stop_event, args.manual), daemon=True
    )
    reader.start()
    started_at = time.monotonic()
    try:
        if args.manual:
            metrics = DEFAULT_METRICS.copy()
            print(
                "Connected. Enter a full or partial metrics JSON object "
                "(or '<temp> <hum>'; 'q' to quit)."
            )
            while True:
                value = input("> ").strip()
                if value.lower() == "q":
                    break
                try:
                    metrics = parse_metrics(value, metrics)
                    metrics["uptime"] = int(time.monotonic() - started_at)
                    send_metrics(ser, metrics)
                except (ValueError, json.JSONDecodeError) as error:
                    print(f"Input error: {error}")
        else:
            print(
                f"Connected. Sending random temperatures from {args.min_temp:g} "
                f"to {args.max_temp:g} C every {args.interval:g}s. Press Ctrl+C to quit."
            )
            while True:
                metrics = generate_metrics(started_at, args.min_temp, args.max_temp)
                send_metrics(ser, metrics)
                print(f"[PC Sensor] temp={metrics['temp']:.1f} C", flush=True)
                time.sleep(args.interval)
    except KeyboardInterrupt:
        print("\nStopping simulator.")
    finally:
        stop_event.set()
        reader.join(timeout=1)
        ser.close()


if __name__ == "__main__":
    main()
