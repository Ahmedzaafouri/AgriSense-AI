const express = require("express");
const mqtt = require("mqtt");
const path = require("path");
require("dotenv").config({ path: path.join(__dirname, ".env") });

const app = express();
app.use(express.json());
app.use(express.static(path.join(__dirname, "public")));

const port = Number(process.env.PORT || 3000);
const telemetryTopic = process.env.MQTT_TELEMETRY_TOPIC || "elbahi-sd7x9/device/status";
const commandTopic = process.env.MQTT_COMMAND_TOPIC || "elbahi-sd7x9/device/cmd";
const replyTopic = process.env.MQTT_REPLY_TOPIC || "elbahi-sd7x9/device/reply";
const aiTopic = process.env.MQTT_AI_TOPIC || "elbahi-sd7x9/ai/result";
const historyTopic = process.env.MQTT_HISTORY_TOPIC || "elbahi-sd7x9/history/data";

const initialStatus = {
  airTemperature: null,
  airHumidity: null,
  soilTemperature: null,
  soilHumidity: null,
  rain: false,
  flood: false,
  fire: false,
  state: "Waiting",
  battery: null,
  light: null,
  pressure: null,
  co2: null,
  windSpeed: null,
  uptime: null,
  pumpOn: null,
  relayOn: null,
  led: null,
  lastUpdate: null,
};

let status = { ...initialStatus };
let mqttClient = null;
let history = [];
const subscribers = new Set();

function numberFrom(payload, names) {
  for (const name of names) {
    if (payload[name] !== undefined && payload[name] !== null && payload[name] !== "") {
      const value = Number(payload[name]);
      if (Number.isFinite(value)) return value;
    }
  }
  return null;
}

function booleanFrom(payload, names) {
  for (const name of names) {
    if (payload[name] !== undefined && payload[name] !== null) {
      if (typeof payload[name] === "boolean") return payload[name];
      const value = String(payload[name]).toLowerCase();
      if (["1", "true", "on", "yes", "detected"].includes(value)) return true;
      if (["0", "false", "off", "no", "clear"].includes(value)) return false;
    }
  }
  return null;
}

function determineState(payload, normalized) {
  if (payload.state || payload.status) {
    const reported = String(payload.state || payload.status).trim().toLowerCase();
    const states = {
      fire: "Fire",
      flood: "Flood",
      rain: "Rain",
      normal: "Normal",
    };
    if (states[reported]) return states[reported];
    return "Normal";
  }
  if (normalized.fire) return "Fire";
  if (normalized.flood) return "Flood";
  if (normalized.rain) return "Rain";
  return "Normal";
}

function normalize(payload) {
  const airTemperature = numberFrom(payload, ["temp", "temperature", "air_temperature", "airTemp"]);
  const airHumidity = numberFrom(payload, ["hum", "humidity", "air_humidity", "airHum"]);
  const soilTemperature = numberFrom(payload, ["soil_temp", "soilTemperature", "earth_temp"]);
  const soilHumidity = numberFrom(payload, ["soil_hum", "soilHumidity", "earth_hum", "soil_pct", "moisture"]);
  const rain = booleanFrom(payload, ["rain", "raining", "rain_detected"]);
  const flood = booleanFrom(payload, ["flood", "flooding", "flood_detected", "water_flood"]);
  const fire = booleanFrom(payload, ["fire", "flame", "fire_detected"]);
  const rainValue = numberFrom(payload, ["rain_mm", "rainfall"]);
  const floodLevel = numberFrom(payload, ["water_level", "flood_level", "waterLevel"]);
  const smoke = numberFrom(payload, ["smoke", "smoke_ppm"]);

  const normalized = {
    airTemperature,
    airHumidity,
    soilTemperature,
    soilHumidity,
    rain: rain === true || (rainValue !== null && rainValue > 0),
    flood: flood === true || (floodLevel !== null && floodLevel >= 80),
    fire: fire === true || (smoke !== null && smoke > 100),
    battery: numberFrom(payload, ["battery", "battery_pct", "batteryPercent", "voltage"]),
    light: numberFrom(payload, ["light", "light_lux", "lux", "illumination"]),
    pressure: numberFrom(payload, ["pressure", "pressure_hpa"]),
    co2: numberFrom(payload, ["co2", "co2_ppm"]),
    windSpeed: numberFrom(payload, ["wind", "wind_speed", "windSpeed"]),
    uptime: numberFrom(payload, ["uptime", "uptime_seconds"]),
    pumpOn: booleanFrom(payload, ["pump", "pump_on", "irrigation"]),
    relayOn: booleanFrom(payload, ["relay", "relay_on"]),
    led: payload.led || payload.led_state || null,
  };
  normalized.state = determineState(payload, normalized);
  normalized.lastUpdate = new Date().toISOString();
  return normalized;
}

// Commands understood by firmware/main/net_mqtt.c handle_command().
const SIMPLE_COMMANDS = new Set([
  "LED_ON", "LED_OFF", "PUMP_ON", "PUMP_OFF", "AUTO",
  "TELEMETRY", "STORAGE_INFO", "CFG?", "RESET",
]);
const CFG_LIMITS = { soil_min: [0, 100], temp_max: [-20, 80], period: [1, 3600] };

/** Returns the command to publish, or throws an Error with a user-facing message. */
function validateCommand(raw) {
  if (typeof raw !== "string") throw new Error("command must be a string");
  const command = raw.trim();
  if (!command) throw new Error("command is empty");
  if (command.length > 200) throw new Error("command is too long");
  const upper = command.toUpperCase();
  if (SIMPLE_COMMANDS.has(upper)) return upper;

  let match = command.match(/^AI:(fire|flood|normal|rain)\.jpg$/i);
  if (match) return `AI:${match[1].toLowerCase()}.jpg`;

  match = command.match(/^HISTORY:(\d{1,2})$/i);
  if (match) {
    const n = Number(match[1]);
    if (n < 1 || n > 50) throw new Error("HISTORY count must be 1-50");
    return `HISTORY:${n}`;
  }

  if (/^CFG:/i.test(command)) {
    let cfg;
    try {
      cfg = JSON.parse(command.slice(4));
    } catch {
      throw new Error("CFG: expects JSON, e.g. CFG:{\"soil_min\":40}");
    }
    if (!cfg || typeof cfg !== "object" || Array.isArray(cfg) || !Object.keys(cfg).length) {
      throw new Error("CFG: expects a JSON object");
    }
    for (const [key, value] of Object.entries(cfg)) {
      const limits = CFG_LIMITS[key];
      if (!limits) throw new Error(`unknown setting "${key}" (soil_min, temp_max, period)`);
      if (typeof value !== "number" || value < limits[0] || value > limits[1]) {
        throw new Error(`${key} must be a number between ${limits[0]} and ${limits[1]}`);
      }
    }
    return `CFG:${JSON.stringify(cfg)}`;
  }
  throw new Error(`unknown command "${command}"`);
}

// ---------- Storage requests (request -> wait for the device's answer) ----------
// The firmware answers STORAGE_INFO / CFG? on device/reply and HISTORY:n with
// one CSV row per message on history/data. These requests are awaited here, on
// the server, so the browser gets one JSON answer instead of having to pick the
// replies out of the live telemetry stream. Requests run one at a time so two
// HISTORY reads can never interleave their rows.
const listeners = new Set();
let deviceQueue = Promise.resolve();

function onDeviceMessage(topic, text) {
  for (const listener of [...listeners]) listener(topic, text);
}

function publishCommand(command) {
  return new Promise((resolve, reject) => {
    if (mqttClient?.connected !== true) return reject(Object.assign(new Error("MQTT broker not connected"), { status: 503 }));
    mqttClient.publish(commandTopic, command, { qos: 1 }, (error) => (error ? reject(error) : resolve()));
  });
}

/**
 * Publish `command`, feed every device message to `collect(topic, text)` until it
 * returns a result (not undefined). `idleMs`: also finish with `onIdle()` once
 * messages stop arriving for that long (HISTORY has no end marker).
 */
function deviceRequest(command, collect, { timeoutMs = 8000, idleMs = 0, onIdle } = {}) {
  const run = () => new Promise((resolve, reject) => {
    let idleTimer;
    const finish = (fn, value) => {
      listeners.delete(listener);
      clearTimeout(timer);
      clearTimeout(idleTimer);
      fn(value);
    };
    const listener = (topic, text) => {
      const result = collect(topic, text);
      if (result !== undefined) return finish(resolve, result);
      if (idleMs && onIdle) {
        clearTimeout(idleTimer);
        idleTimer = setTimeout(() => finish(resolve, onIdle()), idleMs);
      }
    };
    const timer = setTimeout(() => {
      const fallback = onIdle && onIdle();
      if (fallback && fallback.rows && fallback.rows.length) return finish(resolve, fallback);
      finish(reject, Object.assign(new Error(`no answer from the ESP32 to ${command}`), { status: 504 }));
    }, timeoutMs);
    listeners.add(listener);
    publishCommand(command).catch((error) => finish(reject, error));
  });
  const result = deviceQueue.then(run, run);
  deviceQueue = result.catch(() => {});
  return result;
}

function replyFor(cmdName) {
  return (topic, text) => {
    if (topic !== replyTopic) return undefined;
    try {
      const data = JSON.parse(text);
      return data.cmd === cmdName ? data : undefined;
    } catch {
      return undefined;
    }
  };
}

const HISTORY_COLUMNS = ["uptime_s", "soil_pct", "temp_c", "hum_pct", "pump_on"];

/** "123,42,24.5,55.0,1" -> {uptime_s:123, soil_pct:42, temp_c:24.5, hum_pct:55, pump_on:true} */
function parseHistoryRow(text) {
  const cells = text.trim().split(",");
  if (cells.length !== HISTORY_COLUMNS.length) return null;
  const values = cells.map(Number);
  if (values.some((v) => !Number.isFinite(v))) return null;
  const [uptime_s, soil_pct, temp_c, hum_pct, pump] = values;
  return { uptime_s, soil_pct, temp_c, hum_pct, pump_on: pump === 1 };
}

function readHistory(n) {
  const rows = [];
  return deviceRequest(`HISTORY:${n}`, (topic, text) => {
    if (topic !== historyTopic) return undefined;
    const row = parseHistoryRow(text);
    if (row) rows.push(row);
    return rows.length >= n ? { requested: n, rows } : undefined;
  }, { timeoutMs: 10000, idleMs: 1500, onIdle: () => ({ requested: n, rows }) });
}

function sendApiError(res, error) {
  res.status(error.status || 502).json({ ok: false, error: error.message });
}

app.get("/api/storage/info", (_req, res) => {
  deviceRequest("STORAGE_INFO", replyFor("storage_info"))
    .then((info) => res.json({ ok: true, info }))
    .catch((error) => sendApiError(res, error));
});

app.get("/api/storage/config", (_req, res) => {
  deviceRequest("CFG?", replyFor("config"))
    .then((config) => res.json({ ok: true, config }))
    .catch((error) => sendApiError(res, error));
});

app.get("/api/storage/history", (req, res) => {
  const n = Number(req.query.n ?? 10);
  if (!Number.isInteger(n) || n < 1 || n > 50) {
    return res.status(400).json({ ok: false, error: "n must be a whole number from 1 to 50" });
  }
  readHistory(n)
    .then((result) => res.json({ ok: true, ...result }))
    .catch((error) => sendApiError(res, error));
});

function publishEvent(event) {
  const line = `data: ${JSON.stringify(event)}\n\n`;
  for (const subscriber of subscribers) subscriber.write(line);
}

app.get("/api/status", (_req, res) => {
  res.json({ mqttConnected: mqttClient?.connected === true, status, history });
});

app.get("/api/events", (req, res) => {
  res.writeHead(200, {
    "Content-Type": "text/event-stream",
    "Cache-Control": "no-cache",
    Connection: "keep-alive",
  });
  res.write(`data: ${JSON.stringify({ mqttConnected: mqttClient?.connected === true, status })}\n\n`);
  subscribers.add(res);
  req.on("close", () => subscribers.delete(res));
});

app.post("/api/command", (req, res) => {
  let command;
  try {
    command = validateCommand(req.body?.command);
  } catch (error) {
    return res.status(400).json({ ok: false, error: error.message });
  }
  if (mqttClient?.connected !== true) {
    return res.status(503).json({ ok: false, error: "MQTT broker not connected" });
  }
  mqttClient.publish(commandTopic, command, { qos: 1 }, (error) => {
    if (error) return res.status(502).json({ ok: false, error: error.message });
    console.log(`Sent command ${command} on ${commandTopic}`);
    res.json({ ok: true, command, topic: commandTopic });
  });
});

app.get("/api/health", (_req, res) => {
  res.json({ ok: true, mqttConnected: mqttClient?.connected === true });
});

const mqttOptions = {
  clientId: `agrisense-web-${process.pid}-${Date.now()}`,
  username: process.env.MQTT_USERNAME || "web",
  password: process.env.MQTT_PASSWORD || "web1234",
  protocolVersion: 4,
  clean: true,
  reconnectPeriod: 3000,
};

function start() {
  const host = process.env.MQTT_HOST || "broker.emqx.io";
  const mqttPort = Number(process.env.MQTT_PORT || 1883);
  const protocol = process.env.MQTT_PROTOCOL || "mqtt";
  mqttClient = mqtt.connect(`${protocol}://${host}:${mqttPort}`, mqttOptions);

  mqttClient.on("connect", () => {
    const topics = [telemetryTopic, replyTopic, aiTopic, historyTopic];
    mqttClient.subscribe(topics, { qos: 1 }, (error) => {
      if (error) console.error("MQTT subscription failed:", error.message);
    });
    publishEvent({ mqttConnected: true, status });
    console.log(`Connected to MQTT and subscribed to ${topics.join(", ")}`);
  });

  mqttClient.on("message", (topic, message) => {
    onDeviceMessage(topic, message.toString());
    if (topic === historyTopic) return; // rows are delivered by /api/storage/history
    if (topic === replyTopic || topic === aiTopic) {
      publishEvent({
        deviceMessage: {
          kind: topic === aiTopic ? "ai" : "reply",
          payload: message.toString().slice(0, 2000),
          at: new Date().toISOString(),
        },
      });
      return;
    }
    if (topic !== telemetryTopic) return;
    try {
      const payload = JSON.parse(message.toString());
      status = normalize(payload);
      history.push({ ...status });
      if (history.length > 100) history.shift();
      publishEvent({ mqttConnected: true, status, history });
    } catch (error) {
      console.error("Invalid MQTT JSON:", error.message);
    }
  });

  mqttClient.on("reconnect", () => publishEvent({ mqttConnected: false, status }));
  mqttClient.on("close", () => publishEvent({ mqttConnected: false, status }));
  mqttClient.on("error", (error) => console.error("MQTT error:", error.message));

  app.listen(port, () => {
    console.log(`AgriSense dashboard listening at http://localhost:${port}`);
  });
}

if (require.main === module) start();

module.exports = { normalize, determineState, validateCommand, parseHistoryRow, app, start };
