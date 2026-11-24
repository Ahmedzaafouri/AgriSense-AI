"use strict";

const $ = (s) => document.querySelector(s);
const PREFIX = "elbahi-sd7x9/";
const MAX_LOG = 600;
const STAGES = ["contract", "emulator", "simulator", "web", "partitions", "model",
                "android", "firmware", "e2e", "hil"];
const METRICS = [
  ["temp", "Air temp", "°C", 0.1], ["hum", "Humidity", "%", 0.1],
  ["soil_temp", "Soil temp", "°C", 0.1], ["soil_hum", "Soil moisture", "%", 1],
  ["battery", "Battery", "%", 1], ["light", "Light", "lux", 1],
  ["pressure", "Pressure", "hPa", 0.1], ["co2", "CO₂", "ppm", 1],
  ["wind_speed", "Wind", "m/s", 0.1],
];
const INT_FIELDS = new Set(["soil_hum", "battery", "light", "co2"]);
const PRESETS = {
  normal: { state: "normal", temp: 24.5, hum: 55, soil_hum: 42, rain: false, flood: false, fire: false },
  rain: { state: "rain", temp: 19.0, hum: 88, soil_hum: 60, wind_speed: 8.4, rain: true, flood: false, fire: false },
  flood: { state: "flood", temp: 18.5, hum: 92, soil_hum: 96, rain: true, flood: true, fire: false },
  fire: { state: "fire", temp: 58.0, hum: 18, soil_hum: 20, co2: 1600, rain: false, flood: false, fire: true },
};

// ------------------------------------------------------------------ helpers

async function post(path, body = {}) {
  const r = await fetch(`/api/${path}`, {
    method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(body),
  });
  const data = await r.json().catch(() => ({}));
  if (!r.ok) throw new Error(data.error || r.statusText);
  return data;
}

let toastTimer;
function toast(msg, bad = false) {
  const t = $("#toast");
  t.textContent = msg;
  t.className = `toast show${bad ? " bad" : ""}`;
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => (t.className = "toast"), bad ? 5000 : 2200);
}

async function act(btn, fn) {
  if (btn) btn.classList.add("busy");
  try { return await fn(); } catch (e) { toast(e.message, true); } finally { if (btn) btn.classList.remove("busy"); }
}

const cmd = (c, btn) => act(btn, async () => { await post("mqtt/cmd", { cmd: c }); toast(`sent ${c}`); });
const hhmmss = (ts) => new Date(ts * 1000).toLocaleTimeString();
const esc = (s) => String(s).replace(/[&<>"]/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" }[c]));

function appendLog(el, html, cls = "") {
  const stick = el.scrollTop + el.clientHeight >= el.scrollHeight - 30;
  const line = document.createElement("span");
  line.className = `l ${cls}`;
  line.innerHTML = html;
  el.appendChild(line);
  while (el.childElementCount > MAX_LOG) el.firstChild.remove();
  if (stick) el.scrollTop = el.scrollHeight;
  return line;
}

// ------------------------------------------------------------------ status

let appStatus = {};
function renderStatus(s) {
  appStatus = s;
  const ser = $("#pill-serial");
  ser.className = `pill ${s.serial.connected ? "on" : ""}`;
  ser.lastChild.textContent = s.serial.connected ? `Serial ${s.serial.port}` : "Serial off";
  const mq = $("#pill-mqtt");
  mq.className = `pill ${s.mqtt.connected ? "on" : ""}`;
  mq.lastChild.textContent = s.mqtt.connected ? `MQTT ${s.mqtt.broker}` : "MQTT offline";
  if (s.last_status && !lastTelemetry) renderTelemetry(s.last_status, Date.now() / 1000 - (s.last_status_age || 0));
  if (s.emulator) renderEmulator(s.emulator);
  if (s.serial.port) $("#port").value = s.serial.port;
}

let lastTelemetryAt = 0;
setInterval(() => {
  const dev = $("#pill-device");
  if (!lastTelemetryAt) { dev.className = "pill"; dev.lastChild.textContent = "Device silent"; return; }
  const age = Date.now() / 1000 - lastTelemetryAt;
  dev.className = `pill ${age < 15 ? "on" : "stale"}`;
  dev.lastChild.textContent = age < 15 ? "Device online" : `Device ${Math.round(age)}s ago`;
  $("#tel-age").textContent = `updated ${Math.round(age)} s ago`;
}, 1000);

async function loadPorts() {
  const ports = await (await fetch("/api/ports")).json();
  const sel = $("#port");
  const keep = appStatus.serial?.port || sel.value;
  sel.innerHTML = ports.length
    ? ports.map((p) => `<option value="${esc(p.device)}">${esc(p.device)} — ${esc(p.description)}</option>`).join("")
    : `<option value="">no serial ports — plug the board in</option>`;
  const ch = ports.find((p) => /CH34|CP210|UART|USB-Enhanced/i.test(p.description));
  sel.value = keep && ports.some((p) => p.device === keep) ? keep : (ch?.device || ports[0]?.device || "");
}

// ------------------------------------------------------------------ telemetry

const series = [];
let lastTelemetry = null;

function renderTelemetry(t, ts) {
  lastTelemetry = t;
  lastTelemetryAt = ts;
  const tiles = $("#tiles");
  if (!tiles.childElementCount) {
    tiles.innerHTML = [...METRICS, ["uptime", "Uptime", "s", 1]]
      .map(([k, label, u]) => `<div class="tile" data-k="${k}"><div class="k">${label}</div><div class="v">—<span class="u">${u}</span></div></div>`)
      .join("");
  }
  for (const tile of tiles.children) {
    const k = tile.dataset.k;
    if (t[k] === undefined) continue;
    const v = typeof t[k] === "number" ? (Number.isInteger(t[k]) ? t[k] : t[k].toFixed(1)) : t[k];
    const vEl = tile.querySelector(".v");
    const old = vEl.firstChild.textContent;
    vEl.firstChild.textContent = v;
    if (old !== String(v)) { tile.classList.remove("flash"); void tile.offsetWidth; tile.classList.add("flash"); }
  }
  const st = $("#tel-state");
  st.textContent = t.state || "—";
  st.className = `state-badge ${t.state || ""}`;
  const pump = $("#tel-pump");
  pump.textContent = `pump ${t.pump === undefined ? "—" : t.pump ? "ON" : "off"}`;
  pump.className = `chip ${t.pump ? "on" : ""}`;
  $("#tel-ai").textContent = t.ai_class
    ? `AI ${t.ai_class} ${Math.round((t.ai_score || 0) * 100)}% → ${t.ai_cmd}`
    : `AI — (${t.ai_cmd || "NONE"})`;
  series.push({ temp: t.temp, hum: t.hum });
  if (series.length > 120) series.shift();
  drawChart();
}

function drawChart() {
  const c = $("#chart");
  const dpr = window.devicePixelRatio || 1;
  const w = c.clientWidth, h = 140;
  c.width = w * dpr; c.height = h * dpr;
  const g = c.getContext("2d");
  g.scale(dpr, dpr);
  const css = getComputedStyle(document.documentElement);
  const line = css.getPropertyValue("--line"), muted = css.getPropertyValue("--muted");
  g.clearRect(0, 0, w, h);
  g.strokeStyle = line; g.lineWidth = 1; g.fillStyle = muted; g.font = "11px system-ui";
  for (let i = 0; i <= 4; i++) {
    const y = 8 + (i * (h - 24)) / 4;
    g.beginPath(); g.moveTo(32, y); g.lineTo(w, y); g.stroke();
    g.fillText(String(100 - i * 25), 4, y + 4);
  }
  if (series.length < 2) return;
  const x = (i) => 32 + (i * (w - 36)) / Math.max(series.length - 1, 1);
  const y = (v) => 8 + (1 - Math.min(Math.max(v, 0), 100) / 100) * (h - 24);
  for (const [key, color] of [["temp", "--series-a"], ["hum", "--series-b"]]) {
    g.strokeStyle = css.getPropertyValue(color); g.lineWidth = 2; g.beginPath();
    series.forEach((p, i) => (i ? g.lineTo(x(i), y(p[key])) : g.moveTo(x(i), y(p[key]))));
    g.stroke();
  }
}
window.addEventListener("resize", drawChart);

// ------------------------------------------------------------------ emulator

function buildEmulatorForm() {
  const f = $("#emu-form");
  f.innerHTML = METRICS.map(([k, label, u, step]) =>
    `<label>${label} <input type="number" name="${k}" step="${step}"></label>`).join("") +
    `<label>State <select name="state">${["normal", "rain", "flood", "fire"].map((s) => `<option>${s}</option>`).join("")}</select></label>` +
    ["rain", "flood", "fire"].map((k) => `<label>${k} <input type="checkbox" name="${k}"></label>`).join("");
}

function readEmulatorForm() {
  const f = $("#emu-form");
  const m = {};
  for (const [k] of METRICS) {
    const v = f.elements[k].value;
    if (v !== "") m[k] = INT_FIELDS.has(k) ? Math.round(Number(v)) : Number(v);
  }
  m.state = f.elements.state.value;
  for (const k of ["rain", "flood", "fire"]) m[k] = f.elements[k].checked;
  return m;
}

function fillEmulatorForm(m) {
  const f = $("#emu-form");
  for (const [k, v] of Object.entries(m)) {
    const el = f.elements[k];
    if (!el || document.activeElement === el) continue;
    if (el.type === "checkbox") el.checked = !!v; else el.value = v;
  }
}

function renderEmulator(e) {
  if (e.metrics) fillEmulatorForm(e.metrics);
  const chip = $("#emu-auto-chip");
  chip.textContent = e.auto ? `random every ${e.auto.interval}s` : "manual";
  chip.className = `chip ${e.auto ? "on" : ""}`;
  $("#emu-auto").textContent = e.auto ? "Stop random" : "Start random";
}

const sendReading = (extra = {}, btn) => act(btn, async () => {
  await post("emulator/send", { metrics: { ...readEmulatorForm(), ...extra } });
  toast("reading sent over serial");
});

// ------------------------------------------------------------------ AI

const pendingClassify = new Set();

function renderDemos() {
  $("#demos").innerHTML = ["fire", "flood", "normal", "rain"].map((c) => `
    <div class="demo">
      <img src="/demo/${c}.jpg" alt="${c} demo image">
      <div class="cap">${c}<span class="muted" id="demo-${c}"></span></div>
      <div class="btns">
        <button data-ai="${c}.jpg" data-via="mqtt">ESP32 · MQTT</button>
        <button class="ghost" data-ai="${c}.jpg" data-via="serial">serial</button>
        <button class="ghost" data-pc="${c}">PC</button>
      </div>
    </div>`).join("");
}

function addResult(r, where, ts = Date.now() / 1000) {
  const tr = document.createElement("tr");
  tr.innerHTML = r.error
    ? `<td>${hhmmss(ts)}</td><td>${esc(r.image || "")}</td><td>${where}</td><td colspan="4" class="err">${esc(r.error)}</td>`
    : `<td>${hhmmss(ts)}</td><td>${esc(r.image || "")}</td><td>${where}</td>
       <td class="cls-tag ${esc(r.class)}">${esc(r.class)}</td><td>${(r.score * 100).toFixed(1)}%</td>
       <td>${r.ms}</td><td>${esc(r.executed_order || "—")}</td>`;
  $("#ai-results").prepend(tr);
  if (!r.error && r.image) {
    const demo = $(`#demo-${r.image.replace(".jpg", "")}`);
    if (demo) demo.textContent = `${where}: ${r.class} ${Math.round(r.score * 100)}%`;
  }
}

function verdict(who, r) {
  const bars = r.probs ? `<div class="bars">${Object.entries(r.probs).map(([k, p]) =>
    `<div class="bar"><span>${k}</span><span><b style="width:${(p * 100).toFixed(1)}%"></b></span><span>${(p * 100).toFixed(0)}%</span></div>`).join("")}</div>` : "";
  return `<div class="verdict"><div class="who">${who}</div>
    <div class="cls cls-tag ${esc(r.class)}">${esc(r.class)} <span class="muted">${(r.score * 100).toFixed(1)}%</span></div>
    <div class="muted">${r.ms} ms${r.executed_order ? ` · ${esc(r.executed_order)}` : ""}</div>${bars}</div>`;
}

let uploadB64 = null;

async function loadImageFile(file) {
  const img = new Image();
  img.src = URL.createObjectURL(file);
  await img.decode();
  const scale = Math.min(1, 240 / Math.max(img.width, img.height));
  const c = document.createElement("canvas");
  c.width = Math.round(img.width * scale); c.height = Math.round(img.height * scale);
  c.getContext("2d").drawImage(img, 0, 0, c.width, c.height);
  const url = c.toDataURL("image/jpeg", 0.85);
  uploadB64 = url.split(",")[1];
  $("#ai-preview").src = url; $("#ai-preview").hidden = false; $("#drop-text").hidden = true;
  const base = file.name.replace(/\.[^.]+$/, "").replace(/[^A-Za-z0-9_-]/g, "_").slice(0, 16) || "photo";
  $("#ai-name").value = `${base}.jpg`;
  $("#ai-upload").disabled = $("#ai-pc").disabled = false;
  $("#ai-compare").innerHTML = `<span class="muted">${Math.round(uploadB64.length * 0.75 / 1024)} KB, ${c.width}×${c.height}</span>`;
}

// ------------------------------------------------------------------ storage

function renderReply(r) {
  if (r.cmd === "storage_info") {
    if (!r.mounted) { $("#sp-info").innerHTML = `<dt>status</dt><dd class="err">SPIFFS not mounted</dd>`; return; }
    const pct = (r.used / r.total) * 100;
    $("#sp-bar").style.width = `${pct.toFixed(1)}%`;
    $("#sp-info").innerHTML = `
      <dt>used</dt><dd>${(r.used / 1024).toFixed(1)} KB of ${(r.total / 1048576).toFixed(2)} MB (${pct.toFixed(2)}%)</dd>
      <dt>history.csv</dt><dd>${r.history_rows} rows, ${(r.history_bytes / 1024).toFixed(1)} KB</dd>
      <dt>images</dt><dd>${r.images}</dd>
      <dt>logging</dt><dd>${r.logging_stopped ? '<span class="err">stopped (≥70 % full)</span>' : "active"}</dd>`;
  } else if (r.cmd === "images") {
    $("#sp-images").innerHTML = r.images.length ? r.images.map((i) => `
      <li><span>${esc(i.name)}</span><span class="muted">${(i.bytes / 1024).toFixed(1)} KB</span>
      <button class="ghost" data-ai="${esc(i.name)}" data-via="mqtt">Classify</button>
      <button class="ghost" data-del="${esc(i.name)}">Delete</button></li>`).join("")
      : `<li class="muted">no images yet — upload one in AI vision</li>`;
  } else if (r.cmd === "config") {
    if (r.error) return toast(`config: ${r.error}`, true);
    $("#cfg-soil").value = r.soil_min; $("#cfg-temp").value = r.temp_max; $("#cfg-period").value = r.period;
    toast("config read from device");
  } else if (r.cmd === "upload") {
    if (r.ok) {
      toast(`${r.image} stored on ESP32 (${r.bytes} B)`);
      if (pendingClassify.delete(r.image)) post("ai/request", { image: r.image, via: "mqtt" }).catch((e) => toast(e.message, true));
      cmd("IMAGES");
    } else toast(`upload ${r.image}: ${r.error || "failed"}`, true);
  } else if (r.cmd === "delete_image") {
    toast(r.ok ? `deleted ${r.image}` : `could not delete ${r.image}`, !r.ok);
    cmd("IMAGES");
  }
}

function addHistoryRow(csv) {
  const cells = csv.split(",");
  const tr = document.createElement("tr");
  tr.innerHTML = cells.map((c, i) => `<td>${i === 4 ? (c === "1" ? "ON" : "off") : esc(c)}</td>`).join("");
  $("#hist-rows").appendChild(tr);
}

// ------------------------------------------------------------------ tests

function renderStages() {
  $("#stages").innerHTML = STAGES.map((s) =>
    `<label class="check"><input type="checkbox" value="${s}" ${["hil", "android"].includes(s) ? "" : "checked"}> ${s}</label>`).join("");
}

function onTest(d) {
  const log = $("#test-log");
  if (d.event === "start") {
    log.textContent = `$ test_all.py ${d.cmd}\n`;
    $("#stage-results").innerHTML = "";
    $("#test-summary").textContent = "running…";
    $("#test-summary").className = "chip on";
  } else if (d.event === "stage") {
    const li = document.createElement("li");
    li.innerHTML = `<span class="st ${d.status}">${d.status}</span><b>${esc(d.stage)}</b><span>${esc(d.detail)}</span>`;
    $("#stage-results").appendChild(li);
  } else if (d.event === "line") {
    log.textContent += d.line + "\n";
    log.scrollTop = log.scrollHeight;
  } else if (d.event === "end") {
    const items = [...$("#stage-results").querySelectorAll(".st")].map((e) => e.textContent);
    const n = (k) => items.filter((x) => x === k).length;
    $("#test-summary").textContent = `${n("PASS")} passed · ${n("FAIL")} failed · ${n("SKIP")} skipped`;
    $("#test-summary").className = `chip ${d.code === 0 ? "on" : ""}`;
    toast(d.code === 0 ? "tests passed" : "some tests failed", d.code !== 0);
  }
}

// ------------------------------------------------------------------ live events

function onMqtt(m, ts) {
  const { topic, payload, json } = m;
  const short = topic.replace(PREFIX, "");
  if (topic === `${PREFIX}device/status` && json) renderTelemetry(json, ts);
  else if (topic === `${PREFIX}ai/result` && json) {
    addResult(json, "ESP32", ts);
    if (pendingCompare === json.image && !json.error) {
      $("#ai-compare").insertAdjacentHTML("beforeend", verdict("ESP32 (int8)", json));
      pendingCompare = null;
    }
  } else if (topic === `${PREFIX}device/reply` && json) renderReply(json);
  else if (topic === `${PREFIX}history/data`) addHistoryRow(payload);

  if (short === "device/status" && $("#mqtt-hide-status").checked) return;
  appendLog($("#mqtt-log"), `<span class="t">${hhmmss(ts)}</span> <span class="tp">${esc(short)}</span> ${esc(payload)}`);
}

function onSerial(line, tx = false) {
  const filter = $("#serial-filter").value.trim();
  if (filter) { try { if (!new RegExp(filter, "i").test(line)) return; } catch { /* typing */ } }
  const lvl = tx ? "tx" : line.startsWith("[console]") ? "sys" : /^\S*W \(/.test(line) ? "W" : /^\S*E \(/.test(line) ? "E" : "";
  appendLog($("#serial-log"), esc(tx ? `→ ${line}` : line.replace(/\x1b\[[0-9;]*m/g, "")), lvl);
}

let pendingCompare = null;

function connectEvents() {
  const es = new EventSource("/api/events");
  es.onmessage = (ev) => {
    const { kind, ts, data } = JSON.parse(ev.data);
    if (kind === "status") renderStatus(data);
    else if (kind === "mqtt") onMqtt(data, ts);
    else if (kind === "serial") onSerial(data);
    else if (kind === "serial_tx") onSerial(data, true);
    else if (kind === "emulator") renderEmulator(data);
    else if (kind === "test") onTest(data);
  };
  es.onerror = () => {
    $("#pill-mqtt").className = "pill"; $("#pill-serial").className = "pill";
    $("#pill-serial").lastChild.textContent = "console server offline";
  };
}

// ------------------------------------------------------------------ wiring

function wire() {
  document.body.addEventListener("click", (e) => {
    const b = e.target.closest("button");
    if (!b) return;
    if (b.dataset.cmd) cmd(b.dataset.cmd, b);
    else if (b.dataset.ai) act(b, async () => {
      await post("ai/request", { image: b.dataset.ai, via: b.dataset.via });
      toast(`classifying ${b.dataset.ai} on the ESP32 (${b.dataset.via})`);
    });
    else if (b.dataset.pc) act(b, async () => {
      const blob = await (await fetch(`/demo/${b.dataset.pc}.jpg`)).blob();
      const b64 = await new Promise((res) => { const fr = new FileReader(); fr.onload = () => res(fr.result.split(",")[1]); fr.readAsDataURL(blob); });
      const r = await post("ai/pc", { data: b64 });
      addResult({ ...r, image: `${b.dataset.pc}.jpg` }, "PC");
    });
    else if (b.dataset.del) cmd(`DELETE_IMG:${b.dataset.del}`, b);
    else if (b.classList.contains("preset")) {
      const p = PRESETS[b.dataset.state];
      fillEmulatorForm(p);
      sendReading(p, b);
    }
  });

  $("#ports-refresh").onclick = () => loadPorts();
  $("#serial-connect").onclick = (e) => act(e.target, async () => {
    if (!$("#port").value) throw new Error("No serial port selected");
    await post("serial/connect", { port: $("#port").value });
    toast(`connected to ${$("#port").value}`);
  });
  $("#serial-disconnect").onclick = (e) => act(e.target, () => post("serial/disconnect"));
  $("#serial-reset").onclick = (e) => act(e.target, () => post("serial/reset"));
  $("#serial-clear").onclick = () => ($("#serial-log").innerHTML = "");
  $("#serial-form").onsubmit = (e) => {
    e.preventDefault();
    const line = $("#serial-line").value.trim();
    if (line) act(null, async () => { await post("serial/send", { line }); $("#serial-line").value = ""; });
  };
  $("#mqtt-form").onsubmit = (e) => {
    e.preventDefault();
    const c = $("#mqtt-cmd").value.trim();
    if (c) cmd(c).then(() => ($("#mqtt-cmd").value = ""));
  };

  $("#emu-send").onclick = (e) => sendReading({}, e.target);
  $("#emu-lowbat").onclick = (e) => {
    if (confirm("battery ≤ 10 % makes the ESP32 deep-sleep for 15 s and reboot. Send it?")) sendReading({ battery: 8 }, e.target);
  };
  $("#emu-form").elements.state?.addEventListener("change", (e) => {
    const s = e.target.value;
    for (const k of ["rain", "flood", "fire"]) $("#emu-form").elements[k].checked = s === k || (s === "flood" && k === "rain");
  });
  $("#emu-auto").onclick = (e) => act(e.target, async () => {
    const on = !appStatus.emulator?.auto && $("#emu-auto").textContent.startsWith("Start");
    await post("emulator/auto", { on, interval: +$("#emu-interval").value, min_temp: +$("#emu-min").value, max_temp: +$("#emu-max").value });
    if (!on) renderEmulator({ auto: null });
  });

  const drop = $("#drop");
  $("#ai-file").onchange = (e) => e.target.files[0] && loadImageFile(e.target.files[0]).catch((x) => toast(`not an image: ${x.message}`, true));
  drop.ondragover = (e) => { e.preventDefault(); drop.classList.add("over"); };
  drop.ondragleave = () => drop.classList.remove("over");
  drop.ondrop = (e) => {
    e.preventDefault(); drop.classList.remove("over");
    const f = e.dataTransfer.files[0];
    if (f) loadImageFile(f).catch((x) => toast(`not an image: ${x.message}`, true));
  };
  $("#ai-upload").onclick = (e) => act(e.target, async () => {
    const name = $("#ai-name").value.trim();
    pendingClassify.add(name);
    pendingCompare = name;
    const r = await post("ai/upload", { name, data: uploadB64 });
    $("#ai-compare").innerHTML = r.pc ? verdict("PC (float ONNX)", r.pc) : `<span class="err">${esc(r.pc_error || "")}</span>`;
    toast(`uploading ${name} (${r.bytes} B) to the ESP32…`);
  });
  $("#ai-pc").onclick = (e) => act(e.target, async () => {
    const r = await post("ai/pc", { data: uploadB64 });
    $("#ai-compare").innerHTML = verdict("PC (float ONNX)", r);
    addResult({ ...r, image: $("#ai-name").value }, "PC");
  });

  $("#hist-btn").onclick = (e) => { $("#hist-rows").innerHTML = ""; cmd(`HISTORY:${$("#hist-n").value}`, e.target); };
  $("#cfg-save").onclick = (e) => {
    const cfg = { soil_min: +$("#cfg-soil").value, temp_max: +$("#cfg-temp").value, period: +$("#cfg-period").value };
    if (Object.values(cfg).some((v) => Number.isNaN(v) || $("#cfg-soil").value === "")) return toast("press Read first, then edit", true);
    cmd(`CFG:${JSON.stringify(cfg)}`, e.target);
  };

  $("#test-all").onclick = () => $("#stages").querySelectorAll("input").forEach((i) => (i.checked = true));
  $("#test-run").onclick = (e) => act(e.target, () => post("tests/run", {
    stages: [...$("#stages").querySelectorAll("input:checked")].map((i) => i.value),
    offline: $("#test-offline").checked,
  }));
  $("#test-stop").onclick = (e) => act(e.target, () => post("tests/stop"));
}

buildEmulatorForm();
renderDemos();
renderStages();
wire();
loadPorts().then(connectEvents);
