// Full-page particle effects for each greenhouse state.
(() => {
  const canvas = document.getElementById("fx");
  const ctx = canvas.getContext("2d");
  const reduceMotion = matchMedia("(prefers-reduced-motion: reduce)");
  const rand = (a, b) => a + Math.random() * (b - a);
  const WATER_LINE = 0.7; // flood water covers the bottom 30% of the viewport

  let w = 0, h = 0, mode = "none", parts = [], extras = [];
  let running = false, last = 0, strikeTimer = null;

  function resize() {
    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    w = innerWidth;
    h = innerHeight;
    canvas.width = w * dpr;
    canvas.height = h * dpr;
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
  }

  function circle(x, y, r) {
    ctx.beginPath();
    ctx.arc(x, y, r, 0, Math.PI * 2);
    ctx.fill();
  }

  const modes = {
    normal: {
      count: 45,
      make: (init) => ({
        x: rand(0, w), y: init ? rand(0, h) : h + 10,
        vx: rand(-8, 8), vy: -rand(8, 24), r: rand(1.2, 3.4),
        ph: rand(0, 6.28), a: rand(0.25, 0.6),
      }),
      update(p, dt, t) {
        p.x += (p.vx + Math.sin(t / 1000 + p.ph) * 12) * dt;
        p.y += p.vy * dt;
        return p.y > -10;
      },
      draw(p, t) {
        const twinkle = 0.6 + 0.4 * Math.sin(t / 400 + p.ph);
        ctx.fillStyle = `rgba(140, 196, 80, ${p.a * twinkle})`;
        circle(p.x, p.y, p.r);
      },
    },

    rain: {
      count: 260,
      make(init) {
        const speed = rand(750, 1150);
        return {
          x: rand(-100, w + 120), y: init ? rand(-h, h) : rand(-200, -20),
          vx: -speed * 0.18, vy: speed, tail: rand(0.014, 0.024), a: rand(0.25, 0.55),
        };
      },
      update(p, dt) {
        p.x += p.vx * dt;
        p.y += p.vy * dt;
        if (p.y >= h) {
          for (let i = 0; i < 3; i++) {
            extras.push({ x: p.x, y: h - 2, vx: rand(-90, 90), vy: -rand(120, 260), life: rand(0.25, 0.45) });
          }
          return false;
        }
        return true;
      },
      draw(p) {
        ctx.strokeStyle = `rgba(70, 120, 150, ${p.a})`;
        ctx.lineWidth = 1.3;
        ctx.beginPath();
        ctx.moveTo(p.x, p.y);
        ctx.lineTo(p.x - p.vx * p.tail, p.y - p.vy * p.tail);
        ctx.stroke();
      },
      updateExtra(s, dt) {
        s.vy += 900 * dt;
        s.x += s.vx * dt;
        s.y += s.vy * dt;
        s.life -= dt;
        return s.life > 0;
      },
      drawExtra(s) {
        ctx.fillStyle = `rgba(70, 120, 150, ${Math.min(1, s.life * 2)})`;
        circle(s.x, s.y, 1.4);
      },
    },

    flood: {
      count: 70,
      make: (init) => ({
        x: rand(0, w), y: init ? rand(h * (WATER_LINE + 0.02), h) : h + 8,
        vy: -rand(25, 70), r: rand(2, 7), ph: rand(0, 6.28),
      }),
      update(p, dt, t) {
        p.x += Math.sin(t / 450 + p.ph) * 18 * dt;
        p.y += p.vy * dt;
        return p.y > h * WATER_LINE + p.r + 6;
      },
      draw(p) {
        ctx.strokeStyle = "rgba(255, 255, 255, .6)";
        ctx.lineWidth = 1.2;
        ctx.beginPath();
        ctx.arc(p.x, p.y, p.r, 0, Math.PI * 2);
        ctx.stroke();
        ctx.fillStyle = "rgba(255, 255, 255, .55)";
        circle(p.x - p.r * 0.35, p.y - p.r * 0.35, p.r * 0.25);
      },
    },

    fire: {
      count: 140,
      make(init) {
        const life = rand(2, 5);
        return {
          x: rand(0, w), y: init ? rand(h * 0.3, h) : h + rand(0, 30),
          vx: rand(-20, 20), vy: -rand(60, 190), r: rand(1, 3.6), life, max: life,
        };
      },
      update(p, dt) {
        p.vx += rand(-70, 70) * dt;
        p.x += p.vx * dt;
        p.y += p.vy * dt;
        p.life -= dt;
        return p.life > 0 && p.y > -20;
      },
      draw(p) {
        const k = p.life / p.max;
        const hue = 12 + 38 * k; // yellow when fresh, red as it cools
        ctx.fillStyle = `hsla(${hue}, 100%, 60%, ${k * 0.18})`;
        circle(p.x, p.y, p.r * 4);
        ctx.fillStyle = `hsla(${hue}, 100%, ${55 + 20 * k}%, ${k})`;
        circle(p.x, p.y, p.r);
      },
    },
  };

  function frame(t) {
    if (!running) return;
    const dt = Math.min(0.05, (t - (last || t)) / 1000);
    last = t;
    const m = modes[mode];
    ctx.clearRect(0, 0, w, h);
    ctx.globalCompositeOperation = mode === "fire" ? "lighter" : "source-over";

    parts = parts.filter((p) => m.update(p, dt, t));
    const target = Math.round(m.count * Math.max(0.4, Math.min(2, (w * h) / 1e6)));
    while (parts.length < target) parts.push(m.make(false));
    parts.forEach((p) => m.draw(p, t));

    if (m.updateExtra) {
      extras = extras.filter((s) => m.updateExtra(s, dt));
      extras.forEach((s) => m.drawExtra(s));
    }
    requestAnimationFrame(frame);
  }

  function scheduleLightning() {
    clearTimeout(strikeTimer);
    if (mode !== "rain" || reduceMotion.matches) return;
    strikeTimer = setTimeout(() => {
      document.body.classList.add("strike");
      setTimeout(() => document.body.classList.remove("strike"), 900);
      scheduleLightning();
    }, rand(6000, 13000));
  }

  function setMode(next) {
    if (next === mode) return;
    mode = next;
    parts = [];
    extras = [];
    ctx.clearRect(0, 0, w, h);
    scheduleLightning();

    const m = modes[mode];
    if (!m || reduceMotion.matches) {
      running = false;
      return;
    }
    const target = Math.round(m.count * Math.max(0.4, Math.min(2, (w * h) / 1e6)));
    for (let i = 0; i < target; i++) parts.push(m.make(true));
    if (!running) {
      running = true;
      last = 0;
      requestAnimationFrame(frame);
    }
  }

  resize();
  addEventListener("resize", resize);
  window.AgriFX = { setMode };
})();
