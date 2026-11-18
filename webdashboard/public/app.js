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
  uptime: document.getElementById("uptime"),
  stateValue: document.getElementById("stateValue"),
  rainBadge: document.getElementById("rainBadge"),
  fireBadge: document.getElementById("fireBadge"),
  statusBanner: document.getElementById("statusBanner"),
  connectionDot: document.getElementById("connectionDot"),
  connectionText: document.getElementById("connectionText"),
  lastUpdate: document.getElementById("lastUpdate"),
  commandResult: document.getElementById("commandResult"),
};

let history = [];

function displayValue(element, value, digits = 1) {
  element.textContent = value === null || value === undefined ? "--" : Number(value).toFixed(digits);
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
  ctx.strokeStyle = "#79bd43";
  ctx.lineWidth = 3;
  ctx.beginPath();
  values.forEach((value, index) => {
    const x = index * rect.width / (values.length - 1);
    const y = rect.height - ((value - min) / (max - min || 1)) * (rect.height - 16) - 8;
    if (index === 0) ctx.moveTo(x, y);
    else ctx.lineTo(x, y);
  });
  ctx.stroke();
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

  elements.stateValue.textContent = status.state || "Waiting";
  elements.statusBanner.classList.toggle("alert", ["Fire", "Extreme Heat", "Cold"].includes(status.state));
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

async function sendCommand(command) {
  elements.commandResult.textContent = "Sending...";
  try {
    const response = await fetch("/api/command", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ command }),
    });
    const data = await response.json();
    elements.commandResult.textContent = response.ok ? `${command} sent successfully` : data.error;
  } catch (error) {
    elements.commandResult.textContent = "Unable to send command";
  }
}

document.getElementById("pumpOn").addEventListener("click", () => sendCommand("PUMP_ON"));
document.getElementById("pumpOff").addEventListener("click", () => sendCommand("PUMP_OFF"));
document.getElementById("ledOn").addEventListener("click", () => sendCommand("LED_ON"));
document.getElementById("ledOff").addEventListener("click", () => sendCommand("LED_OFF"));

const eventSource = new EventSource("/api/events");
eventSource.onmessage = (event) => {
  const data = JSON.parse(event.data);
  if (data.history) history = data.history;
  renderStatus(data.status, data.mqttConnected);
};
eventSource.onerror = () => {
  elements.connectionDot.className = "dot offline";
  elements.connectionText.textContent = "Dashboard connection lost";
};

window.addEventListener("resize", drawChart);
fetch("/api/status")
  .then((response) => response.json())
  .then((data) => {
    history = data.history || [];
    renderStatus(data.status, data.mqttConnected);
  });
