#include "plugit/model/FactoryPresetBank.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <sstream>
#include <unordered_set>

namespace plugit::model {

namespace {

bool isBlank(const std::string& s)
{
    return std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isspace(c) != 0; });
}

std::string trimmed(const std::string& s)
{
    size_t begin = 0;
    size_t end = s.size();
    while (begin < end && std::isspace(static_cast<unsigned char>(s[begin])))
        ++begin;
    while (end > begin && std::isspace(static_cast<unsigned char>(s[end - 1])))
        --end;
    return s.substr(begin, end - begin);
}

std::string formatDouble(double v)
{
    std::ostringstream os;
    os.precision(10);
    os << v;
    return os.str();
}

FactoryPresetBankIssue issueOf(FactoryPresetBankCode code, std::string message, std::string presetId = {})
{
    return FactoryPresetBankIssue{code, std::move(message), std::move(presetId)};
}

std::string readTextFile(const std::filesystem::path& p, std::string* errOut)
{
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs) {
        if (errOut) *errOut = "Cannot open file for reading: " + p.string();
        return {};
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

bool writeTextFile(const std::filesystem::path& p, const std::string& content, std::string* errOut)
{
    std::error_code ec;
    if (p.has_parent_path())
        std::filesystem::create_directories(p.parent_path(), ec);
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        if (errOut) *errOut = "Cannot open file for writing: " + p.string();
        return false;
    }
    ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
    if (!ofs.good()) {
        if (errOut) *errOut = "Failed writing file: " + p.string();
        return false;
    }
    return true;
}

} // namespace

const char* factoryPresetBankCodeName(FactoryPresetBankCode code) noexcept
{
    switch (code) {
    case FactoryPresetBankCode::Ok:                     return "FACTORY_PRESET_OK";
    case FactoryPresetBankCode::NameEmpty:              return "FACTORY_PRESET_NAME_EMPTY";
    case FactoryPresetBankCode::IdEmpty:                return "FACTORY_PRESET_ID_EMPTY";
    case FactoryPresetBankCode::IdDuplicate:            return "FACTORY_PRESET_ID_DUPLICATE";
    case FactoryPresetBankCode::CategoryEmpty:          return "FACTORY_PRESET_CATEGORY_EMPTY";
    case FactoryPresetBankCode::ValueOutOfRange:        return "FACTORY_PRESET_VALUE_OUT_OF_RANGE";
    case FactoryPresetBankCode::TooManyPresets:         return "FACTORY_PRESET_BANK_TOO_MANY_PRESETS";
    case FactoryPresetBankCode::BankTooLarge:           return "FACTORY_PRESET_BANK_TOO_LARGE";
    case FactoryPresetBankCode::VersionUnsupported:     return "FACTORY_PRESET_BANK_VERSION_UNSUPPORTED";
    case FactoryPresetBankCode::SchemaMismatch:         return "FACTORY_PRESET_BANK_SCHEMA_MISMATCH";
    case FactoryPresetBankCode::MalformedJson:          return "FACTORY_PRESET_BANK_MALFORMED";
    case FactoryPresetBankCode::DefaultIndexOutOfRange: return "FACTORY_PRESET_BANK_DEFAULT_INDEX_OUT_OF_RANGE";
    }
    return "FACTORY_PRESET_UNKNOWN";
}

// ---------------------------------------------------------------------------
// FactoryPresetBank container (7.13)
// ---------------------------------------------------------------------------

void FactoryPresetBank::clear()
{
    presets_.clear();
    defaultPresetIndex_ = kDefaultPresetIndexHostWins;
}

void FactoryPresetBank::reindexOrders() noexcept
{
    for (size_t i = 0; i < presets_.size(); ++i)
        presets_[i].order = static_cast<int>(i);
    syncDefaultFlags();
}

void FactoryPresetBank::syncDefaultFlags() noexcept
{
    for (size_t i = 0; i < presets_.size(); ++i)
        presets_[i].isDefault = (static_cast<int>(i) == defaultPresetIndex_);
}

bool FactoryPresetBank::setDefaultPresetIndex(int index, std::string* errOut)
{
    if (index == kDefaultPresetIndexHostWins) {
        defaultPresetIndex_ = kDefaultPresetIndexHostWins;
        syncDefaultFlags();
        return true;
    }
    if (index < 0 || static_cast<size_t>(index) >= presets_.size()) {
        if (errOut)
            *errOut = "Default preset index " + std::to_string(index)
                + " does not match the " + std::to_string(presets_.size()) + " presets in this bank.";
        return false;
    }
    defaultPresetIndex_ = index;
    syncDefaultFlags();
    return true;
}

bool FactoryPresetBank::addPreset(FactoryPresetSpec spec, std::string* errOut)
{
    if (spec.id.empty()) {
        if (errOut) *errOut = "Preset id must not be empty.";
        return false;
    }
    if (findById(spec.id) != nullptr) {
        if (errOut) *errOut = "Duplicate preset id '" + spec.id + "'.";
        return false;
    }
    if (presets_.size() >= kMaxFactoryPresets) {
        if (errOut)
            *errOut = "Factory preset bank is limited to " + std::to_string(kMaxFactoryPresets)
                + " presets; remove one before adding '" + spec.id + "'.";
        return false;
    }
    spec.order = static_cast<int>(presets_.size());
    spec.isDefault = (defaultPresetIndex_ == static_cast<int>(presets_.size()));
    presets_.push_back(std::move(spec));
    return true;
}

bool FactoryPresetBank::removePreset(const std::string& id, std::string* errOut)
{
    const int index = indexOfId(id);
    if (index < 0) {
        if (errOut) *errOut = "No preset with id '" + id + "'.";
        return false;
    }
    presets_.erase(presets_.begin() + index);
    if (defaultPresetIndex_ == index)
        defaultPresetIndex_ = kDefaultPresetIndexHostWins;
    else if (defaultPresetIndex_ > index)
        --defaultPresetIndex_;
    reindexOrders();
    return true;
}

bool FactoryPresetBank::renamePreset(const std::string& id, const std::string& newName, std::string* errOut)
{
    auto* preset = findMutableById(id);
    if (preset == nullptr) {
        if (errOut) *errOut = "No preset with id '" + id + "'.";
        return false;
    }
    if (isBlank(newName)) {
        if (errOut) *errOut = "Preset name must not be empty.";
        return false;
    }
    preset->name = trimmed(newName);
    return true;
}

bool FactoryPresetBank::duplicatePreset(const std::string& id, const std::string& newId,
                                        const std::string& newName, std::string* errOut)
{
    const auto* source = findById(id);
    if (source == nullptr) {
        if (errOut) *errOut = "No preset with id '" + id + "'.";
        return false;
    }
    if (newId.empty()) {
        if (errOut) *errOut = "Duplicate preset id must not be empty.";
        return false;
    }
    if (findById(newId) != nullptr) {
        if (errOut) *errOut = "Duplicate preset id '" + newId + "' already exists.";
        return false;
    }
    FactoryPresetSpec copy = *source;
    copy.id = newId;
    copy.name = isBlank(newName) ? source->name + " Copy" : trimmed(newName);
    copy.isDefault = false;
    return addPreset(std::move(copy), errOut);
}

bool FactoryPresetBank::movePreset(const std::string& id, size_t targetIndex, std::string* errOut)
{
    const int from = indexOfId(id);
    if (from < 0) {
        if (errOut) *errOut = "No preset with id '" + id + "'.";
        return false;
    }
    if (targetIndex >= presets_.size()) {
        if (errOut)
            *errOut = "Target position " + std::to_string(targetIndex)
                + " is past the end of the " + std::to_string(presets_.size()) + "-preset bank.";
        return false;
    }
    const size_t source = static_cast<size_t>(from);
    if (source != targetIndex) {
        FactoryPresetSpec moving = presets_[source];
        presets_.erase(presets_.begin() + static_cast<std::ptrdiff_t>(source));
        presets_.insert(presets_.begin() + static_cast<std::ptrdiff_t>(targetIndex), std::move(moving));
    }
    reindexOrders();
    return true;
}

bool FactoryPresetBank::setDefault(const std::string& id, std::string* errOut)
{
    const int index = indexOfId(id);
    if (index < 0) {
        if (errOut) *errOut = "No preset with id '" + id + "'.";
        return false;
    }
    return setDefaultPresetIndex(index, errOut);
}

const FactoryPresetSpec* FactoryPresetBank::findById(const std::string& id) const noexcept
{
    for (const auto& p : presets_) {
        if (p.id == id)
            return &p;
    }
    return nullptr;
}

FactoryPresetSpec* FactoryPresetBank::findMutableById(const std::string& id) noexcept
{
    for (auto& p : presets_) {
        if (p.id == id)
            return &p;
    }
    return nullptr;
}

int FactoryPresetBank::indexOfId(const std::string& id) const noexcept
{
    for (size_t i = 0; i < presets_.size(); ++i) {
        if (presets_[i].id == id)
            return static_cast<int>(i);
    }
    return -1;
}

int FactoryPresetBank::indexOfName(const std::string& name) const noexcept
{
    for (size_t i = 0; i < presets_.size(); ++i) {
        if (presets_[i].name == name)
            return static_cast<int>(i);
    }
    return -1;
}

std::vector<std::string> FactoryPresetBank::categories() const
{
    std::vector<std::string> out;
    std::unordered_set<std::string> seen;
    for (const auto& p : presets_) {
        if (seen.insert(p.category).second)
            out.push_back(p.category);
    }
    return out;
}

std::vector<const FactoryPresetSpec*> FactoryPresetBank::presetsInCategory(const std::string& category) const
{
    std::vector<const FactoryPresetSpec*> out;
    for (const auto& p : presets_) {
        if (p.category == category)
            out.push_back(&p);
    }
    return out;
}

// Export subset (7.33 / 7.36): the `Include in Export` flag removes presets
// from the baked bank without deleting them from the project. Ordering is
// `order` then `id` so the generated header is byte-stable across saves.
FactoryPresetBank FactoryPresetBank::exportedSubset() const
{
    std::vector<const FactoryPresetSpec*> kept;
    kept.reserve(presets_.size());
    for (const auto& p : presets_) {
        if (p.includeInExport)
            kept.push_back(&p);
    }
    std::stable_sort(kept.begin(), kept.end(), [](const FactoryPresetSpec* a, const FactoryPresetSpec* b) {
        if (a->order != b->order)
            return a->order < b->order;
        return a->id < b->id;
    });

    FactoryPresetBank out;
    out.setBankVersion(bankVersion_);
    const FactoryPresetSpec* defaultPreset = nullptr;
    if (defaultPresetIndex_ >= 0 && static_cast<size_t>(defaultPresetIndex_) < presets_.size())
        defaultPreset = &presets_[static_cast<size_t>(defaultPresetIndex_)];

    for (const auto* p : kept) {
        FactoryPresetSpec copy = *p;
        copy.id = p->id;
        (void)out.addPreset(std::move(copy));
        if (p == defaultPreset)
            out.defaultPresetIndex_ = static_cast<int>(out.presets_.size()) - 1;
    }
    out.syncDefaultFlags();
    return out;
}

// ---------------------------------------------------------------------------
// Validator (7.14 / 7.19)
// ---------------------------------------------------------------------------

std::vector<FactoryPresetBankIssue> FactoryPresetBankValidator::validatePreset(const FactoryPresetSpec& preset)
{
    std::vector<FactoryPresetBankIssue> issues;
    if (preset.id.empty())
        issues.push_back(issueOf(FactoryPresetBankCode::IdEmpty, "A preset has an empty id; every preset needs a stable id."));
    if (isBlank(preset.name))
        issues.push_back(issueOf(FactoryPresetBankCode::NameEmpty,
                                 "Preset '" + preset.id + "' has an empty name.", preset.id));
    if (preset.category.empty())
        issues.push_back(issueOf(FactoryPresetBankCode::CategoryEmpty,
                                 "Preset '" + preset.name + "' has an empty category.", preset.id));
    for (const auto& v : preset.params) {
        if (!std::isfinite(v.normalizedValue) || v.normalizedValue < 0.0 || v.normalizedValue > 1.0) {
            issues.push_back(issueOf(FactoryPresetBankCode::ValueOutOfRange,
                                     "Preset '" + preset.id + "' parameter '" + v.exposedId
                                         + "' has normalized value " + formatDouble(v.normalizedValue)
                                         + " outside 0..1.",
                                     preset.id));
        }
    }
    return issues;
}

std::vector<FactoryPresetBankIssue> FactoryPresetBankValidator::validate(const FactoryPresetBank& bank)
{
    std::vector<FactoryPresetBankIssue> issues;
    for (const auto& preset : bank.presets()) {
        auto presetIssues = validatePreset(preset);
        issues.insert(issues.end(), presetIssues.begin(), presetIssues.end());
    }

    std::unordered_set<std::string> seenIds;
    for (const auto& preset : bank.presets()) {
        if (!preset.id.empty() && !seenIds.insert(preset.id).second)
            issues.push_back(issueOf(FactoryPresetBankCode::IdDuplicate,
                                     "Duplicate preset id '" + preset.id + "' in this bank.", preset.id));
    }

    if (bank.size() > kMaxFactoryPresets)
        issues.push_back(issueOf(FactoryPresetBankCode::TooManyPresets,
                                 "Factory bank holds " + std::to_string(bank.size()) + " presets; the export cap is "
                                     + std::to_string(kMaxFactoryPresets) + " presets."));

    const int defaultIndex = bank.defaultPresetIndex();
    if (defaultIndex != kDefaultPresetIndexHostWins
        && (defaultIndex < 0 || static_cast<size_t>(defaultIndex) >= bank.size()))
        issues.push_back(issueOf(FactoryPresetBankCode::DefaultIndexOutOfRange,
                                 "Default preset index " + std::to_string(defaultIndex)
                                     + " does not match the " + std::to_string(bank.size())
                                     + " presets in this bank."));

    const std::string serialized = FactoryPresetBankCodec::serialize(bank);
    if (serialized.size() > kMaxFactoryBankBytes)
        issues.push_back(issueOf(FactoryPresetBankCode::BankTooLarge,
                                 "Factory bank serializes to " + std::to_string(serialized.size())
                                     + " bytes; the export cap is " + std::to_string(kMaxFactoryBankBytes)
                                     + " bytes. Merge or remove duplicate presets, or shorten names, before exporting."));

    return issues;
}

bool FactoryPresetBankValidator::isValid(const FactoryPresetBank& bank) noexcept
{
    return validate(bank).empty();
}

FactoryPresetBankIssue FactoryPresetBankValidator::firstIssue(const FactoryPresetBank& bank)
{
    auto issues = validate(bank);
    return issues.empty() ? FactoryPresetBankIssue{} : issues.front();
}

// ---------------------------------------------------------------------------
// Codec (7.12 / 7.20)
// ---------------------------------------------------------------------------

std::string FactoryPresetBankCodec::serialize(const FactoryPresetBank& bank, std::string* /*errOut*/)
{
    // nlohmann objects are key-ordered maps, so dump(2) is deterministic and
    // byte-stable: schema, bankVersion, defaultPresetIndex, presets.
    nlohmann::json root;
    root["schema"] = kFactoryPresetBankSchema;
    root["bankVersion"] = bank.bankVersion();
    root["defaultPresetIndex"] = bank.defaultPresetIndex();

    nlohmann::json presets = nlohmann::json::array();
    for (const auto& preset : bank.presets()) {
        nlohmann::json entry;
        entry["id"] = preset.id;
        entry["name"] = preset.name;
        entry["category"] = preset.category;
        entry["author"] = preset.author;
        entry["order"] = preset.order;
        entry["isDefault"] = preset.isDefault;
        entry["includeInExport"] = preset.includeInExport;

        nlohmann::json params = nlohmann::json::array();
        for (const auto& v : preset.params) {
            nlohmann::json jp;
            jp["exposedId"] = v.exposedId;
            jp["normalizedValue"] = v.normalizedValue;
            params.push_back(std::move(jp));
        }
        entry["params"] = std::move(params);

        nlohmann::json widgets = nlohmann::json::array();
        for (const auto& w : preset.widgets) {
            nlohmann::json jw;
            jw["widgetId"] = w.widgetId;
            if (!w.targetParamName.empty())
                jw["targetParamName"] = w.targetParamName;
            jw["value"] = w.value;
            if (w.hasTextValue)
                jw["textValue"] = w.textValue;
            widgets.push_back(std::move(jw));
        }
        entry["widgets"] = std::move(widgets);

        presets.push_back(std::move(entry));
    }
    root["presets"] = std::move(presets);
    return root.dump(2);
}

bool FactoryPresetBankCodec::parse(const std::string& text, FactoryPresetBank& outBank, std::string* errOut)
{
    auto fail = [&](FactoryPresetBankCode code, std::string message) -> bool {
        if (errOut)
            *errOut = std::string(factoryPresetBankCodeName(code)) + ": " + std::move(message);
        return false;
    };

    nlohmann::json root;
    try {
        root = nlohmann::json::parse(text);
    } catch (const std::exception& e) {
        return fail(FactoryPresetBankCode::MalformedJson,
                    std::string("Factory bank JSON could not be parsed: ") + e.what());
    }
    if (!root.is_object())
        return fail(FactoryPresetBankCode::MalformedJson, "Factory bank root must be a JSON object.");

    if (!root.contains("schema") || !root["schema"].is_string()
        || root["schema"].get<std::string>() != kFactoryPresetBankSchema) {
        const std::string actual = (root.contains("schema") && root["schema"].is_string())
            ? root["schema"].get<std::string>()
            : (root.contains("schema") ? "<non-string>" : "<missing>");
        return fail(FactoryPresetBankCode::SchemaMismatch,
                    "This file is not a Plugit factory bank (schema '" + actual + "', expected '"
                        + kFactoryPresetBankSchema + "').");
    }

    // Version gate (7.20): read v1, keep a migration hook, refuse anything
    // newer instead of guessing at fields this build does not know.
    uint32_t version = kFactoryPresetBankVersion;
    if (root.contains("bankVersion")) {
        if (!root["bankVersion"].is_number_integer())
            return fail(FactoryPresetBankCode::MalformedJson, "bankVersion must be an integer.");
        const auto stored = root["bankVersion"].get<int64_t>();
        if (stored != static_cast<int64_t>(kFactoryPresetBankVersion)) {
            return fail(FactoryPresetBankCode::VersionUnsupported,
                        "Unsupported factory bank version " + std::to_string(stored)
                            + ". This build reads version "
                            + std::to_string(kFactoryPresetBankVersion)
                            + "; re-save the bank from a matching Plugit version.");
        }
        version = kFactoryPresetBankVersion;
    }
    // v1 -> v2 migration hook lives here when kFactoryPresetBankVersion grows.

    if (!root.contains("presets") || !root["presets"].is_array())
        return fail(FactoryPresetBankCode::MalformedJson, "'presets' must be an array.");

    FactoryPresetBank bank;
    bank.setBankVersion(version);

    int defaultIndex = kDefaultPresetIndexHostWins;
    if (root.contains("defaultPresetIndex")) {
        if (!root["defaultPresetIndex"].is_number_integer())
            return fail(FactoryPresetBankCode::MalformedJson, "defaultPresetIndex must be an integer.");
        defaultIndex = root["defaultPresetIndex"].get<int>();
    }

    const auto& entries = root["presets"];
    for (size_t i = 0; i < entries.size(); ++i) {
        const auto& entry = entries[i];
        const std::string where = "preset[" + std::to_string(i) + "]";
        if (!entry.is_object())
            return fail(FactoryPresetBankCode::MalformedJson, where + " must be an object.");

        FactoryPresetSpec preset;
        try {
            if (entry.contains("id"))
                preset.id = entry["id"].get<std::string>();
            if (entry.contains("name"))
                preset.name = entry["name"].get<std::string>();
            if (entry.contains("category"))
                preset.category = entry["category"].get<std::string>();
            if (entry.contains("author"))
                preset.author = entry["author"].get<std::string>();
            if (entry.contains("order"))
                preset.order = entry["order"].get<int>();
            if (entry.contains("isDefault"))
                preset.isDefault = entry["isDefault"].get<bool>();
            if (entry.contains("includeInExport"))
                preset.includeInExport = entry["includeInExport"].get<bool>();
        } catch (const std::exception& e) {
            return fail(FactoryPresetBankCode::MalformedJson,
                        where + " has a field with the wrong type: " + e.what());
        }

        if (entry.contains("params")) {
            if (!entry["params"].is_array())
                return fail(FactoryPresetBankCode::MalformedJson, where + ".params must be an array.");
            for (const auto& jp : entry["params"]) {
                if (!jp.is_object() || !jp.contains("exposedId") || !jp["exposedId"].is_string()
                    || !jp.contains("normalizedValue") || !jp["normalizedValue"].is_number())
                    return fail(FactoryPresetBankCode::MalformedJson,
                                where + ".params entries need a string exposedId and a numeric normalizedValue.");
                preset.params.push_back({jp["exposedId"].get<std::string>(),
                                         jp["normalizedValue"].get<double>()});
            }
        }
        if (entry.contains("widgets")) {
            if (!entry["widgets"].is_array())
                return fail(FactoryPresetBankCode::MalformedJson, where + ".widgets must be an array.");
            for (const auto& jw : entry["widgets"]) {
                if (!jw.is_object() || !jw.contains("widgetId") || !jw["widgetId"].is_number_unsigned()
                    || !jw.contains("value") || !jw["value"].is_number())
                    return fail(FactoryPresetBankCode::MalformedJson,
                                where + ".widgets entries need an unsigned widgetId and a numeric value.");
                FactoryPresetWidgetValue wv;
                wv.widgetId = jw["widgetId"].get<uint64_t>();
                if (jw.contains("targetParamName") && jw["targetParamName"].is_string())
                    wv.targetParamName = jw["targetParamName"].get<std::string>();
                wv.value = jw["value"].get<double>();
                if (jw.contains("textValue")) {
                    if (!jw["textValue"].is_string())
                        return fail(FactoryPresetBankCode::MalformedJson,
                                    where + ".widgets.textValue must be a string.");
                    wv.hasTextValue = true;
                    wv.textValue = jw["textValue"].get<std::string>();
                }
                preset.widgets.push_back(std::move(wv));
            }
        }

        preset.order = static_cast<int>(i);
        if (!bank.addPreset(std::move(preset)))
            return fail(FactoryPresetBankCode::IdDuplicate,
                        "preset[" + std::to_string(i) + "] repeats an id already used in this bank.");
    }

    if (!bank.setDefaultPresetIndex(defaultIndex))
        return fail(FactoryPresetBankCode::DefaultIndexOutOfRange,
                    "defaultPresetIndex " + std::to_string(defaultIndex) + " does not match the "
                        + std::to_string(bank.size()) + " presets in this bank.");

    const auto issues = FactoryPresetBankValidator::validate(bank);
    if (!issues.empty())
        return fail(issues.front().code, issues.front().message);

    outBank = std::move(bank);
    return true;
}

bool FactoryPresetBankCodec::save(const FactoryPresetBank& bank, const std::filesystem::path& path,
                                  std::string* errOut)
{
    return writeTextFile(path, serialize(bank), errOut);
}

bool FactoryPresetBankCodec::load(const std::filesystem::path& path, FactoryPresetBank& outBank,
                                  std::string* errOut)
{
    const std::string text = readTextFile(path, errOut);
    if (text.empty() && errOut && !errOut->empty())
        return false;
    return parse(text, outBank, errOut);
}

} // namespace plugit::model
