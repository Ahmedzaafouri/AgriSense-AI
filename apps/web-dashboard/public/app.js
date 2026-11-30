const elements = {
  airTemperature: document.getElementById("airTemperature"),
  airHumidity: document.getElementById("airHumidity"),
  soilTemperature: document.getElementById("soilTemperature"),
  soilHumidity: document.getElementById("soilHumidity"),
  battery: document.getElementById("battery"),
  light: document.getElementById("light"),
  pressure: document.getElementById("pressure"),
  co2: document.getElementById("co2"),
  windSpeed: document.getElementById("windSpeed"),
  temperatureHint: document.getElementById("temperatureHint"),
  humidityHint: document.getElementById("humidityHint"),
  uptime: document.getElementById("uptime"),
  stateValue: document.getElementById("stateValue"),
  rainBadge: document.getElementById("rainBadge"),
  fireBadge: document.getElementById("fireBadge"),
  statusBanner: document.getElementById("statusBanner"),
  connectionDot: document.getElementById("connectionDot"),
  connectionText: document.getElementById("connectionText"),
  lastUpdate: document.getElementById("lastUpdate"),
};

let history = [];
let currentState = "waiting";
const reduceMotion = matchMedia("(prefers-reduced-motion: reduce)");
const STATE_COLORS = { normal: "#79bd43", rain: "#4f87a6", flood: "#2a8c94", fire: "#dc6942", waiting: "#79bd43" };

document.querySelectorAll(".metric").forEach((card, index) => card.style.setProperty("--i", index));

// Count the number up/down to its new value and pulse the card when it changes.
function displayValue(element, value, digits = 1) {
  if (value === null || value === undefined) {
    element.textContent = "--";
    element._value = null;
    return;
  }
  const to = Number(value);
  const from = element._value ?? to;
  element._value = to;
  cancelAnimationFrame(element._raf);
  if (from === to || reduceMotion.matches) {
    element.textContent = to.toFixed(digits);
    return;
  }
  const card = element.closest(".metric");
  card.classList.remove("bump");
  void card.offsetWidth;
  card.classList.add("bump");
  const start = performance.now();
  const tick = (now) => {
    const k = Math.min(1, (now - start) / 700);
    const eased = 1 - Math.pow(1 - k, 3);
    element.textContent = (from + (to - from) * eased).toFixed(digits);
    if (k < 1) element._raf = requestAnimationFrame(tick);
  };
  element._raf = requestAnimationFrame(tick);
}

function applyState(state) {
  const next = ["normal", "rain", "flood", "fire"].includes(state) ? state : "waiting";
  if (next === currentState) return;
  currentState = next;
  document.body.dataset.state = next;
  document.title = next === "waiting" ? "AgriSense Dashboard" : `${next[0].toUpperCase()}${next.slice(1)} · AgriSense Dashboard`;
  elements.stateValue.classList.remove("pop");
  void elements.stateValue.offsetWidth;
  elements.stateValue.classList.add("pop");
  window.AgriFX?.setMode(next);
}

function drawChart() {
  const canvas = document.getElementById("historyChart");
  const rect = canvas.getBoundingClientRect();
  const ratio = window.devicePixelRatio || 1;
  canvas.width = rect.width * ratio;
  canvas.height = rect.height * ratio;
  const ctx = canvas.getContext("2d");
  ctx.scale(ratio, ratio);
  ctx.clearRect(0, 0, rect.width, rect.height);

  const values = history.map((item) => item.airTemperature).filter((value) => value !== null);
  ctx.strokeStyle = "#dce6de";
  ctx.lineWidth = 1;
  for (let i = 1; i < 4; i++) {
    const y = rect.height * i / 4;
    ctx.beginPath();
    ctx.moveTo(0, y);
    ctx.lineTo(rect.width, y);
    ctx.stroke();
  }
  if (values.length < 2) return;

  const min = Math.min(...values) - 2;
  const max = Math.max(...values) + 2;
  const color = STATE_COLORS[currentState];
  const points = values.map((value, index) => [
    index * rect.width / (values.length - 1),
    rect.height - ((value - min) / (max - min || 1)) * (rect.height - 16) - 8,
  ]);

  ctx.beginPath();
  points.forEach(([x, y], index) => (index === 0 ? ctx.moveTo(x, y) : ctx.lineTo(x, y)));
  ctx.strokeStyle = color;
  ctx.lineWidth = 3;
  ctx.lineJoin = "round";
  ctx.stroke();

  const fill = ctx.createLinearGradient(0, 0, 0, rect.height);
  fill.addColorStop(0, `${color}55`);
  fill.addColorStop(1, `${color}00`);
  ctx.lineTo(rect.width, rect.height);
  ctx.lineTo(0, rect.height);
  ctx.closePath();
  ctx.fillStyle = fill;
  ctx.fill();

  const [lastX, lastY] = points[points.length - 1];
  ctx.fillStyle = color;
  ctx.beginPath();
  ctx.arc(lastX - 4, lastY, 5, 0, Math.PI * 2);
  ctx.fill();
}

function hint(value, low, high, lowText, highText, okText) {
  if (value === null || value === undefined) return "Waiting for sensor data";
  return value < low ? lowText : value > high ? highText : okText;
}

function renderStatus(status, mqttConnected) {
  displayValue(elements.airTemperature, status.airTemperature);
  displayValue(elements.airHumidity, status.airHumidity);
  displayValue(elements.soilTemperature, status.soilTemperature);
  displayValue(elements.soilHumidity, status.soilHumidity);
  displayValue(elements.battery, status.battery);
  displayValue(elements.light, status.light, 0);
  displayValue(elements.pressure, status.pressure);
  displayValue(elements.co2, status.co2, 0);
  displayValue(elements.windSpeed, status.windSpeed);
  displayValue(elements.uptime, status.uptime, 0);
  elements.temperatureHint.textContent = hint(status.airTemperature, 10, 35,
    "Too cold for crops", "Heat stress", "Comfortable range");
  elements.humidityHint.textContent = hint(status.airHumidity, 40, 80,
    "Dry air", "Very humid", "Comfortable range");

  elements.stateValue.textContent = status.state || "Waiting";
  applyState(String(status.state || "waiting").toLowerCase());
  elements.statusBanner.classList.remove("state-normal", "state-rain", "state-flood", "state-fire", "alert");
  const stateClass = {
    Normal: "state-normal",
    Rain: "state-rain",
    Flood: "state-flood",
    Fire: "state-fire",
  }[status.state];
  if (stateClass) elements.statusBanner.classList.add(stateClass);
  elements.rainBadge.textContent = status.rain ? "Rain detected" : "No rain";
  elements.rainBadge.classList.toggle("alert", status.rain);
  elements.fireBadge.textContent = status.fire ? "Fire alert" : "Fire clear";
  elements.fireBadge.classList.toggle("alert", status.fire);

  elements.connectionDot.className = `dot ${mqttConnected ? "online" : "offline"}`;
  elements.connectionText.textContent = mqttConnected ? "MQTT connected" : "MQTT disconnected";

  if (status.lastUpdate) {
    elements.lastUpdate.textContent = `Updated ${new Date(status.lastUpdate).toLocaleTimeString()}`;
  }
  drawChart();
}

// ---------- Commands ----------
const commandLog = document.getElementById("commandLog");
let mqttOnline = false;

function logLine(kind, text) {
  commandLog.querySelector(".empty")?.remove();
  const item = document.createElement("li");
  item.className = kind;
  const time = document.createElement("time");
  time.textContent = new Date().toLocaleTimeString();
  const tag = document.createElement("span");
  tag.className = "tag";
  tag.textContent = { sent: "Sent", reply: "Reply", ai: "AI", error: "Error" }[kind] || kind;
  const msg = document.createElement("span");
  msg.className = "msg";
  msg.textContent = text;
  item.append(time, tag, msg);
  commandLog.prepend(item);
  while (commandLog.children.length > 30) commandLog.lastElementChild.remove();
}

async function sendCommand(command, button) {
  if (button) button.disabled = true;
  try {
    const response = await fetch("/api/command", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ command }),
    });
    const result = await response.json().catch(() => ({}));
    if (!response.ok || !result.ok) throw new Error(result.error || `HTTP ${response.status}`);
    logLine("sent", result.command);
    return true;
  } catch (error) {
    logLine("error", `${command}: ${error.message}`);
    return false;
  } finally {
    if (button) button.disabled = !mqttOnline;
  }
}

function describeDeviceMessage({ kind, payload }) {
  try {
    const data = JSON.parse(payload);
    if (kind === "ai" && data.class) {
      const score = Number.isFinite(data.score) ? ` ${(data.score <= 1 ? data.score * 100 : data.score).toFixed(0)}%` : "";
      const ms = data.ms !== undefined ? ` in ${data.ms} ms` : "";
      const order = data.executed_order ? ` -> ${data.executed_order}` : "";
      return `${data.class}${score}${ms}${order}`;
    }
    return JSON.stringify(data);
  } catch {
    return payload;
  }
}

document.querySelectorAll(".cmd-btn[data-command]").forEach((button) => {
  button.addEventListener("click", () => sendCommand(button.dataset.command, button));
});

document.getElementById("thresholdForm").addEventListener("submit", (event) => {
  event.preventDefault();
  const value = Number(document.getElementById("soilMin").value);
  if (!Number.isInteger(value) || value < 0 || value > 100) {
    logLine("error", "Soil threshold must be a whole number from 0 to 100");
    return;
  }
  sendCommand(`CFG:{"soil_min":${value}}`, event.submitter);
});

document.getElementById("customForm").addEventListener("submit", async (event) => {
  event.preventDefault();
  const input = document.getElementById("customCommand");
  if (!input.value.trim()) return;
  if (await sendCommand(input.value, event.submitter)) input.value = "";
});

function setCommandsEnabled(enabled) {
  mqttOnline = enabled === true;
  document.querySelectorAll(".commands button, .storage button").forEach((button) => {
    button.disabled = !mqttOnline;
    button.title = mqttOnline ? "" : "MQTT broker not connected";
  });
}

// ---------- Storage panel ----------
// Each read is one HTTP request: the server publishes the command and waits for
// the ESP32's answer (device/reply, history/data), so live telemetry cannot
// interleave with it.
const storageEls = {
  refresh: document.getElementById("storageRefresh"),
  count: document.getElementById("historyCount"),
  bar: document.getElementById("spiffsBar"),
  info: document.getElementById("spiffsInfo"),
  config: document.getElementById("nvsConfig"),
  rows: document.getElementById("historyRows"),
  meta: document.getElementById("historyMeta"),
  updated: document.getElementById("storageUpdated"),
};

async function getJson(url) {
  const response = await fetch(url);
  const data = await response.json().catch(() => ({}));
  if (!response.ok || !data.ok) throw new Error(data.error || `HTTP ${response.status}`);
  return data;
}

function fillKv(dl, pairs) {
  dl.replaceChildren(...pairs.flatMap(([key, value, bad]) => {
    const dt = document.createElement("dt");
    dt.textContent = key;
    const dd = document.createElement("dd");
    dd.textContent = value;
    if (bad) dd.className = "bad";
    return [dt, dd];
  }));
}

function showError(target, error) {
  fillKv(target, [["error", error.message, true]]);
}

function formatUptime(seconds) {
  const h = Math.floor(seconds / 3600);
  const m = Math.floor((seconds % 3600) / 60);
  const s = Math.floor(seconds % 60);
  return h ? `${h} h ${String(m).padStart(2, "0")} min` : m ? `${m} min ${String(s).padStart(2, "0")} s` : `${s} s`;
}

function renderInfo(info) {
  if (!info.mounted) {
    storageEls.bar.style.width = "0";
    return fillKv(storageEls.info, [["status", "SPIFFS not mounted", true]]);
  }
  const pct = (info.used / info.total) * 100;
  storageEls.bar.style.width = `${Math.min(100, pct).toFixed(1)}%`;
  storageEls.bar.parentElement.setAttribute("aria-valuenow", pct.toFixed(1));
  fillKv(storageEls.info, [
    ["used", `${(info.used / 1024).toFixed(1)} KB of ${(info.total / 1048576).toFixed(2)} MB (${pct.toFixed(2)} %)`],
    ["history.csv", `${info.history_rows} rows · ${(info.history_bytes / 1024).toFixed(1)} KB`],
    ["logging", info.logging_stopped ? "stopped (70 % full)" : "active", info.logging_stopped],
  ]);
}

function renderConfig(cfg) {
  fillKv(storageEls.config, [
    ["soil_min", `${cfg.soil_min} %  (pump starts below)`],
    ["temp_max", `${Number(cfg.temp_max).toFixed(1)} °C  (pump starts above)`],
    ["period", `${cfg.period} s between samples`],
  ]);
}

function renderHistory({ requested, rows }) {
  storageEls.meta.textContent = `· latest ${rows.length} of ${requested} requested, newest first`;
  if (!rows.length) {
    storageEls.rows.innerHTML = '<tr><td colspan="5" class="empty">No rows in history.csv yet.</td></tr>';
    return;
  }
  storageEls.rows.replaceChildren(...rows.slice().reverse().map((r) => {
    const tr = document.createElement("tr");
    const cells = [formatUptime(r.uptime_s), `${r.soil_pct} %`, `${r.temp_c.toFixed(1)} °C`,
      `${r.hum_pct.toFixed(1)} %`, r.pump_on ? "ON" : "off"];
    cells.forEach((text, i) => {
      const td = document.createElement("td");
      td.textContent = text;
      if (i === 4 && r.pump_on) td.className = "on";
      tr.append(td);
    });
    return tr;
  }));
}

async function readStorage() {
  const button = storageEls.refresh;
  button.disabled = true;
  button.textContent = "Reading…";
  storageEls.updated.textContent = "Waiting for the ESP32…";
  // The server runs these one after the other; each waits for its own answer.
  const [info, config, history] = await Promise.allSettled([
    getJson("/api/storage/info"),
    getJson("/api/storage/config"),
    getJson(`/api/storage/history?n=${storageEls.count.value}`),
  ]);
  if (info.status === "fulfilled") renderInfo(info.value.info); else showError(storageEls.info, info.reason);
  if (config.status === "fulfilled") renderConfig(config.value.config); else showError(storageEls.config, config.reason);
  if (history.status === "fulfilled") {
    renderHistory(history.value);
  } else {
    storageEls.rows.innerHTML = '<tr><td colspan="5" class="empty error"></td></tr>';
    storageEls.rows.querySelector("td").textContent = history.reason.message;
  }
  storageEls.updated.textContent = `Read ${new Date().toLocaleTimeString()}`;
  button.textContent = "Read storage";
  button.disabled = !mqttOnline;
}

storageEls.refresh.addEventListener("click", readStorage);

const eventSource = new EventSource("/api/events");
eventSource.onmessage = (event) => {
  const data = JSON.parse(event.data);
  if (data.deviceMessage) {
    logLine(data.deviceMessage.kind, describeDeviceMessage(data.deviceMessage));
    return;
  }
  if (data.history) history = data.history;
  renderStatus(data.status, data.mqttConnected);
  setCommandsEnabled(data.mqttConnected);
};
eventSource.onerror = () => {
  setCommandsEnabled(false);
  elements.connectionDot.className = "dot offline";
  elements.connectionText.textContent = "Dashboard connection lost";
};

window.addEventListener("resize", drawChart);
fetch("/api/status")
  .then((response) => response.json())
  .then((data) => {
    history = data.history || [];
    renderStatus(data.status, data.mqttConnected);
    setCommandsEnabled(data.mqttConnected);
  });
