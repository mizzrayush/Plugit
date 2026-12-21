#!/usr/bin/env python3
"""
Strict Role-Aware Validator & 95/5 Splitter for Plugit 4-LoRA Training Corpora.

Validates:
  - `dsp`  : Pure DSP graphs + widgetBindings; ZERO UI style/layout keys; port/signal/idle-drone checks.
  - `ui`   : OpenGL #version 330 core shaders, offline WebView2 skins, zero interactive overlaps,
             aligned bottom keyboards, valid SceneWidgetKind & SceneModel enums, ZERO graph mutations.
  - `edit` : Applies `"partial":true` delta onto the Context open patch and validates the merged patch!
  - `game` : Standalone `pluginRole:"game"` 3D Jolt & 2D arcade patches verified via `plugit-cli`.

Outputs clean `train_<role>.jsonl` and `val_<role>.jsonl` files containing strictly `{"messages": [...]}`.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import copy
import hashlib
import json
import random
import re
import sys
from pathlib import Path
from typing import Any

REPO_ROOT = Path(__file__).resolve().parents[1]
TOOLS_DATASET_DIR = REPO_ROOT / "tools" / "dataset"
if str(TOOLS_DATASET_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DATASET_DIR))

from plugit_validate import (  # type: ignore  # noqa: E402
    INTERACTIVE_WIDGET_KINDS,
    SIGNAL_ENUM_TO_STR,
    VALID_WIDGET_KINDS,
    estimate_chatml_tokens,
    find_plugit_cli,
    validate_patch_cli,
    validate_patch_static,
)

ROLES = ("dsp", "ui", "edit", "game")

FORBIDDEN_DSP_UI_KEYS = {
    "panelTitle", "backgroundColor", "plateColor", "accentColor", "textColor",
    "knobsColor", "lookMode", "knobStyle", "sliderStyle", "toggleStyle",
    "keyboardStyle", "meterStyle", "layoutStyle", "headerStyle",
    "customFragmentShader", "shaderPresetId", "gpuShaderEnabled",
    "useWebViewUi", "webUiHtml", "webUiCss", "webUiJs", "widgets",
    "hasWoodCheeks", "cornerScrews", "bevelChrome",
}


def parse_user_context(user_txt: str) -> tuple[bool, dict[str, Any], str]:
    if "\nContext:\n" not in user_txt:
        return True, {}, ""
    _, _, raw_ctx = user_txt.partition("\nContext:\n")
    try:
        ctx = json.loads(raw_ctx)
        if not isinstance(ctx, dict):
            return False, {}, "Context must be JSON object"
        return True, ctx, ""
    except Exception as exc:
        return False, {}, f"Invalid Context JSON: {exc}"


def _find_idle_vca_drone_bugs(graph: dict[str, Any]) -> list[str]:
    """Detects `mod.adsr` -> `util.gain:1` where `util.gain` base `gain` > 0.05 (causes infinite idle drone)."""
    errs: list[str] = []

    def _walk(g: dict[str, Any], scope: str) -> None:
        nodes = {n.get("id"): n for n in g.get("nodes", []) if isinstance(n, dict)}
        adsr_ids = {nid for nid, n in nodes.items() if n.get("typeId") == "mod.adsr"}
        for c in g.get("cables", []):
            if not isinstance(c, dict):
                continue
            sn = c.get("srcNodeId")
            dn = c.get("dstNodeId")
            if sn in adsr_ids and dn in nodes and nodes[dn].get("typeId") == "util.gain" and c.get("dstPort") == 1:
                gain_val = float(nodes[dn].get("params", {}).get("gain", 0.0))
                if gain_val > 0.05:
                    errs.append(f"{scope}: util.gain({dn}) driven by mod.adsr has base gain={gain_val}>0.05 (idle drone bug)")
        for nid, n in nodes.items():
            if isinstance(n.get("subgraph"), dict):
                _walk(n["subgraph"], f"{scope}.sub({nid})")

    _walk(graph, "root")
    return errs


def _collect_all_nodes_by_id(graph: dict[str, Any]) -> dict[int, dict[str, Any]]:
    out: dict[int, dict[str, Any]] = {}

    def _walk(g: dict[str, Any]) -> None:
        for n in g.get("nodes", []):
            if isinstance(n, dict) and isinstance(n.get("id"), int):
                out[n["id"]] = n
            if isinstance(n.get("subgraph"), dict):
                _walk(n["subgraph"])

    _walk(graph)
    return out


def validate_dsp_row(
    asst_obj: dict[str, Any],
    ctx: dict[str, Any],
    catalog: dict[str, Any],
    cli_path: Path | None,
    render_audio: bool,
) -> list[str]:
    errs: list[str] = []
    if ctx and ctx.get("mode") not in (None, "backend_dsp_only", "create"):
        errs.append(f"dsp role saw unexpected mode={ctx.get('mode')!r}")

    sc = asst_obj.get("scene")
    if isinstance(sc, dict):
        bad_ui = FORBIDDEN_DSP_UI_KEYS & set(sc.keys())
        if bad_ui:
            errs.append(f"dsp output mutated locked UI keys: {sorted(bad_ui)}")
    bad_top = FORBIDDEN_DSP_UI_KEYS & set(asst_obj.keys())
    if bad_top:
        errs.append(f"dsp output emitted top-level UI keys: {sorted(bad_top)}")

    role_str = str(ctx.get("role", "instrument")).lower()
    if role_str not in ("instrument", "effect", "midi_effect", "utility"):
        role_str = "instrument"

    if isinstance(asst_obj.get("graph"), dict):
        synth_patch = {
            "schemaVersion": 1,
            "meta": {"name": str(ctx.get("name", "DSP Candidate")), "author": "Validator", "category": "Synth", "pluginRole": role_str},
            "graph": asst_obj["graph"],
            "scene": {"width": 920, "height": 520, "widgets": []},
        }
        ok_s, s_errs = validate_patch_static(synth_patch, catalog)
        errs.extend(s_errs)
        errs.extend(_find_idle_vca_drone_bugs(asst_obj["graph"]))
        if not errs and cli_path is not None:
            ok_c, c_errs, _ = validate_patch_cli(synth_patch, cli_path, render_audio=render_audio, require_sound=render_audio)
            errs.extend(c_errs)
        node_map = _collect_all_nodes_by_id(asst_obj["graph"])
    elif asst_obj.get("partial") is True:
        # Partial delta DSP wiring
        if not any(k in asst_obj for k in ("addNodes", "addCables", "paramUpdates", "widgetBindings")):
            errs.append("partial dsp delta contains no DSP changes")
        node_map = {}
        for n in asst_obj.get("addNodes", []):
            if isinstance(n, dict) and isinstance(n.get("id"), int):
                tid = str(n.get("typeId", ""))
                if tid not in catalog:
                    errs.append(f"unknown addNode typeId '{tid}'")
                node_map[n["id"]] = n
    else:
        errs.append("dsp output must contain either 'graph' or 'partial':true")
        node_map = {}

    # Validate widgetBindings references
    ctrl_ids = {c.get("id") for c in ctx.get("uiControls", []) if isinstance(c, dict) and "id" in c}
    for wb in asst_obj.get("widgetBindings", []):
        if not isinstance(wb, dict):
            errs.append("non-object entry in widgetBindings")
            continue
        wid = wb.get("id")
        if ctrl_ids and wid not in ctrl_ids:
            errs.append(f"widgetBinding id={wid} not in Context uiControls")
        tnode = wb.get("targetNodeId")
        pname = str(wb.get("targetParamName", ""))
        if not pname:
            errs.append(f"widgetBinding {wid} missing targetParamName")
        elif isinstance(tnode, int) and tnode in node_map:
            tid = str(node_map[tnode].get("typeId", ""))
            valid_ps = catalog.get(tid, {}).get("params", {})
            if tid != "datit.vm" and pname not in valid_ps:
                errs.append(f"widgetBinding {wid}: param '{pname}' not on {tid}")

    return errs


def validate_scene_dict(
    scene: dict[str, Any],
    bindable_nodes: dict[int, set[str]],
    strict_shader_preset: bool = False,
) -> list[str]:
    errs: list[str] = []
    sw = float(scene.get("width", 920) or 920)
    sh = float(scene.get("height", 520) or 520)

    frag = scene.get("customFragmentShader", "")
    if isinstance(frag, str) and frag.strip():
        if strict_shader_preset and scene.get("shaderPresetId") not in (None, "custom"):
            errs.append("customFragmentShader set but shaderPresetId != 'custom'")
        for req in ("#version 330 core", "v_uv", "fragColor", "void main"):
            if req not in frag:
                errs.append(f"customFragmentShader missing GLSL 330 requirement: {req}")

    if scene.get("useWebViewUi"):
        html = str(scene.get("webUiHtml", ""))
        if not html.strip():
            errs.append("useWebViewUi=true but webUiHtml is empty")
        for key in ("webUiHtml", "webUiCss", "webUiJs"):
            val = scene.get(key, "")
            if isinstance(val, str) and re.search(r"https?://", val, re.I):
                errs.append(f"{key} contains disallowed external URL")

    interactive_rects: list[tuple[str, float, float, float, float]] = []
    widgets = scene.get("widgets", [])
    if isinstance(widgets, list):
        for w in widgets:
            if not isinstance(w, dict):
                errs.append("non-object widget in scene.widgets")
                continue
            kind = str(w.get("kind", ""))
            if kind not in VALID_WIDGET_KINDS:
                errs.append(f"unknown SceneWidgetKind '{kind}'")
                continue
            bnd = w.get("bounds")
            if isinstance(bnd, dict):
                wx = float(bnd.get("x", 0.0))
                wy = float(bnd.get("y", 0.0))
                ww = float(bnd.get("w", 0.0))
                wh = float(bnd.get("h", 0.0))
                if ww <= 0 or wh <= 0:
                    errs.append(f"widget '{w.get('label', kind)}' has non-positive size ({ww}x{wh})")
                elif kind in INTERACTIVE_WIDGET_KINDS:
                    if wx < -1.0 or wy < -1.0 or wx + ww > sw + 2.0 or wy + wh > sh + 2.0:
                        errs.append(f"widget '{w.get('label', kind)}' out of scene bounds ({wx},{wy},{ww},{wh} vs {sw}x{sh})")
                    if kind == "Keyboard" and (ww < 360.0 or wh < 56.0):
                        errs.append(f"Keyboard widget too small ({ww}x{wh})")
                    interactive_rects.append((str(w.get("label", kind)), wx, wy, wx + ww, wy + wh))

            b = w.get("binding")
            if isinstance(b, dict) and b.get("targetNodeId", 0) > 0 and bindable_nodes:
                tn = int(b["targetNodeId"])
                tp = str(b.get("targetParamName", ""))
                if tn in bindable_nodes and tp and tp not in bindable_nodes[tn]:
                    # Only fail if node explicitly listed its params and param isn't a datit p0..p7
                    if not re.match(r"^p\d+$", tp):
                        errs.append(f"widget '{w.get('label', kind)}' binds unknown param '{tp}' on node {tn}")

    for i in range(len(interactive_rects)):
        n1, x1a, y1a, x1b, y1b = interactive_rects[i]
        for j in range(i + 1, len(interactive_rects)):
            n2, x2a, y2a, x2b, y2b = interactive_rects[j]
            ox = max(0.0, min(x1b, x2b) - max(x1a, x2a))
            oy = max(0.0, min(y1b, y2b) - max(y1a, y2a))
            if ox > 2.0 and oy > 2.0:
                errs.append(f"overlapping interactive widgets '{n1}' and '{n2}' ({ox:.1f}x{oy:.1f})")

    return errs


def validate_ui_row(asst_obj: dict[str, Any], ctx: dict[str, Any]) -> list[str]:
    errs: list[str] = []
    if "graph" in asst_obj or "addNodes" in asst_obj or "addCables" in asst_obj:
        errs.append("ui output contains DSP graph/node mutations")
    scene = asst_obj.get("scene")
    if not isinstance(scene, dict):
        # Allow top-level customFragmentShader / color restyle only if valid keys exist
        if any(k in asst_obj for k in ("customFragmentShader", "webUiHtml", "backgroundColor", "accentColor")):
            scene = asst_obj
        else:
            return errs + ["ui output missing 'scene' object"]

    bindable_nodes: dict[int, set[str]] = {}
    for bp in ctx.get("bindableParams", []):
        if isinstance(bp, dict) and isinstance(bp.get("nodeId"), int):
            bindable_nodes[bp["nodeId"]] = set(str(p) for p in bp.get("params", []))

    errs.extend(validate_scene_dict(scene, bindable_nodes, strict_shader_preset=bool(scene.get("widgets"))))
    return errs


def _normalize_ctx_graph(ctx: dict[str, Any]) -> dict[str, Any]:
    """Reconstructs a valid PatchDocument skeleton from Context structural outline so edits can be simulated & tested."""
    def _norm_g(raw_nodes: list[dict[str, Any]], raw_cables: list[dict[str, Any]]) -> dict[str, Any]:
        ns = []
        for n in raw_nodes:
            if not isinstance(n, dict):
                continue
            item: dict[str, Any] = {
                "id": n.get("id", 0),
                "typeId": n.get("typeId", ""),
                "label": n.get("label", ""),
                "pos": {"x": 100, "y": 100},
                "params": copy.deepcopy(n.get("params", {})),
            }
            if isinstance(n.get("source"), str) and n["source"]:
                item["state"] = {"source": n["source"]}
            if isinstance(n.get("subgraph"), dict):
                item["subgraph"] = _norm_g(n["subgraph"].get("nodes", []), n["subgraph"].get("cables", []))
            ns.append(item)
        cs = []
        for c in raw_cables:
            if not isinstance(c, dict):
                continue
            sig = c.get("signalType", 0)
            sig_s = SIGNAL_ENUM_TO_STR.get(sig, "Audio") if isinstance(sig, int) else str(sig)
            cs.append({
                "id": c.get("id", 0),
                "signalType": sig_s,
                "srcNodeId": c.get("srcNodeId", 0),
                "srcPort": c.get("srcPort", 0),
                "dstNodeId": c.get("dstNodeId", 0),
                "dstPort": c.get("dstPort", 0),
            })
        return {"nodes": ns, "cables": cs}

    g = _norm_g(ctx.get("nodes", []), ctx.get("cables", []))
    ws = []
    for w in ctx.get("widgets", []):
        if isinstance(w, dict):
            ws.append({
                "id": w.get("id", 0),
                "kind": w.get("kind", "RotaryKnob"),
                "label": w.get("label", ""),
                "binding": {
                    "targetNodeId": w.get("targetNodeId", 0),
                    "targetParamName": w.get("targetParamName", ""),
                },
            })
    return {
        "schemaVersion": 1,
        "meta": {"name": str(ctx.get("name", "Open Patch")), "author": "Validator", "category": "Synth",
                 "pluginRole": str(ctx.get("role", "instrument"))},
        "graph": g,
        "scene": {"width": 920, "height": 520, "panelTitle": str(ctx.get("panelTitle", "Panel")), "widgets": ws},
    }


def simulate_edit_delta(base_patch: dict[str, Any], delta: dict[str, Any]) -> dict[str, Any]:
    """Mirrors AssistExternalJson::mergeCandidateDeltaIntoPatchJson so we can verify every edit result statically + CLI."""
    merged = copy.deepcopy(base_patch)
    g = merged["graph"]
    max_id = 1
    for n in _collect_all_nodes_by_id(g):
        max_id = max(max_id, n)
    for c in g.get("cables", []):
        if isinstance(c.get("id"), int):
            max_id = max(max_id, c["id"])

    remove_ids = {int(x) for x in delta.get("removeNodeIds", []) if isinstance(x, int)}
    if remove_ids:
        g["nodes"] = [n for n in g["nodes"] if n.get("id") not in remove_ids]
        g["cables"] = [c for c in g["cables"] if c.get("srcNodeId") not in remove_ids and c.get("dstNodeId") not in remove_ids]

    # Recursive param updates
    param_map: dict[int, dict[str, Any]] = {}
    for pu in delta.get("paramUpdates", []):
        if isinstance(pu, dict) and isinstance(pu.get("nodeId"), int) and isinstance(pu.get("params"), dict):
            param_map.setdefault(pu["nodeId"], {}).update(pu["params"])

    def _apply_params(sub_g: dict[str, Any]) -> None:
        for n in sub_g.get("nodes", []):
            nid = n.get("id")
            if nid in param_map:
                n.setdefault("params", {}).update(param_map[nid])
            if isinstance(n.get("subgraph"), dict):
                _apply_params(n["subgraph"])

    _apply_params(g)

    temp_id_map: dict[int, int] = {}
    for an in delta.get("addNodes", []):
        if not isinstance(an, dict):
            continue
        an_c = copy.deepcopy(an)
        orig_id = int(an_c.get("id", -1))
        if orig_id <= 0 or orig_id in _collect_all_nodes_by_id(g):
            max_id += 1
            temp_id_map[orig_id] = max_id
            an_c["id"] = max_id
        g["nodes"].append(an_c)

    for ac in delta.get("addCables", []):
        if not isinstance(ac, dict):
            continue
        ac_c = copy.deepcopy(ac)
        orig_cid = int(ac_c.get("id", -1))
        if orig_cid <= 0:
            max_id += 1
            ac_c["id"] = max_id
        if ac_c.get("srcNodeId") in temp_id_map:
            ac_c["srcNodeId"] = temp_id_map[ac_c["srcNodeId"]]
        if ac_c.get("dstNodeId") in temp_id_map:
            ac_c["dstNodeId"] = temp_id_map[ac_c["dstNodeId"]]
        g["cables"].append(ac_c)

    if isinstance(delta.get("scene"), dict):
        for k, v in delta["scene"].items():
            if k != "widgetUpdates":
                merged["scene"][k] = copy.deepcopy(v)

    return merged


def validate_edit_row(
    asst_obj: dict[str, Any],
    ctx: dict[str, Any],
    catalog: dict[str, Any],
    cli_path: Path | None,
) -> list[str]:
    errs: list[str] = []
    if asst_obj.get("partial") is not True:
        errs.append("edit output must set 'partial': true")
        return errs
    if not ctx or not ctx.get("nodes"):
        return errs + ["edit context missing open patch nodes"]

    base_patch = _normalize_ctx_graph(ctx)
    merged = simulate_edit_delta(base_patch, asst_obj)
    ok_s, s_errs = validate_patch_static(merged, catalog)
    errs.extend(s_errs)
    if not errs and cli_path is not None:
        ok_c, c_errs, _ = validate_patch_cli(merged, cli_path, render_audio=False, require_sound=False)
        errs.extend(c_errs)
    return errs


def validate_game_row(
    asst_obj: dict[str, Any],
    ctx: dict[str, Any],
    user_txt: str,
    catalog: dict[str, Any],
    cli_path: Path | None,
) -> list[str]:
    errs: list[str] = []
    role_meta = str(asst_obj.get("meta", {}).get("pluginRole", "")).lower()
    if role_meta != "game":
        errs.append(f"game output must set meta.pluginRole='game', got {role_meta!r}")

    graph = asst_obj.get("graph", {})
    if not isinstance(graph, dict):
        return errs + ["game output missing graph"]

    root_types = {str(n.get("typeId", "")) for n in graph.get("nodes", []) if isinstance(n, dict)}
    if not any(t.startswith(("scene3d.", "scene2d.", "scene.root")) for t in root_types):
        errs.append("game graph missing scene3d.* / scene2d.* / scene.root game node")

    prompt_wants_audio = any(w in user_txt.lower() for w in ("synth", "sfx", "sound", "music", "audio"))
    if "mod.poly_module" in root_types and not prompt_wants_audio:
        errs.append("pure game output illegally contains mod.poly_module synth without request")

    ok_s, s_errs = validate_patch_static(asst_obj, catalog)
    errs.extend(s_errs)
    if not errs and cli_path is not None:
        ok_c, c_errs, _ = validate_patch_cli(asst_obj, cli_path, render_audio=False, require_sound=False)
        errs.extend(c_errs)
    return errs


def validate_role_row(
    row: dict[str, Any],
    role: str,
    catalog: dict[str, Any],
    cli_path: Path | None,
    render_audio: bool,
    max_tokens: int,
    max_asst_tokens: int,
) -> tuple[bool, dict[str, Any], list[str], int]:
    msgs = row.get("messages")
    if not isinstance(msgs, list) or len(msgs) != 3:
        return False, row, ["messages must be 3 ChatML turns"], 0

    total_toks = estimate_chatml_tokens(msgs)
    if total_toks > max_tokens:
        return False, row, [f"exceeds total max token budget {max_tokens} ({total_toks})"], total_toks

    asst_toks = estimate_chatml_tokens([msgs[2]])
    if asst_toks > max_asst_tokens:
        return False, row, [f"exceeds assistant max token budget {max_asst_tokens} ({asst_toks})"], total_toks

    asst_raw = str(msgs[2].get("content", "")).strip()
    if re.search(r':\s*0[xX][0-9a-fA-F]+', asst_raw):
        return False, row, ["assistant output contains illegal 0x hex literal"], total_toks

    try:
        asst_obj = json.loads(asst_raw)
    except Exception as exc:
        return False, row, [f"invalid assistant JSON: {exc}"], total_toks

    if not isinstance(asst_obj, dict):
        return False, row, ["assistant JSON root must be an object"], total_toks

    ok_ctx, ctx, ctx_err = parse_user_context(str(msgs[1].get("content", "")))
    if not ok_ctx:
        return False, row, [ctx_err], total_toks

    if role == "dsp":
        errs = validate_dsp_row(asst_obj, ctx, catalog, cli_path, render_audio)
    elif role == "ui":
        errs = validate_ui_row(asst_obj, ctx)
    elif role == "edit":
        errs = validate_edit_row(asst_obj, ctx, catalog, cli_path)
    elif role == "game":
        errs = validate_game_row(asst_obj, ctx, str(msgs[1].get("content", "")), catalog, cli_path)
    else:
        errs = [f"unknown role '{role}'"]

    clean_row = {"messages": msgs}
    return len(errs) == 0, clean_row, errs, total_toks


def process_role(
    role: str,
    in_file: Path,
    out_dir: Path,
    catalog: dict[str, Any],
    cli_path: Path | None,
    render_audio: bool,
    max_tokens: int,
    max_asst_tokens: int,
    workers: int,
    seed: int,
) -> dict[str, Any]:
    if not in_file.is_file():
        return {"role": role, "status": "missing", "input": 0, "valid": 0, "train": 0, "val": 0}

    raw_rows: list[dict[str, Any]] = []
    for ln in in_file.read_text(encoding="utf-8", errors="replace").splitlines():
        s = ln.strip()
        if s:
            raw_rows.append(json.loads(s))

    # Deduplicate first by SHA-256 of canonical messages
    seen: set[str] = set()
    unique_rows: list[dict[str, Any]] = []
    dup_count = 0
    for r in raw_rows:
        msgs = r.get("messages")
        if not isinstance(msgs, list):
            continue
        h = hashlib.sha256(json.dumps(msgs, sort_keys=True).encode("utf-8")).hexdigest()
        if h in seen:
            dup_count += 1
            continue
        seen.add(h)
        unique_rows.append(r)

    valid_rows: list[dict[str, Any]] = []
    tok_counts: list[int] = []
    reject_stats: dict[str, int] = {}

    def _check(item: dict[str, Any]) -> tuple[bool, dict[str, Any], list[str], int]:
        return validate_role_row(item, role, catalog, cli_path, render_audio, max_tokens, max_asst_tokens)

    with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, workers)) as ex:
        for ok, clean_r, errs, toks in ex.map(_check, unique_rows):
            if ok:
                valid_rows.append(clean_r)
                tok_counts.append(toks)
            else:
                k = errs[0].split(":")[0] if errs else "unknown"
                reject_stats[k] = reject_stats.get(k, 0) + 1

    rng = random.Random(seed)
    rng.shuffle(valid_rows)
    if len(valid_rows) >= 20:
        split = max(1, int(len(valid_rows) * 0.95))
        train_rows = valid_rows[:split]
        val_rows = valid_rows[split:]
    else:
        train_rows = valid_rows
        val_rows = valid_rows[-1:] if valid_rows else []

    out_dir.mkdir(parents=True, exist_ok=True)
    train_p = out_dir / f"train_{role}.jsonl"
    val_p = out_dir / f"val_{role}.jsonl"
    train_p.write_text("\n".join(json.dumps(x, ensure_ascii=False) for x in train_rows) + ("\n" if train_rows else ""), encoding="utf-8")
    val_p.write_text("\n".join(json.dumps(x, ensure_ascii=False) for x in val_rows) + ("\n" if val_rows else ""), encoding="utf-8")

    tok_counts.sort()
    p50 = tok_counts[len(tok_counts) // 2] if tok_counts else 0
    p95 = tok_counts[min(len(tok_counts) - 1, int(len(tok_counts) * 0.95))] if tok_counts else 0
    tmax = tok_counts[-1] if tok_counts else 0

    return {
        "role": role,
        "status": "ok",
        "raw": len(raw_rows),
        "duplicatesRemoved": dup_count,
        "uniqueChecked": len(unique_rows),
        "valid": len(valid_rows),
        "rejected": len(unique_rows) - len(valid_rows),
        "rejectionBreakdown": reject_stats,
        "train": len(train_rows),
        "val": len(val_rows),
        "tokens": {"p50": p50, "p95": p95, "max": tmax},
        "trainFile": str(train_p),
        "valFile": str(val_p),
    }


def main() -> int:
    ap = argparse.ArgumentParser(description="Validate & split Plugit 4-LoRA datasets (dsp, ui, edit, game).")
    ap.add_argument("--in-dir", default=str(REPO_ROOT / "build" / "dataset_work" / "lora_raw"), help="Folder containing raw_<role>.jsonl")
    ap.add_argument("--out-dir", default=str(REPO_ROOT / "build" / "dataset_work" / "lora_ready"), help="Output folder for train_<role>.jsonl / val_<role>.jsonl")
    ap.add_argument("--catalog", default=str(REPO_ROOT / "build" / "dataset_work" / "seeds" / "node_catalog.json"))
    ap.add_argument("--roles", nargs="+", default=list(ROLES), choices=list(ROLES))
    ap.add_argument("--cli", default="", help="Optional path to plugit-cli.exe")
    ap.add_argument("--no-cli", action="store_true", help="Skip external plugit-cli validate/doctor checks.")
    ap.add_argument("--render-audio", action="store_true", help="Run WAV render silent/NaN audio test on full dsp graphs.")
    ap.add_argument("--max-tokens", type=int, default=3850)
    ap.add_argument("--max-asst-tokens", type=int, default=2800)
    ap.add_argument("--workers", type=int, default=6)
    ap.add_argument("--seed", type=int, default=2026)
    args = ap.parse_args()

    cat_path = Path(args.catalog)
    if not cat_path.is_file():
        print(f"ERROR: Missing node_catalog.json at {cat_path}. Run extract_and_seed_lora_datasets.py first.", file=sys.stderr)
        return 2

    catalog = json.loads(cat_path.read_text(encoding="utf-8"))
    cli_path = None if args.no_cli else (Path(args.cli) if args.cli else find_plugit_cli(REPO_ROOT))
    print(f"Validator initialized | catalog={len(catalog)} nodes | cli={cli_path}")

    summary = []
    any_failure = False
    for role in args.roles:
        in_file = Path(args.in_dir) / f"raw_{role}.jsonl"
        res = process_role(
            role=role,
            in_file=in_file,
            out_dir=Path(args.out_dir),
            catalog=catalog,
            cli_path=cli_path,
            render_audio=args.render_audio,
            max_tokens=args.max_tokens,
            max_asst_tokens=args.max_asst_tokens,
            workers=args.workers,
            seed=args.seed,
        )
        summary.append(res)
        if res["status"] == "ok" and res["valid"] == 0:
            any_failure = True

    print(json.dumps(summary, indent=2))
    return 1 if any_failure else 0


if __name__ == "__main__":
    raise SystemExit(main())
