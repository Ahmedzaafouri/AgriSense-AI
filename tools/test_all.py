#!/usr/bin/env python3
"""Run every AgriSense-AI check from one place.

Stages (each prints PASS / FAIL / SKIP, exit code is 1 if anything FAILs):

  contract   firmware <-> emulator <-> dashboards agree on JSON keys/topics
  emulator   tools/simulators/pc_sensor_emulator.py input parsing and generation
  simulator  tools/simulators/esp32_mqtt_dashboard_simulator.py payload for every state
  web        apps/web-dashboard/server.js normalize() on every simulated payload
  partitions partitions.csv / sdkconfig.defaults give SPIFFS "storage" to the app
  model      ml/models/farm_cls.onnx accuracy on ml/dataset/val
  android    Gradle unit tests (needs Java)                       [auto-skip]
  firmware   idf.py build (exported ESP-IDF or Windows installer)  [auto-skip]
  e2e        simulator -> public broker -> web server -> /api/status
             on a private random topic (needs internet)             [auto-skip]
  hil        on a flashed board: boot log (SPIFFS, AI model load), PC
             emulator -> ESP32 serial -> MQTT telemetry for every state,
             on-device AI on the 4 demo images (serial + MQTT requests,
             bad input), image upload classified from RAM (not stored),
             SPIFFS info/history, NVS config, PUMP_ON/PUMP_OFF,
             RESET over MQTT  (needs --port)                          [opt-in]

Usage:
  python tools/test_all.py                      # everything that can run here
  python tools/test_all.py --offline            # no network stages
  python tools/test_all.py --port COM5          # also run hardware-in-the-loop
  python tools/test_all.py --only web,model     # selected stages

Python deps: pip install paho-mqtt pyserial onnxruntime numpy pillow
Node deps:   cd apps/web-dashboard && npm install
"""

from __future__ import annotations

import argparse
import importlib.util
import json
import os
import re
import shutil
import socket
import subprocess
import sys
import threading
import time
import traceback
import urllib.request
import uuid
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TOOLS = ROOT / "tools"
SIMS = TOOLS / "simulators"
FIRMWARE = ROOT / "firmware"
WEB = ROOT / "apps" / "web-dashboard"
ANDROID = ROOT / "apps" / "android"
MODEL_DIR = ROOT / "ml"

BROKER = os.getenv("MQTT_HOST", "broker.emqx.io")
BROKER_PORT = int(os.getenv("MQTT_PORT", "1883"))
STATUS_TOPIC = "elbahi-sd7x9/device/status"
AI_TOPIC = "elbahi-sd7x9/ai/result"
REPLY_TOPIC = "elbahi-sd7x9/device/reply"
HISTORY_TOPIC = "elbahi-sd7x9/history/data"
CMD_TOPIC = "elbahi-sd7x9/device/cmd"
UPLOAD_PREFIX = "elbahi-sd7x9/device/upload/"
STATES = ("normal", "rain", "flood", "fire")


class Skip(Exception):
    """Raised by a stage that cannot run in this environment."""


def check(cond: bool, msg: str) -> None:
    if not cond:
        raise AssertionError(msg)


def load_module(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def broker_reachable() -> bool:
    try:
        with socket.create_connection((BROKER, BROKER_PORT), timeout=5):
            return True
    except OSError:
        return False


def mqtt_client(name: str):
    try:
        import paho.mqtt.client as mqtt
    except ImportError:
        raise Skip("paho-mqtt not installed (pip install paho-mqtt)")
    client = mqtt.Client(
        mqtt.CallbackAPIVersion.VERSION2,
        client_id=f"agrisense-test-{name}-{uuid.uuid4().hex[:6]}",
        protocol=mqtt.MQTTv311,
    )
    connected = threading.Event()
    client.on_connect = lambda *_a, **_k: connected.set()
    client.connect(BROKER, BROKER_PORT, keepalive=60)
    client.loop_start()
    if not connected.wait(10):
        client.loop_stop()
        raise AssertionError(f"MQTT handshake with {BROKER}:{BROKER_PORT} timed out")
    return client


# --------------------------------------------------------------------------- stages

def stage_contract(_args) -> str:
    """Key names must match across firmware parser, firmware telemetry and emulator."""
    sensor_c = (FIRMWARE / "main" / "sensor_acq.c").read_text(encoding="utf-8")
    net_c = (FIRMWARE / "main" / "net_mqtt.c").read_text(encoding="utf-8")
    parsed = set(re.findall(r'update_\w+\(root,\s*"(\w+)"', sensor_c)) | {"state"}
    published = set(re.findall(r'add_(?:number|bool|float1)\(root,\s*"(\w+)"', net_c)) | {"state"}

    emu = load_module("pc_sensor_emulator", SIMS / "pc_sensor_emulator.py")
    emitted = set(emu.DEFAULT_METRICS)

    check(emitted == parsed,
          f"emulator keys {sorted(emitted ^ parsed)} not matched by firmware parser")
    check(parsed <= published,
          f"firmware parses but never publishes: {sorted(parsed - published)}")
    check("pump" in published, "firmware telemetry has no 'pump' field")

    for f in ("normal", "rain", "flood", "fire"):
        check(f'"{f}"' in sensor_c, f"firmware does not accept state '{f}'")
    check(STATUS_TOPIC in net_c and CMD_TOPIC in net_c, "firmware MQTT topics changed")
    ai_cpp = (FIRMWARE / "main" / "ai_farm_cls.cpp").read_text(encoding="utf-8")
    names = re.search(r"farm_cat_names\[\]\s*=\s*\{([^}]*)\}", ai_cpp).group(1)
    check(re.findall(r'"(\w+)"', names) == ["fire", "flood", "normal", "rain"],
          "firmware class order differs from training order fire/flood/normal/rain")
    check('"AI:"' in net_c and '"ai"' in sensor_c, "AI request not wired to MQTT and serial")
    check('"RESET"' in net_c, "firmware has no RESET command (Android voice 'reset the board')")
    # Uploaded images are classified from RAM only: no image commands, and
    # neither the MQTT nor the AI module may open files.
    ai_c = (FIRMWARE / "main" / "ai_farm_cls.cpp").read_text(encoding="utf-8")
    for removed in ('"IMAGES"', '"DELETE_IMG:"'):
        check(removed not in net_c, f"image storage command is back: {removed}")
    check("fopen" not in net_c and "fopen" not in ai_c, "MQTT/AI code writes or reads files (uploads must stay in RAM)")
    check("ai_request_jpeg" in net_c, "MQTT upload is not handed to the AI task")
    for key in ("ai_class", "ai_score", "ai_cmd"):
        check(f'"{key}"' in net_c, f"telemetry lacks {key}")
    for path in (WEB / ".env.example",
                 ANDROID / "app/src/main/java/com/example/smartdev/data/MqttConfig.kt",
                 SIMS / "esp32_mqtt_dashboard_simulator.py"):
        check(STATUS_TOPIC in path.read_text(encoding="utf-8"),
              f"{path.relative_to(ROOT)} does not use topic {STATUS_TOPIC}")
    return f"{len(published)} telemetry keys, topics and AI wiring consistent"


def stage_emulator(_args) -> str:
    emu = load_module("pc_sensor_emulator", SIMS / "pc_sensor_emulator.py")
    base = emu.DEFAULT_METRICS.copy()

    m = emu.parse_metrics('{"temp": 30.5, "state": "fire", "fire": true}', base)
    check(m["temp"] == 30.5 and m["state"] == "fire" and m["fire"] is True, "partial JSON")
    check(m["hum"] == base["hum"], "omitted fields must keep previous values")
    check(emu.parse_metrics("21 60", base)["hum"] == 60.0, "'<temp> <hum>' form")

    for bad in ('{"bogus": 1}', '{"temp": "hot"}', '{"soil_hum": 4.2}',
                '{"rain": 1}', '{"state": "storm"}', '{}', "1 2 3"):
        try:
            emu.parse_metrics(bad, base)
        except (ValueError, json.JSONDecodeError):
            continue
        raise AssertionError(f"accepted invalid input {bad!r}")

    started = time.monotonic()
    for _ in range(200):
        g = emu.generate_metrics(started, 18.0, 35.0)
        check(18.0 <= g["temp"] <= 35.0, "generated temp out of range")

    # The firmware drops serial lines >= 511 bytes (serial_line[512]).
    line = json.dumps({**base, "uptime": 4_294_967_295}, separators=(",", ":"))
    check(len(line) + 1 < 512, f"emulator line is {len(line)} bytes, firmware max is 510")
    return f"parser ok, longest line {len(line)} B"


def stage_simulator(_args) -> str:
    try:
        sim = load_module("dash_sim", SIMS / "esp32_mqtt_dashboard_simulator.py")
    except ImportError as e:
        raise Skip(f"{e} (pip install paho-mqtt)")
    for s in STATES:
        p = sim.state_payload(s, 10)
        check(p["state"] == s, f"{s}: state field")
        for flag in ("rain", "flood", "fire"):
            check(p[flag] == (flag == s), f"{s}: flag {flag}={p[flag]}")
    return "4 states"


def run_node_normalize(payloads: list[dict]) -> list[dict]:
    node = shutil.which("node")
    if not node:
        raise Skip("node not found")
    if not (WEB / "node_modules").is_dir():
        raise Skip("run 'npm install' in apps/web-dashboard/ first")
    script = (
        "const {normalize}=require('./server.js');"
        "let d='';process.stdin.on('data',c=>d+=c).on('end',()=>{"
        "process.stdout.write(JSON.stringify(JSON.parse(d).map(p=>normalize(p))));});"
    )
    out = subprocess.run([node, "-e", script], cwd=WEB, input=json.dumps(payloads),
                         capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=60)
    check(out.returncode == 0, f"node failed: {out.stderr.strip()}")
    return json.loads(out.stdout.strip().splitlines()[-1])


def stage_web(_args) -> str:
    try:
        sim = load_module("dash_sim", SIMS / "esp32_mqtt_dashboard_simulator.py")
        payloads = [sim.state_payload(s, 5) for s in STATES]
    except ImportError:
        payloads = [{"state": s, s: s != "normal"} for s in STATES]
    emu = load_module("pc_sensor_emulator", SIMS / "pc_sensor_emulator.py")
    firmware_like = {**emu.DEFAULT_METRICS, "pump": True}
    derived = [{"smoke_ppm": 150}, {"water_level": 85}, {"rain_mm": 0.5}, {"temp": 20}]

    res = run_node_normalize(payloads + [firmware_like] + derived)
    for s, r in zip(STATES, res):
        check(r["state"] == s.capitalize(), f"{s}: web state = {r['state']}")
    fw = res[4]
    check(fw["airTemperature"] == 24.5 and fw["soilHumidity"] == 42, "firmware fields")
    check(fw["pumpOn"] is True, "pump field not mapped to pumpOn")
    check([r["state"] for r in res[5:]] == ["Fire", "Flood", "Rain", "Normal"],
          "state derived from sensor values")

    # Command validation + history.csv row parsing used by the storage panel.
    script = (
        "const s=require('./server.js');const ok=(c)=>{try{return s.validateCommand(c)}catch(e){return 'ERR'}};"
        "process.stdout.write(JSON.stringify({cmds:['reset','AI:fire.jpg','IMAGES','DELETE_IMG:a.jpg',"
        "'AI:x.jpg','HISTORY:20','HISTORY:51'].map(ok),row:s.parseHistoryRow('125,42,24.5,55.0,1'),"
        "bad:s.parseHistoryRow('uptime_s,soil_pct,temp_c,hum_pct,pump_on')}))"
    )
    out = subprocess.run([shutil.which("node"), "-e", script], cwd=WEB, capture_output=True, text=True,
                         encoding="utf-8", errors="replace", timeout=60)
    check(out.returncode == 0, f"node failed: {out.stderr.strip()}")
    got = json.loads(out.stdout.strip().splitlines()[-1])
    check(got["cmds"] == ["RESET", "AI:fire.jpg", "ERR", "ERR", "ERR", "HISTORY:20", "ERR"],
          f"web command validation: {got['cmds']}")
    check(got["row"] == {"uptime_s": 125, "soil_pct": 42, "temp_c": 24.5, "hum_pct": 55, "pump_on": True}
          and got["bad"] is None, f"history row parsing: {got}")
    return f"{len(res)} payloads normalized, commands + history rows ok"


def stage_partitions(_args) -> str:
    defaults = (FIRMWARE / "sdkconfig.defaults").read_text(encoding="utf-8")
    check("CONFIG_PARTITION_TABLE_CUSTOM=y" in defaults,
          "sdkconfig.defaults does not enable partitions.csv")
    check("CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y" in defaults, "flash size not 16MB")
    rows = [
        [c.strip() for c in line.split(",")]
        for line in (FIRMWARE / "partitions.csv").read_text().splitlines()
        if line.strip() and not line.lstrip().startswith("#")
    ]
    end = 0
    names = {}
    for r in rows:
        off, size = int(r[3], 0), int(r[4], 0)
        check(off >= end, f"partition {r[0]} overlaps the previous one")
        end = off + size
        names[r[0]] = r
    check(end <= 16 * 1024 * 1024, f"partitions end at {end:#x}, beyond 16MB")
    check("storage" in names and names["storage"][2] == "spiffs",
          "no 'storage' spiffs partition")
    fs_c = (FIRMWARE / "main" / "flash_storage.c").read_text(encoding="utf-8")
    check('"storage"' in fs_c, "flash_storage.c partition label mismatch")
    app_size = int(names["factory"][4], 0)
    msg = f"app {app_size // 1024} KB, storage {int(names['storage'][4], 0) // 1024} KB"
    bin_path = FIRMWARE / "build" / "smartdevice_project.bin"
    if bin_path.exists():
        used = bin_path.stat().st_size
        check(used <= app_size, f"firmware {used} B does not fit the {app_size} B app partition")
        msg += f", firmware uses {used * 100 // app_size}%"
    return msg


def stage_model(_args) -> str:
    try:
        import numpy as np
        import onnxruntime as ort
        from PIL import Image
    except ImportError as e:
        raise Skip(f"{e.name} missing (pip install onnxruntime numpy pillow)")
    classes = ["fire", "flood", "normal", "rain"]
    sess = ort.InferenceSession(str(MODEL_DIR / "models" / "farm_cls.onnx"))
    name = sess.get_inputs()[0].name

    def predict(path: Path) -> str:
        im = Image.open(path).convert("RGB").resize((96, 96))
        x = (np.asarray(im, np.float32) / 255.0).transpose(2, 0, 1)[None]
        return classes[int(np.argmax(sess.run(None, {name: x})[0][0]))]

    val = [(p, p.parent.name) for p in sorted((MODEL_DIR / "dataset" / "val").glob("*/*.jpg"))]
    check(val, "dataset/val is empty")
    correct = sum(predict(p) == label for p, label in val)
    acc = correct / len(val)
    check(acc >= 0.9, f"val accuracy {acc:.0%} < 90%")

    fw_imgs = MODEL_DIR / "esp32-demo" / "main" / "test_images"
    for c in classes:
        got = predict(fw_imgs / f"{c}.jpg")
        check(got == c, f"firmware test image {c}.jpg predicted as {got}")

    # The firmware shrinks the decoded JPEG with a box filter (area_resize_rgb888
    # in ai_farm_cls.cpp) because ESP-DL's own resize is nearest-neighbour, which
    # loses the thin rain streaks (rain fell to ~64 %). Reproduce that resize.
    ai_cpp = (FIRMWARE / "main" / "ai_farm_cls.cpp").read_text(encoding="utf-8")
    check("area_resize_rgb888(rgb)" in ai_cpp, "firmware no longer box-filters images before the model")

    def firmware_resize(img: Image.Image, d: int = 96):
        a = np.asarray(img, np.int64)
        h, w = a.shape[:2]
        ii = np.zeros((h + 1, w + 1, 3), np.int64)
        ii[1:, 1:] = a.cumsum(0).cumsum(1)                      # integral image
        y0 = np.arange(d) * h // d; y1 = np.maximum(y0 + 1, ((np.arange(d) + 1) * h + d - 1) // d)
        x0 = np.arange(d) * w // d; x1 = np.maximum(x0 + 1, ((np.arange(d) + 1) * w + d - 1) // d)
        tot = ii[y1][:, x1] - ii[y0][:, x1] - ii[y1][:, x0] + ii[y0][:, x0]
        n = ((y1 - y0)[:, None] * (x1 - x0)[None, :])[..., None]
        return ((tot + n // 2) // n).astype(np.float32)

    per_class = {c: [0, 0] for c in classes}
    for p in sorted((MODEL_DIR / "dataset").glob("*/*/*.jpg")):
        x = (firmware_resize(Image.open(p).convert("RGB")) / 255.0).transpose(2, 0, 1)[None]
        got = classes[int(np.argmax(sess.run(None, {name: x})[0][0]))]
        per_class[p.parent.name][0] += got == p.parent.name
        per_class[p.parent.name][1] += 1
    for c, (ok, n) in per_class.items():
        check(ok / n >= 0.95, f"{c}: {ok}/{n} with the firmware's resize")
    fw_ok = sum(v[0] for v in per_class.values())
    fw_n = sum(v[1] for v in per_class.values())
    return f"val {correct}/{len(val)} ({acc:.0%}), firmware resize {fw_ok}/{fw_n}, test images ok"


def stage_android(_args) -> str:
    if not (shutil.which("java") or os.getenv("JAVA_HOME")):
        raise Skip("Java/JAVA_HOME not found (install JDK 17+ or Android Studio)")
    gradlew = ANDROID / ("gradlew.bat" if os.name == "nt" else "gradlew")
    out = subprocess.run([str(gradlew), "testDebugUnitTest", "--console=plain"],
                         cwd=ANDROID, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=1800)
    check(out.returncode == 0, "gradle unit tests failed:\n" + out.stdout[-3000:] + out.stderr[-2000:])
    return "StatusNormalizerTest + VoiceCommandParserTest passed"


def idf_command(*idf_args: str) -> tuple[list[str], dict]:
    """Command line that runs idf.py, activating ESP-IDF if needed."""
    env = {k: v for k, v in os.environ.items() if k not in ("MSYSTEM", "MSYSTEM_PREFIX")}
    idf = shutil.which("idf.py") or shutil.which("idf.py.exe")
    if os.getenv("IDF_PATH") and idf:
        return [idf, *idf_args], env
    # Windows installer (EIM): C:/Espressif/tools/Microsoft.v<ver>.PowerShell_profile.ps1
    tools = Path(os.getenv("IDF_TOOLS_PATH", "C:/Espressif/tools"))
    profiles = sorted(tools.glob("Microsoft.v*.PowerShell_profile.ps1")) if os.name == "nt" else []
    if not profiles:
        raise Skip("ESP-IDF not found (export it, or install with the Espressif installer)")
    quoted = " ".join(f"'{a}'" for a in idf_args)
    ps = f". '{profiles[-1]}' *> $null; idf.py {quoted}; exit $LASTEXITCODE"
    return ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-Command", ps], env


def stage_firmware(_args) -> str:
    if not (FIRMWARE / "sdkconfig").exists():
        cmd, env = idf_command("set-target", "esp32s3")
        subprocess.run(cmd, cwd=FIRMWARE, env=env, check=True, capture_output=True, timeout=900)
    cmd, env = idf_command("build")
    out = subprocess.run(cmd, cwd=FIRMWARE, env=env, capture_output=True, text=True,
                         encoding="utf-8", errors="replace", timeout=1800)
    check(out.returncode == 0, "idf.py build failed:\n" + out.stdout[-4000:] + out.stderr[-2000:])
    m = re.search(r"smartdevice_project\.bin binary size (0x[0-9a-f]+) bytes.*?\((\d+)%\)", out.stdout, re.S)
    return f"build ok, app {int(m.group(1), 16) // 1024} KB ({m.group(2)}% free)" if m else "build ok"


def stage_e2e(args) -> str:
    if args.offline:
        raise Skip("--offline")
    if not broker_reachable():
        raise Skip(f"{BROKER}:{BROKER_PORT} unreachable")
    node = shutil.which("node")
    if not node or not (WEB / "node_modules").is_dir():
        raise Skip("node / apps/web-dashboard node_modules missing")
    sim = load_module("dash_sim", SIMS / "esp32_mqtt_dashboard_simulator.py")

    topic = f"agrisense-test-{uuid.uuid4().hex[:10]}/device/status"  # never hits real dashboards
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        http_port = s.getsockname()[1]
    env = {**os.environ, "PORT": str(http_port), "MQTT_TELEMETRY_TOPIC": topic,
           "MQTT_HOST": BROKER, "MQTT_PORT": str(BROKER_PORT)}
    server = subprocess.Popen([node, "server.js"], cwd=WEB, env=env,
                              stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    base = f"http://127.0.0.1:{http_port}"

    def api(path: str) -> dict:
        with urllib.request.urlopen(base + path, timeout=3) as r:
            return json.loads(r.read())

    client = None
    try:
        deadline = time.time() + 20
        while True:
            try:
                if api("/api/health")["mqttConnected"]:
                    break
            except OSError:
                pass
            check(server.poll() is None, "web server exited early")
            check(time.time() < deadline, "web server never connected to MQTT")
            time.sleep(0.5)
        time.sleep(1)  # let the SUBACK land

        client = mqtt_client("e2e")
        for i, state in enumerate(STATES):
            payload = sim.state_payload(state, 1000 + i)
            client.publish(topic, json.dumps(payload), qos=1).wait_for_publish(5)
            deadline = time.time() + 10
            while True:
                st = api("/api/status")["status"]
                if st["uptime"] == 1000 + i:
                    break
                check(time.time() < deadline, f"{state}: telemetry never reached the web server")
                time.sleep(0.3)
            check(st["state"] == state.capitalize(), f"{state}: dashboard shows {st['state']}")
            check(state == "normal" or st[state] is True, f"{state}: alert flag not set")
        hist = api("/api/status")["history"]
        check(len(hist) == len(STATES), f"history has {len(hist)} rows, expected {len(STATES)}")
        return f"4 states round-tripped via {BROKER}"
    finally:
        if client:
            client.loop_stop()
            client.disconnect()
        server.terminate()
        try:
            server.wait(5)
        except subprocess.TimeoutExpired:
            server.kill()


def stage_hil(args) -> str:
    if not args.port:
        raise Skip("pass --port <COMx|/dev/ttyUSBx> with a flashed ESP32-S3 attached")
    if args.offline:
        raise Skip("--offline")
    try:
        import serial
    except ImportError:
        raise Skip("pyserial not installed (pip install pyserial)")
    emu = load_module("pc_sensor_emulator", SIMS / "pc_sensor_emulator.py")

    messages: list[tuple[str, dict]] = []  # (topic, payload) from the broker
    lock = threading.Condition()

    def on_message(_c, _u, msg):
        if msg.topic == HISTORY_TOPIC:
            data = {"row": msg.payload.decode(errors="replace")}  # CSV, not JSON
        else:
            try:
                data = json.loads(msg.payload)
            except ValueError:
                return
        with lock:
            messages.append((msg.topic, data))
            lock.notify_all()

    client = mqtt_client("hil")
    client.on_message = on_message
    client.subscribe([(STATUS_TOPIC, 1), (AI_TOPIC, 1), (REPLY_TOPIC, 1), (HISTORY_TOPIC, 1)])

    logs: list[str] = []
    stop = threading.Event()
    ser = serial.Serial()
    ser.port, ser.baudrate, ser.timeout = args.port, args.baud, 0.2
    ser.dtr = ser.rts = False  # do not hold the board in reset / boot mode
    ser.open()

    def reader():
        while not stop.is_set():
            try:
                line = ser.readline().decode(errors="ignore").strip()
            except serial.SerialException:
                return
            if line:
                logs.append(line)
                if args.verbose:
                    print(f"      [ESP32] {line}")

    def wait_for(pred, timeout, what, topic=STATUS_TOPIC):
        deadline = time.time() + timeout
        with lock:
            start = len(messages)
            while True:
                for tp, data in messages[start:]:
                    if tp == topic and pred(data):
                        return data
                start = len(messages)
                left = deadline - time.time()
                if left <= 0:
                    last = next((d for tp, d in reversed(messages) if tp == topic), None)
                    raise AssertionError(f"{what}: nothing matching on {topic} in {timeout}s (last: {last})")
                lock.wait(left)

    def wait_log(text, timeout):
        deadline = time.time() + timeout
        while time.time() < deadline:
            if any(text in line for line in logs):
                return True
            time.sleep(0.2)
        return False

    def wait_log_after(index, text, timeout):
        deadline = time.time() + timeout
        while time.time() < deadline:
            if any(text in line for line in logs[index:]):
                return True
            time.sleep(0.2)
        return False

    def send(obj):
        ser.write((json.dumps(obj, separators=(",", ":")) + "\n").encode())

    t = threading.Thread(target=reader, daemon=True)
    t.start()
    results = []
    try:
        # 1. Reset via EN (RTS) so the boot log (SPIFFS mount, model load) is captured.
        ser.rts = True
        time.sleep(0.15)
        ser.rts = False
        wait_for(lambda _d: True, 90, "boot + Wi-Fi + MQTT")
        has_console = bool(logs)
        if has_console:
            boot = "\n".join(logs)
            check("SPIFFS mount failed" not in boot, "SPIFFS mount failed at boot")
            check("SPIFFS mounted" in boot, "no 'SPIFFS mounted' in boot log")
            check(wait_log("Farm classifier ready", 30), "AI model did not load (no 'Farm classifier ready')")
            check(not any("Guru Meditation" in l or "abort()" in l for l in logs), "ESP32 crashed")
            results.append("boot: SPIFFS + model ok")

        # 2. Serial sensor emulator -> ESP32 -> MQTT telemetry, every state.
        for i, state in enumerate(STATES):
            m = {**emu.DEFAULT_METRICS, "rain": state == "rain", "flood": state == "flood",
                 "fire": state == "fire", "state": state, "temp": round(20.3 + i, 1),
                 "uptime": 5000 + i}
            send(m)
            got = wait_for(lambda x, m=m: x.get("uptime") == m["uptime"], 20, f"serial->{state}")
            check(got.get("state") == state, f"{state}: ESP32 published state {got.get('state')}")
            check(abs(got.get("temp", -99) - m["temp"]) < 0.05, f"{state}: temp {got.get('temp')}")
            check(state == "normal" or got.get(state) is True, f"{state}: flag missing")
        results.append("4 serial states")

        # 3. On-device AI on every demo image (serial request) -> result + action.
        expected = {"fire": ("START_IRRIGATION", True), "flood": ("EMERGENCY_STOP", False),
                    "rain": ("STOP_IRRIGATION", False), "normal": ("NONE", False)}
        times = []
        for cls in ("fire", "flood", "rain", "normal"):
            img = f"{cls}.jpg"
            send({"ai": img})
            res = wait_for(lambda d, img=img: d.get("image") == img, 30, f"AI {img}", AI_TOPIC)
            check("error" not in res, f"AI {img}: {res.get('error')}")
            check(res["class"] == cls, f"AI {img}: predicted {res['class']} ({res['score']:.0%})")
            order, pump = expected[cls]
            check(res["executed_order"] == order, f"AI {img}: order {res['executed_order']}")
            tel = wait_for(lambda d, cls=cls: d.get("ai_class") == cls, 15, f"telemetry after {img}")
            check(tel.get("state") == cls and tel.get("ai_cmd") == order, f"{img}: telemetry {tel}")
            check(tel.get("pump") is pump, f"{img}: pump={tel.get('pump')}, expected {pump}")
            times.append(res["ms"])
        results.append(f"AI 4/4 correct ({min(times)}-{max(times)} ms)")

        # 4. AI via MQTT command, plus rejected / missing images.
        client.publish(CMD_TOPIC, "AI:rain.jpg", qos=1).wait_for_publish(5)
        res = wait_for(lambda d: d.get("image") == "rain.jpg", 30, "MQTT AI:rain.jpg", AI_TOPIC)
        check(res.get("class") == "rain", f"MQTT AI:rain.jpg -> {res}")
        for bad, err in (("../x.jpg", "invalid_filename"), ("missing.jpg", "file_not_found")):
            client.publish(CMD_TOPIC, f"AI:{bad}", qos=1).wait_for_publish(5)
            res = wait_for(lambda d, bad=bad: d.get("image") == bad, 30, f"AI:{bad}", AI_TOPIC)
            check(res.get("error") == err, f"AI:{bad} -> {res}")
        results.append("MQTT AI + bad input")

        # 5. Storage: SPIFFS info + history.csv, NVS config.
        def command(c):
            client.publish(CMD_TOPIC, c, qos=1).wait_for_publish(5)

        def reply(cmd_name, timeout=20):
            return wait_for(lambda d: d.get("cmd") == cmd_name, timeout, cmd_name, REPLY_TOPIC)

        def after(fn):
            """Run fn() and return the messages published after it (by index)."""
            with lock:
                mark = len(messages)
            fn()
            return mark

        command("STORAGE_INFO")
        info = reply("storage_info")
        check(info.get("mounted") is True, f"SPIFFS not mounted: {info}")
        check(info["history_rows"] > 0, "history.csv has no rows")

        mark = after(lambda: command("HISTORY:3"))
        deadline = time.time() + 20
        while True:
            with lock:
                rows = [d["row"] for tp, d in messages[mark:] if tp == HISTORY_TOPIC]
            if len(rows) >= 3 or time.time() > deadline:
                break
            time.sleep(0.2)
        check(len(rows) == 3 and all(r.count(",") == 4 for r in rows), f"history rows: {rows}")

        command("CFG?")
        cfg = reply("config")
        command('CFG:{"soil_min":500}')
        check(reply("config").get("error") == "out_of_range", "config range not checked")
        restore = {k: cfg[k] for k in ("soil_min", "temp_max", "period")}
        command("CFG:" + json.dumps(restore))
        saved = reply("config")
        check(all(saved[k] == v for k, v in restore.items()), f"config round-trip: {saved}")
        check("images" not in info, f"firmware still reports stored images: {info}")

        # Upload a JPEG: classified from RAM, never written to SPIFFS.
        img = MODEL_DIR / "dataset" / "val" / "rain" / "rain_007.jpg"  # was misread as normal before the box-filter fix
        name = "hil_rain.jpg"
        client.publish(UPLOAD_PREFIX + name, img.read_bytes(), qos=1).wait_for_publish(10)
        up = wait_for(lambda d: d.get("cmd") == "upload" and d.get("image") == name, 30, "upload", REPLY_TOPIC)
        check(up.get("ok") is True and up.get("stored") == "ram" and up.get("bytes") == img.stat().st_size,
              f"upload: {up}")
        res = wait_for(lambda d: d.get("image") == name, 30, f"AI {name}", AI_TOPIC)
        check(res.get("source") == "ram" and res.get("class") == "rain", f"AI on uploaded image: {res}")
        command("STORAGE_INFO")
        after_up = reply("storage_info")
        grew = after_up["used"] - info["used"]
        check(grew < img.stat().st_size // 2, f"SPIFFS grew {grew} B after an upload: image was stored")
        client.publish(UPLOAD_PREFIX + "bad$name.jpg", b"x", qos=1).wait_for_publish(5)
        bad = wait_for(lambda d: d.get("cmd") == "upload" and d.get("image") == "bad$name.jpg",
                       20, "bad upload", REPLY_TOPIC)
        check(bad.get("error") == "invalid_filename", f"bad upload name accepted: {bad}")
        results.append(f"RAM upload ({res['class']} {res['score']:.0%}, SPIFFS +{grew} B)")
        results.append(f"storage ({info['history_rows']} history rows, NVS config)")

        # 6. MQTT pump commands (override every automatic rule).
        for cmd, want in (("PUMP_ON", True), ("PUMP_OFF", False)):
            client.publish(CMD_TOPIC, cmd, qos=1).wait_for_publish(5)
            got = wait_for(lambda x, want=want: x.get("pump") is want, 20, cmd)
            check(got["pump"] is want, cmd)
        results.append("pump commands")

        # 7. RESET over MQTT (Android voice "reset the board"): ack, reboot, back online.
        boot_mark = len(logs)
        command("RESET")
        check(reply("reset").get("ok") is True, "RESET not acknowledged")
        if has_console:
            check(wait_log_after(boot_mark, "Boot #", 30), "no boot log after RESET")
        else:
            time.sleep(3)  # let the reboot start before looking for fresh telemetry
        wait_for(lambda _d: True, 90, "telemetry after RESET")
        results.append("RESET reboots the board")

        if has_console:
            check(not any("Guru Meditation" in l or "abort()" in l for l in logs), "ESP32 crashed")
        else:
            results.append("no console logs on this port")
        return ", ".join(results)
    finally:
        # Leave the board in a clean state: reboot clears the MQTT pump override.
        try:
            ser.rts = True
            time.sleep(0.15)
            ser.rts = False
        except Exception:  # noqa: BLE001
            pass
        stop.set()
        ser.close()
        client.loop_stop()
        client.disconnect()


STAGES = {
    "contract": stage_contract,
    "emulator": stage_emulator,
    "simulator": stage_simulator,
    "web": stage_web,
    "partitions": stage_partitions,
    "model": stage_model,
    "android": stage_android,
    "firmware": stage_firmware,
    "e2e": stage_e2e,
    "hil": stage_hil,
}


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--only", help="comma-separated stages: " + ",".join(STAGES))
    ap.add_argument("--offline", action="store_true", help="skip stages that need the MQTT broker")
    ap.add_argument("--port", help="ESP32 serial port for the hardware-in-the-loop stage")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("-v", "--verbose", action="store_true", help="show tracebacks and ESP32 logs")
    args = ap.parse_args()

    selected = args.only.split(",") if args.only else list(STAGES)
    unknown = [s for s in selected if s not in STAGES]
    if unknown:
        ap.error(f"unknown stage(s): {', '.join(unknown)}")

    results = []
    for name in selected:
        t0 = time.time()
        try:
            detail, status = STAGES[name](args), "PASS"
        except Skip as e:
            detail, status = str(e), "SKIP"
        except Exception as e:  # noqa: BLE001 - report every failure, keep going
            detail, status = f"{type(e).__name__}: {e}", "FAIL"
            if args.verbose:
                traceback.print_exc()
        results.append(status)
        print(f"[ {status} ] {name:<10} {detail}  ({time.time() - t0:.1f}s)")

    p, f, s = (results.count(x) for x in ("PASS", "FAIL", "SKIP"))
    print(f"\n{p} passed, {f} failed, {s} skipped")
    return 1 if f else 0


if __name__ == "__main__":
    sys.exit(main())
