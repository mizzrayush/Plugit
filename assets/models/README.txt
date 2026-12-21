Plugit Studio — Offline Local AI Model & Specialist LoRA Directory
======================================================================

This directory holds the shared quantized base GGUF model, specialist
LoRA adapters, and GBNF JSON grammar used by Plugit Studio AI Assist:

  model.gguf         Shared Base (Qwen2.5-Coder-1.5B-Instruct Q4_K_M, ~940 MB)
  lora_dsp.gguf      DSP & Backend Architect LoRA (graph + widgetBindings)
  lora_ui.gguf       UI, OpenGL 3.3 Core GLSL Shader & WebView2 Skin LoRA
  lora_edit.gguf     Patch Modifier Surgical Delta LoRA (partial: true)
  lora_game.gguf     Standalone 3D Jolt Physics & 2D Arcade Game LoRA
  plugit_json.gbnf   RFC 8259 JSON grammar constraint for llama.cpp

Dummy Placeholder Behavior:
  Until you replace any `lora_*.gguf` with its trained LoRA GGUF from
  `model_training/PlugitMultiLoraTrainer.ipynb`, a tiny valid GGUF v3
  placeholder sits here cleanly. Plugit automatically detects dummy
  placeholders (tensorCount == 0 / < 64 KB), skips applying them to
  llama_context, and falls back seamlessly to unadapted `model.gguf`
  inference (with GBNF JSON grammar active). Once real `lora_dsp.gguf`
  and `lora_ui.gguf` are dropped in, New synth/FX prompts automatically
  run the 2-Stage Orchestrated DSP -> UI pipeline!

Hardware Acceleration:
  With Vulkan SDK (`GGML_VULKAN=ON`) or CUDA (`GGML_CUDA=ON`), GPUs offload
  layers automatically; CPU-only machines use multi-threaded AVX2 cleanly.

Installer Packaging:
  Running `tools\build_installer.ps1` packages `model.gguf`, `lora_*.gguf`,
  and `plugit_json.gbnf` into `dist\PlugitStudio-<version>-x64-Setup.exe`
  while excluding alternate base backups such as `model_3B.gguf`.
