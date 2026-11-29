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
  "TELEMETRY", "STORAGE_INFO", "IMAGES", "CFG?",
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

  let match = command.match(/^(AI|DELETE_IMG):([A-Za-z0-9_.-]{1,40}\.jpg)$/i);
  if (match) return `${match[1].toUpperCase()}:${match[2]}`;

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
    mqttClient.subscribe([telemetryTopic, replyTopic, aiTopic], { qos: 1 }, (error) => {
      if (error) console.error("MQTT subscription failed:", error.message);
    });
    publishEvent({ mqttConnected: true, status });
    console.log(`Connected to MQTT and subscribed to ${telemetryTopic}, ${replyTopic}, ${aiTopic}`);
  });

  mqttClient.on("message", (topic, message) => {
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

module.exports = { normalize, determineState, validateCommand, app, start };
