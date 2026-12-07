# ADR-007: Out-of-Process Sandboxed VST3 Hosting Architecture

- **Status:** Accepted
- **Date:** 2026-12-02
- **Phase:** Phase 6A (`6.1–6.28`)

## Context
Plugit Studio (`PlugitStudio.exe`) supports third-party VST3 instruments and effects inside Studio patches via the `"host.vst3"` (`Vst3HostNode`) node. Hosting third-party closed-source VST3 binaries in-process poses three critical risks:
1. Any segfault, access violation, or CRT abort inside a third-party VST3 tears down PlugitStudio (and all unsaved work / host DAW audio session).
2. Blocked or stalling third-party `processBlock()` calls stall PlugitStudio's fixed 64-sample real-time audio engine and cause DAW audio dropouts.
3. Monolithic Direct-Export binaries (`plugit_export`) must remain self-contained, zero-external-dependency native plugins/apps; they cannot statically link third-party closed-source `.vst3` bundles.

## Decision
1. **Strict Out-of-Process Isolation (`PlugitHostWorker`):**
   - `JUCE_PLUGINHOST_VST3=1` is enabled **only** on the dedicated `PlugitHostWorker` executable target (`src/host_worker/`). `plugit_runtime` and exported plugin targets never compile or link in-process VST3 hosting code.
   - Parent-child audio and control communication runs exclusively through a fixed POD `SharedWorkerSessionMemory` shared memory region (`CreateFileMappingW` / `shm_open`) paired with named auto-reset OS events (`CreateEventW` / `sem_open`) implemented without JUCE in `src/core/host/`.
2. **Real-Time Watchdog & Lock-Free Audio Bridge (`Vst3AudioBridge`):**
   - `Vst3HostNode::processSubBlock()` delegates strictly via `Vst3AudioBridge::processBlockLockFree()`, performing **zero heap allocations** and **zero mutex acquisitions**.
   - Audio processing enforces a calibrated real-time watchdog deadline (`max(25ms, 0.85 * blockPeriod)`). If a hosted plugin hangs or segfaults mid-block, the parent audio thread trips `HangDetected` / `Crashed`, emits clean fallback audio, and never stalls.
3. **Fault Recovery, Orphan Reaping & Quarantine Scanner:**
   - Windows `JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE` (`OsOrphanReaperJob`) plus child `--watch-pid` monitoring ensure zero orphaned worker processes on host exit or crash.
   - `Vst3WorkerSupervisor` monitors 30Hz telemetry, snapshots healthy Base64 state chunks (only when `workerState == WorkerState::Ready` and non-faulted so hung/crashed states never poison recovery chunks), and automatically respawns crashed/hung workers with exponential backoff while preserving per-parameter Padlocks.
   - `Vst3PluginScanner` probes `.vst3` bundles out of process via `PlugitHostWorker --scan` and persists `vst3_catalog.json` and `vst3_blacklist.json`.
4. **Direct Export Guardrail:**
   - `ExportValidator` rejects any patch containing `host.vst3` with `Severity::Error` (`UNSUPPORTED_HOSTED_VST3`), naming the hosted plugin and blocking monolithic Direct Export.

## Consequences
- Positive: Segfaults and 2500ms audio hangs inside `PlugitCrashDummy.vst3` (and real third-party plugins) are 100% isolated from PlugitStudio and recover automatically without interrupting audio engine stability.
- Trade-off: Each isolated hosted VST3 adds ~150–250 µs IPC sub-block overhead over shared memory events. Both `IsolatedPerPlugin` (dedicated `--session` process per plugin) and `SharedWorkerPool` (true multi-plugin multiplexing over `--pool` manager + `AttachPoolSlot`/`DetachPoolSlot` slots inside one shared worker PID) are implemented and selectable per-node or in Settings -> `VST3 Plugins`.
