# ADR-018: Generic ONNX Runtime Node (`ml.onnx_runtime`)

- **Status:** Accepted
- **Date:** 2026-12-20
- **Scope:** `src/core/include/plugit/core/dsp/OnnxTensorLayout.h`, `src/nodes/onnx/OnnxRuntimeLoader.{h,cpp}`, `src/nodes/OnnxRuntimeNode.cpp`, `src/editor/InlineOnnxNodeView.{h,cpp}`, `src/export/`

## Context
Users building audio/MIDI plugins (e.g., stem separators like Demucs, polyphonic Audio-to-MIDI like Basic Pitch, or custom ML audio effects) asked for ML inference without hardcoding separate built-in nodes for every upstream model or runtime (LibTorch, Demucs, Basic Pitch, Magenta). Hardcoding individual libraries would lock Plugit into continuous DLL updates, bloat, and version churn.

## Decision
1. **Single Generic Node (`ml.onnx_runtime`):** Add one built-in node (`613 -> 614`) that loads arbitrary user `.onnx` models and runs inference off the audio thread using lock-free SPSC float rings (fixed latency = `frameSize`). Models whose output element count matches `channels * frameSize` drive audio (`Out L`/`Out R`); other outputs drive `CV 1..CV 4` while passing delayed dry audio through.
2. **Prebuilt CPU Runtime (Windows-Only, `ADR-013`):** Fetch Microsoft's prebuilt **ONNX Runtime v1.20.1 `win-x64` CPU** release via CMake `FetchContent`. Non-Windows builds compile with `PLUGIT_HAS_ONNX=0` and run in passthrough mode (export emits `ONNX_RUNTIME_WINDOWS_ONLY` warning).
3. **Mandatory Delay-Load & Module-Directory Loading:** Link `onnxruntime.dll` with `/DELAYLOAD:onnxruntime.dll` + `delayimp` and define `ORT_API_MANUAL_INIT` before including `<onnxruntime_cxx_api.h>`. On first use, `ensureOnnxRuntimeLoaded()` loads `onnxruntime.dll` strictly from the host module's own directory via `GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | ..._UNCHANGED_REFCOUNT)` + `LoadLibraryExW(..., LOAD_WITH_ALTERED_SEARCH_PATH)` — never a bare `LoadLibraryW` — preventing collisions with older `System32\onnxruntime.dll` copies and keeping binaries that never touch the node completely free of eager DLL load errors.
4. **Leaked `Ort::Env` Singleton:** Allocate `Ort::Env` once on the heap and intentionally never destroy it to avoid Windows process-exit hangs / CRT teardown ordering issues.
5. **Sidecar DLL Shipping & 32 MB Embed Limit:** Copy `onnxruntime.dll` beside `PlugitStudio.exe`, `plugit_tests.exe`, `plugit_runtime_tests.exe`, `plugit-cli.exe`, and any Direct-Exported `Standalone` / `VST3` (`.vst3/Contents/x86_64-win/`) / `CLAP` binary using `ml.onnx_runtime`. Embedding `.onnx` bytes via `embedded://onnx_model/` shares the existing 32 MB `kMaxEmbeddedAudioAssetTotalBytes` cap; larger models use `runtimeAssetPolicy: "user_supplied"`.

## Consequences
- Any ONNX-exported audio/CV model can run in Plugit Studio and Direct-Exported plugins with zero extra library nodes or Python dependencies.
- Audio thread remains strictly allocation-free and lock-free (`processSubBlock` only pushes/pops preallocated rings and reads atomics).
- Windows plugins using `ml.onnx_runtime` ship a sidecar `onnxruntime.dll` next to the plugin binary.
