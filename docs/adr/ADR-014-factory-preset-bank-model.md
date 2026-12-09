# ADR-014: Factory Preset Bank Model Contract (`.plugfactorybank`, Fixed-Graph Presets, Shared Exposed-Id Source)

- **Status:** Accepted (`2026-12-09`)
- **Milestone:** Phase 7 Section B1 (`docs/05_MASTER_ROADMAP.md`, tasks `7.11–7.20`)
- **Implements:** [ADR-013](ADR-013-phase7-windows-only-product-scope.md) decision 2 (Factory Preset Bank baked into the exported binary)
- **Scope:** `src/model/` + `src/export/` only. No UI; the authoring dialog (`7.21+`) builds on this contract.

## Context

ADR-013 decided *that* a factory preset bank exists and *where* it ships (compiled into `ExportManifest.h`, read by the exported `DevicePresetBrowserOverlay` `Factory` tab). Section B1 fixes the model contract underneath it, before any dialog code exists, so the dialog, the export codegen and the runtime recall path all speak the same language:

1. **A preset must not be able to change topology.** An exported plugin has one fixed graph. If a preset could add, remove or rewire a node, every preset would be a patch and the "Factory" tab would be a patch loader. The contract has to make that structurally impossible, not merely discouraged.
2. **Exposed ids must match the manifest exactly.** `ManifestCodegen` emits `kExposedParameters[]` from `ExportValidator::validate()`. A captured preset that stored raw parameter values or locally-derived ids would drift from the exported binary the first time a binding range or label changes.
3. **The file format will be edited by future versions.** A `.plugfactorybank` written by a newer Plugit must not be silently half-read by an older one, and a bloated bank must be caught before codegen, with a number the dialog can show.
4. **`ExportValidator` already collected bindings inline.** Capture would have re-implemented that logic, and the two copies would diverge — the exact failure `7.17` exists to prevent.

## Decisions

1. **`.plugfactorybank` is a versioned, byte-stable JSON schema.**
   - Root keys: `schema` (`"plugit.factorybank"`), `bankVersion` (`1`), `defaultPresetIndex`, `presets[]`.
   - Writer uses `nlohmann::json::dump(2)`; object keys are alphabetically ordered by the library, so `serialize(parse(serialize(bank))) == serialize(bank)` byte-for-byte. Round-trip stability is asserted in tests, not assumed.
   - Reader: missing keys fall back to their documented defaults (`category: "Init"`, `author: "Plugit Factory"`, `includeInExport: true`, `defaultPresetIndex: -1`); unknown keys at root, preset, param and widget level are skipped (forward compatibility); a wrong `schema` or malformed JSON returns its own `FACTORY_PRESET_*` code; `bankVersion` other than `1` is **refused** with a message naming the version this build reads — the `v1 → v2` migration hook lives at exactly one marked line in `FactoryPresetBank.cpp::parse`.

2. **A preset is exposed parameter values plus front panel widget state — never topology.**
   - `FactoryPresetParamValue { exposedId, normalizedValue }` stores `0..1`, mapped through the binding's `minValue`/`maxValue`/`skew` with the same `plainToNorm`/`normToPlain` math `PlugitAudioProcessor` uses, so a preset survives binding range edits.
   - `FactoryPresetWidgetValue { widgetId, targetParamName, value, textValue, hasTextValue }` stores the raw values of parameters bound to **non-exposed** widgets (toggle, slider, XY axes) plus the literal string of a `ui.text_input` widget, so recall restores the whole front panel.
   - `FactoryPresetBank.h` and `docs/02` §7 both state the rule verbatim: *an exported plugin keeps one fixed graph, so a preset is parameter and widget state only.*

3. **One source of truth for exposed ids: `model::collectExposedParameterBindings()`.**
   - `ExportValidator::validate()` (and therefore `ManifestCodegen`'s `kExposedParameters`), Factory Preset capture and apply all call the same helper in `src/model/ExposedParameterBindings.cpp`. `ExportValidator::makePluginSlug` delegates to `model::makeParamSlug`.
   - Capture maps every stored value to the exact `exposedParamId` the manifest emits. Hidden parameters never enter `params[]`; they are counted and summarized in **one** report line, while their widget-bound values survive as widget state.
   - Apply reports missing ids as `paramsMissing`/`widgetsMissing` instead of guessing; a preset captured against a different graph fails loudly and safely.

4. **Default index semantics: `-1` host state wins, `0` first preset, or an explicit index.**
   - `kDefaultPresetIndexHostWins (-1)` means the exported plugin never overwrites host-restored state. An `Init` preset is *offered* (the spec default category is `"Init"`) but never forced: an empty bank is valid with default `-1`.
   - `FactoryPresetBank::setDefaultPresetIndex()` refuses out-of-range indices with a message, and `FactoryPresetBankValidator` re-checks the index so a caller that bypasses the container API still gets `FACTORY_PRESET_BANK_DEFAULT_INDEX_OUT_OF_RANGE`.

5. **Hard export caps live in the validator, not in the dialog.**
   - `kMaxFactoryPresets = 128`, `kMaxFactoryBankBytes = 256 * 1024`. The `BankTooLarge` message carries the **measured** serialized byte count, the cap and a de-duplication hint, so the blocking warning (`7.19`, dialog in `7.30`) shows real numbers.
   - Every rejection returns exactly one `FactoryPresetBankCode` (`FACTORY_PRESET_*`) and one non-empty message; one test section per code.

6. **Capture/apply are message-thread operations.**
   - They allocate freely, touch `PatchDocument` only, and hand values to the engine through the existing `PatchDocument::setNodeParam()` path (atomic parameter slots downstream). No audio-thread surface, no locks, no new channel. Undo wrapping and the live-recall gesture path are deferred to B2 (`7.23`, `7.39`, `7.44`).

## Consequences

- `tests/test_phase7_factory_presets.cpp` (`9` cases, `386` assertions, `[phase7][factory]`) pins the contract: byte-stable round trip, unknown-key skip, one code per rejection, `3 exposed + 2 hidden → 3 entries + 1 report` with ids compared against `ExportValidator` output, capture/apply restore including `TextInput`, all three default-index cases, both caps with measured bytes, and the `bankVersion: 99` refusal.
- Full suite: `310/310` CTest green; `ctest -L phase7` lists `15` suites.
- `ExportValidator` behavior is unchanged (same bindings, same warnings, same slug); only its implementation moved to the shared helper, so `pluginval` gates are unaffected — the L10 binary gate still arms at `7.47`.
- B2 (`7.21+`) may not derive exposed ids, normalize values, or validate caps on its own; it must call this layer and must match the existing `LookAndFeel` tokens and `LayoutMetrics` so the dialog reads as the same app.
- Growing `kFactoryPresetBankVersion` requires: bump the constant, add the migration at the marked hook, extend this ADR, and keep the refusal path for anything newer.
