// Phase 7 Section B2 (tasks 7.26 - 7.37): project persistence, undo, stale
// detection, bulk import, codegen and the export validator gate.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "plugit/export/ExportValidator.h"
#include "plugit/export/ManifestCodegen.h"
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

std::string readFile(const std::filesystem::path& p)
{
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

// Two exposed knobs on one oscillator, so capture and codegen both have work.
PatchDocument makePatch(NodeRegistry& reg)
{
    PatchDocument doc;
    const uint64_t oscId = doc.addNode(reg, "osc.basic", 40.0f, 40.0f, false);
    REQUIRE(oscId != 0);
    const uint64_t outId = doc.addNode(reg, "core.audio_out", 500.0f, 40.0f, false);
    REQUIRE(outId != 0);
    REQUIRE(doc.addCable(plugit::core::SignalType::Audio, oscId, 0, outId, 0, false) != 0);

    auto addKnob = [&](const char* param, const char* exposedId, int32_t slot, float minV, float maxV) {
        SceneWidgetModel w;
        w.kind = SceneWidgetKind::RotaryKnob;
        w.label = exposedId;
        w.binding.targetNodeId = oscId;
        w.binding.targetParamName = param;
        w.binding.exposedParamId = exposedId;
        w.binding.dawSlotIndex = slot;
        w.binding.label = exposedId;
        w.binding.minValue = minV;
        w.binding.maxValue = maxV;
        w.binding.skew = 1.0f;
        REQUIRE(doc.addSceneWidget(std::move(w), false) != 0);
    };
    addKnob("level", "Level", 0, 0.0f, 1.0f);
    addKnob("pulseWidth", "Pulse Width", 1, 0.0f, 1.0f);
    return doc;
}

} // namespace

// --------------------------------------------------------------------------- 7.26 / 7.27

TEST_CASE("Phase 7: factory bank persists in the project and every edit is one undo step (7.26, 7.27)",
          "[phase7][factory]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    PatchDocument doc = makePatch(reg);

    FactoryPresetBank bank;
    REQUIRE(bank.addPreset(makeSpec("p1", "Bass", "Bass")));
    REQUIRE(bank.addPreset(makeSpec("p2", "Lead", "Lead")));
    REQUIRE(bank.setDefaultPresetIndex(1));

    doc.setExportFactoryBank(bank, false);
    const auto json = doc.toJson();
    REQUIRE(json.contains("exportFactoryBank"));
    REQUIRE(json["exportFactoryBank"]["presets"].size() == 2);
    REQUIRE(json["exportFactoryBank"]["defaultPresetIndex"] == 1);

    PatchDocument reloaded;
    REQUIRE(reloaded.fromJson(json, reg));
    REQUIRE(reloaded.exportFactoryBank().size() == 2);
    REQUIRE(reloaded.exportFactoryBank().presets()[1].name == "Lead");
    REQUIRE(reloaded.exportFactoryBank().defaultPresetIndex() == 1);

    // Absent bank: an older project loads with an empty bank.
    auto noBank = json;
    noBank.erase("exportFactoryBank");
    PatchDocument legacy;
    REQUIRE(legacy.fromJson(noBank, reg));
    REQUIRE(legacy.exportFactoryBank().empty());

    SECTION("undo restores the previous bank exactly")
    {
        PatchDocument editDoc = makePatch(reg);
        editDoc.setExportFactoryBank(bank, false);
        editDoc.clearHistory();

        auto edited = editDoc.exportFactoryBank();
        REQUIRE(edited.renamePreset("p1", "Renamed"));
        editDoc.setExportFactoryBank(edited, true);
        REQUIRE(editDoc.exportFactoryBank().presets()[0].name == "Renamed");
        REQUIRE(editDoc.canUndo());

        REQUIRE(editDoc.undo(reg));
        REQUIRE(editDoc.exportFactoryBank().size() == 2);
        REQUIRE(editDoc.exportFactoryBank().presets()[0].name == "Bass");
        REQUIRE(editDoc.exportFactoryBank().defaultPresetIndex() == 1);

        REQUIRE(editDoc.redo(reg));
        REQUIRE(editDoc.exportFactoryBank().presets()[0].name == "Renamed");
    }
}

// --------------------------------------------------------------------------- 7.28

TEST_CASE("Phase 7: stale exposed ids are reported and dropped without touching live rows (7.28)",
          "[phase7][factory]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    PatchDocument doc = makePatch(reg);

    FactoryPresetSpec preset = makeSpec("p1", "Bass", "Bass");
    REQUIRE(captureFactoryPreset(doc, preset).exposedCaptured == 2);
    REQUIRE(preset.params.size() == 2);

    FactoryPresetBank bank;
    REQUIRE(bank.addPreset(preset));

    auto stale = findStaleFactoryPresetValues(bank, doc);
    REQUIRE_FALSE(stale.any());
    REQUIRE(stale.presetIds.empty());

    // The exposed id disappears from the graph: the row must report it.
    bank.presets()[0].params.push_back(FactoryPresetParamValue{"RemovedParam", 0.5});
    stale = findStaleFactoryPresetValues(bank, doc);
    REQUIRE(stale.any());
    REQUIRE(stale.staleParamValues == 1);
    REQUIRE(stale.staleExposedIds.size() == 1);
    REQUIRE(stale.staleExposedIds[0] == "RemovedParam");
    REQUIRE(stale.presetIds.size() == 1);
    REQUIRE(stale.presetIds[0] == "p1");

    const size_t dropped = dropStaleFactoryPresetValues(bank, doc);
    REQUIRE(dropped == 1);
    REQUIRE(bank.presets()[0].params.size() == 2); // the live rows stay
    REQUIRE_FALSE(findStaleFactoryPresetValues(bank, doc).any());

    // A widget that no longer exists is stale too.
    bank.presets()[0].widgets.push_back(FactoryPresetWidgetValue{999999u, "level", 0.5, {}, false});
    REQUIRE(findStaleFactoryPresetValues(bank, doc).staleWidgetValues == 1);
    REQUIRE(dropStaleFactoryPresetValues(bank, doc) == 1);
    REQUIRE(bank.presets()[0].widgets.empty());
}

// --------------------------------------------------------------------------- 7.29

TEST_CASE("Phase 7: folder import keeps order, skips duplicates and reports every skip (7.29)",
          "[phase7][factory]")
{
    const auto folder = std::filesystem::temp_directory_path() / "plugit_phase7_import";
    std::error_code ec;
    std::filesystem::remove_all(folder, ec);
    std::filesystem::create_directories(folder, ec);

    auto writeFile = [&](const std::string& name, const std::string& content) {
        std::ofstream out(folder / name, std::ios::binary | std::ios::trunc);
        out << content;
    };

    auto single = [](const std::string& id, const std::string& name) {
        nlohmann::json j{{"schema", "plugit.factorypreset"}, {"id", id}, {"name", name},
                         {"category", "Imported"}};
        j["params"] = nlohmann::json::array({{{"exposedId", "Level"}, {"normalizedValue", 0.5}}});
        return j.dump(2);
    };

    writeFile("01.plugpreset", single("i1", "One"));
    writeFile("02.plugpreset", single("i2", "Two"));
    writeFile("03.plugmprst", single("i3", "Three"));
    writeFile("04.plugpreset", single("i4", "Four"));
    writeFile("05.plugpreset", single("i5", "Five"));
    writeFile("06.plugpreset", single("i6", "One"));   // duplicate name
    writeFile("07.txt", single("i7", "Ignored"));      // unsupported extension
    writeFile("08.plugpreset", "{ not json");          // malformed

    FactoryPresetBank bank;
    const auto report = importFactoryPresetsFromFolder(folder, bank);

    REQUIRE(report.filesRead == 7);   // the .txt file is not read
    REQUIRE(report.imported == 5);
    REQUIRE(report.skipped == 2);
    REQUIRE(bank.size() == 5);
    REQUIRE(bank.presets()[0].name == "One"); // folder order preserved
    REQUIRE(bank.presets()[4].name == "Five");
    REQUIRE(report.lines.size() == 2);
    REQUIRE(report.lines[0].find("already exists") != std::string::npos);

    // Two files may carry the same id under different names: the second is
    // renumbered instead of failing the folder.
    const auto folder2 = folder / "ids";
    std::filesystem::create_directories(folder2, ec);
    {
        std::ofstream out(folder2 / "a.plugpreset");
        out << single("same", "Alpha");
    }
    {
        std::ofstream out(folder2 / "b.plugpreset");
        out << single("same", "Beta");
    }
    FactoryPresetBank second;
    const auto report2 = importFactoryPresetsFromFolder(folder2, second);
    REQUIRE(report2.imported == 2);
    REQUIRE(second.size() == 2);
    REQUIRE(second.presets()[1].id != second.presets()[0].id);

    std::filesystem::remove_all(folder, ec);
}

// --------------------------------------------------------------------------- 7.31 - 7.33

TEST_CASE("Phase 7: the manifest bakes the bank with constants, escaping and no paths (7.31, 7.32, 7.33)",
          "[phase7][factory]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    PatchDocument doc = makePatch(reg);

    FactoryPresetSpec p1 = makeSpec("p1", "Bass \\ \"Quoted\"", "Bass");
    REQUIRE(captureFactoryPreset(doc, p1).exposedCaptured == 2);
    FactoryPresetSpec p2 = makeSpec("p2", "Init", "Init");
    REQUIRE(captureFactoryPreset(doc, p2).exposedCaptured == 2);

    FactoryPresetBank bank;
    REQUIRE(bank.addPreset(p1));
    REQUIRE(bank.addPreset(p2));
    REQUIRE(bank.setDefaultPresetIndex(1));

    doc.setExportFactoryBank(bank, false);

    ExportRequest request;
    request.outputDir = std::filesystem::temp_directory_path() / "plugit_phase7_codegen";
    const auto report = ExportValidator::validate(doc, request);
    REQUIRE(report.valid);
    REQUIRE(report.factoryBank.size() == 2);

    const std::string header = ManifestCodegen::renderManifestHeader(report);
    REQUIRE(header.find("kFactoryPresets") != std::string::npos);
    REQUIRE(header.find("kFactoryPresetCount = 2") != std::string::npos);
    REQUIRE(header.find("kDefaultFactoryPresetIndex = 1") != std::string::npos);
    REQUIRE(header.find("kFactoryPresetHasBank = true") != std::string::npos);
    REQUIRE(header.find("kFactoryPresetParams_0") != std::string::npos);
    // Escaping: the raw quote / backslash never leaks into the C++ literal.
    REQUIRE(header.find("Bass \\\\ \\\"Quoted\\\"") != std::string::npos);
    REQUIRE(header.find(":\\") == std::string::npos); // no absolute path
    REQUIRE(header.find("Bass") != std::string::npos);

    // Empty bank: the header still compiles.
    PatchDocument emptyDoc = makePatch(reg);
    const auto emptyReport = ExportValidator::validate(emptyDoc, request);
    const std::string emptyHeader = ManifestCodegen::renderManifestHeader(emptyReport);
    REQUIRE(emptyHeader.find("kFactoryPresetCount = 0") != std::string::npos);
    REQUIRE(emptyHeader.find("kFactoryPresetHasBank = false") != std::string::npos);
    REQUIRE(emptyHeader.find("kDefaultFactoryPresetIndex = -1") != std::string::npos);
}

// --------------------------------------------------------------------------- 7.35 / 7.36

TEST_CASE("Phase 7: the embedded patch carries no bank and excluded presets never reach codegen (7.35, 7.36)",
          "[phase7][factory]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    PatchDocument doc = makePatch(reg);

    FactoryPresetSpec kept = makeSpec("keep", "Keep Me", "Bass");
    REQUIRE(captureFactoryPreset(doc, kept).exposedCaptured == 2);
    FactoryPresetSpec excluded = makeSpec("skip", "Skip Me", "Bass");
    excluded.includeInExport = false;

    FactoryPresetBank bank;
    REQUIRE(bank.addPreset(kept));
    REQUIRE(bank.addPreset(excluded));
    doc.setExportFactoryBank(bank, false);

    ExportRequest request;
    request.outputDir = std::filesystem::temp_directory_path() / "plugit_phase7_embed";
    request.generateCiWorkflow = false;
    const auto report = ExportValidator::validate(doc, request);
    REQUIRE(report.valid);
    REQUIRE(report.factoryBank.size() == 1); // 7.36: only Include in Export
    REQUIRE(report.factoryBank.presets()[0].id == "keep");

    const auto generated = ManifestCodegen::generate(doc, report, request);
    REQUIRE(generated.success);

    const std::string patchData = readFile(generated.patchDataPath);
    REQUIRE(patchData.find("exportFactoryBank") == std::string::npos); // 7.35
    REQUIRE(patchData.find("Skip Me") == std::string::npos);

    const std::string manifest = readFile(generated.manifestHeaderPath);
    REQUIRE(manifest.find("Keep Me") != std::string::npos);
    REQUIRE(manifest.find("Skip Me") == std::string::npos);

    std::error_code ec;
    std::filesystem::remove_all(request.outputDir, ec);
}

// --------------------------------------------------------------------------- 7.34

TEST_CASE("Phase 7: an oversized manifest fails before CMake and leaves no staging directory (7.34)",
          "[phase7][factory]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    PatchDocument doc = makePatch(reg);

    // Build the report directly: the 256 KB bank cap normally stops a bank this
    // big first, so this test proves the codegen guard is a real second fence.
    ExportValidationReport report;
    report.valid = true;
    report.pluginSlug = "phase7_oversize";
    report.resolvedConfig = doc.exportConfig();
    report.exposedParameters = collectExposedParameterBindings(doc).parameters;
    for (size_t i = 0; i < kMaxFactoryPresets; ++i) {
        FactoryPresetSpec spec = makeSpec("p" + std::to_string(i), "Preset " + std::to_string(i));
        for (size_t v = 0; v < 400; ++v)
            spec.params.push_back({std::string(40, 'a' + static_cast<char>(v % 26)) + std::to_string(v), 0.5});
        report.factoryBank.presets().push_back(std::move(spec));
    }

    ExportRequest request;
    request.outputDir = std::filesystem::temp_directory_path() / "plugit_phase7_oversize";
    request.generateCiWorkflow = false;
    std::error_code ec;
    std::filesystem::remove_all(request.outputDir, ec);

    const auto generated = ManifestCodegen::generate(doc, report, request);
    REQUIRE_FALSE(generated.success);
    REQUIRE(generated.errorMessage.find("ExportManifest.h") != std::string::npos);
    REQUIRE(generated.errorMessage.find("cap") != std::string::npos);

    const auto staging = request.outputDir / report.pluginSlug / "build_src";
    REQUIRE_FALSE(std::filesystem::exists(staging));
    std::filesystem::remove_all(request.outputDir, ec);
}
