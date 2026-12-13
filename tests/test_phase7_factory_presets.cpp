// Phase 7 Section B1 (tasks 7.11 - 7.20): Factory Preset Bank model layer.
// Pure model: spec defaults, .plugfactorybank codec, ordered container,
// validator codes, capture/apply, default-index semantics, caps and version
// refusal. No UI - the dialog work lands in B2.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "plugit/export/ExportValidator.h"
#include "plugit/model/ExposedParameterBindings.h"
#include "plugit/model/FactoryPresetCapture.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <string>

using namespace plugit::exporter;
using namespace plugit::model;
using namespace plugit::nodes;

namespace {

std::string readRepoFile(const std::string& relativePath)
{
    const std::filesystem::path p = std::filesystem::path(PLUGIT_REPO_ROOT) / relativePath;
    std::ifstream in(p, std::ios::binary);
    REQUIRE(in.good());
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

FactoryPresetSpec makeSpec(std::string id, std::string name, std::string category = "Init")
{
    FactoryPresetSpec spec;
    spec.id = std::move(id);
    spec.name = std::move(name);
    spec.category = std::move(category);
    return spec;
}

const FactoryPresetBankIssue* findCode(const std::vector<FactoryPresetBankIssue>& issues,
                                       FactoryPresetBankCode code)
{
    for (const auto& issue : issues) {
        if (issue.code == code)
            return &issue;
    }
    return nullptr;
}

void requireNamedCode(const FactoryPresetBankIssue& issue, const char* expectedName)
{
    REQUIRE(std::string(issue.codeName()) == expectedName);
    REQUIRE(std::string(issue.codeName()).rfind("FACTORY_PRESET_", 0) == 0);
    REQUIRE_FALSE(issue.message.empty());
}

} // namespace

// --------------------------------------------------------------------- 7.11 / 7.16

TEST_CASE("Phase 7: FactoryPresetSpec defaults and exported-preset semantics are locked (7.11, 7.16)",
          "[phase7][factory]")
{
    const FactoryPresetSpec spec;
    REQUIRE(spec.id.empty());
    REQUIRE(spec.name.empty());
    REQUIRE(spec.category == "Init"); // an Init preset is offered, never forced
    REQUIRE(spec.author == "Plugit Factory");
    REQUIRE(spec.order == 0);
    REQUIRE_FALSE(spec.isDefault);
    REQUIRE(spec.includeInExport);
    REQUIRE(spec.params.empty());
    REQUIRE(spec.widgets.empty());

    REQUIRE(kFactoryPresetBankVersion == 1);
    REQUIRE(std::string(kFactoryPresetBankSchema) == "plugit.factorybank");
    REQUIRE(std::string(kFactoryPresetBankExtension) == ".plugfactorybank");
    REQUIRE(kMaxFactoryPresets == 128);
    REQUIRE(kMaxFactoryBankBytes == 256u * 1024u);
    REQUIRE(kDefaultPresetIndexHostWins == -1);

    // 7.11 proof: the header compiles headlessly inside plugit_model and pulls
    // in no JUCE UI include.
    const std::string header = readRepoFile("src/model/include/plugit/model/FactoryPresetBank.h");
    REQUIRE(header.find("juce") == std::string::npos);
    REQUIRE(header.find("JUCE") == std::string::npos);
    REQUIRE(header.find("bankVersion") != std::string::npos);

    // 7.16 proof: the fixed-graph sentence lives in the header comment and in
    // docs/02 section 7 (the export dialog help button quotes this line).
    REQUIRE(header.find("one fixed graph") != std::string::npos);
    const std::string doc02 = readRepoFile("docs/02_EXPORT_ARCHITECTURE.md");
    REQUIRE(doc02.find("keeps one fixed graph, so a preset is parameter and widget state only")
            != std::string::npos);
}

// --------------------------------------------------------------------------- 7.12

TEST_CASE("Phase 7: .plugfactorybank codec round-trips byte-stably with defaults and unknown-key skip (7.12)",
          "[phase7][factory]")
{
    FactoryPresetBank bank;
    REQUIRE(bank.addPreset(makeSpec("p1", "Bass Foundation", "Bass")));
    REQUIRE(bank.addPreset(makeSpec("p2", "Saw Lead", "Lead")));
    REQUIRE(bank.addPreset(makeSpec("p3", "Glass Pad", "Texture")));
    REQUIRE(bank.addPreset(makeSpec("p4", "Init", "Init")));
    REQUIRE(bank.setDefaultPresetIndex(2));

    auto* p1 = bank.findMutableById("p1");
    REQUIRE(p1 != nullptr);
    p1->params.push_back(FactoryPresetParamValue{"cutoff", 0.25});
    p1->params.push_back(FactoryPresetParamValue{"resonance", 0.75});
    p1->widgets.push_back(FactoryPresetWidgetValue{42u, "mix", 0.5, {}, false});
    p1->widgets.push_back(FactoryPresetWidgetValue{43u, {}, 0.0, "saw lead", true});

    const std::string first = FactoryPresetBankCodec::serialize(bank);
    REQUIRE(first.find("\"schema\": \"plugit.factorybank\"") != std::string::npos);
    REQUIRE(first.find("\"bankVersion\": 1") != std::string::npos);

    std::string err;
    FactoryPresetBank loaded;
    REQUIRE(FactoryPresetBankCodec::parse(first, loaded, &err));
    REQUIRE(err.empty());
    const std::string second = FactoryPresetBankCodec::serialize(loaded);
    REQUIRE(first == second); // byte-stable round trip over the 4-preset fixture

    REQUIRE(loaded.size() == 4);
    REQUIRE(loaded.presets()[0].id == "p1");
    REQUIRE(loaded.presets()[0].name == "Bass Foundation");
    REQUIRE(loaded.presets()[0].category == "Bass");
    REQUIRE(loaded.presets()[0].order == 0);
    REQUIRE(loaded.presets()[0].params.size() == 2);
    REQUIRE(loaded.presets()[0].params[0].exposedId == "cutoff");
    REQUIRE(loaded.presets()[0].params[0].normalizedValue == 0.25);
    REQUIRE(loaded.presets()[0].widgets.size() == 2);
    REQUIRE(loaded.presets()[0].widgets[0].widgetId == 42u);
    REQUIRE_FALSE(loaded.presets()[0].widgets[0].hasTextValue);
    REQUIRE(loaded.presets()[0].widgets[1].hasTextValue);
    REQUIRE(loaded.presets()[0].widgets[1].textValue == "saw lead");
    REQUIRE(loaded.defaultPresetIndex() == 2);
    REQUIRE(loaded.presets()[2].isDefault);
    REQUIRE_FALSE(loaded.presets()[0].isDefault);

    // Missing keys fall back to their defaults instead of failing the read.
    const std::string minimal =
        R"({"schema":"plugit.factorybank","presets":[{"id":"only","name":"Only"}]})";
    FactoryPresetBank defaulted;
    REQUIRE(FactoryPresetBankCodec::parse(minimal, defaulted, &err));
    REQUIRE(defaulted.bankVersion() == kFactoryPresetBankVersion);
    REQUIRE(defaulted.defaultPresetIndex() == kDefaultPresetIndexHostWins);
    REQUIRE(defaulted.presets()[0].category == "Init");
    REQUIRE(defaulted.presets()[0].author == "Plugit Factory");
    REQUIRE(defaulted.presets()[0].includeInExport);
    REQUIRE_FALSE(defaulted.presets()[0].isDefault);
    REQUIRE(defaulted.presets()[0].params.empty());
    REQUIRE(defaulted.presets()[0].widgets.empty());

    // Forward compatibility: unknown keys at every level are skipped.
    auto root = nlohmann::json::parse(first);
    root["futureRootKey"] = {{"anything", 1}};
    root["presets"][0]["futurePresetKey"] = "skip me";
    root["presets"][0]["params"][0]["futureParamKey"] = true;
    root["presets"][0]["widgets"][0]["futureWidgetKey"] = 7;
    FactoryPresetBank future;
    REQUIRE(FactoryPresetBankCodec::parse(root.dump(2), future, &err));
    REQUIRE(FactoryPresetBankCodec::serialize(future) == first);

    // Disk round trip uses the same bytes.
    const auto path = std::filesystem::temp_directory_path() / "plugit_phase7_bank.plugfactorybank";
    REQUIRE(FactoryPresetBankCodec::save(bank, path, &err));
    FactoryPresetBank fromDisk;
    REQUIRE(FactoryPresetBankCodec::load(path, fromDisk, &err));
    REQUIRE(FactoryPresetBankCodec::serialize(fromDisk) == first);
    std::error_code ec;
    std::filesystem::remove(path, ec);
}

// --------------------------------------------------------------------------- 7.13

TEST_CASE("Phase 7: ordered factory bank preserves insertion order and lookups (7.13)",
          "[phase7][factory]")
{
    FactoryPresetBank bank;
    REQUIRE(bank.empty());
    REQUIRE(bank.findById("x") == nullptr);
    REQUIRE(bank.indexOfId("x") == -1);
    REQUIRE(bank.indexOfName("Nothing") == -1);
    REQUIRE(bank.categories().empty());
    REQUIRE(bank.presetsInCategory("Bass").empty());
    REQUIRE(FactoryPresetBankValidator::isValid(bank)); // an empty bank is valid

    REQUIRE(bank.addPreset(makeSpec("a", "Alpha", "Bass")));
    REQUIRE(bank.addPreset(makeSpec("b", "Beta", "Lead")));
    REQUIRE(bank.addPreset(makeSpec("c", "Alpha", "Bass"))); // duplicate names are legal

    REQUIRE(bank.size() == 3);
    REQUIRE(bank.presets()[0].id == "a");
    REQUIRE(bank.presets()[2].order == 2);
    REQUIRE(bank.indexOfId("c") == 2);
    REQUIRE(bank.indexOfName("Alpha") == 0); // first occurrence wins
    REQUIRE(bank.findById("b")->name == "Beta");

    const auto cats = bank.categories(); // first-appearance order
    REQUIRE(cats.size() == 2);
    REQUIRE(cats[0] == "Bass");
    REQUIRE(cats[1] == "Lead");
    REQUIRE(bank.presetsInCategory("Bass").size() == 2);
    REQUIRE(bank.presetsInCategory("Lead").size() == 1);

    // Reorder keeps the 0..n-1 order fields deterministic.
    REQUIRE(bank.movePreset("a", 2));
    REQUIRE(bank.presets()[0].id == "b");
    REQUIRE(bank.presets()[1].id == "c");
    REQUIRE(bank.presets()[2].id == "a");
    REQUIRE(bank.presets()[0].order == 0);
    REQUIRE(bank.presets()[1].order == 1);
    REQUIRE(bank.presets()[2].order == 2);

    REQUIRE(bank.renamePreset("b", "Gamma"));
    REQUIRE(bank.presets()[0].name == "Gamma");
    REQUIRE(bank.duplicatePreset("b", "b2", ""));
    REQUIRE(bank.findById("b2") != nullptr);
    REQUIRE(bank.findById("b2")->name == "Gamma Copy");
    REQUIRE(bank.size() == 4);

    // Every refusal reports why instead of failing silently.
    std::string err;
    REQUIRE_FALSE(bank.addPreset(makeSpec("b", "Duplicate"), &err));
    REQUIRE(err.find("Duplicate preset id") != std::string::npos);
    REQUIRE_FALSE(bank.duplicatePreset("b", "b2", "Again", &err));
    REQUIRE(bank.renamePreset("b2", "   ", &err) == false);
    REQUIRE_FALSE(bank.movePreset("missing", 0, &err));
    REQUIRE_FALSE(bank.removePreset("missing", &err));
    REQUIRE(bank.size() == 4);

    // Removing the default hands control back to the host.
    REQUIRE(bank.setDefault("a"));
    REQUIRE(bank.presets()[bank.indexOfId("a")].isDefault);
    REQUIRE(bank.removePreset("a"));
    REQUIRE(bank.size() == 3);
    REQUIRE(bank.defaultPresetIndex() == kDefaultPresetIndexHostWins);
    REQUIRE(bank.presets()[0].order == 0);
    REQUIRE(bank.presets()[2].order == 2);
}

// --------------------------------------------------------------------------- 7.14

TEST_CASE("Phase 7: every factory bank rejection returns one code and one message (7.14)",
          "[phase7][factory]")
{
    SECTION("empty name")
    {
        const auto issues = FactoryPresetBankValidator::validatePreset(makeSpec("x", "   "));
        REQUIRE(issues.size() == 1);
        REQUIRE(issues[0].code == FactoryPresetBankCode::NameEmpty);
        requireNamedCode(issues[0], "FACTORY_PRESET_NAME_EMPTY");
        REQUIRE(issues[0].presetId == "x");
    }

    SECTION("empty id")
    {
        FactoryPresetSpec spec;
        spec.name = "Named";
        const auto issues = FactoryPresetBankValidator::validatePreset(spec);
        REQUIRE(issues.size() == 1);
        REQUIRE(issues[0].code == FactoryPresetBankCode::IdEmpty);
        requireNamedCode(issues[0], "FACTORY_PRESET_ID_EMPTY");
    }

    SECTION("empty category")
    {
        const auto issues = FactoryPresetBankValidator::validatePreset(makeSpec("x", "Named", ""));
        REQUIRE(issues.size() == 1);
        REQUIRE(issues[0].code == FactoryPresetBankCode::CategoryEmpty);
        requireNamedCode(issues[0], "FACTORY_PRESET_CATEGORY_EMPTY");
    }

    SECTION("value out of range")
    {
        FactoryPresetSpec spec = makeSpec("x", "Named");
        spec.params.push_back(FactoryPresetParamValue{"cutoff", 1.5});
        const auto issues = FactoryPresetBankValidator::validatePreset(spec);
        REQUIRE(issues.size() == 1);
        REQUIRE(issues[0].code == FactoryPresetBankCode::ValueOutOfRange);
        requireNamedCode(issues[0], "FACTORY_PRESET_VALUE_OUT_OF_RANGE");
        REQUIRE(issues[0].message.find("cutoff") != std::string::npos);
        REQUIRE(issues[0].message.find("0..1") != std::string::npos);
    }

    SECTION("duplicate ids")
    {
        FactoryPresetBank bank;
        REQUIRE(bank.addPreset(makeSpec("a", "Alpha")));
        bank.presets().push_back(makeSpec("a", "Impostor"));
        const auto issues = FactoryPresetBankValidator::validate(bank);
        REQUIRE(issues.size() == 1);
        REQUIRE(issues[0].code == FactoryPresetBankCode::IdDuplicate);
        requireNamedCode(issues[0], "FACTORY_PRESET_ID_DUPLICATE");
        REQUIRE(issues[0].presetId == "a");
    }

    SECTION("more than 128 presets")
    {
        FactoryPresetBank bank;
        for (size_t i = 0; i <= kMaxFactoryPresets; ++i) {
            const std::string n = std::to_string(i);
            bank.presets().push_back(makeSpec("p" + n, "Preset " + n));
        }
        REQUIRE(bank.size() == kMaxFactoryPresets + 1);
        const auto issues = FactoryPresetBankValidator::validate(bank);
        REQUIRE(issues.size() == 1);
        REQUIRE(issues[0].code == FactoryPresetBankCode::TooManyPresets);
        requireNamedCode(issues[0], "FACTORY_PRESET_BANK_TOO_MANY_PRESETS");
        REQUIRE(issues[0].message.find("129") != std::string::npos);
        REQUIRE(issues[0].message.find("128") != std::string::npos);
    }

    SECTION("more than 256 KB serialized")
    {
        FactoryPresetBank bank;
        for (size_t i = 0; i < 120; ++i) {
            const std::string n = std::to_string(i);
            bank.presets().push_back(makeSpec("big" + n, std::string(3000, 'x'), "Bulk"));
        }
        const std::string serialized = FactoryPresetBankCodec::serialize(bank);
        REQUIRE(serialized.size() > kMaxFactoryBankBytes);
        const auto issues = FactoryPresetBankValidator::validate(bank);
        REQUIRE(issues.size() == 1);
        REQUIRE(issues[0].code == FactoryPresetBankCode::BankTooLarge);
        requireNamedCode(issues[0], "FACTORY_PRESET_BANK_TOO_LARGE");
        // The blocking warning carries the measured size and the cap.
        REQUIRE(issues[0].message.find(std::to_string(serialized.size())) != std::string::npos);
        REQUIRE(issues[0].message.find(std::to_string(kMaxFactoryBankBytes)) != std::string::npos);
        // ... plus the de-duplication hint.
        REQUIRE(issues[0].message.find("duplicate") != std::string::npos);
    }
}

// --------------------------------------------------------------------------- 7.17

TEST_CASE("Phase 7: capture stores manifest exposed ids and drops hidden params with one line (7.17)",
          "[phase7][factory]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    const uint64_t oscId = doc.addNode(reg, "osc.basic", 40.0f, 40.0f, false);
    REQUIRE(oscId != 0);

    auto addBoundWidget = [&](SceneWidgetKind kind, const char* param, int32_t slot, const char* label) {
        SceneWidgetModel w;
        w.kind = kind;
        w.label = label;
        w.binding.targetNodeId = oscId;
        w.binding.targetParamName = param;
        w.binding.dawSlotIndex = slot;
        w.binding.label = label;
        w.binding.minValue = 0.0f;
        w.binding.maxValue = 1.0f;
        w.binding.skew = 1.0f;
        return doc.addSceneWidget(std::move(w), false);
    };

    // 3 exposed parameters with explicit DAW slots ...
    REQUIRE(addBoundWidget(SceneWidgetKind::RotaryKnob, "level", 0, "Level") != 0);
    REQUIRE(addBoundWidget(SceneWidgetKind::VerticalSlider, "pulseWidth", 1, "Pulse Width") != 0);
    REQUIRE(addBoundWidget(SceneWidgetKind::ToggleButton, "waveform", 2, "Waveform") != 0);
    // ... and 2 hidden ones (no slot while explicit slots exist).
    REQUIRE(addBoundWidget(SceneWidgetKind::RotaryKnob, "freqHz", -1, "Base Freq") != 0);
    REQUIRE(addBoundWidget(SceneWidgetKind::HorizontalSlider, "fmAmount", -1, "FM Amount") != 0);

    FactoryPresetSpec preset;
    const auto report = captureFactoryPreset(doc, preset);

    REQUIRE(report.exposedCaptured == 3);
    REQUIRE(preset.params.size() == 3);
    REQUIRE(report.nonExposedDropped == 2);
    REQUIRE(report.lines.size() == 1); // exactly one summary line for the group
    REQUIRE(report.lines[0].find("2 non-exposed") != std::string::npos);
    REQUIRE(report.lines[0].find("freqHz") != std::string::npos);
    REQUIRE(report.lines[0].find("fmAmount") != std::string::npos);
    REQUIRE(report.widgetsCaptured == 2); // the hidden pair survives as widget state

    // The stored ids are exactly the ids ExportValidator / ManifestCodegen emit.
    ExportRequest request;
    request.outputDir = std::filesystem::temp_directory_path() / "plugit_phase7_bank_parity";
    const auto exportReport = ExportValidator::validate(doc, request);
    REQUIRE(exportReport.exposedParameters.size() == preset.params.size());
    for (size_t i = 0; i < preset.params.size(); ++i)
        REQUIRE(preset.params[i].exposedId == exportReport.exposedParameters[i].exposedParamId);

    // Hidden params never leak into the exported parameter list.
    REQUIRE(exportReport.exposedParameters.size() == 3);
}

// --------------------------------------------------------------------------- 7.15

TEST_CASE("Phase 7: capture and apply restore every front panel widget value (7.15)",
          "[phase7][factory]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    const uint64_t oscId = doc.addNode(reg, "osc.basic", 40.0f, 40.0f, false);
    const uint64_t satId = doc.addNode(reg, "fx.saturator", 320.0f, 40.0f, false);
    REQUIRE(oscId != 0);
    REQUIRE(satId != 0);

    SceneWidgetModel knob;
    knob.kind = SceneWidgetKind::RotaryKnob;
    knob.label = "Drive";
    knob.binding.targetNodeId = satId;
    knob.binding.targetParamName = "drive";
    knob.binding.dawSlotIndex = 0;
    knob.binding.label = "Drive";
    knob.binding.minValue = 1.0f;
    knob.binding.maxValue = 20.0f;
    knob.binding.skew = 1.0f;
    const uint64_t knobId = doc.addSceneWidget(std::move(knob), false);
    REQUIRE(knobId != 0);

    SceneWidgetModel toggle;
    toggle.kind = SceneWidgetKind::ToggleButton;
    toggle.label = "Wave Switch";
    toggle.binding.targetNodeId = oscId;
    toggle.binding.targetParamName = "waveform";
    toggle.binding.dawSlotIndex = -1; // hidden: captured as widget state
    const uint64_t toggleId = doc.addSceneWidget(std::move(toggle), false);
    REQUIRE(toggleId != 0);

    SceneWidgetModel slider;
    slider.kind = SceneWidgetKind::VerticalSlider;
    slider.label = "Level";
    slider.binding.targetNodeId = oscId;
    slider.binding.targetParamName = "level";
    slider.binding.dawSlotIndex = -1;
    const uint64_t sliderId = doc.addSceneWidget(std::move(slider), false);
    REQUIRE(sliderId != 0);

    SceneWidgetModel text;
    text.kind = SceneWidgetKind::TextInput;
    text.label = "INIT PATCH";
    const uint64_t textId = doc.addSceneWidget(std::move(text), false);
    REQUIRE(textId != 0);

    REQUIRE(doc.setNodeParam(satId, "drive", 12.5f, false));
    REQUIRE(doc.setNodeParam(oscId, "waveform", 2.0f, false));
    REQUIRE(doc.setNodeParam(oscId, "level", 0.65f, false));

    FactoryPresetSpec preset;
    const auto capture = captureFactoryPreset(doc, preset);
    REQUIRE(capture.exposedCaptured == 1);
    REQUIRE(preset.params.size() == 1);
    REQUIRE(preset.params[0].exposedId == "Drive");
    REQUIRE(capture.widgetsCaptured == 3);
    REQUIRE(preset.widgets.size() == 3);
    REQUIRE(capture.nonExposedDropped == 2); // waveform + level are hidden
    REQUIRE(capture.lines.size() == 1);      // ... explained in one line
    REQUIRE(preset.params[0].normalizedValue
            == Catch::Approx((12.5f - 1.0f) / 19.0f).margin(1.0e-5));

    // Warp the whole front panel, then recall the preset.
    REQUIRE(doc.setNodeParam(satId, "drive", 2.0f, false));
    REQUIRE(doc.setNodeParam(oscId, "waveform", 0.0f, false));
    REQUIRE(doc.setNodeParam(oscId, "level", 0.1f, false));
    doc.scene().findWidget(textId)->label = "CHANGED";

    const auto apply = applyFactoryPreset(preset, doc);
    REQUIRE(apply.allApplied());
    REQUIRE(apply.paramsApplied == 1);
    REQUIRE(apply.widgetsApplied == 3);
    REQUIRE(apply.paramsMissing == 0);
    REQUIRE(apply.widgetsMissing == 0);

    REQUIRE(doc.findNodeRecursive(satId)->params.at("drive") == Catch::Approx(12.5f).margin(1.0e-3));
    REQUIRE(doc.findNodeRecursive(oscId)->params.at("waveform") == Catch::Approx(2.0f));
    REQUIRE(doc.findNodeRecursive(oscId)->params.at("level") == Catch::Approx(0.65f).margin(1.0e-5));
    REQUIRE(doc.scene().findWidget(textId)->label == "INIT PATCH");

    SECTION("missing ids are reported instead of guessed")
    {
        FactoryPresetSpec stale;
        stale.params.push_back(FactoryPresetParamValue{"NoSuchParam", 0.5});
        stale.widgets.push_back(FactoryPresetWidgetValue{999999u, "level", 0.5, {}, false});
        const auto report = applyFactoryPreset(stale, doc);
        REQUIRE(report.paramsMissing == 1);
        REQUIRE(report.widgetsMissing == 1);
        REQUIRE(report.paramsApplied == 0);
        REQUIRE(report.widgetsApplied == 0);
        REQUIRE_FALSE(report.allApplied());
    }
}

// --------------------------------------------------------------------------- 7.18

TEST_CASE("Phase 7: default index supports host-wins, first preset and explicit index (7.18)",
          "[phase7][factory]")
{
    FactoryPresetBank bank;
    REQUIRE(bank.addPreset(makeSpec("init", "Init")));
    REQUIRE(bank.addPreset(makeSpec("bass", "Deep Bass", "Bass")));
    REQUIRE(bank.addPreset(makeSpec("lead", "Saw Lead", "Lead")));

    // -1: host state wins, no preset is forced.
    REQUIRE(bank.setDefaultPresetIndex(kDefaultPresetIndexHostWins));
    REQUIRE(bank.defaultPresetIndex() == -1);
    for (const auto& p : bank.presets())
        REQUIRE_FALSE(p.isDefault);
    REQUIRE(FactoryPresetBankValidator::isValid(bank));

    // 0: the first preset is the default.
    REQUIRE(bank.setDefaultPresetIndex(kDefaultPresetIndexFirstPreset));
    REQUIRE(bank.presets()[0].isDefault);
    REQUIRE_FALSE(bank.presets()[1].isDefault);
    REQUIRE_FALSE(bank.presets()[2].isDefault);

    // An explicit index marks exactly that preset.
    REQUIRE(bank.setDefaultPresetIndex(2));
    REQUIRE(bank.presets()[2].isDefault);
    REQUIRE_FALSE(bank.presets()[0].isDefault);

    // Out of range refuses with a readable message.
    std::string err;
    REQUIRE_FALSE(bank.setDefaultPresetIndex(3, &err));
    REQUIRE(err.find("3") != std::string::npos);
    REQUIRE(bank.defaultPresetIndex() == 2);

    // setDefault by id, and the choice survives the codec.
    REQUIRE(bank.setDefault("bass"));
    REQUIRE(bank.defaultPresetIndex() == 1);
    const auto text = FactoryPresetBankCodec::serialize(bank);
    FactoryPresetBank loaded;
    REQUIRE(FactoryPresetBankCodec::parse(text, loaded, &err));
    REQUIRE(loaded.defaultPresetIndex() == 1);
    REQUIRE(loaded.presets()[1].isDefault);
    REQUIRE_FALSE(loaded.presets()[0].isDefault);

    // Removing the default hands control back to the host.
    REQUIRE(bank.removePreset("bass"));
    REQUIRE(bank.defaultPresetIndex() == kDefaultPresetIndexHostWins);
    REQUIRE_FALSE(bank.presets()[0].isDefault);

    // The validator agrees when a caller bypasses the container API.
    bank.presets().pop_back(); // [init]
    REQUIRE(bank.setDefaultPresetIndex(0));
    bank.presets().pop_back(); // empty bank, default still points at 0
    const auto issues = FactoryPresetBankValidator::validate(bank);
    const auto* issue = findCode(issues, FactoryPresetBankCode::DefaultIndexOutOfRange);
    REQUIRE(issue != nullptr);
    requireNamedCode(*issue, "FACTORY_PRESET_BANK_DEFAULT_INDEX_OUT_OF_RANGE");
    REQUIRE(issue->message.find("Default preset index 0") != std::string::npos);
}

// --------------------------------------------------------------------------- 7.19

TEST_CASE("Phase 7: bank caps enforce 128 presets and 256 KB with the measured size (7.19)",
          "[phase7][factory]")
{
    FactoryPresetBank fits;
    for (size_t i = 0; i < kMaxFactoryPresets; ++i) {
        const std::string n = std::to_string(i);
        REQUIRE(fits.addPreset(makeSpec("p" + n, "Preset " + n)));
    }
    REQUIRE(fits.size() == kMaxFactoryPresets);
    REQUIRE(FactoryPresetBankValidator::firstIssue(fits).ok());

    // addPreset refuses the 129th with a message naming the cap.
    std::string err;
    REQUIRE_FALSE(fits.addPreset(makeSpec("overflow", "Overflow"), &err));
    REQUIRE(err.find("128") != std::string::npos);

    // The validator still reports the cap when a caller bypasses addPreset.
    fits.presets().push_back(makeSpec("sneaky", "Sneaky"));
    const auto tooMany = FactoryPresetBankValidator::validate(fits);
    REQUIRE(tooMany.size() == 1);
    const auto* many = findCode(tooMany, FactoryPresetBankCode::TooManyPresets);
    REQUIRE(many != nullptr);
    REQUIRE(many->message.find("129") != std::string::npos);
    REQUIRE(many->message.find("128") != std::string::npos);

    // Oversized bank: the blocking message carries the measured byte count,
    // the cap and the de-duplication hint the dialog shows.
    FactoryPresetBank big;
    for (size_t i = 0; i < 120; ++i) {
        const std::string n = std::to_string(i);
        big.presets().push_back(makeSpec("big" + n, std::string(3000, 'x'), "Bulk"));
    }
    const std::string serialized = FactoryPresetBankCodec::serialize(big);
    REQUIRE(serialized.size() > kMaxFactoryBankBytes);
    const auto issues = FactoryPresetBankValidator::validate(big);
    REQUIRE(issues.size() == 1);
    const auto* large = findCode(issues, FactoryPresetBankCode::BankTooLarge);
    REQUIRE(large != nullptr);
    requireNamedCode(*large, "FACTORY_PRESET_BANK_TOO_LARGE");
    REQUIRE(large->message.find(std::to_string(serialized.size())) != std::string::npos);
    REQUIRE(large->message.find(std::to_string(kMaxFactoryBankBytes)) != std::string::npos);
    REQUIRE(large->message.find("duplicate") != std::string::npos);
}

// --------------------------------------------------------------------------- 7.20

TEST_CASE("Phase 7: a future bankVersion is refused with a clear message (7.20)",
          "[phase7][factory]")
{
    FactoryPresetBank bank;
    std::string err;

    const std::string v99 =
        R"({"schema":"plugit.factorybank","bankVersion":99,"presets":[]})";
    REQUIRE_FALSE(FactoryPresetBankCodec::parse(v99, bank, &err));
    REQUIRE(err.find("FACTORY_PRESET_BANK_VERSION_UNSUPPORTED") != std::string::npos);
    REQUIRE(err.find("99") != std::string::npos);
    REQUIRE(err.find("version 1") != std::string::npos); // says what this build reads
    REQUIRE(bank.empty());                               // nothing half-loaded

    // v1 reads cleanly; the migration hook is reserved for kFactoryPresetBankVersion > 1.
    REQUIRE(kFactoryPresetBankVersion == 1);
    const std::string v1 = R"({"schema":"plugit.factorybank","bankVersion":1,"presets":[]})";
    REQUIRE(FactoryPresetBankCodec::parse(v1, bank, &err));
    REQUIRE(bank.bankVersion() == 1);

    // Wrong schema and malformed JSON get their own codes, one message each.
    const std::string wrongSchema = R"({"schema":"someone.else","bankVersion":1,"presets":[]})";
    REQUIRE_FALSE(FactoryPresetBankCodec::parse(wrongSchema, bank, &err));
    REQUIRE(err.find("FACTORY_PRESET_BANK_SCHEMA_MISMATCH") != std::string::npos);

    REQUIRE_FALSE(FactoryPresetBankCodec::parse("{ this is not json", bank, &err));
    REQUIRE(err.find("FACTORY_PRESET_BANK_MALFORMED") != std::string::npos);

    REQUIRE_FALSE(FactoryPresetBankCodec::parse(R"({"bankVersion":1,"presets":[]})", bank, &err));
    REQUIRE(err.find("FACTORY_PRESET_BANK_SCHEMA_MISMATCH") != std::string::npos);
}
