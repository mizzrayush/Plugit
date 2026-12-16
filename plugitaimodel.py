# -*- coding: utf-8 -*-
"""PlugitAIModel.ipynb — Plugit Studio v2 Local GGUF Fine-Tuning (Colab L4 / A100)"""

# %% Cell 1: Verify uploaded train.jsonl & val.jsonl (works whether uploaded to / or /content/)
import os
import shutil

for fn in ("train.jsonl", "val.jsonl"):
    if os.path.exists(f"/{fn}") and not os.path.exists(f"/content/{fn}"):
        shutil.move(f"/{fn}", f"/content/{fn}")
    assert os.path.exists(f"/content/{fn}"), (
        f"Missing /content/{fn} — upload train.jsonl and val.jsonl via the Files panel first."
    )
    print(f"Found /content/{fn}: {os.path.getsize(f'/content/{fn}') / (1024 * 1024):.2f} MB")

# %% Cell 2: Install Unsloth
# !pip install -q unsloth

# %% Cell 3: Load Qwen2.5-Coder-3B-Instruct + High-Rank LoRA (BF16 on L4/A100 for clean GGUF merge)
import torch
from unsloth import FastLanguageModel

# 1.5B Q4_K_M is ~940 MB GGUF (keeps Windows Setup.exe ~1.05 GB single-file < 2 GB PE cap and fast CPU tok/s).
# Uses full BF16 LoRA on L4 (22.5 GB) / A100 for clean GGUF merge; falls back to 4-bit only on <20 GB GPUs (e.g. T4).
MODEL_NAME = "Qwen/Qwen2.5-Coder-1.5B-Instruct"
MAX_SEQ_LEN = 4096
LOAD_IN_4BIT = not (torch.cuda.is_available() and torch.cuda.get_device_properties(0).total_memory >= 20 * 1024**3)
print(f"Loading {MODEL_NAME} | LOAD_IN_4BIT={LOAD_IN_4BIT}")

model, tokenizer = FastLanguageModel.from_pretrained(
    model_name=MODEL_NAME,
    max_seq_length=MAX_SEQ_LEN,
    dtype=None,
    load_in_4bit=LOAD_IN_4BIT,
)

model = FastLanguageModel.get_peft_model(
    model,
    r=64,
    lora_alpha=128,
    lora_dropout=0.0,
    target_modules=["q_proj", "k_proj", "v_proj", "o_proj", "gate_proj", "up_proj", "down_proj"],
    use_gradient_checkpointing="unsloth",
    random_state=42,
)

# %% Cell 4: Train on Assistant JSON Responses ONLY (packing=False prevents cross-patch layout bleeding)
from datasets import load_dataset
from trl import SFTConfig, SFTTrainer
from unsloth import is_bfloat16_supported
from unsloth.chat_templates import train_on_responses_only

ds = load_dataset("json", data_files={"train": "/content/train.jsonl", "validation": "/content/val.jsonl"})

def format_chat(example):
    return {"text": tokenizer.apply_chat_template(example["messages"], tokenize=False, add_generation_prompt=False)}

ds = ds.map(format_chat, num_proc=4)

# Filter out any rare sample exceeding MAX_SEQ_LEN so assistant JSON never gets truncated mid-object
def fits_context(example):
    return len(tokenizer(example["text"], truncation=False)["input_ids"]) <= MAX_SEQ_LEN

before_train, before_val = len(ds["train"]), len(ds["validation"])
ds["train"] = ds["train"].filter(fits_context, num_proc=4)
ds["validation"] = ds["validation"].filter(fits_context, num_proc=4)
print(f"Train rows kept: {len(ds['train'])}/{before_train} | Val rows kept: {len(ds['validation'])}/{before_val}")

use_bf16 = is_bfloat16_supported()
trainer = SFTTrainer(
    model=model,
    tokenizer=tokenizer,
    train_dataset=ds["train"],
    eval_dataset=ds["validation"],
    args=SFTConfig(
        output_dir="plugit_ckpt",
        dataset_text_field="text",
        max_seq_length=MAX_SEQ_LEN,
        packing=False,  # CRITICAL: never concatenate unrelated .plugit patches into one row!
        per_device_train_batch_size=2,
        gradient_accumulation_steps=8,  # effective batch = 16
        num_train_epochs=3,
        learning_rate=1.5e-4,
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

# Mask system + user prompt loss so 100% of gradient trains assistant JSON structure, bounds, and DSP wiring
trainer = train_on_responses_only(
    trainer,
    instruction_part="<|im_start|>user\n",
    response_part="<|im_start|>assistant\n",
)

# Sanity check: verify labels keep only assistant response tokens
sample_labels = [tok for tok in trainer.train_dataset[0]["labels"] if tok != -100]
print("Masked-in assistant token count (sample 0):", len(sample_labels))
print("Decoded start:", tokenizer.decode(sample_labels[:25]))

trainer.train()

# %% Cell 5: Quick Live Sanity Test BEFORE spending 15 min converting to GGUF
import json

FastLanguageModel.for_inference(model)
test_msgs = [
    {
        "role": "system",
        "content": (
            'You are Plugit Studio AI. Output ONLY strictly valid JSON matching Plugit PatchDocument schema:\n'
            '{"schemaVersion":1,"meta":{"name":"...","pluginRole":"instrument|effect"},'
            '"graph":{"nodes":[{"id":1,"typeId":"...","label":"...","pos":{"x":100,"y":100},"params":{}}],'
            '"cables":[{"id":2,"signalType":"Audio|CV|Midi|Data","srcNodeId":1,"srcPort":0,"dstNodeId":2,"dstPort":0}]},'
            '"scene":{"width":920,"height":520,"backgroundColor":4279046684,"accentColor":4280472558,'
            '"panelTitle":"...","customFragmentShader":"","widgets":[]}}\n'
            'Rules: root needs core.audio_out; poly synths use core.midi_in -> mod.poly_module (with poly.voice_info + poly.audio_out).\n'
            'Built-in Nodes:\n'
            '- core.midi_in (midiOut)\n'
            '- mod.poly_module (midiIn, audioInL, audioInR, cvIn1)\n'
            '- poly.voice_info (pitchCv, velCv, gateCv, voiceIdxCv)\n'
            '- osc.wavetable (pitchCv, morphCv, out)\n'
            '- flt.moog_ladder_nl (in, cutoffCv, out)\n'
            '- mod.adsr (gateCv, envOut, eocData)\n'
            '- util.gain (in, modCv, out)\n'
            '- poly.audio_out (inL, inR)\n'
            '- fx.shimmer_fdn (inL, inR, outL, outR)'
        ),
    },
    {
        "role": "user",
        "content": (
            "Build a dreamy 80s-90s old-fashioned wooden cheek polysynth 'NOCTURNE 86' with warm wavetable pad, "
            "tape saturation, shimmer reverb, warm analog tube filaments shader display and aligned keyboard\n"
            'Context:\n{"mode":"create","role":"instrument"}'
        ),
    },
]
prompt_text = tokenizer.apply_chat_template(test_msgs, tokenize=False, add_generation_prompt=True)
enc = tokenizer(prompt_text, return_tensors="pt").to("cuda")
with torch.no_grad():
    out_ids = model.generate(
        **enc,
        max_new_tokens=3072,
        do_sample=True,
        temperature=0.2,
        top_p=0.8,
        top_k=20,
        use_cache=True,
    )
gen_text = tokenizer.decode(out_ids[0][enc["input_ids"].shape[1]:], skip_special_tokens=True)
try:
    parsed = json.loads(gen_text)
    widgets = parsed.get("scene", {}).get("widgets", [])
    max_y = max((w["bounds"]["y"] + w["bounds"]["h"] for w in widgets if isinstance(w.get("bounds"), dict)), default=0)
    print(f"JSON valid! nodes={len(parsed['graph']['nodes'])}, widgets={len(widgets)}, hasWoodCheeks={parsed['scene'].get('hasWoodCheeks')}, maxY={max_y}")
except Exception as ex:
    print("Sanity JSON check error:", ex)
    print(gen_text[:1000])

# %% Cell 6: Merge LoRA & Export Quantized GGUF (download Q4_K_M -> replace assets/models/model.gguf)
model.save_pretrained_gguf("plugit_gguf", tokenizer, quantization_method="q4_k_m")
# Optional higher-precision (~1.12 GB for 1.5B) quantization if you want slightly tighter widget coordinates:
# model.save_pretrained_gguf("plugit_gguf", tokenizer, quantization_method="q5_k_m")
