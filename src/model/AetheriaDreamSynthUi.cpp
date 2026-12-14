#include <string>

namespace plugit::model::detail {

std::string aetheriaWebUiHtml()
{
    return R"HTML(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<title>AETHERIA — Dream Synth</title>
<link rel="stylesheet" href="styles.css">
</head>
<body>
<div id="aetheria-root">
  <div class="ambient-glow glow-a"></div>
  <div class="ambient-glow glow-b"></div>

  <!-- Top Studio Header -->
  <header class="top-bar">
    <div class="brand-cluster">
      <div class="prism-logo" aria-hidden="true">
        <svg viewBox="0 0 32 32" width="24" height="24">
          <defs>
            <linearGradient id="prismG" x1="0%" y1="0%" x2="100%" y2="100%">
              <stop offset="0%" stop-color="#38bdf8"/>
              <stop offset="50%" stop-color="#a855f7"/>
              <stop offset="100%" stop-color="#f472b6"/>
            </linearGradient>
          </defs>
          <polygon points="16,2 29,11 24,28 8,28 3,11" fill="url(#prismG)" fill-opacity="0.22" stroke="url(#prismG)" stroke-width="1.8"/>
          <polyline points="16,2 16,17 29,11" fill="none" stroke="#e0f2fe" stroke-opacity="0.7" stroke-width="1.2"/>
          <line x1="16" y1="17" x2="3" y2="11" stroke="#c084fc" stroke-opacity="0.7" stroke-width="1.2"/>
          <line x1="16" y1="17" x2="24" y2="28" stroke="#38bdf8" stroke-opacity="0.65" stroke-width="1.2"/>
          <circle cx="16" cy="17" r="2.2" fill="#f8fafc"/>
        </svg>
      </div>
      <div class="brand-text">
        <span class="brand-name">AETHERIA</span>
        <span class="brand-tag">DREAM SYNTH</span>
      </div>
    </div>

    <!-- Preset Pill Bar -->
    <div class="preset-bar">
      <button id="btn-prev-preset" class="icon-btn" title="Previous Preset">&#9664;</button>
      <button id="btn-open-browser" class="preset-trigger" title="Open Preset Browser">
        <span id="preset-cat-badge" class="cat-badge">PADS</span>
        <span id="preset-title" class="preset-name">Velvet Aurora</span>
        <span class="caret">&#9662;</span>
      </button>
      <button id="btn-next-preset" class="icon-btn" title="Next Preset">&#9654;</button>
      <button id="btn-fav-preset" class="icon-btn star-btn" title="Favorite Preset">&#9733;</button>
      <button id="btn-save-preset" class="pill-btn" title="Save User Preset">Save</button>
    </div>

    <!-- Performance Actions & Stereo Meter -->
    <div class="header-actions">
      <button id="btn-chord" class="pill-btn chord-btn" title="Hold / Release Dreamy Chord">CHORD</button>
      <button id="btn-ab" class="pill-btn ab-btn" title="Compare State A / B">A</button>
      <button id="btn-dice" class="pill-btn" title="Musical Inspiration Randomize">&#10022; Drift</button>
      <div class="stereo-meter" title="Master Output L / R">
        <div class="meter-track"><div id="meter-l" class="meter-fill"></div></div>
        <div class="meter-track"><div id="meter-r" class="meter-fill"></div></div>
      </div>
    </div>
  </header>

  <!-- Split Eye-Candy Center Stage -->
  <section class="visual-stage">
    <!-- Left: Lunacy-Style 3D Orbital Prism & Morph Core -->
    <div class="glass-panel stage-card" id="prism-card">
      <div class="panel-hdr">
        <span class="dot-accent dot-violet"></span>
        <span class="panel-title">NEBULA PRISM STAGE</span>
        <span id="prism-readout" class="panel-sub">CUTOFF 2.6 kHz &bull; SHIMMER 58%</span>
      </div>
      <div class="canvas-wrap">
        <canvas id="prism-canvas"></canvas>
      </div>
    </div>

    <!-- Right: FabFilter-Style Live FFT Spectrum + Draggable Filter Curve -->
    <div class="glass-panel stage-card" id="spec-card">
      <div class="panel-hdr">
        <span class="dot-accent dot-cyan"></span>
        <span class="panel-title">SPECTRAL RESONATOR</span>
        <span id="filter-readout" class="panel-sub">LP12 &bull; 2600 Hz &bull; Q 0.24</span>
      </div>
      <div class="canvas-wrap">
        <canvas id="spec-canvas"></canvas>
      </div>
    </div>
  </section>

  <!-- Frosted Glass Synthesis Deck (3 Groups, 18 Custom SVG Knobs) -->
  <section class="knob-deck">
    <div class="glass-panel deck-group">
      <div class="group-hdr"><span class="dot-accent dot-violet"></span>SOURCES &amp; HARMONICS</div>
      <div id="group-sources" class="knob-grid"></div>
    </div>
    <div class="glass-panel deck-group">
      <div class="group-hdr"><span class="dot-accent dot-cyan"></span>ENVELOPE &amp; ANALOG</div>
      <div id="group-env" class="knob-grid"></div>
    </div>
    <div class="glass-panel deck-group">
      <div class="group-hdr"><span class="dot-accent dot-rose"></span>SHIMMER &amp; ECHO</div>
      <div id="group-space" class="knob-grid"></div>
    </div>
  </section>

  <!-- Bottom Playable Translucent Glass Keyboard -->
  <footer class="keyboard-dock glass-panel">
    <div class="kb-controls">
      <span class="kb-label">OCTAVE</span>
      <div class="oct-row">
        <button id="oct-down" class="oct-btn" title="Octave Down">-</button>
        <span id="oct-display" class="oct-val">C3</span>
        <button id="oct-up" class="oct-btn" title="Octave Up">+</button>
      </div>
    </div>
    <div id="piano-keys" class="piano-keys"></div>
  </footer>

  <!-- Full-Featured Frosted Preset Browser Overlay -->
  <div id="browser-modal" class="browser-modal hidden">
    <div class="browser-sheet glass-panel">
      <div class="browser-top">
        <div class="browser-title-row">
          <span class="dot-accent dot-cyan"></span>
          <span class="browser-heading">AETHERIA PRESET VAULT</span>
          <span id="browser-count" class="browser-count">12 Sounds</span>
        </div>
        <div class="browser-tools">
          <input id="browser-search" type="search" placeholder="Search dreamy pads, glass keys, shimmer..." autocomplete="off">
          <button id="browser-save-new" class="pill-btn chord-btn">+ Save Current</button>
          <button id="browser-close" class="icon-btn" title="Close Browser">&#10005;</button>
        </div>
      </div>
      <div id="browser-cats" class="cat-pills"></div>
      <div id="browser-list" class="preset-grid"></div>
    </div>
  </div>
</div>
<script src="app.js"></script>
</body>
</html>
)HTML";
}

std::string aetheriaWebUiCss()
{
    std::string css;
    css.reserve(9000);
    css += R"CSS(
:root {
  --bg-0: #050711;
  --bg-1: #0b1022;
  --glass: rgba(15, 22, 42, 0.56);
  --glass-hi: rgba(255, 255, 255, 0.08);
  --border: rgba(148, 163, 184, 0.16);
  --cyan: #38bdf8;
  --violet: #a855f7;
  --rose: #f472b6;
  --text: #f1f5f9;
  --muted: #94a3b8;
}
* { box-sizing: border-box; user-select: none; -webkit-user-select: none; }
html, body {
  margin: 0; padding: 0; width: 100%; height: 100%; overflow: hidden;
  background: radial-gradient(circle at 18% 12%, #131c3a 0%, #070a17 52%, #04060d 100%);
  color: var(--text);
  font-family: "Segoe UI", "Inter", system-ui, sans-serif;
  font-size: 12px;
}
#aetheria-root {
  position: relative; width: 100%; height: 100%;
  display: grid;
  grid-template-rows: 46px minmax(150px, 1.18fr) auto 86px;
  gap: 8px;
  padding: 10px 12px;
  overflow: hidden;
}
.ambient-glow {
  position: absolute; border-radius: 50%; filter: blur(70px);
  pointer-events: none; z-index: 0; opacity: 0.42;
}
.glow-a { width: 380px; height: 260px; left: -60px; top: -40px; background: radial-gradient(circle, rgba(168,85,247,0.45), transparent 70%); }
.glow-b { width: 420px; height: 280px; right: -80px; bottom: 40px; background: radial-gradient(circle, rgba(56,189,248,0.38), transparent 70%); }

.glass-panel {
  position: relative; z-index: 1;
  background: linear-gradient(155deg, rgba(22, 31, 58, 0.72), rgba(10, 14, 29, 0.80));
  border: 1px solid var(--border);
  box-shadow: inset 0 1px 0 rgba(255,255,255,0.08), 0 10px 28px rgba(2, 6, 23, 0.55);
  backdrop-filter: blur(16px);
  border-radius: 12px;
}

.top-bar {
  position: relative; z-index: 2;
  display: flex; align-items: center; justify-content: space-between; gap: 10px;
  padding: 4px 10px;
  background: linear-gradient(90deg, rgba(16, 23, 45, 0.85), rgba(11, 16, 32, 0.88));
  border: 1px solid rgba(148, 163, 184, 0.18);
  border-radius: 12px;
  box-shadow: inset 0 1px 0 rgba(255,255,255,0.09);
}
.brand-cluster { display: flex; align-items: center; gap: 9px; flex-shrink: 0; }
.prism-logo {
  width: 30px; height: 30px; display: grid; place-items: center;
  border-radius: 8px; background: rgba(56, 189, 248, 0.08);
  border: 1px solid rgba(168, 85, 247, 0.35);
}
.brand-text { display: flex; align-items: baseline; gap: 7px; }
.brand-name { font-weight: 700; font-size: 14px; letter-spacing: 0.24em; color: #f8fafc; }
.brand-tag {
  font-size: 9px; font-weight: 600; letter-spacing: 0.14em;
  color: #a5f3fc; background: rgba(56, 189, 248, 0.12);
  border: 1px solid rgba(56, 189, 248, 0.28); padding: 2px 6px; border-radius: 99px;
}

.preset-bar {
  display: flex; align-items: center; gap: 5px;
  background: rgba(5, 8, 18, 0.65); border: 1px solid rgba(148, 163, 184, 0.2);
  border-radius: 9px; padding: 3px 5px; min-width: 260px; max-width: 420px; flex: 1;
}
.preset-trigger {
  flex: 1; display: flex; align-items: center; gap: 7px;
  background: transparent; border: none; color: var(--text);
  padding: 3px 6px; cursor: pointer; text-align: left; border-radius: 6px;
}
.preset-trigger:hover { background: rgba(255,255,255,0.06); }
.cat-badge {
  font-size: 9px; font-weight: 700; letter-spacing: 0.08em;
  color: #e9d5ff; background: rgba(168, 85, 247, 0.22);
  border: 1px solid rgba(168, 85, 247, 0.42); padding: 1px 6px; border-radius: 5px;
}
.preset-name { flex: 1; font-weight: 600; font-size: 12px; white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }
.caret { color: var(--muted); font-size: 10px; }

.icon-btn, .pill-btn, .oct-btn {
  background: rgba(255, 255, 255, 0.05); border: 1px solid rgba(148, 163, 184, 0.2);
  color: var(--text); border-radius: 6px; cursor: pointer;
  font-family: inherit; font-size: 10.5px; font-weight: 600;
  transition: background 0.14s, border-color 0.14s, box-shadow 0.14s;
}
.icon-btn { width: 24px; height: 24px; display: grid; place-items: center; }
.pill-btn { padding: 4px 9px; height: 24px; letter-spacing: 0.05em; }
.icon-btn:hover, .pill-btn:hover, .oct-btn:hover { background: rgba(56, 189, 248, 0.16); border-color: rgba(56, 189, 248, 0.45); }
.star-btn.active { color: #fbbf24; border-color: rgba(251, 191, 36, 0.5); background: rgba(251, 191, 36, 0.12); }
.chord-btn.active {
  color: #04131c; background: linear-gradient(90deg, #38bdf8, #c084fc);
  border-color: transparent; box-shadow: 0 0 14px rgba(56, 189, 248, 0.55);
}
.ab-btn.state-b { background: rgba(244, 114, 182, 0.2); border-color: rgba(244, 114, 182, 0.55); color: #fbcfe8; }

.header-actions { display: flex; align-items: center; gap: 6px; flex-shrink: 0; }
.stereo-meter { display: flex; flex-direction: column; gap: 3px; width: 64px; padding: 3px 5px; background: rgba(3, 6, 14, 0.7); border-radius: 6px; border: 1px solid rgba(148,163,184,0.16); }
.meter-track { width: 100%; height: 4px; background: rgba(255,255,255,0.06); border-radius: 99px; overflow: hidden; }
.meter-fill { width: 0%; height: 100%; border-radius: 99px; background: linear-gradient(90deg, #38bdf8, #a855f7, #f472b6); transition: width 0.04s linear; }
)CSS";
    css += R"CSS(
.visual-stage {
  position: relative; z-index: 1;
  display: grid; grid-template-columns: 1.02fr 1.18fr; gap: 8px;
  min-height: 0;
}
.stage-card { display: flex; flex-direction: column; padding: 7px 9px 8px; min-height: 0; overflow: hidden; }
.panel-hdr {
  display: flex; align-items: center; gap: 7px; margin-bottom: 5px;
  font-size: 10px; font-weight: 700; letter-spacing: 0.12em; color: var(--muted);
}
.panel-title { color: #cbd5e1; }
.panel-sub {
  margin-left: auto; font-size: 9.5px; letter-spacing: 0.05em; color: #a5f3fc;
  background: rgba(6, 10, 24, 0.65); border: 1px solid rgba(56, 189, 248, 0.22);
  padding: 1px 7px; border-radius: 99px; font-weight: 600;
}
.dot-accent { width: 7px; height: 7px; border-radius: 50%; display: inline-block; }
.dot-violet { background: var(--violet); box-shadow: 0 0 8px var(--violet); }
.dot-cyan { background: var(--cyan); box-shadow: 0 0 8px var(--cyan); }
.dot-rose { background: var(--rose); box-shadow: 0 0 8px var(--rose); }
.canvas-wrap {
  position: relative; flex: 1; min-height: 0; width: 100%;
  border-radius: 8px; overflow: hidden;
  background: radial-gradient(circle at 50% 45%, rgba(16, 26, 54, 0.72), rgba(4, 7, 16, 0.94));
  border: 1px solid rgba(148, 163, 184, 0.14);
}
.canvas-wrap canvas { width: 100%; height: 100%; display: block; cursor: crosshair; }

.knob-deck {
  position: relative; z-index: 1;
  display: grid; grid-template-columns: 1.45fr 1fr 1.45fr; gap: 8px;
}
.deck-group { padding: 7px 9px 8px; display: flex; flex-direction: column; gap: 5px; }
.group-hdr {
  display: flex; align-items: center; gap: 6px;
  font-size: 9.5px; font-weight: 700; letter-spacing: 0.14em; color: #94a3b8;
}
.knob-grid {
  display: grid; grid-template-columns: repeat(auto-fit, minmax(64px, 1fr));
  gap: 4px; align-items: center;
}
.knob-cell {
  display: flex; flex-direction: column; align-items: center; gap: 1px;
  padding: 2px 1px; border-radius: 8px; cursor: ns-resize;
  transition: background 0.12s;
}
.knob-cell:hover { background: rgba(255, 255, 255, 0.04); }
.knob-svg { width: 48px; height: 48px; overflow: visible; }
.knob-lbl { font-size: 9.5px; font-weight: 600; color: #cbd5e1; letter-spacing: 0.03em; white-space: nowrap; }
.knob-val { font-size: 9px; font-weight: 600; color: #7dd3fc; font-variant-numeric: tabular-nums; }

.keyboard-dock {
  display: flex; align-items: stretch; gap: 10px; padding: 7px 10px;
}
.kb-controls {
  display: flex; flex-direction: column; align-items: center; justify-content: center;
  gap: 7px; width: 92px; padding: 6px 8px; flex-shrink: 0;
  background: rgba(5, 8, 18, 0.65); border-radius: 8px; border: 1px solid rgba(148,163,184,0.16);
}
.kb-label { font-size: 9px; font-weight: 700; letter-spacing: 0.14em; color: var(--muted); }
.oct-row { display: flex; align-items: center; justify-content: center; gap: 6px; }
.oct-val { font-size: 12px; font-weight: 700; color: var(--cyan); min-width: 22px; text-align: center; }
.oct-btn { width: 22px; height: 22px; display: grid; place-items: center; line-height: 1; padding: 0; font-size: 13px; }
.piano-keys { position: relative; flex: 1; display: flex; gap: 2px; height: 100%; }
.white-key {
  flex: 1; position: relative; border-radius: 4px 4px 6px 6px; cursor: pointer;
  background: linear-gradient(180deg, rgba(226, 232, 240, 0.90), rgba(148, 163, 184, 0.78));
  border: 1px solid rgba(255, 255, 255, 0.35);
  box-shadow: inset 0 -3px 0 rgba(15, 23, 42, 0.25);
  display: flex; align-items: flex-end; justify-content: center; padding-bottom: 3px;
  font-size: 8.5px; font-weight: 700; color: #334155;
  transition: transform 0.05s, background 0.06s, box-shadow 0.08s;
}
.white-key.active {
  background: linear-gradient(180deg, #7dd3fc, #a855f7);
  color: #ffffff; transform: translateY(1px);
  box-shadow: 0 0 14px rgba(56, 189, 248, 0.7);
}
.black-key {
  position: absolute; top: 0; height: 62%; z-index: 3; cursor: pointer;
  border-radius: 0 0 4px 4px;
  background: linear-gradient(180deg, #1e293b, #090d1a);
  border: 1px solid rgba(148, 163, 184, 0.28);
  box-shadow: 0 4px 8px rgba(0, 0, 0, 0.65);
  transition: background 0.06s, box-shadow 0.08s;
}
.black-key.active {
  background: linear-gradient(180deg, #38bdf8, #7e22ce);
  box-shadow: 0 0 12px rgba(168, 85, 247, 0.85);
}

.browser-modal {
  position: fixed; inset: 0; z-index: 50;
  background: rgba(3, 5, 14, 0.72); backdrop-filter: blur(10px);
  display: flex; align-items: center; justify-content: center; padding: 24px;
}
.browser-modal.hidden { display: none; }
.browser-sheet {
  width: min(760px, 94vw); height: min(440px, 86vh);
  padding: 14px 16px; display: flex; flex-direction: column; gap: 10px;
}
.browser-top { display: flex; align-items: center; justify-content: space-between; gap: 10px; flex-wrap: wrap; }
.browser-title-row { display: flex; align-items: center; gap: 8px; }
.browser-heading { font-size: 13px; font-weight: 700; letter-spacing: 0.16em; }
.browser-count { font-size: 10.5px; color: var(--muted); }
.browser-tools { display: flex; align-items: center; gap: 6px; }
#browser-search {
  width: 220px; height: 26px; padding: 0 10px; border-radius: 7px;
  border: 1px solid rgba(148, 163, 184, 0.25); background: rgba(4, 7, 16, 0.75);
  color: var(--text); font-family: inherit; font-size: 11px; outline: none;
}
#browser-search:focus { border-color: var(--cyan); }
.cat-pills { display: flex; gap: 6px; flex-wrap: wrap; }
.cat-pill {
  padding: 3px 10px; border-radius: 99px; font-size: 10px; font-weight: 600;
  background: rgba(255,255,255,0.05); border: 1px solid rgba(148,163,184,0.2);
  color: var(--muted); cursor: pointer;
}
.cat-pill.active { background: rgba(56, 189, 248, 0.2); border-color: var(--cyan); color: #e0f2fe; }
.preset-grid {
  flex: 1; overflow-y: auto; display: grid;
  grid-template-columns: repeat(auto-fill, minmax(215px, 1fr));
  gap: 8px; padding-right: 4px;
}
.preset-item {
  display: flex; flex-direction: column; gap: 4px; padding: 9px 11px;
  border-radius: 9px; background: rgba(8, 12, 26, 0.72);
  border: 1px solid rgba(148, 163, 184, 0.16); cursor: pointer; text-align: left;
  transition: border-color 0.12s, background 0.12s;
}
.preset-item:hover { background: rgba(56, 189, 248, 0.10); border-color: rgba(56, 189, 248, 0.42); }
.preset-item.selected { background: rgba(168, 85, 247, 0.16); border-color: var(--violet); }
.preset-item-top { display: flex; align-items: center; justify-content: space-between; gap: 6px; }
.preset-item-name { font-weight: 700; font-size: 12px; color: #f8fafc; }
.preset-item-desc { font-size: 10px; color: var(--muted); line-height: 1.3; }
)CSS";
    return css;
}

std::string aetheriaWebUiJs()
{
    std::string js;
    js.reserve(24000);
    js += R"JS(
(function() {
  const PARAM_DEFS = [
    { id: "detune",       label: "Detune",     group: "sources", color: "#a855f7", min: 0.0,   max: 1.0,     def: 0.38, skew: 1.0,  fmt: (v) => Math.round(v * 100) + "%" },
    { id: "saw_lvl",      label: "Saw Mix",    group: "sources", color: "#a855f7", min: 0.0,   max: 1.0,     def: 0.68, skew: 1.0,  fmt: (v) => Math.round(v * 100) + "%" },
    { id: "fm_index",     label: "Crystal FM", group: "sources", color: "#c084fc", min: 0.0,   max: 8.0,     def: 1.4,  skew: 0.5,  fmt: (v) => v.toFixed(2) },
    { id: "fm_ratio",     label: "FM Ratio",   group: "sources", color: "#c084fc", min: 0.25,  max: 12.0,    def: 2.0,  skew: 0.5,  fmt: (v) => v.toFixed(2) + "x" },
    { id: "fm_lvl",       label: "FM Mix",     group: "sources", color: "#818cf8", min: 0.0,   max: 1.0,     def: 0.36, skew: 1.0,  fmt: (v) => Math.round(v * 100) + "%" },
    { id: "sub_lvl",      label: "Sub",        group: "sources", color: "#818cf8", min: 0.0,   max: 1.0,     def: 0.32, skew: 1.0,  fmt: (v) => Math.round(v * 100) + "%" },

    { id: "attack",       label: "Attack",     group: "env",     color: "#38bdf8", min: 0.001, max: 5.0,     def: 0.35, skew: 0.4,  fmt: (v) => v >= 1.0 ? v.toFixed(2) + " s" : Math.round(v * 1000) + " ms" },
    { id: "release",      label: "Release",    group: "env",     color: "#38bdf8", min: 0.001, max: 8.0,     def: 1.45, skew: 0.4,  fmt: (v) => v >= 1.0 ? v.toFixed(2) + " s" : Math.round(v * 1000) + " ms" },
    { id: "chorus_mix",   label: "Ensemble",   group: "env",     color: "#22d3ee", min: 0.0,   max: 1.0,     def: 0.42, skew: 1.0,  fmt: (v) => Math.round(v * 100) + "%" },
    { id: "tape_drive",   label: "Tape Warm",  group: "env",     color: "#22d3ee", min: 0.5,   max: 8.0,     def: 1.6,  skew: 1.0,  fmt: (v) => v.toFixed(1) + "x" },

    { id: "shimmer",      label: "Shimmer",    group: "space",   color: "#f472b6", min: 0.0,   max: 0.9,     def: 0.52, skew: 1.0,  fmt: (v) => Math.round((v / 0.9) * 100) + "%" },
    { id: "reverb_mix",   label: "Space Mix",  group: "space",   color: "#f472b6", min: 0.0,   max: 1.0,     def: 0.48, skew: 1.0,  fmt: (v) => Math.round(v * 100) + "%" },
    { id: "reverb_decay", label: "Decay",      group: "space",   color: "#e879f9", min: 0.2,   max: 0.96,    def: 0.86, skew: 1.0,  fmt: (v) => Math.round(v * 100) + "%" },
    { id: "delay_mix",    label: "Echo Mix",   group: "space",   color: "#c084fc", min: 0.0,   max: 1.0,     def: 0.32, skew: 1.0,  fmt: (v) => Math.round(v * 100) + "%" },
    { id: "delay_fb",     label: "Feedback",   group: "space",   color: "#c084fc", min: 0.0,   max: 0.92,    def: 0.46, skew: 1.0,  fmt: (v) => Math.round(v * 100) + "%" },
    { id: "master",       label: "Output",     group: "space",   color: "#38bdf8", min: 0.0,   max: 2.0,     def: 0.82, skew: 1.0,  fmt: (v) => Math.round(v * 100) + "%" }
  ];
  const HIDDEN_DEFS = {
    cutoff: { min: 20.0, max: 20000.0, def: 2600.0, skew: 0.35 },
    res:    { min: 0.0,  max: 0.98,    def: 0.24,   skew: 1.0 }
  };

  function normFromPlain(plain, d) {
    const p = Math.max(0, Math.min(1, (plain - d.min) / Math.max(1e-6, d.max - d.min)));
    return Math.pow(p, d.skew);
  }
  function plainFromNorm(norm, d) {
    const n = Math.max(0, Math.min(1, norm));
    return d.min + (d.max - d.min) * Math.pow(n, 1.0 / d.skew);
  }

  const state = {};
  for (const d of PARAM_DEFS) state[d.id] = normFromPlain(d.def, d);
  state.cutoff = normFromPlain(HIDDEN_DEFS.cutoff.def, HIDDEN_DEFS.cutoff);
  state.res    = normFromPlain(HIDDEN_DEFS.res.def, HIDDEN_DEFS.res);

  let stateA = { ...state };
  let stateB = { ...state };
  let activeSlot = "A";

  const FACTORY_BANK = [
    { name: "Velvet Aurora", cat: "Pads", fav: true, desc: "Lush wide supersaw + crystalline octave shimmer", vals: { detune: 0.38, saw_lvl: 0.68, fm_index: 1.4, fm_ratio: 2.0, fm_lvl: 0.36, sub_lvl: 0.32, cutoff: 2600, res: 0.24, attack: 0.35, release: 1.45, chorus_mix: 0.42, tape_drive: 1.6, shimmer: 0.52, reverb_mix: 0.48, reverb_decay: 0.86, delay_mix: 0.32, delay_fb: 0.46, master: 0.82 } },
    { name: "Lunacy Prism", cat: "Pads", fav: true, desc: "Glass FM overtones orbiting a resonant cavern", vals: { detune: 0.56, saw_lvl: 0.45, fm_index: 3.1, fm_ratio: 3.0, fm_lvl: 0.62, sub_lvl: 0.40, cutoff: 3800, res: 0.42, attack: 0.48, release: 2.1, chorus_mix: 0.62, tape_drive: 1.2, shimmer: 0.72, reverb_mix: 0.62, reverb_decay: 0.90, delay_mix: 0.44, delay_fb: 0.58, master: 0.78 } },
    { name: "FabGlass Keys", cat: "Keys", fav: true, desc: "Silk electric bell keys with sparkling tail", vals: { detune: 0.14, saw_lvl: 0.28, fm_index: 2.2, fm_ratio: 4.0, fm_lvl: 0.74, sub_lvl: 0.22, cutoff: 5400, res: 0.18, attack: 0.008, release: 0.85, chorus_mix: 0.36, tape_drive: 1.4, shimmer: 0.38, reverb_mix: 0.42, reverb_decay: 0.78, delay_mix: 0.28, delay_fb: 0.38, master: 0.86 } },
    { name: "Midnight Tape", cat: "Keys", fav: false, desc: "Lo-fi warm saturated chords with drifted echo", vals: { detune: 0.44, saw_lvl: 0.74, fm_index: 0.75, fm_ratio: 1.5, fm_lvl: 0.25, sub_lvl: 0.46, cutoff: 1450, res: 0.32, attack: 0.06, release: 0.95, chorus_mix: 0.55, tape_drive: 3.6, shimmer: 0.18, reverb_mix: 0.38, reverb_decay: 0.74, delay_mix: 0.40, delay_fb: 0.52, master: 0.80 } },
    { name: "Celestial Choir", cat: "Pads", fav: true, desc: "Slow cathedral bloom with high fifth harmonic shimmer", vals: { detune: 0.68, saw_lvl: 0.76, fm_index: 1.85, fm_ratio: 1.5, fm_lvl: 0.42, sub_lvl: 0.35, cutoff: 2100, res: 0.28, attack: 0.95, release: 2.8, chorus_mix: 0.68, tape_drive: 1.3, shimmer: 0.80, reverb_mix: 0.72, reverb_decay: 0.93, delay_mix: 0.30, delay_fb: 0.48, master: 0.76 } },
    { name: "Neon Raindrop", cat: "Plucks", fav: false, desc: "Crisp glassy arpeggio pluck with ping-pong delay", vals: { detune: 0.22, saw_lvl: 0.40, fm_index: 3.4, fm_ratio: 2.5, fm_lvl: 0.68, sub_lvl: 0.18, cutoff: 6200, res: 0.35, attack: 0.004, release: 0.42, chorus_mix: 0.30, tape_drive: 1.8, shimmer: 0.45, reverb_mix: 0.40, reverb_decay: 0.80, delay_mix: 0.52, delay_fb: 0.62, master: 0.84 } },
    { name: "Submerged Horizon", cat: "Textures", fav: false, desc: "Deep ocean sub floor under filtered tape mist", vals: { detune: 0.52, saw_lvl: 0.60, fm_index: 0.9, fm_ratio: 0.5, fm_lvl: 0.34, sub_lvl: 0.78, cutoff: 780, res: 0.46, attack: 0.65, release: 2.4, chorus_mix: 0.50, tape_drive: 2.8, shimmer: 0.32, reverb_mix: 0.64, reverb_decay: 0.91, delay_mix: 0.38, delay_fb: 0.56, master: 0.82 } },
    { name: "Solar Flare", cat: "Pads", fav: false, desc: "Bright stadium supersaw wash with golden saturation", vals: { detune: 0.78, saw_lvl: 0.90, fm_index: 1.2, fm_ratio: 2.0, fm_lvl: 0.22, sub_lvl: 0.48, cutoff: 7800, res: 0.20, attack: 0.22, release: 1.25, chorus_mix: 0.58, tape_drive: 2.4, shimmer: 0.56, reverb_mix: 0.46, reverb_decay: 0.84, delay_mix: 0.26, delay_fb: 0.40, master: 0.76 } },
    { name: "Astral Pluck", cat: "Plucks", fav: true, desc: "Resonant liquid pluck dancing into shimmer space", vals: { detune: 0.18, saw_lvl: 0.55, fm_index: 2.6, fm_ratio: 5.0, fm_lvl: 0.52, sub_lvl: 0.25, cutoff: 4100, res: 0.54, attack: 0.003, release: 0.55, chorus_mix: 0.28, tape_drive: 1.5, shimmer: 0.64, reverb_mix: 0.54, reverb_decay: 0.85, delay_mix: 0.48, delay_fb: 0.60, master: 0.82 } },
    { name: "Cloud Drift", cat: "Textures", fav: false, desc: "Weightless ambient haze with endless feedback tails", vals: { detune: 0.60, saw_lvl: 0.48, fm_index: 1.6, fm_ratio: 3.5, fm_lvl: 0.46, sub_lvl: 0.28, cutoff: 1850, res: 0.22, attack: 1.20, release: 3.4, chorus_mix: 0.72, tape_drive: 1.1, shimmer: 0.76, reverb_mix: 0.78, reverb_decay: 0.94, delay_mix: 0.55, delay_fb: 0.72, master: 0.75 } },
    { name: "Obsidian Halo", cat: "Textures", fav: false, desc: "Dark metallic FM resonance with slow swell", vals: { detune: 0.34, saw_lvl: 0.32, fm_index: 4.8, fm_ratio: 1.41, fm_lvl: 0.66, sub_lvl: 0.52, cutoff: 1950, res: 0.58, attack: 0.55, release: 1.9, chorus_mix: 0.44, tape_drive: 3.1, shimmer: 0.48, reverb_mix: 0.58, reverb_decay: 0.88, delay_mix: 0.36, delay_fb: 0.54, master: 0.78 } },
    { name: "Starlight Harp", cat: "Plucks", fav: false, desc: "Delicate celesta chimes floating in prism air", vals: { detune: 0.10, saw_lvl: 0.20, fm_index: 2.9, fm_ratio: 6.0, fm_lvl: 0.80, sub_lvl: 0.14, cutoff: 8400, res: 0.16, attack: 0.005, release: 1.15, chorus_mix: 0.40, tape_drive: 1.0, shimmer: 0.68, reverb_mix: 0.56, reverb_decay: 0.87, delay_mix: 0.42, delay_fb: 0.50, master: 0.84 } }
  ];
)JS";
    js += R"JS(
  let userBank = [];
  try { userBank = JSON.parse(localStorage.getItem("aetheria_user_presets_v1") || "[]"); } catch (_) { userBank = []; }
  let allPresets = [...FACTORY_BANK, ...userBank];
  let currentPresetIdx = 0;
  let browserCat = "All";

  function sendParam(id, norm) {
    const n = Math.max(0, Math.min(1, norm));
    state[id] = n;
    if (window.__PLUGIT__) window.__PLUGIT__.setParam(id, n);
    updateKnobVisual(id);
    updateReadouts();
  }

  function buildKnobs() {
    const groups = {
      sources: document.getElementById("group-sources"),
      env: document.getElementById("group-env"),
      space: document.getElementById("group-space")
    };
    const r = 18, cx = 24, cy = 24;
    const a0 = -2.356194, a1 = 2.356194;
    function arcPath(start, end) {
      const x1 = cx + Math.sin(start) * r, y1 = cy - Math.cos(start) * r;
      const x2 = cx + Math.sin(end) * r,   y2 = cy - Math.cos(end) * r;
      const large = Math.abs(end - start) > Math.PI ? 1 : 0;
      return `M ${x1.toFixed(2)} ${y1.toFixed(2)} A ${r} ${r} 0 ${large} 1 ${x2.toFixed(2)} ${y2.toFixed(2)}`;
    }
    const trackD = arcPath(a0, a1);

    for (const def of PARAM_DEFS) {
      const cell = document.createElement("div");
      cell.className = "knob-cell";
      cell.dataset.id = def.id;
      cell.innerHTML = `
        <svg class="knob-svg" viewBox="0 0 48 48">
          <defs>
            <radialGradient id="cap_${def.id}" cx="35%" cy="30%" r="70%">
              <stop offset="0%" stop-color="#334155"/>
              <stop offset="65%" stop-color="#0f172a"/>
              <stop offset="100%" stop-color="#050814"/>
            </radialGradient>
          </defs>
          <path d="${trackD}" fill="none" stroke="rgba(148,163,184,0.18)" stroke-width="3.2" stroke-linecap="round"/>
          <path id="arc_${def.id}" d="${trackD}" fill="none" stroke="${def.color}" stroke-width="3.4" stroke-linecap="round" style="filter: drop-shadow(0 0 5px ${def.color}88);"/>
          <circle cx="${cx}" cy="${cy}" r="13.2" fill="url(#cap_${def.id})" stroke="rgba(255,255,255,0.16)" stroke-width="1"/>
          <line id="ptr_${def.id}" x1="${cx}" y1="${cy}" x2="${cx}" y2="${cy - 10}" stroke="#f8fafc" stroke-width="2" stroke-linecap="round"/>
        </svg>
        <div class="knob-lbl">${def.label}</div>
        <div id="val_${def.id}" class="knob-val"></div>
      `;
      groups[def.group].appendChild(cell);

      let dragging = false, startY = 0, startNorm = 0;
      cell.addEventListener("pointerdown", (e) => {
        dragging = true; startY = e.clientY; startNorm = state[def.id];
        cell.setPointerCapture(e.pointerId);
      });
      cell.addEventListener("pointermove", (e) => {
        if (!dragging) return;
        const sens = e.shiftKey ? 420 : 140;
        sendParam(def.id, startNorm + (startY - e.clientY) / sens);
      });
      cell.addEventListener("pointerup", (e) => { dragging = false; });
      cell.addEventListener("dblclick", () => sendParam(def.id, normFromPlain(def.def, def)));
      cell.addEventListener("wheel", (e) => {
        e.preventDefault();
        const step = (e.shiftKey ? 0.01 : 0.04) * (e.deltaY < 0 ? 1 : -1);
        sendParam(def.id, state[def.id] + step);
      }, { passive: false });

      updateKnobVisual(def.id);
    }
  }

  function updateKnobVisual(id) {
    const def = PARAM_DEFS.find((p) => p.id === id);
    if (!def) return;
    const norm = Math.max(0, Math.min(1, state[id]));
    const r = 18, cx = 24, cy = 24;
    const a0 = -2.356194, a1 = 2.356194;
    const aVal = a0 + norm * (a1 - a0);
    const x1 = cx + Math.sin(a0) * r, y1 = cy - Math.cos(a0) * r;
    const x2 = cx + Math.sin(aVal) * r, y2 = cy - Math.cos(aVal) * r;
    const large = Math.abs(aVal - a0) > Math.PI ? 1 : 0;
    const arcEl = document.getElementById("arc_" + id);
    const ptrEl = document.getElementById("ptr_" + id);
    const valEl = document.getElementById("val_" + id);
    if (arcEl) arcEl.setAttribute("d", norm < 0.005 ? `M ${x1.toFixed(2)} ${y1.toFixed(2)}` : `M ${x1.toFixed(2)} ${y1.toFixed(2)} A ${r} ${r} 0 ${large} 1 ${x2.toFixed(2)} ${y2.toFixed(2)}`);
    if (ptrEl) {
      ptrEl.setAttribute("x2", (cx + Math.sin(aVal) * 10.5).toFixed(2));
      ptrEl.setAttribute("y2", (cy - Math.cos(aVal) * 10.5).toFixed(2));
    }
    if (valEl) valEl.textContent = def.fmt(plainFromNorm(norm, def));
  }

  function updateReadouts() {
    const cutHz = plainFromNorm(state.cutoff, HIDDEN_DEFS.cutoff);
    const qVal  = plainFromNorm(state.res, HIDDEN_DEFS.res);
    const shPct = Math.round(state.shimmer * 100);
    const hzTxt = cutHz >= 1000 ? (cutHz / 1000).toFixed(2) + " kHz" : Math.round(cutHz) + " Hz";
    document.getElementById("prism-readout").textContent = `CUTOFF ${hzTxt} \u2022 SHIMMER ${shPct}%`;
    document.getElementById("filter-readout").textContent = `ZDF LP12 \u2022 ${hzTxt} \u2022 Q ${qVal.toFixed(2)}`;
  }

  function loadPreset(idx) {
    currentPresetIdx = (idx + allPresets.length) % allPresets.length;
    const p = allPresets[currentPresetIdx];
    document.getElementById("preset-title").textContent = p.name;
    document.getElementById("preset-cat-badge").textContent = p.cat.toUpperCase();
    document.getElementById("btn-fav-preset").classList.toggle("active", !!p.fav);
    for (const [k, plain] of Object.entries(p.vals)) {
      const def = PARAM_DEFS.find((d) => d.id === k) || HIDDEN_DEFS[k];
      if (def) sendParam(k, normFromPlain(plain, def));
    }
    renderBrowserList();
  }

  function renderBrowserList() {
    const q = (document.getElementById("browser-search").value || "").toLowerCase().trim();
    const cats = ["All", "Favorites", "Pads", "Keys", "Plucks", "Textures", "User"];
    const catRow = document.getElementById("browser-cats");
    catRow.innerHTML = "";
    for (const c of cats) {
      const btn = document.createElement("button");
      btn.className = "cat-pill" + (browserCat === c ? " active" : "");
      btn.textContent = c;
      btn.onclick = () => { browserCat = c; renderBrowserList(); };
      catRow.appendChild(btn);
    }

    const listEl = document.getElementById("browser-list");
    listEl.innerHTML = "";
    let shown = 0;
    allPresets.forEach((p, idx) => {
      if (browserCat === "Favorites" && !p.fav) return;
      if (browserCat !== "All" && browserCat !== "Favorites" && p.cat !== browserCat) return;
      if (q && !(p.name.toLowerCase().includes(q) || p.desc.toLowerCase().includes(q) || p.cat.toLowerCase().includes(q))) return;
      shown++;
      const card = document.createElement("button");
      card.className = "preset-item" + (idx === currentPresetIdx ? " selected" : "");
      card.innerHTML = `
        <div class="preset-item-top">
          <span class="preset-item-name">${p.name}</span>
          <span class="cat-badge">${p.cat.toUpperCase()}</span>
        </div>
        <div class="preset-item-desc">${p.desc}</div>
      `;
      card.onclick = () => { loadPreset(idx); };
      listEl.appendChild(card);
    });
    document.getElementById("browser-count").textContent = `${shown} Sounds`;
  }
)JS";
    js += R"JS(
  // Header controls + Chord Audition + A/B + Randomize
  let chordActive = false;
  const chordNotes = [48, 55, 59, 62, 67]; // Cmaj9 dreamy pad voicing
  document.getElementById("btn-chord").onclick = () => {
    chordActive = !chordActive;
    document.getElementById("btn-chord").classList.toggle("active", chordActive);
    for (const n of chordNotes) {
      if (window.__PLUGIT__) {
        if (chordActive) window.__PLUGIT__.noteOn(n, 92);
        else window.__PLUGIT__.noteOff(n);
      }
      const el = document.querySelector(`[data-midi="${n}"]`);
      if (el) el.classList.toggle("active", chordActive);
    }
  };

  document.getElementById("btn-prev-preset").onclick = () => loadPreset(currentPresetIdx - 1);
  document.getElementById("btn-next-preset").onclick = () => loadPreset(currentPresetIdx + 1);
  document.getElementById("btn-open-browser").onclick = () => {
    renderBrowserList();
    document.getElementById("browser-modal").classList.remove("hidden");
  };
  document.getElementById("browser-close").onclick = () => document.getElementById("browser-modal").classList.add("hidden");
  document.getElementById("browser-search").oninput = renderBrowserList;
  document.getElementById("btn-fav-preset").onclick = () => {
    allPresets[currentPresetIdx].fav = !allPresets[currentPresetIdx].fav;
    document.getElementById("btn-fav-preset").classList.toggle("active", !!allPresets[currentPresetIdx].fav);
    renderBrowserList();
  };

  function saveCurrentPreset() {
    const vals = {};
    for (const d of PARAM_DEFS) vals[d.id] = Number(plainFromNorm(state[d.id], d).toFixed(4));
    vals.cutoff = Number(plainFromNorm(state.cutoff, HIDDEN_DEFS.cutoff).toFixed(2));
    vals.res = Number(plainFromNorm(state.res, HIDDEN_DEFS.res).toFixed(4));
    const num = userBank.length + 1;
    const entry = { name: `Dream User ${num}`, cat: "User", fav: true, desc: "Custom AETHERIA nebula patch", vals };
    userBank.push(entry);
    allPresets = [...FACTORY_BANK, ...userBank];
    try { localStorage.setItem("aetheria_user_presets_v1", JSON.stringify(userBank)); } catch (_) {}
    loadPreset(allPresets.length - 1);
  }
  document.getElementById("btn-save-preset").onclick = saveCurrentPreset;
  document.getElementById("browser-save-new").onclick = saveCurrentPreset;

  document.getElementById("btn-ab").onclick = () => {
    if (activeSlot === "A") { stateA = { ...state }; activeSlot = "B"; Object.assign(state, stateB); }
    else { stateB = { ...state }; activeSlot = "A"; Object.assign(state, stateA); }
    const btn = document.getElementById("btn-ab");
    btn.textContent = activeSlot;
    btn.classList.toggle("state-b", activeSlot === "B");
    for (const k of Object.keys(state)) sendParam(k, state[k]);
  };

  document.getElementById("btn-dice").onclick = () => {
    const rnd = (a, b) => a + Math.random() * (b - a);
    sendParam("detune", rnd(0.18, 0.72));
    sendParam("fm_index", rnd(0.15, 0.55));
    sendParam("fm_lvl", rnd(0.20, 0.68));
    sendParam("cutoff", rnd(0.32, 0.78));
    sendParam("res", rnd(0.12, 0.48));
    sendParam("shimmer", rnd(0.28, 0.82));
    sendParam("reverb_mix", rnd(0.32, 0.70));
    sendParam("delay_mix", rnd(0.18, 0.52));
    sendParam("chorus_mix", rnd(0.25, 0.68));
  };

  // Playable 3-Octave (+ top C) Translucent Keyboard
  let baseOctave = 3;
  const whiteNames = ["C","D","E","F","G","A","B"];
  const whiteSemis = [0, 2, 4, 5, 7, 9, 11];
  const blackOffsets = [
    { semi: 1, slot: 0.68 }, { semi: 3, slot: 1.72 },
    { semi: 6, slot: 3.66 }, { semi: 8, slot: 4.70 }, { semi: 10, slot: 5.74 }
  ];
  let heldMouseNote = -1;

  function buildKeyboard() {
    const root = document.getElementById("piano-keys");
    root.innerHTML = "";
    document.getElementById("oct-display").textContent = "C" + baseOctave;
    const baseMidi = (baseOctave + 1) * 12;
    const numOctaves = 3;
    const totalWhites = numOctaves * 7 + 1;

    for (let i = 0; i < totalWhites; i++) {
      const oct = Math.floor(i / 7);
      const wi = i % 7;
      const midi = baseMidi + oct * 12 + whiteSemis[wi];
      const k = document.createElement("div");
      k.className = "white-key";
      k.dataset.midi = midi;
      if (wi === 0) k.textContent = "C" + (baseOctave + oct);
      root.appendChild(k);
    }
    for (let oct = 0; oct < numOctaves; oct++) {
      for (const b of blackOffsets) {
        const midi = baseMidi + oct * 12 + b.semi;
        const bk = document.createElement("div");
        bk.className = "black-key";
        bk.dataset.midi = midi;
        const pct = ((oct * 7 + b.slot) / totalWhites) * 100;
        bk.style.left = pct.toFixed(3) + "%";
        bk.style.width = (60 / totalWhites).toFixed(3) + "%";
        root.appendChild(bk);
      }
    }

    function playNote(m) {
      if (m === heldMouseNote) return;
      if (heldMouseNote >= 0) {
        if (window.__PLUGIT__) window.__PLUGIT__.noteOff(heldMouseNote);
        const old = root.querySelector(`[data-midi="${heldMouseNote}"]`);
        if (old) old.classList.remove("active");
      }
      heldMouseNote = m;
      if (m >= 0) {
        if (window.__PLUGIT__) window.__PLUGIT__.noteOn(m, 108);
        const cur = root.querySelector(`[data-midi="${m}"]`);
        if (cur) cur.classList.add("active");
      }
    }
    root.onpointerdown = (e) => {
      const m = Number(e.target.dataset.midi || -1);
      if (m >= 0) { root.setPointerCapture(e.pointerId); playNote(m); }
    };
    root.onpointermove = (e) => {
      if (heldMouseNote < 0) return;
      const el = document.elementFromPoint(e.clientX, e.clientY);
      const m = el ? Number(el.dataset.midi || -1) : -1;
      if (m >= 0 && m !== heldMouseNote) playNote(m);
    };
    root.onpointerup = () => playNote(-1);
    root.onpointercancel = () => playNote(-1);
  }
  document.getElementById("oct-down").onclick = () => { baseOctave = Math.max(1, baseOctave - 1); buildKeyboard(); };
  document.getElementById("oct-up").onclick   = () => { baseOctave = Math.min(5, baseOctave + 1); buildKeyboard(); };

  // Live Telemetry + 60fps Dual Canvases (3D Prism Orbit + FabFilter Spectral Filter)
  const smoothSpec = new Float32Array(32);
  const peakSpec   = new Float32Array(32);
  let rmsSmooth = 0, peakSmooth = 0, animT = 0;

  if (window.__PLUGIT__) {
    window.__PLUGIT__.onTelemetry((t) => {
      if (!t) return;
      const r = Math.max(t.rmsL || 0, t.rmsR || 0);
      const p = Math.max(t.peakL || 0, t.peakR || 0);
      rmsSmooth = rmsSmooth * 0.72 + r * 0.28;
      peakSmooth = Math.max(p, peakSmooth * 0.88);
      document.getElementById("meter-l").style.width = Math.min(100, (t.rmsL || 0) * 140).toFixed(1) + "%";
      document.getElementById("meter-r").style.width = Math.min(100, (t.rmsR || 0) * 140).toFixed(1) + "%";
      if (Array.isArray(t.spectrum)) {
        for (let i = 0; i < 32; i++) {
          const v = Math.min(1.0, Math.max(0.0, t.spectrum[i] || 0));
          smoothSpec[i] = smoothSpec[i] * 0.64 + v * 0.36;
          peakSpec[i] = Math.max(smoothSpec[i], peakSpec[i] * 0.965);
        }
      }
    });
    window.__PLUGIT__.onParamChanged((ev) => {
      if (ev && ev.id && typeof ev.norm === "number") {
        state[ev.id] = ev.norm;
        updateKnobVisual(ev.id);
        updateReadouts();
      }
    });
    window.__PLUGIT__.getParams().then((arr) => {
      if (!Array.isArray(arr)) return;
      for (const p of arr) {
        if (p && p.id && typeof p.norm === "number") {
          state[p.id] = p.norm;
          updateKnobVisual(p.id);
        }
      }
      updateReadouts();
    });
  }
)JS";
    js += R"JS(
  // 3D Orbital Prism & Nebula Morph Stage (Left Canvas)
  const prismCanvas = document.getElementById("prism-canvas");
  const prismCtx = prismCanvas.getContext("2d");
  const stars = Array.from({ length: 58 }, (_, i) => ({
    a: (i * 2.39996), r: 0.14 + (i / 58) * 0.82, spd: 0.12 + (i % 7) * 0.04, sz: 0.8 + (i % 4) * 0.55
  }));
  const morphTrail = [];
  let dragPrism = false;

  // Octahedron / Prism geometry
  const verts = [[0,-1,0],[1,0,0],[0,0,1],[-1,0,0],[0,0,-1],[0,1,0]];
  const edges = [[0,1],[0,2],[0,3],[0,4],[5,1],[5,2],[5,3],[5,4],[1,2],[2,3],[3,4],[4,1]];
  const faces = [[0,1,2],[0,2,3],[0,3,4],[0,4,1],[5,2,1],[5,3,2],[5,4,3],[5,1,4]];

  function updatePrismFromPt(e) {
    const r = prismCanvas.getBoundingClientRect();
    const nx = Math.max(0, Math.min(1, (e.clientX - r.left) / Math.max(1, r.width)));
    const ny = Math.max(0, Math.min(1, 1.0 - (e.clientY - r.top) / Math.max(1, r.height)));
    sendParam("cutoff", 0.12 + nx * 0.84);
    sendParam("shimmer", ny);
    sendParam("reverb_mix", 0.15 + ny * 0.75);
  }
  prismCanvas.addEventListener("pointerdown", (e) => { dragPrism = true; prismCanvas.setPointerCapture(e.pointerId); updatePrismFromPt(e); });
  prismCanvas.addEventListener("pointermove", (e) => { if (dragPrism) updatePrismFromPt(e); });
  prismCanvas.addEventListener("pointerup", () => { dragPrism = false; });

  // FabFilter Spectral Resonator + Draggable ZDF SVF Curve (Right Canvas)
  const specCanvas = document.getElementById("spec-canvas");
  const specCtx = specCanvas.getContext("2d");
  let dragSpec = false;

  function cutoffNormToLogX(norm) {
    const hz = plainFromNorm(norm, HIDDEN_DEFS.cutoff);
    return Math.max(0, Math.min(1, Math.log10(Math.max(20, hz) / 20.0) / 3.0));
  }
  function logXToCutoffNorm(lx) {
    const hz = 20.0 * Math.pow(1000.0, Math.max(0, Math.min(1, lx)));
    return normFromPlain(hz, HIDDEN_DEFS.cutoff);
  }
  function updateFilterFromPt(e) {
    const r = specCanvas.getBoundingClientRect();
    const lx = (e.clientX - r.left) / Math.max(1, r.width);
    const ly = 1.0 - (e.clientY - r.top) / Math.max(1, r.height);
    sendParam("cutoff", logXToCutoffNorm(lx));
    sendParam("res", Math.max(0, Math.min(1, (ly - 0.16) / 0.72)));
  }
  specCanvas.addEventListener("pointerdown", (e) => { dragSpec = true; specCanvas.setPointerCapture(e.pointerId); updateFilterFromPt(e); });
  specCanvas.addEventListener("pointermove", (e) => { if (dragSpec) updateFilterFromPt(e); });
  specCanvas.addEventListener("pointerup", () => { dragSpec = false; });
  specCanvas.addEventListener("wheel", (e) => {
    e.preventDefault();
    sendParam("res", state.res + (e.deltaY < 0 ? 0.05 : -0.05));
  }, { passive: false });

  function fitCanvas(c) {
    const dpr = Math.min(2, window.devicePixelRatio || 1);
    const w = Math.max(10, Math.round(c.clientWidth * dpr));
    const h = Math.max(10, Math.round(c.clientHeight * dpr));
    if (c.width !== w || c.height !== h) { c.width = w; c.height = h; }
    return { w, h, dpr };
  }

  function frame() {
    animT += 0.016 + rmsSmooth * 0.032;

    // --- 1. Draw Lunacy Nebula Prism Stage ---
    {
      const { w, h, dpr } = fitCanvas(prismCanvas);
      const ctx = prismCtx;
      ctx.clearRect(0, 0, w, h);

      const orbNx = (state.cutoff - 0.12) / 0.84;
      const orbNy = 1.0 - state.shimmer;
      const ox = Math.max(0.08, Math.min(0.92, orbNx)) * w;
      const oy = Math.max(0.10, Math.min(0.90, orbNy)) * h;
      morphTrail.push({ x: ox, y: oy });
      if (morphTrail.length > 18) morphTrail.shift();

      // Atmospheric radial nebula backdrop
      const neb = ctx.createRadialGradient(ox, oy, 4 * dpr, ox, oy, Math.max(w, h) * 0.58);
      neb.addColorStop(0, `rgba(168, 85, 247, ${(0.24 + rmsSmooth * 0.30).toFixed(3)})`);
      neb.addColorStop(0.45, `rgba(56, 189, 248, ${(0.12 + state.shimmer * 0.16).toFixed(3)})`);
      neb.addColorStop(1, "rgba(4, 7, 16, 0)");
      ctx.fillStyle = neb;
      ctx.fillRect(0, 0, w, h);

      // Orbiting shimmer dust particles
      const cx = w * 0.5, cy = h * 0.52;
      const maxR = Math.min(w, h) * 0.44;
      for (let i = 0; i < stars.length; i++) {
        const s = stars[i];
        const ang = s.a + animT * s.spd * (0.4 + state.chorus_mix * 1.1);
        const px = cx + Math.cos(ang) * maxR * s.r * (1.0 + state.detune * 0.22);
        const py = cy + Math.sin(ang) * maxR * s.r * 0.58;
        const alpha = 0.22 + 0.55 * state.shimmer + rmsSmooth * 0.35;
        ctx.fillStyle = (i % 3 === 0) ? `rgba(244,114,182,${alpha})` : (i % 2 === 0 ? `rgba(56,189,248,${alpha})` : `rgba(192,132,252,${alpha})`);
        ctx.beginPath();
        ctx.arc(px, py, s.sz * dpr * (1 + rmsSmooth * 0.6), 0, Math.PI * 2);
        ctx.fill();
      }

      // Rotating tilted orbital ellipses
      for (let ring = 0; ring < 2; ring++) {
        ctx.save();
        ctx.translate(ox, oy);
        ctx.rotate(animT * (ring === 0 ? 0.35 : -0.25) + state.detune * 0.8);
        ctx.strokeStyle = ring === 0 ? "rgba(56, 189, 248, 0.26)" : "rgba(244, 114, 182, 0.22)";
        ctx.lineWidth = 1.2 * dpr;
        ctx.beginPath();
        ctx.ellipse(0, 0, maxR * (0.58 + ring * 0.18), maxR * (0.20 + ring * 0.10), 0, 0, Math.PI * 2);
        ctx.stroke();
        ctx.restore();
      }

      // 3D Crystalline Octahedron Prism centered around live morph orb
      const sc = maxR * (0.42 + state.shimmer * 0.16 + rmsSmooth * 0.14);
      const yaw = animT * (0.55 + state.fm_index * 0.4);
      const pitch = 0.42 + Math.sin(animT * 0.5) * 0.24 + (state.shimmer - 0.5) * 0.4;
      const proj = verts.map(([vx, vy, vz]) => {
        const rx = vx * Math.cos(yaw) - vz * Math.sin(yaw);
        const rz = vx * Math.sin(yaw) + vz * Math.cos(yaw);
        const py = vy * Math.cos(pitch) - rz * Math.sin(pitch);
        const pz = vy * Math.sin(pitch) + rz * Math.cos(pitch);
        const persp = 2.6 / (3.1 + pz);
        return [ox + rx * sc * persp, oy + py * sc * persp, pz];
      });

      const sortedFaces = faces.map((f) => ({
        f, z: (proj[f[0]][2] + proj[f[1]][2] + proj[f[2]][2]) / 3
      })).sort((a, b) => b.z - a.z);

      for (let i = 0; i < sortedFaces.length; i++) {
        const [a, b, c] = sortedFaces[i].f;
        ctx.beginPath();
        ctx.moveTo(proj[a][0], proj[a][1]);
        ctx.lineTo(proj[b][0], proj[b][1]);
        ctx.lineTo(proj[c][0], proj[c][1]);
        ctx.closePath();
        const fAlpha = 0.10 + Math.max(0, -sortedFaces[i].z) * 0.20 + rmsSmooth * 0.12;
        ctx.fillStyle = (i % 2 === 0) ? `rgba(56, 189, 248, ${fAlpha})` : `rgba(168, 85, 247, ${fAlpha})`;
        ctx.fill();
      }
      ctx.strokeStyle = `rgba(224, 242, 254, ${(0.58 + rmsSmooth * 0.42).toFixed(3)})`;
      ctx.lineWidth = 1.35 * dpr;
      for (const [a, b] of edges) {
        ctx.beginPath();
        ctx.moveTo(proj[a][0], proj[a][1]);
        ctx.lineTo(proj[b][0], proj[b][1]);
        ctx.stroke();
      }

      // Comet trail + luminous morph handle
      for (let i = 1; i < morphTrail.length; i++) {
        const alpha = (i / morphTrail.length) * 0.42;
        ctx.strokeStyle = `rgba(125, 211, 252, ${alpha})`;
        ctx.lineWidth = (i / morphTrail.length) * 3.5 * dpr;
        ctx.beginPath();
        ctx.moveTo(morphTrail[i - 1].x, morphTrail[i - 1].y);
        ctx.lineTo(morphTrail[i].x, morphTrail[i].y);
        ctx.stroke();
      }
      ctx.fillStyle = "#f8fafc";
      ctx.shadowColor = "#38bdf8";
      ctx.shadowBlur = 12 * dpr;
      ctx.beginPath();
      ctx.arc(ox, oy, 4.2 * dpr, 0, Math.PI * 2);
      ctx.fill();
      ctx.shadowBlur = 0;
    }

    // --- 2. Draw FabFilter Spectral Resonator + Draggable SVF Curve ---
    {
      const { w, h, dpr } = fitCanvas(specCanvas);
      const ctx = specCtx;
      ctx.clearRect(0, 0, w, h);

      // Log-frequency vertical grid lines (50, 100, 200, 500, 1k, 2k, 5k, 10k)
      const gridHz = [50, 100, 200, 500, 1000, 2000, 5000, 10000];
      const labels = { 100: "100", 1000: "1k", 10000: "10k" };
      ctx.font = `${9.5 * dpr}px Segoe UI, sans-serif`;
      for (const hz of gridHz) {
        const gx = (Math.log10(hz / 20.0) / 3.0) * w;
        ctx.strokeStyle = labels[hz] ? "rgba(148,163,184,0.18)" : "rgba(148,163,184,0.08)";
        ctx.lineWidth = 1;
        ctx.beginPath(); ctx.moveTo(gx, 0); ctx.lineTo(gx, h); ctx.stroke();
        if (labels[hz]) {
          ctx.fillStyle = "rgba(148,163,184,0.55)";
          ctx.fillText(labels[hz], gx + 4 * dpr, h - 6 * dpr);
        }
      }
      for (let row = 1; row <= 3; row++) {
        const gy = (row / 4) * h;
        ctx.strokeStyle = "rgba(148,163,184,0.08)";
        ctx.beginPath(); ctx.moveTo(0, gy); ctx.lineTo(w, gy); ctx.stroke();
      }

      // Smoothed 32-band Live FFT Spectrum with Gradient Area Fill
      ctx.beginPath();
      ctx.moveTo(0, h);
      for (let i = 0; i < 32; i++) {
        const sx = (i / 31) * w;
        const amp = Math.pow(smoothSpec[i], 0.65);
        const sy = h - Math.max(2, amp * h * 0.88);
        if (i === 0) ctx.lineTo(sx, sy);
        else {
          const px = ((i - 1) / 31) * w;
          const pAmp = Math.pow(smoothSpec[i - 1], 0.65);
          const py = h - Math.max(2, pAmp * h * 0.88);
          ctx.quadraticCurveTo(px, py, (px + sx) * 0.5, (py + sy) * 0.5);
        }
      }
      ctx.lineTo(w, h);
      ctx.closePath();
      const specGrad = ctx.createLinearGradient(0, 0, w, h);
      specGrad.addColorStop(0, "rgba(168, 85, 247, 0.42)");
      specGrad.addColorStop(0.55, "rgba(56, 189, 248, 0.34)");
      specGrad.addColorStop(1, "rgba(244, 114, 182, 0.28)");
      ctx.fillStyle = specGrad;
      ctx.fill();

      // Peak-hold hairline
      ctx.beginPath();
      for (let i = 0; i < 32; i++) {
        const sx = (i / 31) * w;
        const sy = h - Math.max(2, Math.pow(peakSpec[i], 0.65) * h * 0.88);
        if (i === 0) ctx.moveTo(sx, sy); else ctx.lineTo(sx, sy);
      }
      ctx.strokeStyle = "rgba(192, 132, 252, 0.48)";
      ctx.lineWidth = 1.2 * dpr;
      ctx.stroke();

      // 2-Pole ZDF SVF Frequency Magnitude Curve
      const cutHz = plainFromNorm(state.cutoff, HIDDEN_DEFS.cutoff);
      const qNorm = state.res;
      const Q = 0.65 + qNorm * 8.5;
      const zeroY = h * 0.50;
      const pxPerDb = h * 0.014;

      ctx.beginPath();
      const samples = 96;
      for (let i = 0; i <= samples; i++) {
        const lx = i / samples;
        const f = 20.0 * Math.pow(1000.0, lx);
        const ratio = f / Math.max(20.0, cutHz);
        const r2 = ratio * ratio;
        const mag = 1.0 / Math.sqrt((1.0 - r2) * (1.0 - r2) + (ratio / Q) * (ratio / Q));
        const db = Math.max(-28, Math.min(20, 20.0 * Math.log10(Math.max(1e-4, mag))));
        const cx = lx * w;
        const cy = Math.max(6 * dpr, Math.min(h - 6 * dpr, zeroY - db * pxPerDb));
        if (i === 0) ctx.moveTo(cx, cy); else ctx.lineTo(cx, cy);
      }
      ctx.save();
      ctx.lineTo(w, h); ctx.lineTo(0, h); ctx.closePath();
      const curveFill = ctx.createLinearGradient(0, 0, 0, h);
      curveFill.addColorStop(0, "rgba(56, 189, 248, 0.18)");
      curveFill.addColorStop(1, "rgba(56, 189, 248, 0.0)");
      ctx.fillStyle = curveFill;
      ctx.fill();
      ctx.restore();

      ctx.strokeStyle = "#38bdf8";
      ctx.shadowColor = "#38bdf8";
      ctx.shadowBlur = 10 * dpr;
      ctx.lineWidth = 2.2 * dpr;
      ctx.stroke();
      ctx.shadowBlur = 0;

      // Draggable FabFilter Luminous Handle Node
      const hx = cutoffNormToLogX(state.cutoff) * w;
      const hy = (1.0 - (0.16 + state.res * 0.72)) * h;
      ctx.fillStyle = "rgba(56, 189, 248, 0.25)";
      ctx.beginPath(); ctx.arc(hx, hy, 12 * dpr, 0, Math.PI * 2); ctx.fill();
      ctx.fillStyle = "#f8fafc";
      ctx.strokeStyle = "#38bdf8";
      ctx.lineWidth = 2.2 * dpr;
      ctx.beginPath(); ctx.arc(hx, hy, 6 * dpr, 0, Math.PI * 2); ctx.fill(); ctx.stroke();
    }

    requestAnimationFrame(frame);
  }

  buildKnobs();
  buildKeyboard();
  updateReadouts();
  requestAnimationFrame(frame);
})();
)JS";
    return js;
}

} // namespace plugit::model::detail
