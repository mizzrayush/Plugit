#include "plugit/editor/SceneWebUiEditorPanel.h"

namespace plugit::editor {

const std::vector<WebUiTemplate>& SceneWebUiEditorPanel::starterTemplates()
{
    static const std::vector<WebUiTemplate> kTemplates = {
        WebUiTemplate{
            "shatter_radial",
            "SHATTER — Radial Sequencer",
            "Acid lime concentric polar step matrix wired to window.__PLUGIT__ telemetry & params",
            R"HTML(<div class="shell">
  <header class="topbar">
    <div class="brand">SHATTER</div>
    <div class="pill" id="beatReadout">BEAT 1.00</div>
    <button class="btn accent" id="shatterBtn">SHATTER</button>
  </header>
  <main class="stage">
    <canvas id="radialCanvas" width="460" height="460"></canvas>
    <aside class="controls" id="paramRack"></aside>
  </main>
</div>)HTML",
            R"CSS(:root {
  --bg: #0b0e10;
  --panel: #13181c;
  --lime: #d9f94b;
  --muted: #6e7d87;
  --fg: #f3f7f9;
}
* { box-sizing: border-box; margin: 0; padding: 0; font-family: 'Inter', system-ui, sans-serif; }
body { background: radial-gradient(circle at 38% 52%, #182019 0%, var(--bg) 72%); color: var(--fg); overflow: hidden; height: 100vh; }
.shell { display: flex; flex-direction: column; height: 100vh; padding: 14px; gap: 12px; }
.topbar { display: flex; align-items: center; justify-content: space-between; background: var(--panel); border: 1px solid #263138; border-radius: 10px; padding: 8px 14px; }
.brand { font-weight: 800; letter-spacing: 0.22em; color: var(--lime); font-size: 16px; }
.pill { font-size: 11px; letter-spacing: 0.12em; color: var(--muted); }
.btn { border: 1px solid #394852; background: #182026; color: var(--fg); padding: 7px 14px; border-radius: 7px; font-weight: 700; cursor: pointer; }
.btn.accent { background: var(--lime); color: #0a0c0e; border-color: var(--lime); }
.stage { flex: 1; display: grid; grid-template-columns: 1fr 220px; gap: 14px; align-items: center; min-height: 0; }
#radialCanvas { width: 100%; height: 100%; max-height: 440px; object-fit: contain; cursor: pointer; }
.controls { display: flex; flex-direction: column; gap: 10px; background: var(--panel); border: 1px solid #242e35; border-radius: 10px; padding: 12px; }
.paramRow { display: flex; flex-direction: column; gap: 4px; font-size: 11px; color: #b8c4cc; }
.paramRow input[type=range] { accent-color: var(--lime); width: 100%; })CSS",
            R"JS((function() {
  const cv = document.getElementById('radialCanvas');
  const ctx = cv.getContext('2d');
  const beatEl = document.getElementById('beatReadout');
  const rack = document.getElementById('paramRack');
  const rings = 5, steps = 16;
  const grid = Array.from({ length: rings }, (_, r) =>
    Array.from({ length: steps }, (_, s) => ((s + r * 3) % 4 === 0)));
  let liveBeat = 0, rms = 0;

  cv.addEventListener('click', (e) => {
    const rect = cv.getBoundingClientRect();
    const x = (e.clientX - rect.left) * (cv.width / rect.width) - cv.width * 0.5;
    const y = (e.clientY - rect.top) * (cv.height / rect.height) - cv.height * 0.5;
    const r = Math.hypot(x, y);
    const outer = 200, inner = 52;
    if (r < inner || r > outer) return;
    const rIdx = Math.floor(((r - inner) / (outer - inner)) * rings);
    let ang = Math.atan2(x, -y);
    if (ang < 0) ang += Math.PI * 2;
    const sIdx = Math.floor((ang / (Math.PI * 2)) * steps);
    grid[rIdx][sIdx] = !grid[rIdx][sIdx];
    if (window.__PLUGIT__) window.__PLUGIT__.setParam(0, grid[rIdx][sIdx] ? 0.85 : 0.25);
  });

  document.getElementById('shatterBtn').addEventListener('click', () => {
    for (let r = 0; r < rings; ++r)
      for (let s = 0; s < steps; ++s) grid[r][s] = Math.random() > 0.62;
  });

  if (window.__PLUGIT__) {
    window.__PLUGIT__.onTelemetry((t) => {
      liveBeat = t.beat || 0;
      rms = (t.rmsL + t.rmsR) * 0.5;
      beatEl.textContent = 'BEAT ' + liveBeat.toFixed(2);
    });
    window.__PLUGIT__.getParams().then((params) => {
      rack.innerHTML = '';
      params.slice(0, 6).forEach((p) => {
        const row = document.createElement('label');
        row.className = 'paramRow';
        row.innerHTML = '<span>' + (p.label || p.param) + '</span>';
        const sl = document.createElement('input');
        sl.type = 'range'; sl.min = 0; sl.max = 1; sl.step = 0.01; sl.value = p.norm;
        sl.oninput = () => window.__PLUGIT__.setParam(p.id, Number(sl.value));
        row.appendChild(sl);
        rack.appendChild(row);
      });
    });
  }

  function frame() {
    ctx.clearRect(0, 0, cv.width, cv.height);
    const cx = cv.width * 0.5, cy = cv.height * 0.5, outer = 200, inner = 52;
    const stepAng = (Math.PI * 2) / steps;
    const playStep = Math.floor(liveBeat * 4) % steps;
    for (let r = 0; r < rings; ++r) {
      const r0 = inner + (r / rings) * (outer - inner) + 2;
      const r1 = inner + ((r + 1) / rings) * (outer - inner) - 2;
      for (let s = 0; s < steps; ++s) {
        const a0 = s * stepAng - Math.PI * 0.5 + 0.02;
        const a1 = (s + 1) * stepAng - Math.PI * 0.5 - 0.02;
        ctx.beginPath();
        ctx.arc(cx, cy, r1, a0, a1);
        ctx.arc(cx, cy, r0, a1, a0, true);
        ctx.closePath();
        ctx.fillStyle = grid[r][s]
          ? (s === playStep ? '#ffffff' : '#d9f94b')
          : (s === playStep ? '#2c3820' : '#182026');
        ctx.fill();
      }
    }
    ctx.beginPath();
    ctx.arc(cx, cy, inner * (0.72 + rms * 0.25), 0, Math.PI * 2);
    ctx.fillStyle = '#d9f94b';
    ctx.fill();
    requestAnimationFrame(frame);
  }
  requestAnimationFrame(frame);
})();)JS"
        },
        WebUiTemplate{
            "shoal_orbital",
            "SHOAL — Orbital Melody Generator",
            "Deep navy orbital particle visualizer with dotted LED controls and window.__PLUGIT__ MIDI triggers",
            R"HTML(<div class="frame">
  <header class="hdr">
    <span class="title">shoal</span>
    <span class="sub">ORBITAL MELODY GENERATOR</span>
    <button id="pulseNote" class="pillBtn">TRIG C4</button>
  </header>
  <canvas id="orbitalCanvas" width="760" height="320"></canvas>
  <footer class="scales" id="scaleBar"></footer>
</div>)HTML",
            R"CSS(* { box-sizing: border-box; margin: 0; padding: 0; font-family: 'Inter', system-ui, sans-serif; }
body { background: radial-gradient(circle at 50% 45%, #0d1d2e 0%, #050a11 100%); color: #e2eef7; height: 100vh; overflow: hidden; }
.frame { display: flex; flex-direction: column; height: 100vh; padding: 14px; gap: 10px; }
.hdr { display: flex; align-items: center; gap: 12px; }
.title { font-size: 20px; font-weight: 700; color: #34d399; letter-spacing: 0.08em; }
.sub { font-size: 11px; color: #7890a8; letter-spacing: 0.16em; margin-right: auto; }
.pillBtn { background: #10323c; color: #34d399; border: 1px solid #2dd4bf; padding: 6px 14px; border-radius: 999px; cursor: pointer; font-weight: 600; }
#orbitalCanvas { flex: 1; width: 100%; border-radius: 12px; background: rgba(7, 15, 24, 0.72); border: 1px solid #163044; }
.scales { display: flex; gap: 6px; justify-content: center; flex-wrap: wrap; }
.scaleDot { width: 32px; height: 32px; border-radius: 50%; background: #0f1f2e; border: 1px solid #214057; color: #9ec5df; cursor: pointer; font-size: 11px; }
.scaleDot.active { background: #2dd4bf; color: #051317; font-weight: 700; })CSS",
            R"JS((function() {
  const cv = document.getElementById('orbitalCanvas');
  const ctx = cv.getContext('2d');
  const bar = document.getElementById('scaleBar');
  const notes = [60, 62, 64, 67, 69, 72, 74, 76];
  const labels = ['C', 'D', 'E', 'G', 'A', 'C4', 'D4', 'E4'];
  let activeIdx = 0, phase = 0, rms = 0;

  labels.forEach((lbl, i) => {
    const b = document.createElement('button');
    b.className = 'scaleDot' + (i === 0 ? ' active' : '');
    b.textContent = lbl;
    b.onclick = () => {
      document.querySelectorAll('.scaleDot').forEach(x => x.classList.remove('active'));
      b.classList.add('active');
      activeIdx = i;
      if (window.__PLUGIT__) {
        window.__PLUGIT__.noteOn(notes[i], 108);
        setTimeout(() => window.__PLUGIT__.noteOff(notes[i]), 220);
      }
    };
    bar.appendChild(b);
  });

  document.getElementById('pulseNote').onclick = () => {
    if (window.__PLUGIT__) {
      window.__PLUGIT__.noteOn(notes[activeIdx], 112);
      setTimeout(() => window.__PLUGIT__.noteOff(notes[activeIdx]), 260);
    }
  };

  if (window.__PLUGIT__) {
    window.__PLUGIT__.onTelemetry((t) => { rms = (t.rmsL + t.rmsR) * 0.5; });
  }

  function render() {
    phase += 0.02 + rms * 0.08;
    ctx.clearRect(0, 0, cv.width, cv.height);
    const cx = cv.width * 0.5, cy = cv.height * 0.5;
    for (let ring = 1; ring <= 3; ++ring) {
      ctx.beginPath();
      ctx.arc(cx, cy, ring * 44, 0, Math.PI * 2);
      ctx.strokeStyle = 'rgba(45, 212, 191, 0.14)';
      ctx.stroke();
    }
    for (let i = 0; i < 12; ++i) {
      const a = phase * (1 + (i % 3) * 0.35) + i * 0.52;
      const rad = 52 + (i % 3) * 40 + rms * 24;
      const px = cx + Math.cos(a) * rad, py = cy + Math.sin(a) * rad * 0.78;
      ctx.beginPath();
      ctx.arc(px, py, i === activeIdx ? 8 : 5, 0, Math.PI * 2);
      ctx.fillStyle = i === activeIdx ? '#f472b6' : '#34d399';
      ctx.fill();
    }
    ctx.beginPath();
    ctx.arc(cx, cy, 32 + rms * 14, 0, Math.PI * 2);
    ctx.fillStyle = '#4f46e5';
    ctx.fill();
    requestAnimationFrame(render);
  }
  requestAnimationFrame(render);
})();)JS"
        },
        WebUiTemplate{
            "estels_starfield",
            "ESTELS — Starfield Ambient Synth",
            "Luminous celestial starfield canvas with frosted glass footer & micro piano bar",
            R"HTML(<div class="skyShell">
  <header class="skyTop">
    <div class="logo">E S T E L S</div>
    <div class="kbdStrip" id="kbd"></div>
  </header>
  <canvas id="starCanvas" width="800" height="360"></canvas>
  <footer class="glassDock" id="dock"></footer>
</div>)HTML",
            R"CSS(* { box-sizing: border-box; margin: 0; padding: 0; font-family: 'Inter', system-ui, sans-serif; }
body { background: radial-gradient(ellipse at 52% 48%, #231b42 0%, #0d1021 56%, #060811 100%); color: #eef2ff; height: 100vh; overflow: hidden; }
.skyShell { display: flex; flex-direction: column; height: 100vh; padding: 14px; gap: 10px; }
.skyTop { display: flex; align-items: center; justify-content: space-between; }
.logo { font-size: 16px; font-weight: 600; letter-spacing: 0.36em; color: #c7d2fe; }
.kbdStrip { display: flex; gap: 3px; background: rgba(255,255,255,0.06); padding: 4px; border-radius: 6px; border: 1px solid rgba(255,255,255,0.12); }
.keyBtn { width: 22px; height: 26px; border: none; border-radius: 3px; background: rgba(235,241,255,0.88); color: #0f172a; font-size: 9px; cursor: pointer; }
.keyBtn:active { background: #818cf8; color: white; }
#starCanvas { flex: 1; width: 100%; border-radius: 12px; }
.glassDock { display: grid; grid-template-columns: repeat(5, 1fr); gap: 10px; padding: 10px 14px; border-radius: 12px; background: rgba(16, 22, 42, 0.65); backdrop-filter: blur(10px); border: 1px solid rgba(199, 210, 254, 0.16); }
.dockParam { display: flex; flex-direction: column; gap: 4px; font-size: 11px; color: #c7d2fe; }
.dockParam input { accent-color: #a5b4fc; width: 100%; })CSS",
            R"JS((function() {
  const cv = document.getElementById('starCanvas');
  const ctx = cv.getContext('2d');
  const dock = document.getElementById('dock');
  const kbd = document.getElementById('kbd');
  const stars = Array.from({ length: 42 }, (_, i) => ({
    x: ((i * 197 + 43) % 760) + 20,
    y: ((i * 131 + 29) % 320) + 20,
    r: 1.5 + (i % 3) * 1.1,
    ph: i * 0.7
  }));
  let rms = 0, tSec = 0;

  [60, 62, 64, 65, 67, 69, 71, 72].forEach((midi, idx) => {
    const b = document.createElement('button');
    b.className = 'keyBtn';
    b.textContent = ['C','D','E','F','G','A','B','C'][idx];
    b.onmousedown = () => window.__PLUGIT__ && window.__PLUGIT__.noteOn(midi, 100);
    b.onmouseup = () => window.__PLUGIT__ && window.__PLUGIT__.noteOff(midi);
    kbd.appendChild(b);
  });

  if (window.__PLUGIT__) {
    window.__PLUGIT__.onTelemetry((t) => { rms = (t.rmsL + t.rmsR) * 0.5; });
    window.__PLUGIT__.getParams().then((params) => {
      dock.innerHTML = '';
      params.slice(0, 5).forEach((p) => {
        const w = document.createElement('label');
        w.className = 'dockParam';
        w.innerHTML = '<span>' + (p.label || p.param) + '</span>';
        const s = document.createElement('input');
        s.type = 'range'; s.min = 0; s.max = 1; s.step = 0.01; s.value = p.norm;
        s.oninput = () => window.__PLUGIT__.setParam(p.id, Number(s.value));
        w.appendChild(s);
        dock.appendChild(w);
      });
    });
  }

  function tick() {
    tSec += 0.02;
    ctx.clearRect(0, 0, cv.width, cv.height);
    for (const st of stars) {
      const tw = 0.35 + 0.65 * (0.5 + 0.5 * Math.sin(tSec * 1.8 + st.ph)) + rms * 0.5;
      const g = ctx.createRadialGradient(st.x, st.y, 0, st.x, st.y, st.r * 5.0 * (1 + rms));
      g.addColorStop(0, 'rgba(224, 231, 255, ' + Math.min(1, tw) + ')');
      g.addColorStop(1, 'rgba(99, 102, 241, 0)');
      ctx.fillStyle = g;
      ctx.beginPath();
      ctx.arc(st.x, st.y, st.r * 5.0, 0, Math.PI * 2);
      ctx.fill();
    }
    requestAnimationFrame(tick);
  }
  requestAnimationFrame(tick);
})();)JS"
        }
    };
    return kTemplates;
}

const WebUiTemplate* SceneWebUiEditorPanel::findTemplate(std::string_view id)
{
    for (const auto& t : starterTemplates()) {
        if (t.id == id)
            return &t;
    }
    return nullptr;
}

} // namespace plugit::editor
