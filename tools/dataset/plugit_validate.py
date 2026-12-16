#!/usr/bin/env python3
"""
Static + Native CLI (`plugit-cli`) validator for Plugit .plugit patches and ChatML .jsonl datasets.

Can be used:
  1. As a library imported by dataset generators / Neon enrichment scripts.
  2. As a standalone CLI filter:
       python tools/dataset/plugit_validate.py --jsonl raw.jsonl --out valid.jsonl --render-audio
"""

from __future__ import annotations

import argparse
import concurrent.futures
import json
import math
import re
import struct
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Any

SIGNAL_ENUM_TO_STR = {
    0: "Audio", 1: "CV", 2: "Midi", 3: "Data",
    4: "SceneObject", 5: "SceneMaterial", 6: "SceneSurface",
}
VALID_SIGNAL_STRS = {
    "Audio", "CV", "Midi", "Data",
    "SceneObject", "SceneMaterial", "SceneSurface",
}
INTERACTIVE_WIDGET_KINDS = {
    "RotaryKnob", "VerticalSlider", "HorizontalSlider", "SliderThumbV", "SliderThumbH",
    "RangeSlider", "XYPad", "ToggleButton", "MomentaryButton", "RadioGroup", "ComboBox",
    "Keyboard", "EnvelopeView", "MseEditor", "SpectrumAnalyzer", "ScopeDisplay",
    "ShaderOrb", "ShaderViewport", "Viewport3D", "RadialStepSequencer", "StepLaneGrid",
    "AnalogVuDual", "TapeReelMeter", "PresetManager", "Stepper", "ChordStrip", "LedReadout",
}

VALID_WIDGET_KINDS = {
    "RotaryKnob", "VerticalSlider", "HorizontalSlider", "XYPad", "ToggleButton",
    "MomentaryButton", "Label", "Keyboard", "LevelMeter", "ScopeDisplay",
    "MseEditor", "ShaderOrb", "SpectrumAnalyzer", "TabRack", "DiceButton",
    "SliderThumbV", "SliderThumbH", "RangeSlider", "RadioGroup", "TextInput",
    "Image", "FilmStrip", "FileDrop", "SampleView", "Sampler", "MidiDragExporter",
    "LoopRing", "PresetManager", "EnvelopeView", "Shape", "PolygonShadow",
    "States", "StateMorpher", "JackIn", "JackOut", "RackCanvas", "ComboBox",
    "ChordStrip", "StepLaneGrid", "ShaderViewport", "Viewport3D", "ScriptCanvas",
    "RadialStepSequencer", "Stepper", "LedReadout", "AnalogVuDual", "TapeReelMeter",
}


def default_repo_root() -> Path:
    return Path(__file__).resolve().parents[2]


def find_plugit_cli(repo_root: Path) -> Path | None:
    candidates = [
        repo_root / "build" / "win-release" / "src" / "cli" / "plugit-cli.exe",
        repo_root / "build" / "win-release" / "src" / "cli" / "RelWithDebInfo" / "plugit-cli.exe",
        repo_root / "build" / "win-release" / "src" / "cli" / "Release" / "plugit-cli.exe",
        repo_root / "build" / "src" / "cli" / "plugit-cli",
    ]
    for p in candidates:
        if p.is_file():
            return p
    return None


def estimate_chatml_tokens(messages: list[dict[str, str]]) -> int:
    """Conservative token estimator (~3.3 chars/token for JSON/code)."""
    chars = sum(len(m.get("content", "")) + 12 for m in messages)
    return int(math.ceil(chars / 3.3))


def analyze_wav_metrics(wav_path: Path) -> dict[str, Any]:
    """Reads uncompressed PCM (16/24-bit) or IEEE Float32 RIFF WAV without external deps."""
    raw = wav_path.read_bytes()
    if len(raw) < 44 or raw[:4] != b"RIFF" or raw[8:12] != b"WAVE":
        return {"ok": False, "error": "invalid RIFF header"}

    pos = 12
    fmt_tag = 0
    channels = 0
    bits = 0
    sample_rate = 0
    pcm_data = b""

    while pos + 8 <= len(raw):
        cid = raw[pos:pos + 4]
        csz = struct.unpack_from("<I", raw, pos + 4)[0]
        pos += 8
        chunk = raw[pos:pos + csz]
        if cid == b"fmt " and len(chunk) >= 16:
            fmt_tag, channels, sample_rate, _, _, bits = struct.unpack_from("<HHIIHH", chunk, 0)
        elif cid == b"data":
            pcm_data = chunk
        pos += csz + (csz & 1)

    if not pcm_data or channels == 0:
        return {"ok": False, "error": "missing audio samples"}

    samples: list[float] = []
    if fmt_tag == 3 and bits == 32:
        count = len(pcm_data) // 4
        samples = list(struct.unpack_from(f"<{count}f", pcm_data, 0))
    elif fmt_tag == 1 and bits == 16:
        count = len(pcm_data) // 2
        samples = [v / 32768.0 for v in struct.unpack_from(f"<{count}h", pcm_data, 0)]
    elif fmt_tag == 1 and bits == 24:
        for i in range(0, len(pcm_data) - 2, 3):
            b0, b1, b2 = pcm_data[i], pcm_data[i + 1], pcm_data[i + 2]
            val = b0 | (b1 << 8) | (b2 << 16)
            if val & 0x800000:
                val -= 0x1000000
            samples.append(val / 8388608.0)
    else:
        return {"ok": False, "error": f"unsupported wav fmt={fmt_tag} bits={bits}"}

    peak = 0.0
    sq_sum = 0.0
    non_finite = 0
    for s in samples:
        if not math.isfinite(s):
            non_finite += 1
            continue
        a = abs(s)
        if a > peak:
            peak = a
        sq_sum += s * s

    rms = math.sqrt(sq_sum / max(1, len(samples)))
    # Check tail last 0.25s to detect stuck-note infinite oscillation
    tail_n = max(channels * 64, int(sample_rate * 0.25) * channels)
    tail_slice = samples[-tail_n:] if len(samples) > tail_n else samples
    tail_sq = sum(s * s for s in tail_slice if math.isfinite(s))
    tail_rms = math.sqrt(tail_sq / max(1, len(tail_slice)))

    return {
        "ok": non_finite == 0 and peak < 8.0,
        "nonFinite": non_finite,
        "peak": peak,
        "rms": rms,
        "tailRms": tail_rms,
        "sampleCount": len(samples),
    }


def validate_patch_static(
    patch: dict[str, Any],
    node_catalog: dict[str, Any],
) -> tuple[bool, list[str]]:
    errors: list[str] = []
    if not isinstance(patch, dict):
        return False, ["patch root is not a JSON object"]

    graph = patch.get("graph")
    if not isinstance(graph, dict):
        return False, ["missing graph object"]

    def check_graph_level(g: dict[str, Any], label: str) -> None:
        nodes = g.get("nodes")
        cables = g.get("cables")
        if not isinstance(nodes, list) or not isinstance(cables, list):
            errors.append(f"{label}: nodes/cables must be arrays")
            return

        node_map: dict[int, dict[str, Any]] = {}
        for n in nodes:
            if not isinstance(n, dict):
                errors.append(f"{label}: non-object node")
                continue
            nid = n.get("id")
            tid = n.get("typeId", "")
            if not isinstance(nid, int) or nid <= 0:
                errors.append(f"{label}: invalid node id {nid!r}")
            else:
                node_map[nid] = n
            if tid not in node_catalog:
                errors.append(f"{label}: unknown typeId '{tid}'")
            elif tid == "host.vst3":
                # Guard against machine-local third-party VST3 paths in training data
                st = n.get("state", {})
                if isinstance(st, dict) and any(k in json.dumps(st) for k in ("C:\\", "D:\\", "/Users/")):
                    errors.append(f"{label}: machine-local path inside host.vst3")

            sub = n.get("subgraph")
            if isinstance(sub, dict):
                check_graph_level(sub, f"{label}.sub({nid})")

        for c in cables:
            if not isinstance(c, dict):
                errors.append(f"{label}: non-object cable")
                continue
            sig = c.get("signalType")
            if isinstance(sig, int):
                sig = SIGNAL_ENUM_TO_STR.get(sig, "")
            if sig not in VALID_SIGNAL_STRS:
                errors.append(f"{label}: invalid signalType {c.get('signalType')!r}")
                continue
            sn = node_map.get(c.get("srcNodeId"))
            dn = node_map.get(c.get("dstNodeId"))
            if sn is None or dn is None:
                errors.append(f"{label}: dangling cable {c.get('srcNodeId')}->{c.get('dstNodeId')}")
                continue
            s_spec = node_catalog.get(sn.get("typeId", ""))
            d_spec = node_catalog.get(dn.get("typeId", ""))
            if s_spec and d_spec and sig not in ("SceneObject", "SceneMaterial"):
                sp = c.get("srcPort", -1)
                dp = c.get("dstPort", -1)
                outs = s_spec.get("outPorts", [])
                ins = d_spec.get("inPorts", [])
                if not isinstance(sp, int) or sp < 0 or sp >= len(outs):
                    errors.append(f"{label}: srcPort {sp} OOB on {sn.get('typeId')} (len={len(outs)})")
                if not isinstance(dp, int) or dp < 0 or dp >= len(ins):
                    errors.append(f"{label}: dstPort {dp} OOB on {dn.get('typeId')} (len={len(ins)})")
                if 0 <= sp < len(outs) and 0 <= dp < len(ins):
                    if outs[sp]["signalType"] != sig or ins[dp]["signalType"] != sig:
                        errors.append(
                            f"{label}: signal mismatch {sn.get('typeId')}[{sp}:{outs[sp]['signalType']}] "
                            f"-({sig})-> {dn.get('typeId')}[{dp}:{ins[dp]['signalType']}]"
                        )

    check_graph_level(graph, "root")

    # Instrument vs effect vs midi_effect vs pure game sanity
    role = str(patch.get("meta", {}).get("pluginRole", "instrument")).lower()
    root_types = {n.get("typeId") for n in graph.get("nodes", []) if isinstance(n, dict)}
    is_midi_fx = (role == "midi_effect") or ("core.midi_out" in root_types and "core.audio_out" not in root_types)
    is_game_only = (role == "game") or any(t in root_types for t in ("scene3d.world", "scene2d.world", "scene3d.physics"))
    if not is_midi_fx and not is_game_only and "core.audio_out" not in root_types:
        errors.append("missing core.audio_out at root")
    if role == "effect" and "core.audio_in" not in root_types and not any(t.startswith("gen.") or t.startswith("datit.") for t in root_types):
        errors.append("effect patch missing core.audio_in")

    # Scene checks (widgets, keyboard alignment, zero interactive overlap, OpenGL 330 core shaders, offline WebView2)
    scene = patch.get("scene", {})
    if isinstance(scene, dict):
        sw = float(scene.get("width", 920) or 920)
        sh = float(scene.get("height", 520) or 520)
        frag = scene.get("customFragmentShader", "")
        if isinstance(frag, str) and frag.strip():
            if scene.get("shaderPresetId") != "custom":
                errors.append("customFragmentShader set but shaderPresetId != 'custom'")
            for req in ("#version 330 core", "v_uv", "fragColor", "void main"):
                if req not in frag:
                    errors.append(f"customFragmentShader missing GLSL 330 requirement: {req}")

        if scene.get("useWebViewUi"):
            for k in ("webUiHtml", "webUiCss", "webUiJs"):
                s = scene.get(k, "")
                if isinstance(s, str) and re.search(r"https?://", s, re.I):
                    errors.append(f"{k} contains disallowed external URL")

        interactive_rects: list[tuple[str, float, float, float, float]] = []
        for w in scene.get("widgets", []):
            if not isinstance(w, dict):
                continue
            kind = w.get("kind", "RotaryKnob")
            if kind not in VALID_WIDGET_KINDS:
                errors.append(f"unknown widget kind '{kind}'")
            bnd = w.get("bounds")
            if isinstance(bnd, dict) and kind in INTERACTIVE_WIDGET_KINDS:
                wx = float(bnd.get("x", 0.0))
                wy = float(bnd.get("y", 0.0))
                ww = float(bnd.get("w", 0.0))
                wh = float(bnd.get("h", 0.0))
                if wx < -1.0 or wy < -1.0 or wx + ww > sw + 2.0 or wy + wh > sh + 2.0:
                    errors.append(f"widget '{w.get('label', kind)}' out of scene bounds ({wx},{wy},{ww},{wh} vs {sw}x{sh})")
                if kind == "Keyboard":
                    if wh < 56.0 or ww < 360.0:
                        errors.append(f"keyboard widget too narrow/short ({ww}x{wh})")
                interactive_rects.append((str(w.get("label", kind)), wx, wy, wx + ww, wy + wh))

        for i in range(len(interactive_rects)):
            n1, x1a, y1a, x1b, y1b = interactive_rects[i]
            for j in range(i + 1, len(interactive_rects)):
                n2, x2a, y2a, x2b, y2b = interactive_rects[j]
                ox = max(0.0, min(x1b, x2b) - max(x1a, x2a))
                oy = max(0.0, min(y1b, y2b) - max(y1a, y2a))
                if ox > 2.0 and oy > 2.0:
                    errors.append(f"overlapping interactive widgets '{n1}' and '{n2}' ({ox:.1f}x{oy:.1f})")

    return len(errors) == 0, errors


def validate_patch_cli(
    patch: dict[str, Any],
    cli_path: Path,
    render_audio: bool = False,
    require_sound: bool = True,
) -> tuple[bool, list[str], dict[str, Any]]:
    errors: list[str] = []
    audio_info: dict[str, Any] = {}
    with tempfile.TemporaryDirectory(prefix="plugit_val_") as td:
        tmp_patch = Path(td) / "cand.plugit"
        tmp_patch.write_text(json.dumps(patch), encoding="utf-8")

        v_res = subprocess.run(
            [str(cli_path), "validate", "--patch", str(tmp_patch)],
            capture_output=True, text=True, timeout=15, check=False,
        )
        if v_res.returncode != 0:
            errors.append(f"cli validate exit={v_res.returncode}: {(v_res.stdout + v_res.stderr).strip()}")
            return False, errors, audio_info

        d_res = subprocess.run(
            [str(cli_path), "doctor", "--patch", str(tmp_patch)],
            capture_output=True, text=True, timeout=15, check=False,
        )
        if d_res.returncode != 0:
            errors.append(f"cli doctor exit={d_res.returncode}: {(d_res.stdout + d_res.stderr).strip()}")
            return False, errors, audio_info

        if render_audio:
            tmp_wav = Path(td) / "out.wav"
            r_res = subprocess.run(
                [str(cli_path), "render", "--patch", str(tmp_patch),
                 "--seconds", "1.2", "--tail", "1.0", "--sr", "48000", "--bits", "32", "--out", str(tmp_wav)],
                capture_output=True, text=True, timeout=30, check=False,
            )
            if r_res.returncode != 0 or not tmp_wav.is_file():
                errors.append(f"cli render failed: {(r_res.stdout + r_res.stderr).strip()}")
                return False, errors, audio_info

            audio_info = analyze_wav_metrics(tmp_wav)
            if not audio_info.get("ok"):
                errors.append(f"audio check failed: {audio_info}")
            elif require_sound:
                role = str(patch.get("meta", {}).get("pluginRole", "instrument")).lower()
                root_types = {n.get("typeId") for n in patch.get("graph", {}).get("nodes", []) if isinstance(n, dict)}
                is_pure_fx = (role in ("effect", "midi_effect", "game", "utility")) or ("core.audio_in" in root_types and "mod.poly_module" not in root_types and "core.midi_in" not in root_types)
                is_game_only = any(t in root_types for t in ("scene3d.world", "scene2d.world", "scene3d.physics")) and "mod.poly_module" not in root_types and not any(t.startswith("osc.") for t in root_types)
                if not is_pure_fx and not is_game_only and audio_info.get("peak", 0.0) < 1e-4:
                    errors.append(f"instrument produced near-silence peak={audio_info.get('peak'):.6f}")

    return len(errors) == 0, errors, audio_info


def validate_jsonl_row(
    row: dict[str, Any],
    node_catalog: dict[str, Any],
    cli_path: Path | None,
    render_audio: bool,
    max_tokens: int = 3900,
) -> tuple[bool, list[str]]:
    msgs = row.get("messages")
    if not isinstance(msgs, list) or len(msgs) != 3:
        return False, ["messages must be 3 ChatML turns (system, user, assistant)"]

    if estimate_chatml_tokens(msgs) > max_tokens:
        return False, [f"exceeds max token budget {max_tokens}"]

    sys_txt = msgs[0].get("content", "")
    user_txt = msgs[1].get("content", "")
    asst_txt = msgs[2].get("content", "").strip()

    try:
        asst_json = json.loads(asst_txt)
    except Exception as exc:
        return False, [f"assistant output is not valid JSON: {exc}"]

    if not isinstance(asst_json, dict):
        return False, ["assistant JSON must be an object"]

    # Parse user Context if present
    ctx_json: dict[str, Any] = {}
    if "\nContext:\n" in user_txt:
        _, _, raw_ctx = user_txt.partition("\nContext:\n")
        try:
            ctx_json = json.loads(raw_ctx)
        except Exception as exc:
            return False, [f"invalid user Context JSON: {exc}"]

    # Enforce strict UI lock invariant for [DSP] / BackendDspOnly examples
    if ctx_json.get("mode") == "backend_dsp_only" or "DSP & Backend Architect" in sys_txt:
        forbidden_scene_keys = {"panelTitle", "backgroundColor", "accentColor", "plateColor",
                                "customFragmentShader", "webUiHtml", "webUiCss", "webUiJs", "widgets"}
        sc = asst_json.get("scene")
        if isinstance(sc, dict) and (forbidden_scene_keys & set(sc.keys())):
            return False, [f"DSP mode candidate contains locked UI keys: {sorted(forbidden_scene_keys & set(sc.keys()))}"]

    # For full patches, validate statically + via CLI
    if "graph" in asst_json and not asst_json.get("partial", False) and ctx_json.get("mode") in (None, "create"):
        ok, errs = validate_patch_static(asst_json, node_catalog)
        if not ok:
            return False, errs
        if cli_path is not None:
            ok_c, c_errs, _ = validate_patch_cli(asst_json, cli_path, render_audio=render_audio)
            if not ok_c:
                return False, c_errs

    return True, []


def main() -> int:
    repo_root = default_repo_root()
    ap = argparse.ArgumentParser(description="Validate Plugit .plugit patches or training .jsonl files.")
    ap.add_argument("--jsonl", default="", help="Input .jsonl dataset file to filter & validate.")
    ap.add_argument("--out", default="", help="Filtered valid output .jsonl path.")
    ap.add_argument("--catalog", default=str(repo_root / "build" / "dataset_work" / "seeds" / "node_catalog.json"))
    ap.add_argument("--cli", default="", help="Optional path to plugit-cli binary.")
    ap.add_argument("--render-audio", action="store_true", help="Render WAV audio via plugit-cli for every CreateNew patch.")
    ap.add_argument("--workers", type=int, default=4)
    ap.add_argument("--max-tokens", type=int, default=3900)
    args = ap.parse_args()

    cat_path = Path(args.catalog)
    if not cat_path.is_file():
        print(f"ERROR: node_catalog.json missing at {cat_path}. Run extract_seeds.py first.", file=sys.stderr)
        return 2
    node_catalog = json.loads(cat_path.read_text(encoding="utf-8"))
    cli_path = Path(args.cli) if args.cli else find_plugit_cli(repo_root)

    if not args.jsonl:
        print(f"Validator ready. Catalog nodes={len(node_catalog)}, cli={cli_path}")
        return 0

    rows = [json.loads(ln) for ln in Path(args.jsonl).read_text(encoding="utf-8").splitlines() if ln.strip()]
    passed: list[str] = []
    fail_reasons: dict[str, int] = {}

    def check_one(r: dict[str, Any]) -> tuple[bool, str, list[str]]:
        ok, errs = validate_jsonl_row(r, node_catalog, cli_path, args.render_audio, args.max_tokens)
        return ok, json.dumps(r, ensure_ascii=False), errs

    with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, args.workers)) as ex:
        for ok, line, errs in ex.map(check_one, rows):
            if ok:
                passed.append(line)
            else:
                key = errs[0].split(":")[0] if errs else "unknown"
                fail_reasons[key] = fail_reasons.get(key, 0) + 1

    if args.out:
        Path(args.out).parent.mkdir(parents=True, exist_ok=True)
        Path(args.out).write_text("\n".join(passed) + ("\n" if passed else ""), encoding="utf-8")

    print(f"Validated {len(rows)} rows -> {len(passed)} passed, {len(rows) - len(passed)} rejected")
    if fail_reasons:
        print("Rejection breakdown:", json.dumps(fail_reasons, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
