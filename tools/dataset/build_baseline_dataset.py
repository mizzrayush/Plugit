#!/usr/bin/env python3
"""
Builds a validated baseline ChatML dataset (train.jsonl / val.jsonl) from Plugit's
real repository seeds across all 4 AssistEditScope modes (CreateNew, ModifyCurrent,
BackendDspOnly, UiAndShaderOnly) + exports structured creative tasks for Neon enrichment.

Matches LocalGgufClient.cpp system/user/assistant framing and token limits.
"""

from __future__ import annotations

import argparse
import copy
import hashlib
import json
import random
from pathlib import Path
from typing import Any

from plugit_validate import (
    estimate_chatml_tokens,
    find_plugit_cli,
    validate_jsonl_row,
)

# Exact system prompt templates matching src/editor/LocalGgufClient.cpp
SYS_CREATE = (
    'You are Plugit Studio AI. Output ONLY strictly valid JSON matching Plugit PatchDocument schema:\n'
    '{"schemaVersion":1,"meta":{"name":"...","pluginRole":"instrument|effect"},'
    '"graph":{"nodes":[{"id":1,"typeId":"...","label":"...","pos":{"x":100,"y":100},"params":{}}],'
    '"cables":[{"id":2,"signalType":"Audio|CV|Midi|Data","srcNodeId":1,"srcPort":0,"dstNodeId":2,"dstPort":0}]},'
    '"scene":{"width":920,"height":520,"backgroundColor":4279046684,"accentColor":4280472558,'
    '"panelTitle":"...","customFragmentShader":"","widgets":[]}}\n'
    'Rules: root needs core.audio_out; poly synths use core.midi_in -> mod.poly_module (with poly.voice_info + poly.audio_out).'
)

SYS_MODIFY = (
    'You are Plugit Patch Modifier. Output ONLY strictly valid JSON delta on the open patch:\n'
    '{"partial":true,"paramUpdates":[{"nodeId":1,"params":{"cutoff":1400}}],'
    '"addNodes":[],"addCables":[],"removeNodeIds":[],"scene":{}}\n'
    'Keep untouched nodes and cables intact.'
)

SYS_UI = (
    'You are Plugit UI & Shader Designer. Modify ONLY visuals of the provided scene slice.\n'
    'Output strictly valid JSON matching {"partial":true,"scene":{"panelTitle":"...","backgroundColor":4279046684,'
    '"accentColor":4280472558,"lookMode":"...","knobStyle":"...","customFragmentShader":"...",'
    '"webUiHtml":"...","webUiCss":"...","webUiJs":"..."}}\n'
    'Preserve existing node wiring and widget param bindings.'
)

SYS_DSP = (
    'You are Plugit DSP & Backend Architect. Build or modify ONLY DSP nodes, cables, and params for existing uiControls.\n'
    'Output valid JSON: {"partial":true,"addNodes":[],"addCables":[],"paramUpdates":[],"widgetBindings":[{"id":1,"targetNodeId":2,"targetParamName":"mix"}]}\n'
    'Or {"graph":{"nodes":[...],"cables":[...]},"widgetBindings":[...]}. Do NOT change UI layout, colors, or shaders.'
)

STYLE_THEMES = [
    ("Obsidian Cyan", "#0B1016", "#22D3EE", "#121A24", "Night", "ArcGlow", "Segmented"),
    ("Emerald Glass", "#06110E", "#10B981", "#0C1E18", "Glass", "MinimalLine", "NeonBar"),
    ("Amber Hardware", "#16120E", "#F59E0B", "#231B14", "Hardware", "HardwareCap", "AnalogArc"),
    ("Crimson Analog", "#140A0E", "#F43F5E", "#211118", "Night", "ClassicFluted", "Gradient"),
    ("Solar Pearl", "#EEF2F7", "#0284C7", "#FFFFFF", "Day", "MinimalLine", "Segmented"),
    ("Violet Nebula", "#0D0918", "#A855F7", "#161029", "Glass", "ArcGlow", "NeonBar"),
]

SIGNAL_TO_INT = {"Audio": 0, "CV": 1, "Midi": 2, "Data": 3, "SceneSurface": 4}


def default_repo_root() -> Path:
    return Path(__file__).resolve().parents[2]


def compact_graph_in_place(g: dict[str, Any]) -> None:
    if not isinstance(g, dict):
        return
    g.pop("cableTies", None)
    if isinstance(g.get("groupFrames"), list) and not g["groupFrames"]:
        g.pop("groupFrames", None)
    for n in g.get("nodes", []):
        if not isinstance(n, dict):
            continue
        if n.get("bypassed") is False: n.pop("bypassed", None)
        if n.get("customAccentColor") == 0: n.pop("customAccentColor", None)
        if n.get("viewMode") in (0, 1): n.pop("viewMode", None)
        if n.get("customHeight") == 0: n.pop("customHeight", None)
        if n.get("hiddenUnconnected") is False: n.pop("hiddenUnconnected", None)
        for ek in ("explicitVisiblePins", "lockedParams", "params", "state"):
            if isinstance(n.get(ek), (list, dict)) and not n[ek]:
                n.pop(ek, None)
        if isinstance(n.get("subgraph"), dict):
            compact_graph_in_place(n["subgraph"])
    for c in g.get("cables", []):
        if isinstance(c, dict) and isinstance(c.get("joints"), list) and not c["joints"]:
            c.pop("joints", None)


def compact_patch_for_training(patch: dict[str, Any]) -> dict[str, Any]:
    """Strips heavy blobs and default-valued verbose fields so patches fit inside 4096 n_ctx."""
    p = copy.deepcopy(patch)
    p.pop("assistHistory", None)
    p.pop("uiState", None)
    p.pop("exportFactoryBank", None)
    p.pop("exportConfig", None)
    if isinstance(p.get("graph"), dict):
        compact_graph_in_place(p["graph"])
    scene = p.get("scene", {})
    if isinstance(scene, dict):
        for heavy in ("customFontDataBase64", "backgroundImageDataBase64", "backgroundImagePath",
                      "legacyBindings", "panelWires", "layerGroups"):
            scene.pop(heavy, None)
        for noisy in ("cornerScrews", "bevelChrome", "noSectionBadges", "singleAccentOnly",
                      "uppercaseLabels", "tooltipBgColor", "tooltipTextColor", "snapToGrid",
                      "gridInFront", "cableAlpha", "gridSize", "panelLocked", "activeStateIndex",
                      "morphLockPositions", "morphPadX", "morphPadY", "deviceId",
                      "activeDevicePresetName", "activeDevicePresetCategory", "showSectionPlates",
                      "borderRadiusPx", "borderOpacity", "letterTracking", "headerStyle",
                      "layoutStyle", "backgroundImageMode", "dockPosition", "dockSizePx", "dockColor"):
            scene.pop(noisy, None)
        if isinstance(scene.get("shaderUniformBindings"), list) and not scene["shaderUniformBindings"]:
            scene.pop("shaderUniformBindings", None)
        if isinstance(scene.get("states"), list):
            # Keep states compact if > 3 or empty
            if not scene["states"]:
                scene.pop("states", None)
            elif len(scene["states"]) > 3:
                scene["states"] = scene["states"][:3]
        for w in scene.get("widgets", []):
            if not isinstance(w, dict):
                continue
            for wk in ("tooltip", "knobMod", "jack", "shape", "layer", "scopeNodeId",
                       "appearanceNodeId", "parentWidgetId", "imagePath", "filmstripFrames",
                       "filmstripHorizontal"):
                if wk == "tooltip" and not w.get("tooltip"): w.pop(wk, None)
                elif wk in ("knobMod", "jack", "shape", "layer"): w.pop(wk, None)
                elif wk in ("scopeNodeId", "appearanceNodeId", "parentWidgetId") and not w.get(wk): w.pop(wk, None)
                elif wk == "filmstripFrames" and w.get(wk) in (0, 32): w.pop(wk, None)
                elif wk in ("imagePath", "filmstripHorizontal") and not w.get(wk): w.pop(wk, None)
            st = w.get("style", {})
            if isinstance(st, dict):
                if st.get("tabGroupIndex", -1) < 0:
                    st.pop("tabGroupIndex", None); st.pop("tabPageIndex", None); st.pop("tabLabels", None)
                for sk in ("customFragmentShader", "shaderPresetId", "itemsList", "stepperFormat",
                           "pickParamName", "widgetStyle"):
                    if not st.get(sk): st.pop(sk, None)
                for zero_k in ("shadowBlur", "tabOrder", "pickParamNodeId", "stepCount", "ringCount"):
                    if st.get(zero_k) == 0: st.pop(zero_k, None)
                if st.get("gridDiv") == 4: st.pop("gridDiv", None)
                if st.get("snapGrid") is True: st.pop("snapGrid", None)
                if st.get("cornerRadius") == 8.0: st.pop("cornerRadius", None)
                if st.get("fontSize") == 13.0: st.pop("fontSize", None)
                if st.get("accentColor") == scene.get("accentColor"): st.pop("accentColor", None)
                if st.get("bgColor") == scene.get("plateColor"): st.pop("bgColor", None)
                if st.get("textColor") == scene.get("textColor"): st.pop("textColor", None)
                if not st: w.pop("style", None)
            b = w.get("binding", {})
            if isinstance(b, dict):
                if b.get("targetNodeId", 0) == 0 and not b.get("targetParamName"):
                    w.pop("binding", None)
                else:
                    for bk in ("exposedParamId", "unit", "prefix", "suffix", "choiceLabels"):
                        if not b.get(bk): b.pop(bk, None)
                    if b.get("dawSlotIndex", -1) < 0: b.pop("dawSlotIndex", None)
                    if b.get("polyModulatable") is False: b.pop("polyModulatable", None)
                    if b.get("step") == 0: b.pop("step", None)
                    if b.get("skew") == 1: b.pop("skew", None)
    return p


def node_hints_block(patch_or_types: list[str], catalog: dict[str, Any], limit: int = 10) -> str:
    seen: list[str] = []
    for tid in patch_or_types:
        if tid in catalog and tid not in seen:
            seen.append(tid)
        if len(seen) >= limit:
            break
    if not seen:
        return ""
    lines = ["\nBuilt-in Nodes:"]
    for tid in seen:
        sp = catalog[tid]
        ports = [p["name"] for p in sp.get("inPorts", [])] + [p["name"] for p in sp.get("outPorts", [])]
        lines.append(f"- {tid} ({', '.join(ports[:4])})")
    return "\n".join(lines)


def collect_node_types(graph: dict[str, Any]) -> list[str]:
    out: list[str] = []
    for n in graph.get("nodes", []):
        out.append(n.get("typeId", ""))
        if isinstance(n.get("subgraph"), dict):
            out.extend(collect_node_types(n["subgraph"]))
    return out


def build_modify_context_slice(patch: dict[str, Any]) -> dict[str, Any]:
    def outline(g: dict[str, Any]) -> dict[str, Any]:
        ns = []
        for n in g.get("nodes", []):
            item: dict[str, Any] = {
                "id": n.get("id", 0),
                "typeId": n.get("typeId", ""),
                "label": n.get("label", ""),
                "bypassed": bool(n.get("bypassed", False)),
                "params": n.get("params", {}),
            }
            st = n.get("state", {})
            if isinstance(st, dict) and isinstance(st.get("source"), str) and st["source"]:
                item["source"] = st["source"][:1200]
            if isinstance(n.get("subgraph"), dict):
                item["subgraph"] = outline(n["subgraph"])
            ns.append(item)
        cs = []
        for c in g.get("cables", []):
            sig = c.get("signalType", "Audio")
            sig_i = SIGNAL_TO_INT.get(sig, 0) if isinstance(sig, str) else sig
            cs.append({
                "id": c.get("id", 0),
                "signalType": sig_i,
                "srcNodeId": c.get("srcNodeId", 0),
                "srcPort": c.get("srcPort", 0),
                "dstNodeId": c.get("dstNodeId", 0),
                "dstPort": c.get("dstPort", 0),
            })
        return {"nodes": ns, "cables": cs}

    root_g = outline(patch.get("graph", {}))
    sc = patch.get("scene", {})
    ws = []
    for w in sc.get("widgets", []):
        b = w.get("binding", {})
        ws.append({
            "id": w.get("id", 0),
            "kind": w.get("kind", "RotaryKnob"),
            "label": w.get("label", ""),
            "targetNodeId": b.get("targetNodeId", 0),
            "targetParamName": b.get("targetParamName", ""),
            "dawSlotIndex": b.get("dawSlotIndex", -1),
        })
    return {
        "mode": "modify",
        "name": patch.get("meta", {}).get("name", "Patch"),
        "role": patch.get("meta", {}).get("pluginRole", "instrument"),
        "nodeCount": len(root_g["nodes"]),
        "cableCount": len(root_g["cables"]),
        "widgetCount": len(ws),
        "panelTitle": sc.get("panelTitle", ""),
        "nodes": root_g["nodes"],
        "cables": root_g["cables"],
        "widgets": ws,
    }


def build_ui_context_slice(patch: dict[str, Any]) -> dict[str, Any]:
    sc = patch.get("scene", {})
    ws = []
    for w in sc.get("widgets", [])[:24]:
        b = w.get("binding", {})
        bnd = w.get("bounds", {})
        ws.append({
            "id": w.get("id", 0),
            "kind": w.get("kind", "RotaryKnob"),
            "label": w.get("label", ""),
            "bounds": [bnd.get("x", 0), bnd.get("y", 0), bnd.get("w", 80), bnd.get("h", 90)],
            "targetNodeId": b.get("targetNodeId", 0),
            "targetParamName": b.get("targetParamName", ""),
        })
    return {
        "mode": "ui_and_shader",
        "name": patch.get("meta", {}).get("name", "Patch"),
        "role": patch.get("meta", {}).get("pluginRole", "instrument"),
        "scene": {
            "width": sc.get("width", 920),
            "height": sc.get("height", 520),
            "panelTitle": sc.get("panelTitle", ""),
            "lookMode": sc.get("lookMode", "Night"),
            "knobStyle": sc.get("knobStyle", "ArcGlow"),
            "meterStyle": sc.get("meterStyle", "Segmented"),
            "backgroundColor": sc.get("backgroundColor", 4279046684),
            "accentColor": sc.get("accentColor", 4280472558),
            "widgets": ws,
        },
    }


def build_dsp_context_slice(patch: dict[str, Any]) -> dict[str, Any]:
    sc = patch.get("scene", {})
    ctrls = []
    for w in sc.get("widgets", []):
        b = w.get("binding", {})
        ctrls.append({
            "id": w.get("id", 0),
            "kind": w.get("kind", "RotaryKnob"),
            "label": w.get("label", ""),
            "minVal": b.get("min", 0.0),
            "maxVal": b.get("max", 1.0),
            "targetNodeId": 0,
            "targetParamName": "",
        })
    return {
        "mode": "backend_dsp_only",
        "uiLocked": True,
        "name": patch.get("meta", {}).get("name", "UI Skin"),
        "role": patch.get("meta", {}).get("pluginRole", "instrument"),
        "panelTitle": sc.get("panelTitle", ""),
        "nodes": [],
        "cables": [],
        "uiControls": ctrls,
    }


def make_row(sys_txt: str, prompt: str, ctx: dict[str, Any], target_obj: Any, bucket: str) -> dict[str, Any]:
    return {
        "bucket": bucket,
        "messages": [
            {"role": "system", "content": sys_txt},
            {"role": "user", "content": f"{prompt}\nContext:\n{json.dumps(ctx, separators=(',', ':'))}"},
            {"role": "assistant", "content": json.dumps(target_obj, separators=(",", ":"))},
        ],
    }


def main() -> int:
    repo_root = default_repo_root()
    ap = argparse.ArgumentParser(description="Build baseline ChatML dataset from extracted Plugit seeds.")
    ap.add_argument("--seeds", default=str(repo_root / "build" / "dataset_work" / "seeds"))
    ap.add_argument("--out", default=str(repo_root / "build" / "dataset_work" / "baseline"))
    ap.add_argument("--render-audio", action="store_true", help="Render WAV audio check for every full patch.")
    ap.add_argument("--max-tokens", type=int, default=3900, help="Max ChatML token budget per row (default 3900 for n_ctx=4096).")
    ap.add_argument("--seed", type=int, default=42)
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

    raw_rows: list[dict[str, Any]] = []

    # 1. [CREATE] Showcase full-patch baselines + parameter-variation variants (that stay <= 3900 tok)
    for sc_entry in showcases:
        patch = compact_patch_for_training(sc_entry["patch"])
        name = patch.get("meta", {}).get("name", sc_entry["file"].replace(".plugit", ""))
        role = patch.get("meta", {}).get("pluginRole", "instrument")
        types = collect_node_types(patch.get("graph", {}))
        sys_p = SYS_CREATE + node_hints_block(types, catalog, limit=10)
        ctx = {"mode": "create", "role": role}
        prompts = [
            f"Build a {role} patch inspired by {name}",
            f"Create {name}, a complete Plugit {role} with full front panel UI",
        ]
        for pr in prompts:
            row = make_row(sys_p, pr, ctx, patch, "CREATE")
            if estimate_chatml_tokens(row["messages"]) <= args.max_tokens:
                raw_rows.append(row)

    # 1b. [CREATE_DATIT] Complete playable Datit v2 FX / Synth patches from all 73 verified scripts
    if "datit.vm" in catalog:
        datit_tid = "datit.vm"
        for ds in datit_list:
            dname = ds.get("name", "Custom Datit")
            is_fx = bool(ds.get("isFx", True))
            role = "effect" if is_fx else "instrument"
            nodes_arr = []
            cables_arr = []
            if is_fx:
                nodes_arr.append({"id": 1, "typeId": "core.audio_in", "label": "Audio In", "pos": {"x": 80, "y": 140}})
                nodes_arr.append({"id": 2, "typeId": datit_tid, "label": dname, "pos": {"x": 340, "y": 140}, "state": {"source": ds["source"]}})
                nodes_arr.append({"id": 3, "typeId": "core.audio_out", "label": "Audio Out", "pos": {"x": 620, "y": 140}})
                cables_arr.extend([
                    {"id": 10, "signalType": "Audio", "srcNodeId": 1, "srcPort": 0, "dstNodeId": 2, "dstPort": 0},
                    {"id": 11, "signalType": "Audio", "srcNodeId": 1, "srcPort": 1, "dstNodeId": 2, "dstPort": 1},
                    {"id": 12, "signalType": "Audio", "srcNodeId": 2, "srcPort": 0, "dstNodeId": 3, "dstPort": 0},
                    {"id": 13, "signalType": "Audio", "srcNodeId": 2, "srcPort": 1, "dstNodeId": 3, "dstPort": 1},
                ])
            else:
                nodes_arr.append({"id": 1, "typeId": "core.midi_in", "label": "MIDI In", "pos": {"x": 80, "y": 140}})
                nodes_arr.append({"id": 2, "typeId": datit_tid, "label": dname, "pos": {"x": 340, "y": 140}, "state": {"source": ds["source"]}})
                nodes_arr.append({"id": 3, "typeId": "core.audio_out", "label": "Audio Out", "pos": {"x": 620, "y": 140}})
                cables_arr.extend([
                    {"id": 10, "signalType": "Audio", "srcNodeId": 2, "srcPort": 0, "dstNodeId": 3, "dstPort": 0},
                    {"id": 11, "signalType": "Audio", "srcNodeId": 2, "srcPort": 1, "dstNodeId": 3, "dstPort": 1},
                ])
            dpatch = {
                "schemaVersion": 1,
                "meta": {"name": dname, "author": "Plugit AI", "category": ds.get("category", "Datit"), "pluginRole": role},
                "graph": {"masterAudioOutNodeId": 3, "nodes": nodes_arr, "cables": cables_arr},
                "scene": {"width": 920, "height": 520, "panelTitle": dname.upper(), "backgroundColor": 4279046684, "accentColor": 4280472558, "widgets": []},
            }
            sys_p = SYS_CREATE + node_hints_block([n["typeId"] for n in nodes_arr], catalog, limit=6)
            pr = f"Write a custom Datit DSP {role} patch '{dname}': {ds.get('algorithm', dname)}"
            row = make_row(sys_p, pr, {"mode": "create", "role": role}, dpatch, "DATIT")
            if estimate_chatml_tokens(row["messages"]) <= args.max_tokens:
                raw_rows.append(row)

    # 2. [EDIT] Targeted parameter tuning & DSP insertion diffs from showcases
    for sc_entry in showcases:
        patch = compact_patch_for_training(sc_entry["patch"])
        mod_ctx = build_modify_context_slice(patch)
        types = collect_node_types(patch.get("graph", {}))
        sys_p = SYS_MODIFY + node_hints_block(types, catalog, limit=8)

        # Find nodes with tunable float params
        tunable_updates = []
        for n in mod_ctx["nodes"]:
            ps = n.get("params", {})
            spec = catalog.get(n["typeId"], {}).get("params", {})
            if isinstance(ps, dict) and ps and isinstance(spec, dict):
                chosen = {}
                for pk, pv in list(ps.items())[:2]:
                    if pk in spec and isinstance(pv, (int, float)):
                        lo, hi = spec[pk]["min"], spec[pk]["max"]
                        new_v = round(max(lo, min(hi, float(pv) * rng.choice([0.75, 1.25]))), 4)
                        chosen[pk] = new_v
                if chosen:
                    tunable_updates.append({"nodeId": n["id"], "params": chosen})
            if len(tunable_updates) >= 2:
                break

        if tunable_updates:
            delta = {"partial": True, "paramUpdates": tunable_updates}
            pr = rng.choice([
                "Make the tone warmer and rebalance parameter modulation on the main stage",
                "Fine-tune the primary DSP stage levels without changing any wiring or UI",
            ])
            row = make_row(sys_p, pr, mod_ctx, delta, "EDIT")
            if estimate_chatml_tokens(row["messages"]) <= 3900:
                raw_rows.append(row)

    # 3. [DSP] UI-first BackendDspOnly tasks from showcases (Scene stripped -> wire graph + widgetBindings)
    for sc_entry in showcases:
        patch = compact_patch_for_training(sc_entry["patch"])
        widgets = patch.get("scene", {}).get("widgets", [])
        bindings = []
        for w in widgets:
            b = w.get("binding", {})
            if b.get("targetNodeId", 0) > 0 and b.get("targetParamName"):
                bindings.append({
                    "id": w["id"],
                    "targetNodeId": b["targetNodeId"],
                    "targetParamName": b["targetParamName"],
                })
        if not bindings:
            continue
        dsp_ctx = build_dsp_context_slice(patch)
        types = collect_node_types(patch.get("graph", {}))
        sys_p = SYS_DSP + node_hints_block(types, catalog, limit=10)
        target_dsp = {
            "graph": patch["graph"],
            "widgetBindings": bindings,
        }
        pr = f"Wire a {patch.get('meta', {}).get('pluginRole', 'synth')} DSP backend to these existing UI controls without modifying the UI"
        row = make_row(sys_p, pr, dsp_ctx, target_dsp, "DSP")
        if estimate_chatml_tokens(row["messages"]) <= 3900:
            raw_rows.append(row)

    # 4. [UI] Visual restyles & GLSL #version 330 core shader pairings
    for sc_entry in showcases[:32]:
        patch = compact_patch_for_training(sc_entry["patch"])
        ui_ctx = build_ui_context_slice(patch)
        for theme_name, bg_hex, acc_hex, plate_hex, look, knob, meter in rng.sample(STYLE_THEMES, 2):
            sh = rng.choice(shaders) if shaders else None
            scene_delta: dict[str, Any] = {
                "lookMode": look,
                "knobStyle": knob,
                "meterStyle": meter,
                "backgroundColor": bg_hex,
                "plateColor": plate_hex,
                "accentColor": acc_hex,
            }
            if sh:
                scene_delta["gpuShaderEnabled"] = True
                scene_delta["shaderPresetId"] = "custom"
                scene_delta["customFragmentShader"] = sh["fragmentSource"]
            delta = {"partial": True, "scene": scene_delta}
            pr = f"Restyle the UI to a {theme_name} aesthetic with custom audio-reactive backdrop shader"
            row = make_row(SYS_UI, pr, ui_ctx, delta, "UI")
            if estimate_chatml_tokens(row["messages"]) <= 3900:
                raw_rows.append(row)

    # Deduplicate + run validator
    seen_hashes: set[str] = set()
    valid_rows: list[dict[str, Any]] = []
    rejected = 0
    for r in raw_rows:
        h = hashlib.sha256(json.dumps(r["messages"], sort_keys=True).encode("utf-8")).hexdigest()
        if h in seen_hashes:
            continue
        seen_hashes.add(h)
        ok, _ = validate_jsonl_row(r, catalog, cli_path, render_audio=args.render_audio, max_tokens=args.max_tokens)
        if ok:
            valid_rows.append(r)
        else:
            rejected += 1

    rng.shuffle(valid_rows)
    split_idx = max(1, int(len(valid_rows) * 0.95)) if len(valid_rows) > 10 else len(valid_rows)
    train_rows = valid_rows[:split_idx]
    val_rows = valid_rows[split_idx:]

    def write_chatml(path: Path, items: list[dict[str, Any]]) -> None:
        lines = [json.dumps({"messages": it["messages"]}, ensure_ascii=False) for it in items]
        path.write_text("\n".join(lines) + ("\n" if lines else ""), encoding="utf-8")

    write_chatml(out_dir / "train.jsonl", train_rows)
    write_chatml(out_dir / "val.jsonl", val_rows)

    # Export Neon creative prompt tasks manifest so Gemini Neon can populate high-craft synthetic patches
    neon_tasks = [
        {"targetBucket": "CREATE_WEBVIEW", "count": 400, "brief": "Dreamy/Boutique Synths & FX with offline self-contained WebView2 HTML/CSS/JS + window.__PLUGIT__ + valid DSP graph"},
        {"targetBucket": "CREATE_GLSL330", "count": 400, "brief": "Synths & FX with OpenGL #version 330 core customFragmentShader + u_param0..7 audio reactivity"},
        {"targetBucket": "CREATE_POLY_FX", "count": 1200, "brief": "Diverse subtractive, FM, wavetable, physical, Dub/LoFi/Reverb/Multiband racks"},
        {"targetBucket": "EDIT_SURGICAL", "count": 1100, "brief": "Natural-language surgical parameter, cable-splice, and Datit v2 edits"},
        {"targetBucket": "DSP_UIFIRST", "count": 650, "brief": "Wire DSP backends cleanly onto pre-built uiControls using widgetBindings without touching scene"},
        {"targetBucket": "UI_SHADER_DATIT", "count": 600, "brief": "Pure OpenGL 330 shaders, WebView2 reskins, and standalone Datit v2 custom DSP algorithms"},
    ]
    (out_dir / "neon_enrichment_plan.json").write_text(json.dumps(neon_tasks, indent=2), encoding="utf-8")

    counts: dict[str, int] = {}
    for it in valid_rows:
        b = it["bucket"]
        counts[b] = counts.get(b, 0) + 1

    print(
        f"Baseline dataset ready -> {out_dir}\n"
        f"  Total validated : {len(valid_rows)} (rejected={rejected})\n"
        f"  By bucket       : {counts}\n"
        f"  Split           : train={len(train_rows)}, val={len(val_rows)}\n"
        f"  Neon task plan  : {out_dir / 'neon_enrichment_plan.json'}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
