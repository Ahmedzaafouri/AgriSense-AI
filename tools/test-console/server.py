#!/usr/bin/env python3
"""AgriSense-AI test console: one web page to drive and watch everything.

    python tools/test-console/server.py            # then open http://localhost:8080
    python tools/test-console/server.py --port COM6 --http 8080

It bridges the browser to:
  * the ESP32 serial port (live log, raw lines, reset, PC sensor emulator)
  * the MQTT broker (all elbahi-sd7x9/# traffic, commands, RAM-only image upload)
  * the ONNX model on the PC (compare with the on-device result)
  * tools/test_all.py (run any stage and stream its output)

Only listens on 127.0.0.1. Needs: pip install paho-mqtt pyserial
(optional for the PC model: onnxruntime numpy pillow).
"""

from __future__ import annotations

import argparse
import base64
import importlib.util
import io
import json
import mimetypes
import os
import queue
import random
import re
import subprocess
import sys
import threading
import time
import uuid
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
STATIC = Path(__file__).resolve().parent / "static"
DEMO_IMAGES = ROOT / "ml" / "esp32-demo" / "main" / "test_images"
MODEL = ROOT / "ml" / "models" / "farm_cls.onnx"

PREFIX = "elbahi-sd7x9/"
CMD_TOPIC = PREFIX + "device/cmd"
CLASSES = ["fire", "flood", "normal", "rain"]
UPLOAD_PREFIX = PREFIX + "device/upload/"  # JPEG -> ESP32 RAM -> classified, never stored
IMAGE_NAME = re.compile(r"^[A-Za-z0-9_\-]{1,16}\.jpg$")


def load_module(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


emulator = load_module("pc_sensor_emulator", ROOT / "tools" / "simulators" / "pc_sensor_emulator.py")


# --------------------------------------------------------------------------- event hub

class Hub:
    """Fan-out of server-sent events to every open browser tab."""

    def __init__(self):
        self.clients: list[queue.Queue] = []
        self.lock = threading.Lock()

    def subscribe(self) -> queue.Queue:
        q: queue.Queue = queue.Queue(maxsize=2000)
        with self.lock:
            self.clients.append(q)
        return q

    def unsubscribe(self, q: queue.Queue) -> None:
        with self.lock:
            if q in self.clients:
                self.clients.remove(q)

    def emit(self, kind: str, data) -> None:
        msg = json.dumps({"kind": kind, "ts": time.time(), "data": data})
        with self.lock:
            for q in self.clients:
                try:
                    q.put_nowait(msg)
                except queue.Full:
                    pass


hub = Hub()


# --------------------------------------------------------------------------- serial

class SerialBridge:
    def __init__(self):
        self.ser = None
        self.port = None
        self.lock = threading.Lock()
        self.stop = threading.Event()

    @staticmethod
    def ports() -> list[dict]:
        try:
            from serial.tools import list_ports
        except ImportError:
            return []
        return [{"device": p.device, "description": p.description} for p in list_ports.comports()]

    def connect(self, port: str, baud: int = 115200) -> None:
        import serial

        self.disconnect()
        ser = serial.Serial()
        ser.port, ser.baudrate, ser.timeout = port, baud, 0.2
        ser.dtr = ser.rts = False  # opening must not reset or hold the board
        ser.open()
        with self.lock:
            self.ser, self.port = ser, port
        self.stop.clear()
        threading.Thread(target=self._reader, args=(ser,), daemon=True).start()
        hub.emit("status", status())

    def disconnect(self) -> None:
        with self.lock:
            ser, self.ser, self.port = self.ser, None, None
        self.stop.set()
        if ser:
            try:
                ser.close()
            except Exception:  # noqa: BLE001
                pass
        hub.emit("status", status())

    def _reader(self, ser) -> None:
        while not self.stop.is_set():
            try:
                line = ser.readline().decode(errors="replace").rstrip()
            except Exception as e:  # noqa: BLE001 - unplugged board
                hub.emit("serial", f"[console] serial error: {e}")
                with self.lock:
                    if self.ser is ser:
                        self.ser, self.port = None, None
                hub.emit("status", status())
                return
            if line:
                hub.emit("serial", line)

    def require(self):
        if self.ser is None:
            raise RuntimeError("Serial port not connected (connect the ESP32 first)")
        return self.ser

    def send_line(self, line: str) -> None:
        ser = self.require()
        with self.lock:
            ser.write((line.rstrip("\r\n") + "\n").encode())
        hub.emit("serial_tx", line)

    def reset(self) -> None:
        ser = self.require()
        ser.rts = True
        time.sleep(0.15)
        ser.rts = False
        hub.emit("serial", "[console] board reset (EN pulse)")


serial_bridge = SerialBridge()


# --------------------------------------------------------------------------- MQTT

class MqttBridge:
    def __init__(self, host: str, port: int):
        self.host, self.port = host, port
        self.client = None
        self.connected = False
        self.last_status: dict | None = None
        self.last_status_at: float | None = None

    def start(self) -> None:
        try:
            import paho.mqtt.client as mqtt
        except ImportError:
            hub.emit("serial", "[console] paho-mqtt missing: pip install paho-mqtt")
            return
        c = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2,
                        client_id=f"agrisense-console-{uuid.uuid4().hex[:8]}",
                        protocol=mqtt.MQTTv311)
        c.on_connect = self._on_connect
        c.on_disconnect = self._on_disconnect
        c.on_message = self._on_message
        c.reconnect_delay_set(1, 10)
        c.connect_async(self.host, self.port, keepalive=60)
        c.loop_start()
        self.client = c

    def _on_connect(self, client, _u, _f, rc, _p=None):
        self.connected = rc == 0
        if self.connected:
            client.subscribe(PREFIX + "#", qos=1)
        hub.emit("status", status())

    def _on_disconnect(self, *_a, **_k):
        self.connected = False
        hub.emit("status", status())

    def _on_message(self, _c, _u, msg):
        topic = msg.topic
        if topic.startswith(UPLOAD_PREFIX):
            payload, parsed = f"<{len(msg.payload)} bytes of JPEG>", None
        else:
            payload = msg.payload.decode(errors="replace")
            try:
                parsed = json.loads(payload)
            except ValueError:
                parsed = None
        if topic == PREFIX + "device/status" and isinstance(parsed, dict):
            self.last_status, self.last_status_at = parsed, time.time()
        hub.emit("mqtt", {"topic": topic, "payload": payload, "json": parsed})

    def publish(self, topic: str, payload, qos: int = 1) -> None:
        if not (self.client and self.connected):
            raise RuntimeError(f"MQTT not connected to {self.host}:{self.port}")
        info = self.client.publish(topic, payload, qos=qos)
        info.wait_for_publish(10)


mqtt_bridge: MqttBridge  # created in main()


# --------------------------------------------------------------------------- emulator

class Emulator:
    """tools/simulators/pc_sensor_emulator.py logic, driven from the page."""

    def __init__(self):
        self.metrics = emulator.DEFAULT_METRICS.copy()
        self.started = time.monotonic()
        self.auto = None  # dict(interval, min_temp, max_temp) while running
        self.thread = None

    def send(self, update: dict) -> dict:
        text = json.dumps(update)
        self.metrics = emulator.parse_metrics(text, self.metrics) if update else self.metrics
        self.metrics["uptime"] = int(time.monotonic() - self.started)
        serial_bridge.send_line(json.dumps(self.metrics, separators=(",", ":")))
        hub.emit("emulator", {"metrics": self.metrics, "auto": self.auto})
        return self.metrics

    def start_auto(self, interval: float, min_temp: float, max_temp: float) -> None:
        if not (0.2 <= interval <= 3600 and min_temp < max_temp):
            raise ValueError("interval must be 0.2..3600 s and min < max")
        serial_bridge.require()
        self.auto = {"interval": interval, "min_temp": min_temp, "max_temp": max_temp}
        if self.thread is None or not self.thread.is_alive():
            self.thread = threading.Thread(target=self._loop, daemon=True)
            self.thread.start()

    def stop_auto(self) -> None:
        self.auto = None
        hub.emit("emulator", {"metrics": self.metrics, "auto": None})

    def _loop(self) -> None:
        while self.auto:
            a = self.auto
            try:
                self.send({"temp": round(random.uniform(a["min_temp"], a["max_temp"]), 1)})
            except Exception as e:  # noqa: BLE001
                hub.emit("serial", f"[console] emulator stopped: {e}")
                self.auto = None
                hub.emit("emulator", {"metrics": self.metrics, "auto": None})
                return
            time.sleep(a["interval"])


emu = Emulator()


# --------------------------------------------------------------------------- PC model

_session = None


def pc_classify(jpeg: bytes) -> dict:
    global _session
    try:
        import numpy as np
        import onnxruntime as ort
        from PIL import Image
    except ImportError as e:
        raise RuntimeError(f"{e.name} missing: pip install onnxruntime numpy pillow")
    if _session is None:
        _session = ort.InferenceSession(str(MODEL))
    im = Image.open(io.BytesIO(jpeg)).convert("RGB").resize((96, 96))
    x = (np.asarray(im, np.float32) / 255.0).transpose(2, 0, 1)[None]
    t0 = time.perf_counter()
    probs = _session.run(None, {_session.get_inputs()[0].name: x})[0][0]
    ms = (time.perf_counter() - t0) * 1000
    best = int(np.argmax(probs))
    return {"class": CLASSES[best], "score": float(probs[best]), "ms": round(ms, 1),
            "probs": {c: float(p) for c, p in zip(CLASSES, probs)}}


# --------------------------------------------------------------------------- test runner

class TestRunner:
    def __init__(self):
        self.proc = None

    def run(self, stages: list[str], offline: bool) -> None:
        if self.proc and self.proc.poll() is None:
            raise RuntimeError("Tests already running")
        cmd = [sys.executable, "-u", str(ROOT / "tools" / "test_all.py"), "-v"]
        if stages:
            cmd += ["--only", ",".join(stages)]
        if offline:
            cmd.append("--offline")
        reconnect = None
        if "hil" in stages or not stages:
            if serial_bridge.port:
                reconnect = serial_bridge.port
                emu.stop_auto()
                serial_bridge.disconnect()  # the HIL stage needs the port to itself
                cmd += ["--port", reconnect]
            elif "hil" in stages:
                raise RuntimeError("Connect the serial port first: the hil stage uses it")
        env = {k: v for k, v in os.environ.items() if k not in ("MSYSTEM", "MSYSTEM_PREFIX")}
        env["PYTHONIOENCODING"] = "utf-8"
        self.proc = subprocess.Popen(cmd, cwd=ROOT, env=env, stdout=subprocess.PIPE,
                                     stderr=subprocess.STDOUT, text=True, encoding="utf-8",
                                     errors="replace")
        hub.emit("test", {"event": "start", "cmd": " ".join(cmd[2:])})
        threading.Thread(target=self._pump, args=(self.proc, reconnect), daemon=True).start()

    def _pump(self, proc, reconnect) -> None:
        for line in proc.stdout:
            line = line.rstrip()
            m = re.match(r"\[ (PASS|FAIL|SKIP) \] (\S+)\s+(.*)", line)
            if m:
                hub.emit("test", {"event": "stage", "status": m[1], "stage": m[2], "detail": m[3]})
            elif line.strip().startswith("[ESP32]"):
                hub.emit("serial", line.strip()[8:])
            else:
                hub.emit("test", {"event": "line", "line": line})
        code = proc.wait()
        hub.emit("test", {"event": "end", "code": code})
        if reconnect:
            try:
                time.sleep(1)
                serial_bridge.connect(reconnect)
            except Exception as e:  # noqa: BLE001
                hub.emit("serial", f"[console] could not reopen {reconnect}: {e}")

    def stop(self) -> None:
        if self.proc and self.proc.poll() is None:
            self.proc.terminate()


tests = TestRunner()


# --------------------------------------------------------------------------- HTTP

def status() -> dict:
    m = globals().get("mqtt_bridge")
    return {
        "serial": {"port": serial_bridge.port, "connected": serial_bridge.ser is not None},
        "mqtt": {"connected": bool(m and m.connected), "broker": f"{m.host}:{m.port}" if m else None},
        "last_status": m.last_status if m else None,
        "last_status_age": (time.time() - m.last_status_at) if m and m.last_status_at else None,
        "emulator": {"metrics": emu.metrics, "auto": emu.auto},
        "tests_running": bool(tests.proc and tests.proc.poll() is None),
    }


def api(path: str, body: dict):
    """Dispatch POST /api/<path>. Returns a JSON-able result or raises."""
    if path == "serial/connect":
        serial_bridge.connect(body["port"], int(body.get("baud", 115200)))
    elif path == "serial/disconnect":
        emu.stop_auto()
        serial_bridge.disconnect()
    elif path == "serial/reset":
        serial_bridge.reset()
    elif path == "serial/send":
        serial_bridge.send_line(str(body["line"])[:500])
    elif path == "emulator/send":
        return {"metrics": emu.send(body.get("metrics") or {})}
    elif path == "emulator/auto":
        if body.get("on"):
            emu.start_auto(float(body["interval"]), float(body["min_temp"]), float(body["max_temp"]))
        else:
            emu.stop_auto()
    elif path == "mqtt/cmd":
        cmd = str(body["cmd"]).strip()
        if not cmd or len(cmd) > 250:
            raise ValueError("command must be 1..250 characters")
        mqtt_bridge.publish(CMD_TOPIC, cmd)
    elif path == "ai/request":
        image, via = str(body["image"]), body.get("via", "mqtt")
        if via == "serial":
            serial_bridge.send_line(json.dumps({"ai": image}))
        else:
            mqtt_bridge.publish(CMD_TOPIC, f"AI:{image}")
    elif path == "ai/upload":
        name = str(body["name"])
        if not IMAGE_NAME.match(name):
            raise ValueError("name must be 1-16 letters/digits/_/- followed by .jpg")
        data = base64.b64decode(body["data"])
        if len(data) > 80 * 1024:
            raise ValueError(f"image is {len(data)} B, the ESP32 limit is 80 KB")
        result = {"bytes": len(data)}
        try:
            result["pc"] = pc_classify(data)
        except Exception as e:  # noqa: BLE001
            result["pc_error"] = str(e)
        mqtt_bridge.publish(UPLOAD_PREFIX + name, data)  # the ESP32 classifies it on arrival
        return result
    elif path == "ai/pc":
        return pc_classify(base64.b64decode(body["data"]))
    elif path == "tests/run":
        stages = [s for s in body.get("stages", []) if re.fullmatch(r"[a-z0-9]+", s)]
        tests.run(stages, bool(body.get("offline")))
    elif path == "tests/stop":
        tests.stop()
    else:
        raise KeyError(path)
    return {"ok": True}


class Handler(BaseHTTPRequestHandler):
    server_version = "AgriSenseConsole/1.0"

    def log_message(self, *_a):  # keep the terminal quiet
        pass

    def _json(self, obj, code=HTTPStatus.OK):
        data = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def _file(self, path: Path):
        if not path.is_file():
            self.send_error(HTTPStatus.NOT_FOUND)
            return
        data = path.read_bytes()
        self.send_response(HTTPStatus.OK)
        self.send_header("Content-Type", mimetypes.guess_type(path.name)[0] or "application/octet-stream")
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-cache")
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        path = self.path.split("?")[0]
        if path == "/":
            return self._file(STATIC / "index.html")
        if path.startswith("/static/") and "/.." not in path:
            return self._file(STATIC / path[len("/static/"):])
        if path.startswith("/demo/"):
            name = path[len("/demo/"):]
            if name in {f"{c}.jpg" for c in CLASSES}:
                return self._file(DEMO_IMAGES / name)
        if path == "/api/status":
            return self._json(status())
        if path == "/api/ports":
            return self._json(SerialBridge.ports())
        if path == "/api/events":
            return self._events()
        self.send_error(HTTPStatus.NOT_FOUND)

    def do_POST(self):
        if not self.path.startswith("/api/"):
            return self.send_error(HTTPStatus.NOT_FOUND)
        try:
            length = int(self.headers.get("Content-Length") or 0)
            body = json.loads(self.rfile.read(length) or b"{}") if length else {}
            result = api(self.path[len("/api/"):], body)
            self._json(result)
        except KeyError as e:
            self._json({"error": f"missing or unknown: {e}"}, HTTPStatus.BAD_REQUEST)
        except Exception as e:  # noqa: BLE001 - report to the page
            self._json({"error": str(e)}, HTTPStatus.BAD_REQUEST)

    def _events(self):
        self.send_response(HTTPStatus.OK)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Cache-Control", "no-cache")
        self.end_headers()
        q = hub.subscribe()
        try:
            self.wfile.write(f"data: {json.dumps({'kind': 'status', 'data': status()})}\n\n".encode())
            self.wfile.flush()
            while True:
                try:
                    msg = q.get(timeout=15)
                    self.wfile.write(f"data: {msg}\n\n".encode())
                except queue.Empty:
                    self.wfile.write(b": ping\n\n")
                self.wfile.flush()
        except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError):
            pass
        finally:
            hub.unsubscribe(q)


def main() -> int:
    global mqtt_bridge
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--http", type=int, default=8080, help="web page port (default 8080)")
    ap.add_argument("--port", help="ESP32 serial port to open at start, e.g. COM6")
    ap.add_argument("--broker", default=os.getenv("MQTT_HOST", "broker.emqx.io"))
    ap.add_argument("--broker-port", type=int, default=int(os.getenv("MQTT_PORT", "1883")))
    args = ap.parse_args()

    mqtt_bridge = MqttBridge(args.broker, args.broker_port)
    mqtt_bridge.start()
    if args.port:
        try:
            serial_bridge.connect(args.port)
        except Exception as e:  # noqa: BLE001
            print(f"Could not open {args.port}: {e}")

    server = ThreadingHTTPServer(("127.0.0.1", args.http), Handler)
    server.daemon_threads = True
    print(f"AgriSense test console: http://localhost:{args.http}  (Ctrl+C to stop)")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        emu.stop_auto()
        serial_bridge.disconnect()
    return 0


if __name__ == "__main__":
    sys.exit(main())
