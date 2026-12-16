#!/usr/bin/env python3
"""
Commercial-grade dataset generator for Plugit Studio (1.5B GGUF / BYOK evaluation).

Generates validated ChatML .jsonl examples across:
  - Boutique native JUCE + OpenGL #version 330 core reflection/shader synths & FX
  - Self-contained WebView2 HTML/CSS/JS photoreal hardware & glass skins
  - Pure standalone 3D Jolt physics & 2D games (ZERO synth instrument)
  - Paired [EDIT] surgical diffs, [DSP] UI-locked backend wiring, [UI] GLSL/CSS restyles,
    and custom datit.vm DSP modules

All candidates pass static checks + native `plugit-cli` validate/doctor (+ WAV render checks).
"""

from __future__ import annotations

import argparse
import concurrent.futures
import copy
import hashlib
import json
import random
import sys
from pathlib import Path
from typing import Any

from boutique_skins import (
    SHADER_BRUSHED_HARDWARE,
    SHADER_CELESTIAL_SPHERES,
    SHADER_CHROME_ORBIT_REFLECT,
    SHADER_NEBULA_COSMIC,
    SHADER_TUBE_FILAMENT_GLOW,
    build_arcturus_analog_panel,
    build_game_3d_scene,
    build_gyre16_panel,
    build_lumen_reflection_panel,
    build_nebula_panel,
    build_reel_echo_panel,
    build_shatter_fx_panel,
    build_tessera_panel,
    build_walnut_six_panel,
    build_webview_boutique_skin,
)
from build_baseline_dataset import (
    STYLE_THEMES,
    SYS_CREATE,
    SYS_DSP,
    SYS_MODIFY,
    SYS_UI,
    build_dsp_context_slice,
    build_modify_context_slice,
    build_ui_context_slice,
    collect_node_types,
    compact_patch_for_training,
    node_hints_block,
)
from plugit_validate import (
    estimate_chatml_tokens,
    find_plugit_cli,
    validate_jsonl_row,
    validate_patch_cli,
    validate_patch_static,
)

# Diverse visual palettes matching flagship plugins (ARBG ints)
PALETTES = [
    ("Cosmic Indigo", 0xff0d1226, 0xff161f3f, 0xff6366f1, 0xffeef2ff),
    ("Midnight Cyan", 0xff090f18, 0xff111c2b, 0xff22d3ee, 0xfff0f9ff),
    ("Emerald Obsidian", 0xff06110e, 0xff0c1e18, 0xff10b981, 0xffecfdf5),
    ("Amber Crimson", 0xff140a0c, 0xff221115, 0xfff97316, 0xfffff7ed),
    ("Violet Nebula", 0xff0e091a, 0xff18102d, 0xffa855f7, 0xfff5f3ff),
    ("Brushed Titanium", 0xff12161c, 0xff1e2631, 0xff38bdf8, 0xfff8fafc),
]

SYNTH_NAMES = [
    "NEBULA", "AETHERIA", "LUMEN", "VELVET ECHO", "WALNUT SIX", "ARCTURUS 8",
    "TESSERA", "CHRONOS", "SOLSTICE", "ORBITAL", "PRISM CORE", "HYPERION",
    "VESPERA", "DRIFT PAD", "AURA FM", "CRYSTAL KEYS", "ANALOG BRASS", "NOCTURNE",
]

FX_NAMES = [
    "REEL ECHO RE-7", "FOLDTAPE", "SHATTER", "CATHEDRAL", "TAPE WARP",
    "VALVE DRIVE", "SPACE VAULT", "GLITCH MATRIX", "VINTAGE COIL", "DIFFUSION",
]

OSC_TYPES = [
    ("osc.basic", "waveform", "freqHz"),
    ("osc.supersaw", "detune", "spread"),
    ("osc.wavetable", "morph", "freqHz"),
    ("osc.fm2", "fmAmount", "freqHz"),
]


def default_repo_root() -> Path:
    return Path(__file__).resolve().parents[2]


def _color_family_from_argb(argb: int) -> str:
    """Derives an accurate English color family name from a 32-bit ARGB color integer."""
    r = (int(argb) >> 16) & 0xFF
    g = (int(argb) >> 8) & 0xFF
    b = int(argb) & 0xFF
    if b > r + 35 and g < r + 40 and b > 160 and r > 110:
        return rng_pick_fixed(argb, ("cosmic violet", "midnight purple", "nebula violet"))
    if b > g + 35 and b > r + 35:
        return "cosmic indigo" if r > 70 else "electric blue"
    if g > r + 40 and b > r + 40:
        return "cyan" if b >= g else "teal emerald"
    if g > r + 35 and g > b + 20:
        return "emerald green"
    if r > b + 60 and g > b + 40:
        return "warm amber gold"
    if r > g + 50 and r > b + 50:
        return "crimson ruby"
    return "brushed silver"


def rng_pick_fixed(seed_val: int, choices: tuple[str, ...]) -> str:
    return choices[int(seed_val) % len(choices)]


def _describe_native_prompt(
    rng: random.Random, arch_key: str, title: str, pal_name: object, acc_c: int, bg_c: int
) -> str:
    """Builds natural, feature-accurate English prompts with zero internal archetype IDs."""
    acc_hex = f"#{int(acc_c) & 0xFFFFFF:06X}"
    bg_hex = f"#{int(bg_c) & 0xFFFFFF:06X}"
    col_word = _color_family_from_argb(acc_c)
    pal_clean = str(pal_name).replace("_", " ").replace("-", " ").strip().lower()
    if pal_clean in ("", "none", "default"):
        pal_clean = col_word

    accent_phrase = (
        f"{col_word} {acc_hex} accents"
        if rng.random() < 0.70
        else f"{pal_clean} glowing highlights"
    )
    bg_phrase = f"dark {bg_hex} chassis" if rng.random() < 0.25 else "deep midnight chassis"

    if arch_key == "nebula":
        pool = [
            f"midnight cosmic polysynth '{title}' with glowing nebula GPU shader display, {accent_phrase}, panel reflections and aligned keyboard",
            f"modern space ambient synthesizer '{title}' in {bg_phrase} with swirling cosmic nebula shader, {accent_phrase}, stereo reverb and full piano keys",
            f"boutique cosmic wavetable synth '{title}' featuring animated nebula backdrop shader, {accent_phrase}, glass floor sheen and aligned keyboard",
        ]
    elif arch_key == "lumen":
        pool = [
            f"glossy dark reflective polyphonic synth '{title}' with crisp brushed aluminum knobs, glassy floor reflections and aligned keyboard",
            f"modern atmospheric studio synthesizer '{title}' with metallic hardware bevels, dual envelopes, shimmer reverb and full piano keys",
            f"polished obsidian glass polysynth '{title}' with silver studio controls, clear readout display and aligned keyboard",
        ]
    elif arch_key == "tessera":
        pool = [
            f"minimalist geometric dark hardware polysynth '{title}' with crimson accents, clean modular grid and aligned keyboard",
            f"sleek architectural studio synth '{title}' with matte slate faceplate, warm overdrive, chorus and lower piano layout",
            f"precision modern digital-analog synthesizer '{title}' with dark anodized panel, scarlet markers and aligned keyboard",
        ]
    elif arch_key == "arcturus":
        pool = [
            f"vintage 80s mahogany wood-sided analog synth '{title}' with warm amber glow, dual envelopes, pitch and mod wheels and aligned keyboard",
            f"classic 80s-90s old-fashioned wooden analog synthesizer '{title}' with warm filter drive, mahogany trim and aligned piano",
            f"retro brass-and-mahogany polysynth '{title}' with glowing amber switches, silky pad warmth and full keyboard",
        ]
    elif arch_key == "walnut_six":
        pool = [
            f"80s-90s vintage walnut wooden cheek analog polysynth '{title}' with brushed silver faceplate, waveform toggles and aligned keyboard",
            f"dreamy retro mahogany-trimmed synth '{title}' with brushed steel panel, warm wavetable pad, tape warmth and piano keys",
            f"classic old-fashioned wooden polysynth '{title}' with oiled walnut side panels, analog vintage switches and clean aligned keyboard",
        ]
    elif arch_key == "walnut_tube_shader":
        pool = [
            f"dreamy 80s-90s wooden cheek polysynth '{title}' with warm analog tube filaments shader display, warm wavetable pad, tape saturation, shimmer reverb and aligned keyboard",
            f"retro walnut wood side-panel synth '{title}' with glowing warm vacuum tube GPU shader, vintage silver faceplate, warm pad and piano keys",
            f"old-fashioned wooden analog synth '{title}' featuring warm glowing tube filament shader window, wooden cheeks, stereo tape warmth and full aligned keyboard",
        ]
    elif arch_key == "gyre16":
        pool = [
            f"industrial cyan-lit 16-voice digital polysynth '{title}' with orbital ring dials, crisp spectrum display and aligned keyboard",
            f"futuristic midnight synth '{title}' with glowing teal meters, wavetable sweeps, chorus reverb and piano keys",
            f"modern workstation synthesizer '{title}' with electric cyan encoders, warm studio drive and full keyboard",
        ]
    elif arch_key == "reel_echo":
        pool = [
            f"vintage reel-to-reel tape echo hardware rack effect '{title}' with brushed aluminum faceplate, VU meters and warm saturation",
            f"analog magnetic tape delay and reverb unit '{title}' with metallic chassis, glowing dual meters and rotary dials",
            f"retro studio tape machine FX rack '{title}' with machined silver front panel, warm wow-flutter grit and feedback knobs",
        ]
    else:  # shatter FX
        pool = [
            f"modern studio multi-FX distortion and shimmer rack '{title}' with glowing gold accents, wavefolder drive and wet/dry controls",
            f"punchy hardware saturator and stereo space effect '{title}' with brushed dark alloy faceplate and crisp telemetry meters",
            f"commercial mastering drive and reverb rack '{title}' with warm amber highlights and sculpted knobs",
        ]
    return rng.choice(pool)


def _describe_webview_prompt(rng: random.Random, variant: str, title: str) -> str:
    """Builds natural English prompts for WebView2 HTML/CSS/JS boutique skins."""
    pools = {
        "nebula": [
            f"sleek HTML/CSS/JS WebView2 cosmic midnight synthesizer '{title}' with frosted glass, violet glow, floor shadows and interactive piano",
            f"modern CSS glassmorphism space polysynth '{title}' with animated backdrop glow, soft reflections and interactive keyboard",
        ],
        "lumen": [
            f"sleek HTML/CSS/JS WebView2 reflective silver-glass synthesizer '{title}' with brushed chrome bevels, live meters and piano keys",
            f"modern hardware-styled CSS WebView2 synth '{title}' with studio metallic controls, pad filter knobs and responsive keyboard",
        ],
        "tessera": [
            f"sleek HTML/CSS/JS WebView2 matte slate architectural synth '{title}' with crimson glow rings, modular grid and interactive keyboard",
            f"clean dark minimalist CSS WebView2 synthesizer '{title}' with precision rotary knobs, overdrive FX and lower keyboard",
        ],
        "arcturus": [
            f"sleek HTML/CSS/JS WebView2 retro 80s mahogany wood-trimmed analog synth '{title}' with warm amber switches and interactive piano",
            f"vintage old-fashioned HTML/CSS/JS wooden polysynth '{title}' with walnut cheeks, warm analog glow and playable piano keys",
        ],
    }
    if variant in pools:
        return rng.choice(pools[variant])
    return f"modern CSS/WebView2 vintage tape echo rack '{title}' with brushed silver faceplate and live RMS scope"


def _describe_showcase_prompt(rng: random.Random, cp: dict) -> str:
    """Derives an accurate natural-English description from a showcase patch's graph and scene."""
    meta = cp.get("meta", {})
    scene = cp.get("scene", {})
    graph = cp.get("graph", {})
    name = meta.get("name", "Showcase")
    role = meta.get("pluginRole", "instrument")
    raw_cat = meta.get("category", "Synth" if role == "instrument" else "FX")
    cat = raw_cat.split("(")[0].strip().lower()
    cat_map = {
        "synthesizers": "synthesizer",
        "studio fx & mastering": "studio FX rack",
        "modular, datit & utilities": "modular DSP unit",
        "acoustic & physical": "physical-modeling instrument",
    }
    cat = cat_map.get(cat, cat or ("synthesizer" if role == "instrument" else "effect rack"))
    nodes = [n.get("typeId", "") for n in graph.get("nodes", [])]
    feats = []
    if any("fm" in t for t in nodes):
        feats.append("FM synthesis")
    if any("wavetable" in t for t in nodes):
        feats.append("wavetable oscillator")
    if any("saw" in t or "sub" in t for t in nodes):
        feats.append("analog subtractive voice")
    if any("reverb" in t or "shimmer" in t for t in nodes):
        feats.append("stereo reverb")
    if any("delay" in t or "tape" in t for t in nodes):
        feats.append("delay texture")
    if any("chorus" in t or "phaser" in t for t in nodes):
        feats.append("analog modulation")
    if scene.get("gpuShaderEnabled"):
        feats.append("live GPU shader visuals")
    if any((w.get("kind") or w.get("type")) == "Keyboard" for w in scene.get("widgets", [])):
        feats.append("aligned piano keyboard")
    feat_txt = ", ".join(feats[:4]) if feats else "expressive DSP chain and polished controls"
    return f"boutique {cat} '{name}' with {feat_txt}"


def humanize_prompt(rng: random.Random, core_desc: str, style_tag: str = "") -> str:
    """Generates natural musician, producer shorthand, or casual human-style phrasings."""
    r = rng.random()
    extra = f" {style_tag}" if style_tag else ""
    if r < 0.45:
        prefixes = ["Build", "Create", "Design", "Make a studio-grade", "Generate"]
        return f"{rng.choice(prefixes)} {core_desc}{extra}"
    if r < 0.78:
        # Shorthand producer prompt (space-padded so words like 'standard'/'band' never break)
        short = core_desc.replace(" with ", " + ").replace(" and ", " + ").replace("a complete ", "")
        return f"{short}{extra}".strip()
    # Casual / imperfect grammar / realistic human typing
    casual = [
        f"make {core_desc}{extra} look crisp and modern",
        f"pls create {core_desc}{extra} ready to play",
        f"need {core_desc}{extra} clean aligned ui",
    ]
    return rng.choice(casual)


# ---------------------------------------------------------------------------
# Parametric Validated Patch Builders (Synth, FX, WebView2 CSS, 3D/2D Games)
# ---------------------------------------------------------------------------

def build_poly_synth_graph(rng: random.Random) -> tuple[dict[str, Any], dict[str, int]]:
    osc_tid, osc_p, osc_det = rng.choice(OSC_TYPES)
    rev_tid = rng.choice(["fx.fdn_reverb", "fx.shimmer_fdn"])
    use_cutoff = rng.uniform(900.0, 7500.0)
    osc_params: dict[str, float] = {"level": round(rng.uniform(0.68, 0.88), 2)}
    if osc_tid == "osc.basic":
        osc_params["waveform"] = float(rng.choice([0, 1, 2]))
    elif osc_tid == "osc.supersaw":
        osc_params["detune"] = round(rng.uniform(0.15, 0.55), 2)
        osc_params["spread"] = round(rng.uniform(0.4, 0.9), 2)
    elif osc_tid == "osc.wavetable":
        osc_params["morph"] = round(rng.uniform(0.1, 0.8), 2)
    else:
        osc_params["fmAmount"] = round(rng.uniform(0.2, 0.7), 2)

    poly_nodes = [
        {"id": 11, "typeId": "poly.voice_info", "label": "Voice", "pos": {"x": 60, "y": 100}},
        {"id": 12, "typeId": osc_tid, "label": "Osc", "pos": {"x": 240, "y": 80}, "params": osc_params},
        {"id": 13, "typeId": "flt.moog_ladder_nl", "label": "Ladder", "pos": {"x": 420, "y": 80},
         "params": {"cutoffHz": round(use_cutoff, 1), "resonance": round(rng.uniform(0.15, 0.52), 2), "drive": round(rng.uniform(1.0, 2.2), 2)}},
        {"id": 14, "typeId": "mod.adsr", "label": "Env", "pos": {"x": 240, "y": 240},
         "params": {"attack": round(rng.uniform(0.01, 0.35), 3), "decay": round(rng.uniform(0.2, 1.1), 2),
                    "sustain": round(rng.uniform(0.45, 0.85), 2), "release": round(rng.uniform(0.25, 1.3), 2)}},
        {"id": 15, "typeId": "util.gain", "label": "VCA", "pos": {"x": 580, "y": 110}, "params": {"gain": 0.0}},
        {"id": 16, "typeId": "poly.audio_out", "label": "Voice Out", "pos": {"x": 760, "y": 110}},
    ]
    osc_out_cables = [
        {"id": 101, "signalType": "CV", "srcNodeId": 11, "srcPort": 0, "dstNodeId": 12, "dstPort": 0},
        {"id": 102, "signalType": "CV", "srcNodeId": 11, "srcPort": 2, "dstNodeId": 14, "dstPort": 0},
        {"id": 103, "signalType": "Audio", "srcNodeId": 12, "srcPort": 0, "dstNodeId": 13, "dstPort": 0},
        {"id": 104, "signalType": "Audio", "srcNodeId": 13, "srcPort": 0, "dstNodeId": 15, "dstPort": 0},
        {"id": 105, "signalType": "CV", "srcNodeId": 14, "srcPort": 0, "dstNodeId": 15, "dstPort": 1},
        {"id": 106, "signalType": "Audio", "srcNodeId": 15, "srcPort": 0, "dstNodeId": 16, "dstPort": 0},
        {"id": 107, "signalType": "Audio", "srcNodeId": 15, "srcPort": 0, "dstNodeId": 16, "dstPort": 1},
    ]
    root_graph = {
        "masterAudioOutNodeId": 5,
        "nodes": [
            {"id": 1, "typeId": "core.midi_in", "label": "MIDI In", "pos": {"x": 60, "y": 140}},
            {"id": 2, "typeId": "mod.poly_module", "label": "Poly Synth", "pos": {"x": 240, "y": 140},
             "params": {"voices": 8.0, "polyGain": 0.72},
             "subgraph": {"nodes": poly_nodes, "cables": osc_out_cables}},
            {"id": 4, "typeId": "fx.tape_sat", "label": "Saturation", "pos": {"x": 450, "y": 140},
             "params": {"drive": round(rng.uniform(1.1, 2.8), 2), "mix": round(rng.uniform(0.25, 0.75), 2)}},
            {"id": 3, "typeId": rev_tid, "label": "Space", "pos": {"x": 640, "y": 140},
             "params": {"decay": round(rng.uniform(0.5, 0.88), 2), "mix": round(rng.uniform(0.2, 0.5), 2)}},
            {"id": 5, "typeId": "core.audio_out", "label": "Audio Out", "pos": {"x": 840, "y": 140}},
        ],
        "cables": [
            {"id": 201, "signalType": "Midi", "srcNodeId": 1, "srcPort": 0, "dstNodeId": 2, "dstPort": 0},
            {"id": 202, "signalType": "Audio", "srcNodeId": 2, "srcPort": 0, "dstNodeId": 4, "dstPort": 0},
            {"id": 203, "signalType": "Audio", "srcNodeId": 2, "srcPort": 1, "dstNodeId": 4, "dstPort": 1},
            {"id": 204, "signalType": "Audio", "srcNodeId": 4, "srcPort": 0, "dstNodeId": 3, "dstPort": 0},
            {"id": 205, "signalType": "Audio", "srcNodeId": 4, "srcPort": 1, "dstNodeId": 3, "dstPort": 1},
            {"id": 206, "signalType": "Audio", "srcNodeId": 3, "srcPort": 0, "dstNodeId": 5, "dstPort": 0},
            {"id": 207, "signalType": "Audio", "srcNodeId": 3, "srcPort": 1, "dstNodeId": 5, "dstPort": 1},
        ],
    }
    ids = {"midi": 1, "poly": 2, "osc": 12, "flt": 13, "adsr": 14, "gain": 15, "sat": 4, "rev": 3, "osc_p": osc_p, "osc_det": osc_det}
    return root_graph, ids


def build_fx_chain_graph(rng: random.Random) -> tuple[dict[str, Any], dict[str, int]]:
    rev_tid = rng.choice(["fx.fdn_reverb", "fx.shimmer_fdn"])
    sat_tid = rng.choice(["fx.tape_sat", "fx.wavefolder_pro"])
    root_graph = {
        "masterAudioOutNodeId": 5,
        "nodes": [
            {"id": 1, "typeId": "core.audio_in", "label": "Audio In", "pos": {"x": 60, "y": 140}},
            {"id": 2, "typeId": "fx.ping_pong_delay", "label": "Tape Echo", "pos": {"x": 260, "y": 140},
             "params": {"timeL": round(rng.uniform(180.0, 520.0), 1), "feedback": round(rng.uniform(0.3, 0.72), 2), "mix": round(rng.uniform(0.25, 0.6), 2)}},
            {"id": 3, "typeId": sat_tid, "label": "Analog Drive", "pos": {"x": 460, "y": 140},
             "params": {"mix": round(rng.uniform(0.35, 0.85), 2)}},
            {"id": 4, "typeId": rev_tid, "label": "Hall", "pos": {"x": 660, "y": 140},
             "params": {"decay": round(rng.uniform(0.45, 0.86), 2), "mix": round(rng.uniform(0.2, 0.5), 2)}},
            {"id": 5, "typeId": "core.audio_out", "label": "Audio Out", "pos": {"x": 860, "y": 140}},
        ],
        "cables": [
            {"id": 301, "signalType": "Audio", "srcNodeId": 1, "srcPort": 0, "dstNodeId": 2, "dstPort": 0},
            {"id": 302, "signalType": "Audio", "srcNodeId": 1, "srcPort": 1, "dstNodeId": 2, "dstPort": 1},
            {"id": 303, "signalType": "Audio", "srcNodeId": 2, "srcPort": 0, "dstNodeId": 3, "dstPort": 0},
            {"id": 304, "signalType": "Audio", "srcNodeId": 2, "srcPort": 1, "dstNodeId": 3, "dstPort": 1},
            {"id": 305, "signalType": "Audio", "srcNodeId": 3, "srcPort": 0, "dstNodeId": 4, "dstPort": 0},
            {"id": 306, "signalType": "Audio", "srcNodeId": 3, "srcPort": 1, "dstNodeId": 4, "dstPort": 1},
            {"id": 307, "signalType": "Audio", "srcNodeId": 4, "srcPort": 0, "dstNodeId": 5, "dstPort": 0},
            {"id": 308, "signalType": "Audio", "srcNodeId": 4, "srcPort": 1, "dstNodeId": 5, "dstPort": 1},
        ],
    }
    ids = {"dly": 2, "sat": 3, "rev": 4}
    return root_graph, ids


def build_pure_3d_game_patch(rng: random.Random) -> tuple[dict[str, Any], str]:
    """Builds a pure standalone 3D Jolt physics game WITHOUT any synthesizer instrument."""
    themes = [
        ("FOREST CLEARING 3D", "LEVEL 1 - ZONE 1", "SLIMES 0/8", 0xff22d3ee, 0xff091410, 0.72, -9.81, 0.35),
        ("NEBULA PINBALL 3D", "ORBITAL TABLE 1", "SCORE 0000", 0xffa855f7, 0xff0b0816, 0.25, -12.0, 0.88),
        ("CYBER ARENA 3D", "SECTOR 4 MATRIX", "WAVE 01", 0xffd9f928, 0xff080c09, 0.55, -9.81, 0.5),
        ("CITADEL QUEST 3D", "SUNKEN COURTYARD", "GEMS 0/12", 0xfff59e0b, 0xff140d08, 0.62, -9.81, 0.4),
    ]
    title, zone, counter, acc, bg, sun_h, grav, bounce = rng.choice(themes)
    nodes = [
        {"id": 1, "typeId": "scene3d.view", "label": "3D Viewport", "pos": {"x": 620, "y": 140},
         "params": {"bloom": 1.0, "outline": 0.0, "saturation": 1.1}},
        {"id": 2, "typeId": "scene.root", "label": "Game Loop", "pos": {"x": 60, "y": 60}, "params": {"speed": 1.0}},
        {"id": 3, "typeId": "scene3d.sky", "label": "Sky Dome", "pos": {"x": 280, "y": 60}, "params": {"sunHeight": sun_h, "sunTurn": 0.35}},
        {"id": 4, "typeId": "scene3d.physics", "label": "Jolt Physics", "pos": {"x": 280, "y": 140},
         "params": {"gravity": grav, "bounce": bounce}},
        {"id": 5, "typeId": "scene3d.world", "label": "World Terrain", "pos": {"x": 280, "y": 220},
         "params": {"tileSize": 2.0, "ambient": 0.45}},
        {"id": 6, "typeId": "scene3d.character", "label": "Player Hero", "pos": {"x": 280, "y": 300},
         "params": {"speed": 5.2, "camMode": 1.0}},
        {"id": 7, "typeId": "scene3d.enemy", "label": "Slime Patrol", "pos": {"x": 280, "y": 380}},
        {"id": 8, "typeId": "scene3d.item", "label": "Gems & Hearts", "pos": {"x": 280, "y": 460}},
        {"id": 9, "typeId": "scene3d.light", "label": "Sun Light", "pos": {"x": 60, "y": 220}},
        {"id": 10, "typeId": "scene3d.camera", "label": "Iso Camera", "pos": {"x": 60, "y": 300}},
        {"id": 11, "typeId": "util.gamepad", "label": "Gamepad Input", "pos": {"x": 60, "y": 380}},
        {"id": 12, "typeId": "core.audio_out", "label": "Audio Bus", "pos": {"x": 820, "y": 140}},
    ]
    cables = [
        {"id": 101, "signalType": "SceneObject", "srcNodeId": 3, "srcPort": 0, "dstNodeId": 1, "dstPort": 0},
        {"id": 102, "signalType": "SceneObject", "srcNodeId": 4, "srcPort": 0, "dstNodeId": 1, "dstPort": 0},
        {"id": 103, "signalType": "SceneObject", "srcNodeId": 5, "srcPort": 0, "dstNodeId": 1, "dstPort": 0},
        {"id": 104, "signalType": "SceneObject", "srcNodeId": 6, "srcPort": 0, "dstNodeId": 1, "dstPort": 0},
        {"id": 105, "signalType": "SceneObject", "srcNodeId": 7, "srcPort": 0, "dstNodeId": 1, "dstPort": 0},
        {"id": 106, "signalType": "SceneObject", "srcNodeId": 8, "srcPort": 0, "dstNodeId": 1, "dstPort": 0},
        {"id": 107, "signalType": "SceneObject", "srcNodeId": 9, "srcPort": 0, "dstNodeId": 1, "dstPort": 0},
        {"id": 108, "signalType": "SceneObject", "srcNodeId": 10, "srcPort": 0, "dstNodeId": 1, "dstPort": 0},
        {"id": 109, "signalType": "CV", "srcNodeId": 11, "srcPort": 0, "dstNodeId": 6, "dstPort": 0},
        {"id": 110, "signalType": "CV", "srcNodeId": 11, "srcPort": 6, "dstNodeId": 6, "dstPort": 1},
    ]
    scene = build_game_3d_scene(title, zone, counter, accent=acc, bg=bg)
    patch = {
        "schemaVersion": 1,
        "meta": {"name": title, "author": "Plugit AI", "category": "3D Game", "pluginRole": "game"},
        "graph": {"masterAudioOutNodeId": 12, "nodes": nodes, "cables": cables},
        "scene": scene,
    }
    prompt = humanize_prompt(rng, f"standalone 3D Jolt physics adventure game '{title}' with isometric terrain, enemies, collectibles and HUD with no instrument")
    return patch, prompt


def make_chatml_row(sys_txt: str, prompt: str, ctx: dict[str, Any], target: dict[str, Any], bucket: str) -> dict[str, Any]:
    return {
        "bucket": bucket,
        "messages": [
            {"role": "system", "content": sys_txt},
            {"role": "user", "content": f"{prompt}\nContext:\n{json.dumps(ctx, separators=(',', ':'))}"},
            {"role": "assistant", "content": json.dumps(target, separators=(",", ":"))},
        ],
    }


def main() -> int:
    repo_root = default_repo_root()
    ap = argparse.ArgumentParser(description="Generate commercial-grade validated Plugit dataset.")
    ap.add_argument("--seeds", default=str(repo_root / "build" / "dataset_work" / "seeds"))
    ap.add_argument("--out", default=str(repo_root / "build" / "dataset_work" / "commercial_v1"))
    ap.add_argument("--total", type=int, default=1600, help="Target total validated rows to generate (e.g. 1600..5000).")
    ap.add_argument("--max-tokens", type=int, default=3900)
    ap.add_argument("--workers", type=int, default=6)
    ap.add_argument("--seed", type=int, default=2026)
    ap.add_argument("--audio-sample-rate-check", type=int, default=120,
                    help="Number of generated CreateNew patches to also WAV-render via plugit-cli render (0=skip, all passed via validate+doctor).")
    args = ap.parse_args()

    rng = random.Random(args.seed)
    seeds_dir = Path(args.seeds)
    out_dir = Path(args.out)
    out_dir.mkdir(parents=True, exist_ok=True)

    catalog = json.loads((seeds_dir / "node_catalog.json").read_text(encoding="utf-8"))
    showcases = json.loads((seeds_dir / "showcases.json").read_text(encoding="utf-8"))
    shaders = json.loads((seeds_dir / "shaders.json").read_text(encoding="utf-8"))
    datit_list = json.loads((seeds_dir / "datit_examples.json").read_text(encoding="utf-8"))
    cli_path = find_plugit_cli(repo_root)

    if cli_path is None:
        print("ERROR: plugit-cli binary not found. Build plugit-cli first.", file=sys.stderr)
        return 2

    target_create_native = int(args.total * 0.24)
    target_create_webview = int(args.total * 0.14)
    target_create_game = max(24, int(args.total * 0.05))
    target_edit = int(args.total * 0.25)
    target_dsp = int(args.total * 0.16)
    target_ui = int(args.total * 0.11)
    target_datit = max(73, int(args.total * 0.05))

    candidates: list[tuple[dict[str, Any], bool]] = []  # (row, should_render_wav)

    # Track validated patches to pair for [EDIT], [DSP], [UI]
    generated_patches: list[dict[str, Any]] = []

    # 1. Native Boutique Shader + Reflection Synths & FX ([CREATE])
    native_builders = [
        ("nebula", "instrument", lambda nm, ids, pal: build_nebula_panel(nm, ids, pal, SHADER_NEBULA_COSMIC)),
        ("nebula", "instrument", lambda nm, ids, pal: build_nebula_panel(nm, ids, pal, SHADER_NEBULA_COSMIC)),
        ("lumen", "instrument", lambda nm, ids, pal: build_lumen_reflection_panel(nm, ids)),
        ("tessera", "instrument", lambda nm, ids, pal: build_tessera_panel(nm, ids)),
        ("arcturus", "instrument", lambda nm, ids, pal: build_arcturus_analog_panel(nm, ids)),
        ("walnut_six", "instrument", lambda nm, ids, pal: build_walnut_six_panel(nm, ids)),
        ("walnut_tube_shader", "instrument", lambda nm, ids, pal: build_walnut_six_panel(nm, ids, SHADER_TUBE_FILAMENT_GLOW)),
        ("walnut_tube_shader", "instrument", lambda nm, ids, pal: build_walnut_six_panel(nm, ids, SHADER_TUBE_FILAMENT_GLOW)),
        ("gyre16", "instrument", lambda nm, ids, pal: build_gyre16_panel(nm, ids)),
        ("reel_echo", "effect", lambda nm, ids, pal: build_reel_echo_panel(nm, ids)),
        ("shatter", "effect", lambda nm, ids, pal: build_shatter_fx_panel(nm, ids)),
    ]

    for idx in range(target_create_native):
        arch_name, role, builder = rng.choice(native_builders)
        pal_name, bg_c, pl_c, acc_c, txt_c = rng.choice(PALETTES)
        pal = (bg_c, pl_c, acc_c, txt_c)
        if role == "instrument":
            graph, ids = build_poly_synth_graph(rng)
            title = f"{rng.choice(SYNTH_NAMES)} {rng.randint(1, 9)}"
            scene = builder(title, ids, pal)
            desc = _describe_native_prompt(rng, arch_name, title, pal_name, acc_c, bg_c)
        else:
            graph, ids = build_fx_chain_graph(rng)
            title = f"{rng.choice(FX_NAMES)} {rng.randint(1, 9)}"
            scene = builder(title, ids, pal)
            desc = _describe_native_prompt(rng, arch_name, title, pal_name, acc_c, bg_c)
        patch = {
            "schemaVersion": 1,
            "meta": {"name": title, "author": "Plugit AI", "category": "Synth" if role == "instrument" else "FX", "pluginRole": role},
            "graph": graph,
            "scene": scene,
        }
        generated_patches.append(patch)
        sys_p = SYS_CREATE + node_hints_block(collect_node_types(graph), catalog, limit=9)
        pr = humanize_prompt(rng, desc)
        row = make_chatml_row(sys_p, pr, {"mode": "create", "role": role}, patch, "CREATE_NATIVE")
        if estimate_chatml_tokens(row["messages"]) <= args.max_tokens:
            candidates.append((row, idx < args.audio_sample_rate_check))

    # 2. Boutique WebView2 + CSS Reflection Skins ([CREATE])
    wv_variants = ["nebula", "lumen", "tessera", "arcturus", "reel"]
    for idx in range(target_create_webview):
        v = rng.choice(wv_variants)
        is_fx = (v == "reel")
        role = "effect" if is_fx else "instrument"
        if is_fx:
            graph, ids = build_fx_chain_graph(rng)
            title = f"{rng.choice(FX_NAMES)} CSS"
            ctrls = [
                ("Time", ids["dly"], "timeL", 20.0, 1200.0, 280.0),
                ("Feedback", ids["dly"], "feedback", 0.0, 0.92, 0.45),
                ("Drive", ids["sat"], "drive", 1.0, 8.0, 2.2),
                ("Space", ids["rev"], "mix", 0.0, 1.0, 0.35),
            ]
            desc = f"modern CSS/WebView2 vintage tape echo rack '{title}' with brushed silver faceplate and live RMS scope"
        else:
            graph, ids = build_poly_synth_graph(rng)
            title = f"{rng.choice(SYNTH_NAMES)} WEB"
            ctrls = [
                ("Cutoff", ids["flt"], "cutoffHz", 40.0, 16000.0, 2800.0),
                ("Reso", ids["flt"], "resonance", 0.0, 0.96, 0.35),
                ("Attack", ids["adsr"], "attack", 0.005, 3.0, 0.12),
                ("Release", ids["adsr"], "release", 0.04, 4.0, 0.65),
                ("Drive", ids["sat"], "drive", 1.0, 8.0, 1.8),
                ("Space", ids["rev"], "mix", 0.0, 1.0, 0.35),
            ]
            desc = _describe_webview_prompt(rng, v, title)
        scene = build_webview_boutique_skin(title, "CUSTOM CSS + WEBVIEW2", v, ctrls, has_keyboard=not is_fx)
        patch = {
            "schemaVersion": 1,
            "meta": {"name": title, "author": "Plugit AI", "category": "WebView2", "pluginRole": role},
            "graph": graph,
            "scene": scene,
        }
        generated_patches.append(patch)
        sys_p = SYS_CREATE + node_hints_block(collect_node_types(graph), catalog, limit=9)
        pr = humanize_prompt(rng, desc)
        row = make_chatml_row(sys_p, pr, {"mode": "create", "role": role}, patch, "CREATE_CSS")
        if estimate_chatml_tokens(row["messages"]) <= args.max_tokens:
            candidates.append((row, idx < (args.audio_sample_rate_check // 2)))

    # 3. Pure Standalone 3D / Jolt Physics Games (NO Synth Instrument!)
    for idx in range(target_create_game):
        gpatch, gprompt = build_pure_3d_game_patch(rng)
        sys_p = SYS_CREATE + node_hints_block(collect_node_types(gpatch["graph"]), catalog, limit=10)
        row = make_chatml_row(sys_p, gprompt, {"mode": "create", "role": "game"}, gpatch, "CREATE_GAME")
        if estimate_chatml_tokens(row["messages"]) <= args.max_tokens:
            candidates.append((row, False))

    # 4. Also fold showcase baselines + Datit v2 custom modules ([DATIT])
    normalized_showcases = []
    for sc in showcases:
        raw_cp = compact_patch_for_training(sc["patch"])
        name = raw_cp.get("meta", {}).get("name", "Showcase")
        role = raw_cp.get("meta", {}).get("pluginRole", "instrument")
        cat = raw_cp.get("meta", {}).get("category", "Synth" if role == "instrument" else "FX")
        cp = {
            "schemaVersion": raw_cp.get("schemaVersion", 1),
            "meta": raw_cp.get("meta", {"name": name, "author": "Plugit Factory", "category": cat, "pluginRole": role}),
            "graph": raw_cp.get("graph", {}),
            "scene": raw_cp.get("scene", {}),
        }
        for extra_k in ("uiBindings", "exposedParams", "scripts", "assets"):
            if extra_k in raw_cp:
                cp[extra_k] = raw_cp[extra_k]
        normalized_showcases.append(cp)
        sys_p = SYS_CREATE + node_hints_block(collect_node_types(cp.get("graph", {})), catalog, limit=9)
        desc = _describe_showcase_prompt(rng, cp)
        row = make_chatml_row(sys_p, humanize_prompt(rng, desc), {"mode": "create", "role": role}, cp, "CREATE_SHOWCASE")
        if estimate_chatml_tokens(row["messages"]) <= args.max_tokens:
            candidates.append((row, False))

    datit_idx = 0
    while datit_idx < target_datit and datit_list:
        ds = datit_list[datit_idx % len(datit_list)]
        datit_idx += 1
        dname = ds.get("name", "Datit Algo")
        is_fx = bool(ds.get("isFx", True))
        role = "effect" if is_fx else "instrument"
        nodes_arr = (
            [
                {"id": 1, "typeId": "core.audio_in", "label": "Audio In", "pos": {"x": 80, "y": 140}},
                {"id": 2, "typeId": "datit.vm", "label": dname, "pos": {"x": 340, "y": 140}, "state": {"source": ds["source"]}},
                {"id": 3, "typeId": "core.audio_out", "label": "Audio Out", "pos": {"x": 620, "y": 140}},
            ] if is_fx else [
                {"id": 1, "typeId": "core.midi_in", "label": "MIDI In", "pos": {"x": 80, "y": 140}},
                {"id": 2, "typeId": "datit.vm", "label": dname, "pos": {"x": 340, "y": 140}, "state": {"source": ds["source"]}},
                {"id": 3, "typeId": "core.audio_out", "label": "Audio Out", "pos": {"x": 620, "y": 140}},
            ]
        )
        cables_arr = (
            [
                {"id": 10, "signalType": "Audio", "srcNodeId": 1, "srcPort": 0, "dstNodeId": 2, "dstPort": 0},
                {"id": 11, "signalType": "Audio", "srcNodeId": 1, "srcPort": 1, "dstNodeId": 2, "dstPort": 1},
                {"id": 12, "signalType": "Audio", "srcNodeId": 2, "srcPort": 0, "dstNodeId": 3, "dstPort": 0},
                {"id": 13, "signalType": "Audio", "srcNodeId": 2, "srcPort": 1, "dstNodeId": 3, "dstPort": 1},
            ] if is_fx else [
                {"id": 12, "signalType": "Audio", "srcNodeId": 2, "srcPort": 0, "dstNodeId": 3, "dstPort": 0},
                {"id": 13, "signalType": "Audio", "srcNodeId": 2, "srcPort": 1, "dstNodeId": 3, "dstPort": 1},
            ]
        )
        dpatch = {
            "schemaVersion": 1,
            "meta": {"name": dname, "author": "Plugit AI", "category": ds.get("category", "Datit"), "pluginRole": role},
            "graph": {"masterAudioOutNodeId": 3, "nodes": nodes_arr, "cables": cables_arr},
            "scene": build_shatter_fx_panel(dname.upper(), {"sat": 2, "rev": 2, "dly": 2}) if datit_idx % 2 == 0 else {
                "width": 920, "height": 520, "panelTitle": dname.upper(), "lookMode": "Hardware",
                "backgroundColor": 0xff11161d, "accentColor": 0xfffacc15, "gpuShaderEnabled": True,
                "shaderPresetId": "custom", "customFragmentShader": SHADER_BRUSHED_HARDWARE, "widgets": [],
            },
        }
        sys_p = SYS_CREATE + node_hints_block([n["typeId"] for n in nodes_arr], catalog, limit=6)
        pr = humanize_prompt(rng, f"custom Datit DSP {role} '{dname}': {ds.get('algorithm', dname)}")
        row = make_chatml_row(sys_p, pr, {"mode": "create", "role": role}, dpatch, "CREATE_DATIT")
        if estimate_chatml_tokens(row["messages"]) <= args.max_tokens:
            candidates.append((row, False))

    # 5. [EDIT] Surgical parameter tuning & node splice deltas on generated boutique patches
    pool_for_edits = generated_patches + normalized_showcases
    for _ in range(target_edit):
        base_p = rng.choice(pool_for_edits)
        mod_ctx = build_modify_context_slice(base_p)
        sys_p = SYS_MODIFY + node_hints_block(collect_node_types(base_p["graph"]), catalog, limit=8)

        mode_pick = rng.random()
        if mode_pick < 0.65:
            updates = []
            for n in mod_ctx["nodes"]:
                spec = catalog.get(n["typeId"], {}).get("params", {})
                ps = n.get("params", {})
                if ps and spec:
                    ch = {}
                    for k, v in list(ps.items())[:2]:
                        if k in spec and isinstance(v, (int, float)):
                            lo, hi = spec[k]["min"], spec[k]["max"]
                            ch[k] = round(max(lo, min(hi, float(v) * rng.choice([0.65, 1.35]))), 3)
                    if ch:
                        updates.append({"nodeId": n["id"], "params": ch})
                if len(updates) >= 2:
                    break
            if not updates:
                continue
            delta = {"partial": True, "paramUpdates": updates}
            pr = rng.choice([
                "Make the filter & space settings warmer and more atmospheric",
                "tweak cutoff and reverb decay gently without changing wiring",
                "Add more punch and shimmer on the open patch",
            ])
        else:
            # Splicing a chorus or tape saturation node cleanly before core.audio_out
            out_n = next((n for n in base_p["graph"]["nodes"] if n["typeId"] == "core.audio_out"), None)
            in_cable = next((c for c in base_p["graph"]["cables"] if out_n and c["dstNodeId"] == out_n["id"] and c["dstPort"] == 0), None)
            if not out_n or not in_cable:
                continue
            add_tid = rng.choice(["fx.chorus", "fx.tape_sat", "fx.ping_pong_delay"])
            delta = {
                "partial": True,
                "addNodes": [{"id": -1, "typeId": add_tid, "label": "Warmth Stage", "pos": {"x": 620, "y": 240}}],
                "addCables": [
                    {"id": -2, "signalType": "Audio", "srcNodeId": in_cable["srcNodeId"], "srcPort": in_cable["srcPort"], "dstNodeId": -1, "dstPort": 0},
                    {"id": -3, "signalType": "Audio", "srcNodeId": -1, "srcPort": 0, "dstNodeId": out_n["id"], "dstPort": 0},
                    {"id": -4, "signalType": "Audio", "srcNodeId": -1, "srcPort": 1, "dstNodeId": out_n["id"], "dstPort": 1},
                ],
            }
            pr = humanize_prompt(rng, f"add {add_tid.split('.')[1].replace('_',' ')} before the master output")

        row = make_chatml_row(sys_p, pr, mod_ctx, delta, "EDIT")
        if estimate_chatml_tokens(row["messages"]) <= args.max_tokens:
            candidates.append((row, False))

    # 6. [DSP] UI-First Locked Backend Wiring Tasks
    for _ in range(target_dsp):
        base_p = rng.choice(pool_for_edits)
        bindings = []
        for w in base_p.get("scene", {}).get("widgets", []):
            b = w.get("binding", {})
            if b.get("targetNodeId", 0) > 0 and b.get("targetParamName"):
                bindings.append({"id": w["id"], "targetNodeId": b["targetNodeId"], "targetParamName": b["targetParamName"]})
        if not bindings:
            continue
        dsp_ctx = build_dsp_context_slice(base_p)
        sys_p = SYS_DSP + node_hints_block(collect_node_types(base_p["graph"]), catalog, limit=9)
        target_dsp_obj = {"graph": base_p["graph"], "widgetBindings": bindings}
        role = base_p.get("meta", {}).get("pluginRole", "synth")
        pr = humanize_prompt(rng, f"complete {role} DSP backend wired to these existing UI controls without modifying the skin")
        row = make_chatml_row(sys_p, pr, dsp_ctx, target_dsp_obj, "DSP")
        if estimate_chatml_tokens(row["messages"]) <= args.max_tokens:
            candidates.append((row, False))

    # 7. [UI] OpenGL 330 Reflection/Nebula/Tube Shaders & WebView2 CSS Skins
    shader_choices = [
        ("Cosmic Nebula Glow", SHADER_NEBULA_COSMIC),
        ("Chrome Gyro Floor Reflection", SHADER_CHROME_ORBIT_REFLECT),
        ("Brushed Dark Aluminum Sheen", SHADER_BRUSHED_HARDWARE),
        ("Celestial Orbit Rings", SHADER_CELESTIAL_SPHERES),
        ("Warm Analog Tube Filaments", SHADER_TUBE_FILAMENT_GLOW),
    ]
    for _ in range(target_ui):
        base_p = rng.choice(pool_for_edits)
        ui_ctx = build_ui_context_slice(base_p)
        th_name, bg_hex, acc_hex, pl_hex, look, knob, meter = rng.choice(STYLE_THEMES)
        sh_name, sh_src = rng.choice(shader_choices)
        if rng.random() < 0.72:
            delta = {
                "partial": True,
                "scene": {
                    "lookMode": look,
                    "knobStyle": knob,
                    "meterStyle": meter,
                    "backgroundColor": bg_hex,
                    "plateColor": pl_hex,
                    "accentColor": acc_hex,
                    "gpuShaderEnabled": True,
                    "shaderPresetId": "custom",
                    "customFragmentShader": sh_src,
                },
            }
            pr = humanize_prompt(rng, f"restyle the interface to {th_name} with custom '{sh_name}' GLSL reflection shader")
        else:
            # Pure CSS WebView2 reskin bound cleanly to existing bindableParams if present
            ctrls = [("Cutoff", 1, "cutoffHz", 40.0, 16000.0, 2800.0), ("Space", 2, "mix", 0.0, 1.0, 0.35)]
            wv = build_webview_boutique_skin("CUSTOM RESKIN", th_name.upper(), rng.choice(wv_variants), ctrls, has_keyboard=True)
            delta = {
                "partial": True,
                "scene": {
                    "useWebViewUi": True,
                    "webUiHtml": wv["webUiHtml"],
                    "webUiCss": wv["webUiCss"],
                    "webUiJs": wv["webUiJs"],
                },
            }
            pr = humanize_prompt(rng, f"convert front panel to glossy CSS WebView2 {th_name} skin with reflection and keyboard")
        row = make_chatml_row(SYS_UI, pr, ui_ctx, delta, "UI")
        if estimate_chatml_tokens(row["messages"]) <= args.max_tokens:
            candidates.append((row, False))

    # Deduplicate + Run Parallel Static + Native CLI Validation Filter!
    seen: set[str] = set()
    unique_cands: list[tuple[dict[str, Any], bool]] = []
    for row, do_render in candidates:
        h = hashlib.sha256(json.dumps(row["messages"], sort_keys=True).encode("utf-8")).hexdigest()
        if h not in seen:
            seen.add(h)
            unique_cands.append((row, do_render))

    print(f"Prepared {len(unique_cands)} deduplicated commercial candidates; running plugit-cli validation...")

    valid_rows: list[dict[str, Any]] = []
    reject_stats: dict[str, int] = {}

    def verify(item: tuple[dict[str, Any], bool]) -> tuple[bool, dict[str, Any], str]:
        row, do_render = item
        ok, errs = validate_jsonl_row(row, catalog, cli_path, render_audio=do_render, max_tokens=args.max_tokens)
        return ok, row, (errs[0] if errs else "")

    with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, args.workers)) as ex:
        for ok, row, err in ex.map(verify, unique_cands):
            if ok:
                valid_rows.append(row)
            else:
                k = err.split(":")[0] if err else "unknown"
                reject_stats[k] = reject_stats.get(k, 0) + 1

    rng.shuffle(valid_rows)
    split = max(1, int(len(valid_rows) * 0.95)) if len(valid_rows) > 20 else len(valid_rows)
    train_rows = valid_rows[:split]
    val_rows = valid_rows[split:]

    def dump_chatml(p: Path, items: list[dict[str, Any]]) -> None:
        p.write_text("\n".join(json.dumps({"messages": it["messages"]}, ensure_ascii=False) for it in items) + ("\n" if items else ""), encoding="utf-8")

    dump_chatml(out_dir / "train.jsonl", train_rows)
    dump_chatml(out_dir / "val.jsonl", val_rows)

    bucket_counts: dict[str, int] = {}
    for r in valid_rows:
        b = r["bucket"]
        bucket_counts[b] = bucket_counts.get(b, 0) + 1

    print(
        f"\nCommercial dataset complete -> {out_dir}\n"
        f"  Total validated : {len(valid_rows)} / {len(unique_cands)}\n"
        f"  Rejections      : {reject_stats if reject_stats else 'NONE'}\n"
        f"  By bucket       : {bucket_counts}\n"
        f"  Train / Val     : {len(train_rows)} / {len(val_rows)}\n"
        f"  Files           : {out_dir / 'train.jsonl'}, {out_dir / 'val.jsonl'}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
