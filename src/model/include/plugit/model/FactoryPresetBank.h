#pragma once
#include "plugit/model/PatchDocument.h"
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace plugit::model {

// ---------------------------------------------------------------------------
// Phase 7 Section B (tasks 7.11 - 7.20): Factory Preset Bank for Direct Export.
//
// Exported-preset semantics (7.16): an exported plugin keeps one fixed graph,
// compiled at export time. A factory preset can therefore only carry
// EXPOSED parameter values and Scene widget state - it can never add, remove
// or rewire a node. Anything a preset stores is limited to what the manifest
// exposes (`kExposedParameters`) plus the front panel values bound to it.
//
// The bank is authored in Plugit Studio, persisted in the project and in
// `.plugfactorybank` files, and baked into `ExportManifest.h` by
// `ManifestCodegen` (7.31+). Nothing here touches the audio thread: capture
// and apply run on the message thread and hand values to the engine through
// the existing parameter slots.
// ---------------------------------------------------------------------------

inline constexpr uint32_t kFactoryPresetBankVersion = 1;
inline constexpr const char* kFactoryPresetBankSchema = "plugit.factorybank";
inline constexpr const char* kFactoryPresetBankExtension = ".plugfactorybank";
inline constexpr size_t kMaxFactoryPresets = 128;
inline constexpr size_t kMaxFactoryBankBytes = 256u * 1024u;
inline constexpr int kDefaultPresetIndexHostWins = -1;  // 7.18: host state wins
inline constexpr int kDefaultPresetIndexFirstPreset = 0;

// One exposed parameter value, normalized to 0..1 so the preset survives
// binding range edits (7.11).
struct FactoryPresetParamValue {
    std::string exposedId;
    double normalizedValue = 0.0;
};

// One front panel widget value. Numeric entries hold the raw (plain) value of
// a parameter bound to a NON-exposed widget, keyed by widget id plus target
// parameter name so an XY pad can carry both axes. Text entries hold the
// literal string of a `ui.text_input` widget. Both exist so recalling a preset
// restores the whole front panel (7.15).
struct FactoryPresetWidgetValue {
    uint64_t widgetId = 0;
    std::string targetParamName;
    double value = 0.0;
    std::string textValue;   // TextInput content (7.15)
    bool hasTextValue = false;
};

struct FactoryPresetSpec {
    std::string id;
    std::string name;
    std::string category{"Init"};
    std::string author{"Plugit Factory"};
    int order = 0;
    bool isDefault = false;
    bool includeInExport = true;
    std::vector<FactoryPresetParamValue> params;
    std::vector<FactoryPresetWidgetValue> widgets;
};

// One rejection, one code, one message (7.14). The FACTORY_PRESET_* prefix is
// what the export dialog later shows as a readable failure row (7.37).
enum class FactoryPresetBankCode : uint8_t {
    Ok = 0,
    NameEmpty,
    IdEmpty,
    IdDuplicate,
    CategoryEmpty,
    ValueOutOfRange,
    TooManyPresets,
    BankTooLarge,
    VersionUnsupported,
    SchemaMismatch,
    MalformedJson,
    DefaultIndexOutOfRange,
};

[[nodiscard]] const char* factoryPresetBankCodeName(FactoryPresetBankCode code) noexcept;

struct FactoryPresetBankIssue {
    FactoryPresetBankCode code = FactoryPresetBankCode::Ok;
    std::string message;
    std::string presetId;

    [[nodiscard]] bool ok() const noexcept { return code == FactoryPresetBankCode::Ok; }
    [[nodiscard]] const char* codeName() const noexcept { return factoryPresetBankCodeName(code); }
};

// Ordered container: vector order IS the bank order, and the `order` field is
// rewritten to 0..n-1 after every mutation so codegen output is deterministic
// (7.13).
class FactoryPresetBank {
public:
    [[nodiscard]] uint32_t bankVersion() const noexcept { return bankVersion_; }
    void setBankVersion(uint32_t version) noexcept { bankVersion_ = version; }

    [[nodiscard]] int defaultPresetIndex() const noexcept { return defaultPresetIndex_; }
    [[nodiscard]] bool setDefaultPresetIndex(int index, std::string* errOut = nullptr);

    [[nodiscard]] const std::vector<FactoryPresetSpec>& presets() const noexcept { return presets_; }
    [[nodiscard]] std::vector<FactoryPresetSpec>& presets() noexcept { return presets_; }
    [[nodiscard]] size_t size() const noexcept { return presets_.size(); }
    [[nodiscard]] bool empty() const noexcept { return presets_.empty(); }
    void clear();

    // Container operations. Each keeps `order` deterministic and reports why it
    // refused through errOut instead of silently doing nothing.
    [[nodiscard]] bool addPreset(FactoryPresetSpec spec, std::string* errOut = nullptr);
    [[nodiscard]] bool removePreset(const std::string& id, std::string* errOut = nullptr);
    [[nodiscard]] bool renamePreset(const std::string& id, const std::string& newName, std::string* errOut = nullptr);
    [[nodiscard]] bool duplicatePreset(const std::string& id, const std::string& newId,
                                       const std::string& newName, std::string* errOut = nullptr);
    [[nodiscard]] bool movePreset(const std::string& id, size_t targetIndex, std::string* errOut = nullptr);
    [[nodiscard]] bool setDefault(const std::string& id, std::string* errOut = nullptr);

    [[nodiscard]] const FactoryPresetSpec* findById(const std::string& id) const noexcept;
    [[nodiscard]] FactoryPresetSpec* findMutableById(const std::string& id) noexcept;
    [[nodiscard]] int indexOfId(const std::string& id) const noexcept;   // -1 when absent
    [[nodiscard]] int indexOfName(const std::string& name) const noexcept;
    [[nodiscard]] std::vector<std::string> categories() const;          // first-appearance order
    [[nodiscard]] std::vector<const FactoryPresetSpec*> presetsInCategory(const std::string& category) const;

    // Rewrites `order` to the vector position and re-derives `isDefault`.
    void reindexOrders() noexcept;

private:
    void syncDefaultFlags() noexcept;

    uint32_t bankVersion_ = kFactoryPresetBankVersion;
    int defaultPresetIndex_ = kDefaultPresetIndexHostWins;
    std::vector<FactoryPresetSpec> presets_;
};

// `.plugfactorybank` codec: versioned, stable key order, defaults for missing
// keys, unknown-key skip, forward-version refusal (7.12 / 7.20).
class FactoryPresetBankCodec {
public:
    [[nodiscard]] static std::string serialize(const FactoryPresetBank& bank, std::string* errOut = nullptr);
    [[nodiscard]] static bool parse(const std::string& text, FactoryPresetBank& outBank, std::string* errOut = nullptr);
    [[nodiscard]] static bool save(const FactoryPresetBank& bank, const std::filesystem::path& path,
                                   std::string* errOut = nullptr);
    [[nodiscard]] static bool load(const std::filesystem::path& path, FactoryPresetBank& outBank,
                                   std::string* errOut = nullptr);
};

// Semantic validation with hard export caps (7.14 / 7.19).
class FactoryPresetBankValidator {
public:
    [[nodiscard]] static std::vector<FactoryPresetBankIssue> validatePreset(const FactoryPresetSpec& preset);
    [[nodiscard]] static std::vector<FactoryPresetBankIssue> validate(const FactoryPresetBank& bank);
    [[nodiscard]] static bool isValid(const FactoryPresetBank& bank) noexcept;
    [[nodiscard]] static FactoryPresetBankIssue firstIssue(const FactoryPresetBank& bank);
};

// Capture / apply (7.15 / 7.17). Both run on the message thread; B2 wires them
// into single undoable commands.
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

} // namespace plugit::model
