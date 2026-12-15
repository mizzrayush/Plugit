# ADR-016: ARA2 Offline Analysis, Multi-Clip Time/Pitch Engine & Host Bridge

- **Status:** Accepted
- **Date:** 2026-12-14
- **Scope:** Core (`src/core/ara/`), Nodes (`src/nodes/`), Model (`src/model/`), Runtime (`src/runtime/`), Direct Export (`src/export/`), Editor (`src/editor/`)
- **Supersedes / Extends:** Resolves the non-ARA2 limitation noted prior to Phase 7 completion while preserving Plugit's strict 6-layer DAG and zero-allocation real-time audio invariants.

## 1. Context & Architectural Decision
Audio Random Access 2 (ARA2) enables compatible DAWs (Reaper, Studio One, Cubase, Logic Pro, Cakewalk) to grant plugins random-access reading of clip audio outside linear streaming buffers alongside DAW musical context (tempo, time signature, key, chords, region boundaries). Because ARA2 random-access reads and pitch/time analysis cannot run inside `AudioProcessor::processBlock()` without heap allocation or blocking locks, Plugit cleanly splits ARA2 into:
1. **Lock-Free Audio-Thread Store (`AraSharedClipStore`)** — immutable pre-rendered stereo PCM + note/chord/warp metadata swaps via `std::atomic<AraRenderedClip*>` (`seq_cst` / `acquire-release`) guarded by an odd/even reader epoch counter (`audioEpoch_`), with deferred reclamation on the Message Thread (`reclaimRetired()`). Zero allocations, zero locks in `ScopedClipReader` / `readStereoBlock()`.
2. **Background Analysis & Offline Render Worker (`AraAnalysisWorker`)** — dedicated worker thread running:
   - `AraPitchAnalyzer`: YIN fundamental tracking, pitch-contour note segmentation (`pitchCurve[32]`), Krumhansl-Schmuckler key/scale estimation, chord recognition, and built-in deterministic vocal test clip generator.
   - `AraTransientDetector`: High-Frequency Content (HFC) spectral-flux onset detection, median IBI tempo estimator, 1/16 grid quantizer, and dynamic time-warping (DTW) VocAlign-style guide-to-dub warp marker aligner.
   - `AraNoteOperations`: zero-crossing + 4.2 kHz HPF sibilance classifier (`sibilanceRatio`), sample-accurate note split/join with interpolated pitch curves, and per-note RMS leveling.
   - `AraClipRenderEngine`: offline Signalsmith Stretch stereo per-note pitch, drift, vibrato, formant preservation, sibilance protection, and piecewise-linear warp rendering.
   - `AraHarmonyEngine`: 4-voice diatonic & chord-following harmony renderer (`Off`, `ThirdAbove`, `FifthAbove`, `Triad`, `Octaves`, `Gospel4`, `ChordFollow`) with stereo panning, formant tracking, and humanization.
   - `AraMidiExtractor`: converts segmented notes and `pitchCurve` micro-bends into timed NoteOn/Off + 14-bit PitchBend events and serializes standard binary Type-0 SMF (`.mid`) files.
   - `AraEditHistory`: bounded 128-entry undo/redo snapshot stack supporting drag-gesture coalescing.
   - `AraMultiClipBank`: multi-slot clip storage supporting guide-track designation and cross-clip VocAlign alignment.

## 2. Nodes & Patch Showcase
Four built-in nodes under category `ARA2 Timeline` implement `AraNodeInterface`:
- `ara.clip_reader`: lock-free Hermite-interpolated random-access clip reader with playhead scrub/host-sync and Pitch V/Oct, Gate, and Transient trigger outputs.
- `ara.pitch_editor`: Melodic pitch quantization, drift flatten, and formant shifter (auto-bypassing double live-shifting when linked to `AraSharedClipStore`).
- `ara.time_align`: Transient gate/accent generator, tight clock offset CV, and real-time stereo time-alignment micro-adjuster.
- `ara.harmony_gen`: Zero-allocation real-time 3-voice stereo chord/scale harmony generator using fixed-stack scale masks and pre-allocated `SignalsmithStretch` engines.

`ara2_vocal_studio` (**MELODYA — ARA2 Vocal & Warp Studio**) wires all 4 nodes into a GPU-shader flagship panel starring `SceneWidgetKind::AraTimelineEditor (47)` with multi-tool interaction (`PITCH`, `VIB`, `FORM`, `GAIN`, `SPLIT`, `WARP`), `Undo`/`Redo`, chord track overlay, 6 factory vocal presets, MIDI/WAV export, and `enableAra2 = true`.

## 3. Host Bridge & Direct Export Contract
- CMake fetches Celemony `ARA_SDK` `releases/2.3.0` (`PLUGIT_ENABLE_ARA2`) and invokes `juce_set_ara_sdk_path(...)`.
- `PlugitAraDocumentController` (`ARADocumentControllerSpecialisation` + `ARAPlaybackRenderer` + `ARAEditorRenderer`) pulls random-access PCM from `ARAAudioSourceReader`, syncs DAW `MusicalContext` (tempo/key/chords) into `PlugitAraSession`, and bridges `PlugitAudioProcessorEditor` via `AudioProcessorEditorARAExtension`.
- `ExportValidator` & `ManifestCodegen` require valid reverse-DNS `araFactoryId` / `araDocumentArchiveId` when `enableAra2 == true`, emit `IS_ARA_EFFECT TRUE`, `ARA_FACTORY_ID`, `ARA_DOCUMENT_ARCHIVE_ID`, `PlugitAraExportedProcessor`, and `createARAFactory()` in exported CMake/entry C++ targets.
- If a DAW runs without ARA2 enabled (e.g. Standalone mode or non-ARA VST3/CLAP hosts), `PlugitAraSession` runs seamlessly against loaded WAV/AIFF/FLAC/MP3 files or live host audio inputs with identical timeline editing and rendering fidelity.

## 4. Invariants Verified by CTest
- `test_ara2_core_and_dsp.cpp` (`ScopedNoAllocs` zero-alloc checks for `ara.clip_reader`, `ara.pitch_editor`, `ara.time_align`).
- `test_ara2_harmony_midi_history.cpp` (sibilance, split/join, 4-voice harmony, SMF Type-0 `.mid` format, undo/redo coalescing, multi-clip DTW alignment, `ScopedNoAllocs` on `ara.harmony_gen`).
- `test_ara2_model_export_and_ui.cpp` (`.plugit` JSON persistence, `MELODYA` graph compilation, `ManifestCodegen` `IS_ARA_EFFECT` / `createARAFactory()`, `PlugitAraSession` edits/MIDI/WAV export, `AraTimelinePainter` hit-testing, and `AraTimelineEditorPanel` UI smoke check).
