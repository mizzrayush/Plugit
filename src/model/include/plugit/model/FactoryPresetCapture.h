#pragma once
#include "plugit/model/FactoryPresetBank.h"
#include "plugit/model/PatchDocument.h"
#include <filesystem>
#include <string>
#include <vector>

namespace plugit::model {

// ---------------------------------------------------------------------------
// Phase 7 Section B (tasks 7.15 / 7.17 / 7.28 / 7.29): capture, apply, stale
// detection and bulk import. All of it runs on the message thread.
// ---------------------------------------------------------------------------

struct FactoryPresetCaptureReport {
    size_t exposedCaptured = 0;
    size_t nonExposedDropped = 0;
    size_t widgetsCaptured = 0;
    // Exactly one summary line when anything was dropped from the parameter
    // list: the export only exposes `kExposedParameters`, so hidden
    // parameters never reach `params[]` (7.17).
    std::vector<std::string> lines;
};

struct FactoryPresetApplyReport {
    size_t paramsApplied = 0;
    size_t paramsMissing = 0;
    size_t widgetsApplied = 0;
    size_t widgetsMissing = 0;

    [[nodiscard]] bool allApplied() const noexcept { return paramsMissing == 0 && widgetsMissing == 0; }
};

[[nodiscard]] FactoryPresetCaptureReport captureFactoryPreset(const PatchDocument& doc, FactoryPresetSpec& preset);
[[nodiscard]] FactoryPresetApplyReport applyFactoryPreset(const FactoryPresetSpec& preset, PatchDocument& doc);

// Stale detection on graph change (7.28): values whose exposed id or widget
// no longer exists in the current patch. Reported per preset so the dialog can
// mark the row instead of failing the whole bank at export.
struct FactoryPresetStaleReport {
    size_t staleParamValues = 0;
    size_t staleWidgetValues = 0;
    std::vector<std::string> presetIds;      // presets that carry stale values
    std::vector<std::string> staleExposedIds;
    std::vector<uint64_t> staleWidgetIds;

    [[nodiscard]] bool any() const noexcept { return staleParamValues != 0 || staleWidgetValues != 0; }
};

[[nodiscard]] FactoryPresetStaleReport findStaleFactoryPresetValues(const FactoryPresetBank& bank,
                                                                    const PatchDocument& doc);

// Removes the stale values reported above. Returns the number of entries
// dropped; the bank is otherwise left untouched.
[[nodiscard]] size_t dropStaleFactoryPresetValues(FactoryPresetBank& bank, const PatchDocument& doc);

// Bulk import (7.29). Each file is read as a `.plugfactorybank` (all presets)
// or as one preset JSON object (`plugit.factorypreset`, or a bare object with
// an id and a name). Folder order is kept, duplicate names are skipped, and
// every skip is reported.
struct FactoryPresetImportReport {
    size_t filesRead = 0;
    size_t imported = 0;
    size_t skipped = 0;
    std::vector<std::string> lines;
};

[[nodiscard]] FactoryPresetImportReport importFactoryPresetsFromFolder(
    const std::filesystem::path& folder, FactoryPresetBank& outBank, bool dedupeByName = true);

} // namespace plugit::model
