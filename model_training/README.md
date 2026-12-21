# Plugit Studio — 4-LoRA Training Pipeline (`model_training/`)

Architecture: **1 Shared Base Model (`Qwen/Qwen2.5-Coder-1.5B-Instruct` `Q4_K_M`, ~940 MB) + 4 Specialist LoRAs (~35–60 MB each)**.
Total bundled disk footprint stays around **~1.1–1.2 GB** (safely under the 2 GB Windows Installer PE ceiling) while eliminating 1.5B context-attention drift across DSP graphs, shaders/WebView UI, surgical edits, and 3D games.

---

## Directory Contents

| File | Purpose |
|---|---|
| [`NEON_DATASET_PROMPT.md`](./NEON_DATASET_PROMPT.md) | Paste-ready master specification & rules for **Gemini 4 Neon** to generate bulk commercial datasets (`dsp`, `ui`, `edit`, `game`). |
| [`extract_and_seed_lora_datasets.py`](./extract_and_seed_lora_datasets.py) | Extracts repo ground-truth seeds (`showcases`, `node_catalog`, `shaders`, `datit_examples`), optionally merges Neon JSONLs from `neon_drops/`, normalizes prompts/colors/hints, and writes `raw_<role>.jsonl`. |
| [`validate_lora_datasets.py`](./validate_lora_datasets.py) | Strictly validates every role (`dsp`, `ui`, `edit`, `game`) using `tools/dataset/plugit_validate.py` + `plugit-cli.exe` (`validate` & `doctor`), verifies delta-merge compilation on `edit`, prevents UI overlap/GLSL/drone bugs, deduplicates, and writes 95/5 `train_<role>.jsonl` & `val_<role>.jsonl`. |
| [`grammars/plugit_json.gbnf`](./grammars/plugit_json.gbnf) | Strict `llama.cpp` GBNF JSON grammar for `llama_sampler_init_grammar` (eliminates unquoted tokens like `u_textColor` at decode time). |
| [`train_multi_lora.py`](./train_multi_lora.py) | Standalone Unsloth trainer script for Colab L4/A100 (`BF16`, `r=64`, `packing=False`, `train_on_responses_only`, live JSON check, `base-q4_k_m.gguf` + `lora_<role>.gguf` export via `convert_lora_to_gguf.py`). |
| [`PlugitMultiLoraTrainer.ipynb`](./PlugitMultiLoraTrainer.ipynb) | Ready-to-run Colab L4/A100 notebook wrapping `train_multi_lora.py` cell by cell. |

---

## End-to-End Operator Workflow

### Step 1 — Generate & Drop Datasets from Gemini 4 Neon
1. Open [`NEON_DATASET_PROMPT.md`](./NEON_DATASET_PROMPT.md) and give it to **Gemini 4 Neon (`xhigh` thinking)**.
2. Request batches of 200–500 rows per role (`dsp`, `ui`, `edit`, `game`) and save them into `model_training/neon_drops/`:
   - `model_training/neon_drops/dsp_*.jsonl`
   - `model_training/neon_drops/ui_*.jsonl`
   - `model_training/neon_drops/edit_*.jsonl`
   - `model_training/neon_drops/game_*.jsonl`

### Step 2 — Merge Seeds + Neon Drops & Run Strict Validation
From `d:\MyApps\Plugit`:

```powershell
# 1. Seed baseline rows + merge everything in model_training/neon_drops/
python model_training/extract_and_seed_lora_datasets.py --neon-dir model_training/neon_drops --out build/dataset_work/lora_raw

# 2. Validate statically + via build/win-release/src/cli/plugit-cli.exe and create 95/5 splits
python model_training/validate_lora_datasets.py --in-dir build/dataset_work/lora_raw --out-dir build/dataset_work/lora_ready
```

This creates 8 clean training files in `build/dataset_work/lora_ready/`:
- `train_dsp.jsonl`, `val_dsp.jsonl`
- `train_ui.jsonl`, `val_ui.jsonl`
- `train_edit.jsonl`, `val_edit.jsonl`
- `train_game.jsonl`, `val_game.jsonl`

*(Optional: add `--render-audio` when validating `dsp` if you want slow full WAV audio silence/NaN checking via `plugit-cli render`, or `--no-cli` only when running off-build-machine checks.)*

### Step 3 — Train in Google Colab Pro (L4 / A100)
1. Open [`PlugitMultiLoraTrainer.ipynb`](./PlugitMultiLoraTrainer.ipynb) in Google Colab (`L4` 22.5 GB recommended).
2. Upload your validated `train_<role>.jsonl` and `val_<role>.jsonl` (either into `/` or `/content/`, or store them in Google Drive `/MyDrive/plugit_datasets/`).
3. In Cell 1, set:
   ```python
   LORA_ROLE = "dsp"        # "dsp", "ui", "edit", or "game"
   EXPORT_BASE_GGUF = True  # Set True ONLY on your first run to export base-q4_k_m.gguf
   ```
4. Run all cells. Cell 5 tests live JSON inference *before* GGUF conversion; Cell 6 saves `lora_<role>.gguf` (via `llama.cpp/convert_lora_to_gguf.py --outtype q8_0`) plus `base-q4_k_m.gguf` (when enabled).
5. Repeat for `"ui"`, `"edit"`, and `"game"` (takes ~35–55 min each on L4 at 4k–5k rows, ~15 min for `game`).

### Step 4 — Deploy Files
Place the exported GGUF artifacts into `assets/models/`:
- `assets/models/model.gguf` (the shared `base-q4_k_m.gguf`)
- `assets/models/lora_dsp.gguf`
- `assets/models/lora_ui.gguf`
- `assets/models/lora_edit.gguf`
- `assets/models/lora_game.gguf`
- `assets/models/plugit_json.gbnf` (copied from `model_training/grammars/plugit_json.gbnf`)
