const express = require("express");
const mqtt = require("mqtt");
const path = require("path");
require("dotenv").config({ path: path.join(__dirname, ".env") });

const app = express();
app.use(express.json());
app.use(express.static(path.join(__dirname, "public")));

const port = Number(process.env.PORT || 3000);
const telemetryTopic = process.env.MQTT_TELEMETRY_TOPIC || "esp32/data";
const commandTopic = process.env.MQTT_COMMAND_TOPIC || "esp32/cmd";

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
    const reported = String(payload.state || payload.status).trim();
    if (reported) return reported;
  }
  if (normalized.fire) return "Fire";
  if (normalized.flood) return "Flood";
  if (normalized.rain) return "Raining";
  if (normalized.airTemperature !== null && normalized.airTemperature >= 40) return "Extreme Heat";
  if (normalized.soilHumidity !== null && normalized.soilHumidity < 20) return "Dry Soil";
  if (normalized.airTemperature !== null && normalized.airTemperature < 5) return "Cold";
  if (normalized.airHumidity !== null && normalized.airHumidity > 90) return "High Humidity";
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
  const command = String(req.body.command || "").trim();
  if (!["LED_ON", "LED_OFF", "PUMP_ON", "PUMP_OFF"].includes(command)) {
    return res.status(400).json({ error: "Invalid command" });
  }
  if (!mqttClient?.connected) {
    return res.status(503).json({ error: "MQTT is not connected" });
  }
  mqttClient.publish(commandTopic, command, { qos: 1 }, (error) => {
    if (error) return res.status(502).json({ error: "Failed to publish command" });
    res.json({ ok: true, command });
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

const host = process.env.MQTT_HOST || "w771dd21.al.euc1.emqxsl.com";
const mqttPort = Number(process.env.MQTT_PORT || 8883);
const protocol = process.env.MQTT_PROTOCOL || "mqtts";
const mqttClient = mqtt.connect(`${protocol}://${host}:${mqttPort}`, mqttOptions);

mqttClient.on("connect", () => {
  mqttClient.subscribe(telemetryTopic, { qos: 1 }, (error) => {
    if (error) console.error("MQTT subscription failed:", error.message);
  });
  publishEvent({ mqttConnected: true, status });
  console.log(`Connected to MQTT and subscribed to ${telemetryTopic}`);
});

mqttClient.on("message", (_topic, message) => {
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
