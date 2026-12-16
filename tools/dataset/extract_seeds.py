#!/usr/bin/env python3
"""
Extract Plugit Studio ground-truth dataset seeds from the compiled MCPB docs archive,
plugit-cli binary, showcase .plugit files, Datit v2 fixtures, and GLSL 330 presets.

Outputs clean machine-readable JSON files into build/dataset_work/seeds/ (by default).
"""

from __future__ import annotations

import argparse
import json
import re
import subprocess
import sys
import zipfile
from pathlib import Path
from typing import Any

PORT_RE = re.compile(r"^(IN|OUT)\s+(.+?)\s+\[(Audio|CV|Midi|Data|SceneObject|SceneMaterial|SceneSurface)\]$")
PARAM_RE = re.compile(r"^([^\s(]+)\s+\(([^)]*)\):\s+([-+]?\d*\.?\d+(?:[eE][-+]?\d+)?)\.\.([-+]?\d*\.?\d+(?:[eE][-+]?\d+)?)\s*=\s*([-+]?\d*\.?\d+(?:[eE][-+]?\d+)?)$")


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


def parse_node_entry(raw: dict[str, Any]) -> dict[str, Any]:
    in_ports: list[dict[str, Any]] = []
    out_ports: list[dict[str, Any]] = []
    for p_str in raw.get("ports", []):
        m = PORT_RE.match(p_str.strip())
        if not m:
            continue
        direction, name, sig = m.groups()
        entry = {"name": name, "signalType": sig}
        if direction == "IN":
            entry["index"] = len(in_ports)
            in_ports.append(entry)
        else:
            entry["index"] = len(out_ports)
            out_ports.append(entry)

    params: dict[str, dict[str, Any]] = {}
    for pr_str in raw.get("parameters", []):
        m = PARAM_RE.match(pr_str.strip())
        if not m:
            continue
        pname, label, mn, mx, df = m.groups()
        params[pname] = {
            "label": label,
            "min": float(mn),
            "max": float(mx),
            "default": float(df),
        }

    return {
        "typeId": raw.get("typeId", ""),
        "displayName": raw.get("displayName", ""),
        "category": raw.get("category", ""),
        "inPorts": in_ports,
        "outPorts": out_ports,
        "params": params,
    }


def extract_shader_catalog(repo_root: Path) -> list[dict[str, str]]:
    shaders: list[dict[str, str]] = []
    pattern = re.compile(
        r'\{\s*"([^"]+)"\s*,\s*"([^"]+)"\s*,\s*"([^"]+)"\s*,\s*"([^"]+)"\s*,\s*R"GLSL\((.*?)\)GLSL"\s*\}',
        re.DOTALL,
    )
    for cpp_name in ("ShaderPresets.cpp", "ShaderPresetsPart2.cpp", "ShaderPresetsPart3.cpp"):
        p = repo_root / "src" / "runtime" / cpp_name
        if not p.is_file():
            continue
        txt = p.read_text(encoding="utf-8", errors="replace")
        for m in pattern.finditer(txt):
            sid, name, category, desc, src = m.groups()
            shaders.append({
                "id": sid,
                "name": name,
                "category": category,
                "description": desc,
                "fragmentSource": src.strip(),
            })
    return shaders


def main() -> int:
    repo_root = default_repo_root()
    ap = argparse.ArgumentParser(description="Extract Plugit seeds for AI dataset preparation.")
    ap.add_argument("--out", default=str(repo_root / "build" / "dataset_work" / "seeds"),
                    help="Output directory for extracted seed JSON files.")
    ap.add_argument("--mcpb", default=str(repo_root / "tools" / "plugit_mcp" / "plugit-docs.mcpb"),
                    help="Path to plugit-docs.mcpb archive.")
    ap.add_argument("--cli", default="", help="Optional path to plugit-cli binary.")
    args = ap.parse_args()

    out_dir = Path(args.out)
    out_dir.mkdir(parents=True, exist_ok=True)
    mcpb_path = Path(args.mcpb)
    cli_path = Path(args.cli) if args.cli else find_plugit_cli(repo_root)

    # Refresh plugit-docs.mcpb if missing and CLI is present
    if not mcpb_path.is_file() and cli_path is not None:
        mcpb_path.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run([str(cli_path), "build-mcpb", "--out", str(mcpb_path)], check=True)

    if not mcpb_path.is_file():
        print(f"ERROR: Missing MCPB archive at {mcpb_path} and plugit-cli not found.", file=sys.stderr)
        return 2

    # 1. Extract 613 built-in nodes + Datit/Schema docs from MCPB
    with zipfile.ZipFile(mcpb_path, "r") as zf:
        raw_nodes = json.loads(zf.read("docs/nodes_599.json").decode("utf-8"))
        schema_doc = json.loads(zf.read("docs/schema_v2.json").decode("utf-8"))
        datit_doc = json.loads(zf.read("docs/datit_73.json").decode("utf-8"))
        cookbooks_doc = json.loads(zf.read("docs/cookbooks.json").decode("utf-8"))

    node_catalog: dict[str, Any] = {}
    for rn in raw_nodes:
        parsed = parse_node_entry(rn)
        if parsed["typeId"]:
            node_catalog[parsed["typeId"]] = parsed

    (out_dir / "node_catalog.json").write_text(json.dumps(node_catalog, indent=2), encoding="utf-8")
    (out_dir / "schema_v2.json").write_text(json.dumps(schema_doc, indent=2), encoding="utf-8")
    (out_dir / "datit_examples.json").write_text(json.dumps(datit_doc, indent=2), encoding="utf-8")
    (out_dir / "cookbooks.json").write_text(json.dumps(cookbooks_doc, indent=2), encoding="utf-8")

    # 2. Extract Showcase .plugit files (cleanly stripped of assistHistory/uiState)
    showcases: list[dict[str, Any]] = []
    showcase_dir = repo_root / "assets" / "showcase"
    for fp in sorted(showcase_dir.glob("*.plugit")):
        try:
            data = json.loads(fp.read_text(encoding="utf-8"))
            data.pop("assistHistory", None)
            data.pop("uiState", None)
            showcases.append({"file": fp.name, "patch": data})
        except Exception as exc:
            print(f"WARN: skipped {fp.name}: {exc}", file=sys.stderr)
    (out_dir / "showcases.json").write_text(json.dumps(showcases, indent=2), encoding="utf-8")

    # 3. Extract Datit fixtures & GLSL shader presets
    datit_fixtures: list[dict[str, str]] = []
    for dfp in sorted((repo_root / "tests" / "fixtures").glob("*.datit")):
        datit_fixtures.append({"file": dfp.name, "source": dfp.read_text(encoding="utf-8", errors="replace")})
    (out_dir / "datit_fixtures.json").write_text(json.dumps(datit_fixtures, indent=2), encoding="utf-8")

    shaders = extract_shader_catalog(repo_root)
    (out_dir / "shaders.json").write_text(json.dumps(shaders, indent=2), encoding="utf-8")

    # 4. Extract built-in preset list from plugit-cli if available
    presets: list[dict[str, str]] = []
    if cli_path is not None:
        res = subprocess.run([str(cli_path), "list-presets"], capture_output=True, text=True, check=False)
        if res.returncode == 0:
            for line in res.stdout.splitlines():
                line = line.strip()
                if not line or "|" not in line:
                    continue
                pid, rest = line.split("|", 1)
                name_cat, _, desc = rest.partition(" - ")
                presets.append({"id": pid.strip(), "summary": name_cat.strip(), "description": desc.strip()})
            (out_dir / "presets.json").write_text(json.dumps(presets, indent=2), encoding="utf-8")

    print(
        f"Extracted seeds -> {out_dir}\n"
        f"  Nodes indexed : {len(node_catalog)}\n"
        f"  Showcases     : {len(showcases)}\n"
        f"  Datit scripts : {len(datit_doc)} (+ {len(datit_fixtures)} test fixtures)\n"
        f"  GLSL shaders  : {len(shaders)}\n"
        f"  Preset bank   : {len(presets)}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
