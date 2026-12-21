#!/usr/bin/env python3
"""
PlugitMultiLoraTrainer — Train 1 Shared Base + 4 Specialist LoRAs (dsp, ui, edit, game)
on Google Colab L4 / A100 using Unsloth + Qwen/Qwen2.5-Coder-1.5B-Instruct (BF16).

Key design guarantees:
  - packing=False + train_on_responses_only (100% gradient on assistant JSON responses)
  - Live JSON & role invariant assertion BEFORE exporting GGUF
  - Exports PEFT LoRA adapter separately as `lora_<role>.gguf` via `llama.cpp/convert_lora_to_gguf.py`
  - Exports `base-q4_k_m.gguf` from the UNADAPTED base weights (never double-baking a LoRA!)
"""

from __future__ import annotations

import gc
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

# ==============================================================================
# 1. CONFIGURATION (Set LORA_ROLE to "dsp", "ui", "edit", or "game")
# ==============================================================================
LORA_ROLE = os.environ.get("PLUGIT_LORA_ROLE", "dsp").strip().lower()
assert LORA_ROLE in ("dsp", "ui", "edit", "game"), f"Invalid LORA_ROLE={LORA_ROLE!r}"

MODEL_NAME = "Qwen/Qwen2.5-Coder-1.5B-Instruct"
MAX_SEQ_LEN = 4096
LORA_RANK = 64
LORA_ALPHA = 128
EPOCHS = int(os.environ.get("PLUGIT_EPOCHS", "3"))
LEARNING_RATE = 1.5e-4
LORA_GGUF_OUTTYPE = os.environ.get("PLUGIT_LORA_OUTTYPE", "q8_0")  # f16 | bf16 | q8_0
EXPORT_BASE_GGUF = os.environ.get("PLUGIT_EXPORT_BASE", "1") == "1"  # Only needed once!
BASE_QUANT_METHOD = "q4_k_m"  # ~940 MB shared base -> total installer stays ~1.15 GB

WORK_ROOT = Path(os.environ.get("PLUGIT_WORK_ROOT", "/content"))
OUT_GGUF_DIR = WORK_ROOT / "plugit_ggufs"
ADAPTER_DIR = WORK_ROOT / "adapters" / f"lora_{LORA_ROLE}"
CKPT_DIR = WORK_ROOT / f"ckpt_{LORA_ROLE}"
LLAMA_CPP_DIR = WORK_ROOT / "llama.cpp"


def locate_dataset_files(role: str) -> tuple[Path, Path]:
    candidates = [
        (WORK_ROOT / f"train_{role}.jsonl", WORK_ROOT / f"val_{role}.jsonl"),
        (Path(f"/train_{role}.jsonl"), Path(f"/val_{role}.jsonl")),
        (WORK_ROOT / "drive" / "MyDrive" / "plugit_datasets" / f"train_{role}.jsonl",
         WORK_ROOT / "drive" / "MyDrive" / "plugit_datasets" / f"val_{role}.jsonl"),
        (WORK_ROOT / "train.jsonl", WORK_ROOT / "val.jsonl"),
        (Path("/train.jsonl"), Path("/val.jsonl")),
    ]
    for tr, va in candidates:
        if tr.is_file() and va.is_file():
            dest_tr = WORK_ROOT / f"train_{role}.jsonl"
            dest_va = WORK_ROOT / f"val_{role}.jsonl"
            if tr.resolve() != dest_tr.resolve() and str(tr).startswith("/") and not str(tr).startswith("/content/drive"):
                shutil.move(str(tr), str(dest_tr))
                shutil.move(str(va), str(dest_va))
                return dest_tr, dest_va
            return tr, va
    raise FileNotFoundError(
        f"Could not find train_{role}.jsonl & val_{role}.jsonl in {WORK_ROOT}, /, or Google Drive. "
        "Upload the outputs from validate_lora_datasets.py first."
    )


def ensure_llama_cpp_converter() -> Path:
    script = LLAMA_CPP_DIR / "convert_lora_to_gguf.py"
    if script.is_file():
        return script
    print(f"Cloning shallow llama.cpp into {LLAMA_CPP_DIR} for convert_lora_to_gguf.py...")
    subprocess.run(
        ["git", "clone", "--depth", "1", "https://github.com/ggml-org/llama.cpp.git", str(LLAMA_CPP_DIR)],
        check=True,
    )
    assert script.is_file(), f"Converter missing at {script}"
    return script


def build_role_sanity_prompt(role: str) -> list[dict[str, str]]:
    if role == "dsp":
        return [
            {
                "role": "system",
                "content": (
                    "You are Plugit DSP & Backend Architect. Build or modify ONLY DSP nodes, cables, and params for existing uiControls.\n"
                    'Output valid JSON: {"partial":true,"addNodes":[],"addCables":[],"paramUpdates":[],"widgetBindings":[{"id":1,"targetNodeId":2,"targetParamName":"mix"}]}\n'
                    'Or {"graph":{"nodes":[...],"cables":[...]},"widgetBindings":[...]}. Do NOT change UI layout, colors, or shaders.\n'
                    "Built-in Nodes:\n- core.midi_in (midiOut)\n- mod.poly_module (midiIn, outL, outR)\n"
                    "- poly.voice_info (pitchCv, velCv, gateCv)\n- osc.wavetable (pitchCv, morphCv, out)\n"
                    "- flt.moog_ladder_nl (in, cutoffCv, out)\n- mod.adsr (gateCv, envOut)\n"
                    "- util.gain (in, modCv, out)\n- poly.audio_out (inL, inR)\n"
                    "- fx.shimmer_fdn (inL, inR, outL, outR)\n- core.audio_out (inL, inR)"
                ),
            },
            {
                "role": "user",
                "content": (
                    "Wire a dreamy wavetable polysynth with ladder filter and shimmer reverb to these controls without touching the UI\nContext:\n"
                    '{"mode":"backend_dsp_only","uiLocked":true,"name":"Velvet Pad","role":"instrument","panelTitle":"VELVET PAD","nodes":[],"cables":[],'
                    '"uiControls":[{"id":101,"kind":"RotaryKnob","label":"Morph","minVal":0.0,"maxVal":1.0,"targetNodeId":0,"targetParamName":""},'
                    '{"id":102,"kind":"RotaryKnob","label":"Cutoff","minVal":40.0,"maxVal":16000.0,"targetNodeId":0,"targetParamName":""},'
                    '{"id":103,"kind":"RotaryKnob","label":"Shimmer","minVal":0.0,"maxVal":1.0,"targetNodeId":0,"targetParamName":""}]}'
                ),
            },
        ]
    if role == "ui":
        return [
            {
                "role": "system",
                "content": (
                    "You are Plugit UI & Shader Designer. Modify ONLY visuals of the provided scene slice.\n"
                    'Output strictly valid JSON matching {"partial":true,"scene":{"panelTitle":"...","backgroundColor":4279046684,'
                    '"accentColor":4280472558,"lookMode":"...","knobStyle":"...","customFragmentShader":"...",'
                    '"webUiHtml":"...","webUiCss":"...","webUiJs":"..."}}\n'
                    "Preserve existing node wiring and widget param bindings."
                ),
            },
            {
                "role": "user",
                "content": (
                    "Build a cosmic nebula walnut-side polysynth UI with warm tube glow OpenGL shader viewport and flush bottom keyboard\nContext:\n"
                    '{"mode":"ui_and_shader","name":"Nocturne 86","role":"instrument","scene":{"width":920,"height":520,"panelTitle":"NOCTURNE 86","widgets":[]},'
                    '"bindableParams":[{"nodeId":12,"typeId":"osc.wavetable","label":"Osc","params":["morph","level"]},'
                    '{"nodeId":13,"typeId":"flt.moog_ladder_nl","label":"Filter","params":["cutoffHz","resonance"]},'
                    '{"nodeId":3,"typeId":"fx.shimmer_fdn","label":"Shimmer","params":["decay","mix"]}]}'
                ),
            },
        ]
    if role == "edit":
        return [
            {
                "role": "system",
                "content": (
                    "You are Plugit Patch Modifier. Output ONLY strictly valid JSON delta on the open patch:\n"
                    '{"partial":true,"paramUpdates":[{"nodeId":1,"params":{"cutoff":1400}}],'
                    '"addNodes":[],"addCables":[],"removeNodeIds":[],"scene":{}}\n'
                    "Keep untouched nodes and cables intact.\n"
                    "Built-in Nodes:\n- fx.chorus (inL, inR, outL, outR)"
                ),
            },
            {
                "role": "user",
                "content": (
                    "Splice a stereo chorus right before master audio out without resetting other params\nContext:\n"
                    '{"mode":"modify","name":"Sub Bass","role":"instrument","nodeCount":3,"cableCount":4,"widgetCount":1,"panelTitle":"SUB",'
                    '"nodes":[{"id":1,"typeId":"core.midi_in","label":"MIDI In","bypassed":false,"params":{}},'
                    '{"id":2,"typeId":"mod.poly_module","label":"Poly","bypassed":false,"params":{"voices":8.0}},'
                    '{"id":3,"typeId":"core.audio_out","label":"Audio Out","bypassed":false,"params":{"gain":0.85}}],'
                    '"cables":[{"id":10,"signalType":2,"srcNodeId":1,"srcPort":0,"dstNodeId":2,"dstPort":0},'
                    '{"id":11,"signalType":0,"srcNodeId":2,"srcPort":0,"dstNodeId":3,"dstPort":0},'
                    '{"id":12,"signalType":0,"srcNodeId":2,"srcPort":1,"dstNodeId":3,"dstPort":1}],"widgets":[]}'
                ),
            },
        ]
    # game
    return [
        {
            "role": "system",
            "content": (
                "You are Plugit Studio AI. Output ONLY strictly valid JSON matching Plugit PatchDocument schema:\n"
                '{"schemaVersion":1,"meta":{"name":"...","pluginRole":"instrument|effect"},'
                '"graph":{"nodes":[{"id":1,"typeId":"...","label":"...","pos":{"x":100,"y":100},"params":{}}],'
                '"cables":[{"id":2,"signalType":"Audio|CV|Midi|Data","srcNodeId":1,"srcPort":0,"dstNodeId":2,"dstPort":0}]},'
                '"scene":{"width":920,"height":520,"backgroundColor":4279046684,"accentColor":4280472558,'
                '"panelTitle":"...","customFragmentShader":"","widgets":[]}}\n'
                "Rules: root needs core.audio_out; poly synths use core.midi_in -> mod.poly_module (with poly.voice_info + poly.audio_out).\n"
                "Built-in Nodes:\n- scene3d.view (objectsIn, cameraIn, skyIn, objectOut)\n- scene3d.physics (resetTrig, worldOut)\n"
                "- scene3d.world (moveX, jumpTrig, objectOut)\n- scene3d.character (moveX, jumpTrig, objectOut)\n- core.audio_out (inL, inR)"
            ),
        },
        {
            "role": "user",
            "content": 'create standalone 3D physics orbital arena game with collectibles and score HUD with zero synth\nContext:\n{"mode":"create","role":"game"}',
        },
    ]


def verify_sanity_output(role: str, raw_text: str) -> None:
    parsed = json.loads(raw_text)
    assert isinstance(parsed, dict), "Generated JSON root must be dict"
    if role == "dsp":
        assert "graph" in parsed or parsed.get("partial") is True
        assert not ({"backgroundColor", "customFragmentShader", "webUiHtml"} & set(parsed.keys()))
        print(f"[SANITY OK: dsp] keys={list(parsed.keys())}, bindings={len(parsed.get('widgetBindings', []))}")
    elif role == "ui":
        sc = parsed.get("scene", {})
        assert parsed.get("partial") is True and isinstance(sc, dict)
        print(f"[SANITY OK: ui] sceneKeys={list(sc.keys())}, widgets={len(sc.get('widgets', []))}")
    elif role == "edit":
        assert parsed.get("partial") is True
        print(f"[SANITY OK: edit] addNodes={len(parsed.get('addNodes', []))}, addCables={len(parsed.get('addCables', []))}")
    elif role == "game":
        assert parsed.get("meta", {}).get("pluginRole") == "game"
        print(f"[SANITY OK: game] nodes={len(parsed.get('graph', {}).get('nodes', []))}")


def run_training() -> None:
    import torch
    from datasets import load_dataset
    from trl import SFTConfig, SFTTrainer
    from unsloth import FastLanguageModel, is_bfloat16_supported
    from unsloth.chat_templates import train_on_responses_only

    train_path, val_path = locate_dataset_files(LORA_ROLE)
    print(f"Role={LORA_ROLE} | Train={train_path} | Val={val_path}")

    use_4bit = not (torch.cuda.is_available() and torch.cuda.get_device_properties(0).total_memory >= 20 * 1024**3)
    print(f"Loading {MODEL_NAME} | LOAD_IN_4BIT={use_4bit} | r={LORA_RANK}, alpha={LORA_ALPHA}")

    model, tokenizer = FastLanguageModel.from_pretrained(
        model_name=MODEL_NAME,
        max_seq_length=MAX_SEQ_LEN,
        dtype=None,
        load_in_4bit=use_4bit,
    )

    model = FastLanguageModel.get_peft_model(
        model,
        r=LORA_RANK,
        lora_alpha=LORA_ALPHA,
        lora_dropout=0.0,
        target_modules=["q_proj", "k_proj", "v_proj", "o_proj", "gate_proj", "up_proj", "down_proj"],
        use_gradient_checkpointing="unsloth",
        random_state=42,
    )

    ds = load_dataset("json", data_files={"train": str(train_path), "validation": str(val_path)})

    def format_chat(ex):
        return {"text": tokenizer.apply_chat_template(ex["messages"], tokenize=False, add_generation_prompt=False)}

    ds = ds.map(format_chat, num_proc=4)
    before_tr, before_va = len(ds["train"]), len(ds["validation"])
    ds["train"] = ds["train"].filter(lambda ex: len(tokenizer(ex["text"], truncation=False)["input_ids"]) <= MAX_SEQ_LEN, num_proc=4)
    ds["validation"] = ds["validation"].filter(lambda ex: len(tokenizer(ex["text"], truncation=False)["input_ids"]) <= MAX_SEQ_LEN, num_proc=4)
    print(f"Filtered to <= {MAX_SEQ_LEN} tok: train={len(ds['train'])}/{before_tr}, val={len(ds['validation'])}/{before_va}")

    use_bf16 = is_bfloat16_supported()
    trainer = SFTTrainer(
        model=model,
        tokenizer=tokenizer,
        train_dataset=ds["train"],
        eval_dataset=ds["validation"],
        args=SFTConfig(
            output_dir=str(CKPT_DIR),
            dataset_text_field="text",
            max_seq_length=MAX_SEQ_LEN,
            packing=False,  # CRITICAL: keep unrelated examples separated
            per_device_train_batch_size=2,
            gradient_accumulation_steps=8,
            num_train_epochs=EPOCHS,
            learning_rate=LEARNING_RATE,
            lr_scheduler_type="cosine",
            warmup_ratio=0.05,
            weight_decay=0.01,
            logging_steps=25,
            eval_strategy="steps",
            eval_steps=150,
            save_strategy="steps",
            save_steps=150,
            save_total_limit=2,
            load_best_model_at_end=True,
            metric_for_best_model="eval_loss",
            bf16=use_bf16,
            fp16=not use_bf16,
            seed=42,
        ),
    )

    trainer = train_on_responses_only(
        trainer,
        instruction_part="<|im_start|>user\n",
        response_part="<|im_start|>assistant\n",
    )

    sample_lbls = [t for t in trainer.train_dataset[0]["labels"] if t != -100]
    print(f"Assistant-only sample 0 masked token count: {len(sample_lbls)}")

    trainer.train()

    # Live sanity test before GGUF conversion
    FastLanguageModel.for_inference(model)
    test_msgs = build_role_sanity_prompt(LORA_ROLE)
    prompt_text = tokenizer.apply_chat_template(test_msgs, tokenize=False, add_generation_prompt=True)
    enc = tokenizer(prompt_text, return_tensors="pt").to("cuda")
    with torch.no_grad():
        out_ids = model.generate(**enc, max_new_tokens=2048, do_sample=True, temperature=0.2, top_p=0.85, top_k=20, use_cache=True)
    gen_text = tokenizer.decode(out_ids[0][enc["input_ids"].shape[1]:], skip_special_tokens=True)
    verify_sanity_output(LORA_ROLE, gen_text)

    # 1. Save pure PEFT LoRA weights + convert to lora_<role>.gguf
    ADAPTER_DIR.mkdir(parents=True, exist_ok=True)
    OUT_GGUF_DIR.mkdir(parents=True, exist_ok=True)
    model.save_pretrained(str(ADAPTER_DIR))
    tokenizer.save_pretrained(str(ADAPTER_DIR))
    assert (ADAPTER_DIR / "adapter_config.json").is_file(), "Expected PEFT adapter_config.json!"

    converter = ensure_llama_cpp_converter()
    lora_gguf_out = OUT_GGUF_DIR / f"lora_{LORA_ROLE}.gguf"
    subprocess.run(
        [
            sys.executable,
            str(converter),
            "--outfile", str(lora_gguf_out),
            "--outtype", LORA_GGUF_OUTTYPE,
            "--base-model-id", MODEL_NAME,
            str(ADAPTER_DIR),
        ],
        check=True,
    )
    print(f"Exported LoRA GGUF -> {lora_gguf_out} ({lora_gguf_out.stat().st_size / (1024 * 1024):.1f} MB)")

    # 2. Export UNADAPTED shared base Q4_K_M GGUF once (so NO LoRA is double-baked into model.gguf!)
    if EXPORT_BASE_GGUF:
        del trainer, model
        gc.collect()
        torch.cuda.empty_cache()
        print(f"Reloading clean unadapted {MODEL_NAME} to export shared base {BASE_QUANT_METHOD} GGUF...")
        base_model, base_tok = FastLanguageModel.from_pretrained(
            model_name=MODEL_NAME,
            max_seq_length=MAX_SEQ_LEN,
            dtype=None,
            load_in_4bit=False,
        )
        base_export_dir = WORK_ROOT / "plugit_base_gguf_tmp"
        base_model.save_pretrained_gguf(str(base_export_dir), base_tok, quantization_method=BASE_QUANT_METHOD)
        # Locate generated quantized GGUF (Unsloth names it *Q4_K_M.gguf or *q4_k_m.gguf)
        ggufs = [
            p for p in (
                list(base_export_dir.rglob("*.gguf"))
                + list(WORK_ROOT.glob("*q4_k_m*.gguf"))
                + list(WORK_ROOT.glob("*Q4_K_M*.gguf"))
                + list(Path.cwd().glob("**/*Q4_K_M*.gguf"))
            )
            if "lora_" not in p.name.lower() and "f16" not in p.name.lower()
        ]
        if ggufs:
            src_gguf = max(ggufs, key=lambda p: p.stat().st_size)
            target_base = OUT_GGUF_DIR / "model.gguf"
            shutil.copy2(str(src_gguf), str(target_base))
            print(f"Exported shared base GGUF -> {target_base} ({target_base.stat().st_size / (1024 * 1024):.1f} MB)")
        else:
            print(f"WARNING: Could not auto-locate exported base GGUF inside {base_export_dir} or {WORK_ROOT}")


if __name__ == "__main__":
    run_training()
