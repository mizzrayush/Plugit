Plugit Studio — Offline Local AI Model Directory
=================================================

Place your quantized GGUF model file here named:

    model.gguf

Recommended model:
  Qwen2.5-Coder-1.5B-Instruct (fine-tuned on Plugit patches, Datit DSP,
  GLSL shaders, and WebView2 panels), quantized to Q4_K_M (~1.0 GB).

Placeholder behavior:
  Until you replace `model.gguf` with a trained GGUF model, a tiny valid
  GGUF v3 placeholder sits in this directory so Plugit Studio builds,
  installs, and validates cleanly while seamlessly falling back to the
  built-in Deterministic Engine if Local AI is selected.

Hardware acceleration:
  When Plugit Studio is configured with Vulkan SDK (`GGML_VULKAN=ON`) or
  CUDA Toolkit (`GGML_CUDA=ON`), PCs with NVIDIA / AMD / Intel GPUs
  automatically offload layers to GPU (`Auto` mode in Settings -> AI Assist),
  while CPU-only PCs run multi-threaded AVX2 CPU inference cleanly.

Installer packaging:
  Running `tools\build_installer.ps1` automatically packages everything in
  `assets\models\` (with `nocompression` for fast setup compilation) into
  `dist\PlugitStudio-<version>-x64-Setup.exe`.
