# ADR-017: Cross-Platform macOS Source Bundles & Linux / WSL2 Direct Export

- **Status:** Accepted
- **Date:** 2026-12-15
- **Extends:** `ADR-013` (Windows-Only Product Binary Scope), `ADR-015` (Phase 7 Direct Export)

## Context

Under `ADR-013`, Plugit Studios shipped native local compilation only for Windows (`Standalone`, `VST3`, `CLAP`), keeping proprietary SDK-gated formats (`AAX`, legacy `VST2`) out of scope. However:
1. Creators frequently distribute **portable C++20/CMake source bundles** so Mac users or GitHub Actions (`macos-latest`) can build Universal (`arm64;x86_64`) `AU` (`.component`), `AUv3`, `VST3`, `CLAP`, and `.app` binaries—even though **macOS plugins cannot be compiled locally on a Windows PC**.
2. Creators on Windows with **WSL2** (or Linux hosts) can natively compile open-standard **Linux plugins** (`Standalone`, `VST3`, `CLAP`, `LV2`) without external proprietary SDKs.

## Decision

1. **Preserve Default Windows (`ADR-013`) Semantics:**
   - `ExportTargetPlatform::Windows` (`"windows"`) remains the default for `ExportRequest`, `model::ExportConfig::targetPlatform`, `ExportValidator`, `ManifestCodegen`, and `parseFormatTokens(tokens)`.
   - All existing `ADR-013` validation rules (`FORMAT_NOT_SUPPORTED_AU/AAX/AUv3/VST2`), Windows `.iss`/Authenticode packaging, and CMake outputs remain 100% intact for Windows exports.

2. **Explicit `ExportTargetPlatform::MacOsSource` (`"macos-source"`):**
   - `ExportValidator` accepts `{Standalone, VST3, CLAP, AU, AUv3}`, rejects `{AAX, VST2, LV2}`, warns prominently with `MACOS_CANNOT_COMPILE_ON_WINDOWS`, and warns `MACOS_WEBVIEW_UNSUPPORTED` when WebView2 HTML UI is enabled.
   - `PortableExportGen` emits zero hardcoded Windows drive paths (resolving `PLUGIT_SDK_DIR` via CLI/env/`./plugit_sdk`/`$HOME/Plugit`), sets `CMAKE_OSX_ARCHITECTURES "arm64;x86_64"`, `CMAKE_OSX_DEPLOYMENT_TARGET "12.0"`, guards `RTNEURAL_USE_AVX OFF` on `arm64`, disables WebView2, selects `-G Xcode` automatically when `AUv3` is enabled, and writes `build_macos.sh`, `.github/workflows/build_plugin.yml` (`macos-latest`), and `PORTABLE_BUILD_README.txt`.
   - `ExportDialogComponent` explicitly informs the user that macOS plugins cannot compile locally on Windows and disables `Build Binaries` (`Mac / CI Only`) while keeping `Generate Mac Source` active. `ExportBuilder::build` also blocks local compilation on `#ifndef __APPLE__` while preserving generated source artifacts.

3. **Explicit `ExportTargetPlatform::Linux` (`"linux"`):**
   - Adds `ExportFormat::LV2` (`LV2URI` auto-derived from `bundleId`/`slug`). `ExportValidator` accepts `{Standalone, VST3, CLAP, LV2}`.
   - `PortableExportGen` generates Linux `CMakeLists.txt` (`PLUGIT_ENABLE_WEBVIEW2 OFF`, `JUCE_USE_CURL=0` on `plugit_runtime` when `PLUGIT_BUILD_STUDIO=OFF`), `build_linux.sh`, and `.github/workflows/build_plugin.yml` (`ubuntu-24.04`).
   - On Windows, `WslLinuxBuilder` translates paths via `windowsToWslPath()`, probes `wsl.exe` (`cmake`, `ninja`, `g++|clang++`, `pkg-config alsa freetype2 x11 gl`), streams Ninja/CMake progress lines live into `ExportDialogComponent`, and collects `.vst3`, `.clap`, `.lv2`, and standalone binaries—or reports exact `apt-get` / `wsl --install` steps while leaving the portable source bundle intact.

## Consequences

- Makers gain one-click **macOS Source + GitHub Actions CI** and **Linux (WSL2 / CI)** export targets (`plugit-cli export --target ...`, `.plugit` `targetPlatform` persistence, and Export Dialog Target selector) with zero hardcoded `D:/` host paths and zero regressions to Windows `ADR-013` exports.
