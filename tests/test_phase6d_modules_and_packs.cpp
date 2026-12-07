#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "AllocGuard.h"
#include "plugit/model/FactoryModuleLibrary6B.h"
#include "plugit/model/ModulePackager.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace plugit::core;
using namespace plugit::model;
using namespace plugit::nodes;

TEST_CASE("Phase 6D Packs: All 64 factory modules across 8 curated packs instantiate, compile & run audio-cleanly", "[phase6d][factory][packs]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    const auto& specs = FactoryModuleLibrary6B::allSpecs();
    const auto& packs = FactoryModuleLibrary6B::allPacks();
    REQUIRE(specs.size() >= 64);
    REQUIRE(packs.size() == 8);

    size_t packModuleTotal = 0;
    for (const auto& pk : packs) {
        REQUIRE_FALSE(pk.packId.empty());
        REQUIRE_FALSE(pk.packName.empty());
        REQUIRE(pk.moduleIds.size() == 8);
        packModuleTotal += pk.moduleIds.size();
    }
    REQUIRE(packModuleTotal == 64);

    for (const auto& sp : specs) {
        INFO("Testing factory module: " << sp.id);
        const auto entry = FactoryModuleLibrary6B::buildModuleEntry(sp.id, reg);
        REQUIRE(entry.meta.id == sp.id);
        REQUIRE(entry.meta.widthHp >= 6);
        REQUIRE(entry.meta.accentColorArgb != 0);

        PatchDocument doc;
        doc.clear(false);
        const uint64_t modId = ModulePackager::instantiatePackagedModule(doc, reg, entry, 140.0f, 120.0f, false);
        REQUIRE(modId != 0);

        const uint64_t outId = doc.addNode(reg, "core.audio_out", 460.0f, 120.0f, false);
        if (const auto* nm = doc.findNode(modId); nm && nm->processor) {
            uint32_t ptIdx = 0;
            for (const auto& pt : nm->processor->getPorts()) {
                if (pt.isOutput && pt.type == SignalType::Audio) {
                    (void)doc.addCable(SignalType::Audio, modId, ptIdx, outId, 0, false);
                    break;
                }
                ++ptIdx;
            }
        }

        auto compiled = doc.compile(48000.0, 64, reg);
        REQUIRE(compiled.success);
        REQUIRE(compiled.tape != nullptr);

        std::vector<float> l(64, 0.0f), r(64, 0.0f);
        std::vector<MidiEvent> midi;
        midi.push_back(MidiEvent{0x90, 60, 100, 0});
        ProcessContext ctx{};
        ctx.sampleRate = 48000.0;
        ctx.numSamples = 64;
        ctx.hostAudioOutLeft = l.data();
        ctx.hostAudioOutRight = r.data();
        ctx.hostMidiIn = midi;
        compiled.tape->executeSubBlock(ctx);
        for (float s : l) REQUIRE(std::isfinite(s));
        for (float s : r) REQUIRE(std::isfinite(s));
    }
}

TEST_CASE("Phase 6D Archives: Export 8 packs + 192 presets, checksum verification & tamper detection", "[phase6d][pack][export]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    const auto tmpDir = std::filesystem::temp_directory_path() / "plugit_6d_full_export";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);

    REQUIRE(FactoryModuleLibrary6B::exportFactoryLibraryToDirectory(tmpDir, reg));
    REQUIRE(std::filesystem::exists(tmpDir / "PlugitStudioProMaster.plugmodpack"));

    int mprstCount = 0;
    int plugmodCount = 0;
    for (const auto& de : std::filesystem::recursive_directory_iterator(tmpDir, ec)) {
        if (!de.is_regular_file()) continue;
        const auto ext = de.path().extension().string();
        if (ext == ".plugmprst") ++mprstCount;
        else if (ext == ".plugmod") ++plugmodCount;
    }
    REQUIRE(plugmodCount == 64);
    REQUIRE(mprstCount == 64 * 4);

    // Pack load + FNV-1a tamper check
    const auto packPath = tmpDir / "plugit_pack_synths.plugmodpack";
    const auto altPath = tmpDir / "Synths and Vintage Keys" / "Synths and Vintage Keys.plugmodpack";
    const auto targetPack = std::filesystem::exists(packPath) ? packPath : altPath;
    if (std::filesystem::exists(targetPack)) {
        ModulePackBundle bundle;
        REQUIRE(ModulePackager::loadModulePack(targetPack, bundle));
        REQUIRE(bundle.modules.size() == 8);

        std::ifstream ifs(targetPack);
        std::string raw((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        ifs.close();
        auto tampered = nlohmann::json::parse(raw);
        tampered["integrityHash"] = 0x12345678ULL;
        const auto badPath = tmpDir / "tampered.plugmodpack";
        std::ofstream ofs(badPath);
        ofs << tampered.dump();
        ofs.close();

        ModulePackBundle badBundle;
        std::string err;
        REQUIRE_FALSE(ModulePackager::loadModulePack(badPath, badBundle, &err));
        REQUIRE_FALSE(err.empty());
    }

    std::filesystem::remove_all(tmpDir, ec);
}

TEST_CASE("Phase 6D Morph: Extended .plugmprst captures nested subgraph params, morphs linearly & respects Padlocks", "[phase6d][mprst][morph]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    doc.clear(false);
    const auto entry = FactoryModuleLibrary6B::buildModuleEntry("fac_poly_sub", reg);
    const uint64_t modId = ModulePackager::instantiatePackagedModule(doc, reg, entry, 100.0f, 100.0f, false);
    REQUIRE(modId != 0);

    auto* nm = doc.findNode(modId);
    REQUIRE(nm != nullptr);
    REQUIRE(nm->subgraph != nullptr);
    REQUIRE_FALSE(nm->subgraph->nodes().empty());

    // Capture Preset A
    const auto tmpDir = std::filesystem::temp_directory_path() / "plugit_6d_morph_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir, ec);

    // Pick a top-level param & a nested subgraph param to vary between Preset A and Preset B
    const auto childId = nm->subgraph->nodes().front().id;
    std::string childKey;
    if (nm->subgraph->nodes().front().processor && !nm->subgraph->nodes().front().processor->getParameters().empty())
        childKey = nm->subgraph->nodes().front().processor->getParameters().front().id;

    nm->params["voices"] = 4.0f;
    if (!childKey.empty())
        nm->subgraph->setNodeParam(childId, childKey, 0.20f, false);
    const auto presetAPath = tmpDir / "PresetA.plugmprst";
    REQUIRE(ModulePackager::saveModulePresetExtended(*nm, "Preset A", "Tester", presetAPath));

    nm->params["voices"] = 12.0f;
    if (!childKey.empty())
        nm->subgraph->setNodeParam(childId, childKey, 0.80f, false);
    const auto presetBPath = tmpDir / "PresetB.plugmprst";
    REQUIRE(ModulePackager::saveModulePresetExtended(*nm, "Preset B", "Tester", presetBPath));

    ModulePresetArchive pa, pb;
    REQUIRE(ModulePackager::loadModulePreset(presetAPath, pa));
    REQUIRE(ModulePackager::loadModulePreset(presetBPath, pb));

    // Lock "voices" -> Padlock must protect it from morph overwrite!
    nm->params["voices"] = 6.0f;
    nm->lockedParams.push_back("voices");

    REQUIRE(ModulePackager::morphModulePresets(doc, modId, pa, pb, 0.5f, true));
    REQUIRE(nm->params["voices"] == Catch::Approx(6.0f));
    if (!childKey.empty()) {
        const auto cit = nm->subgraph->nodes().front().params.find(childKey);
        REQUIRE(cit != nm->subgraph->nodes().front().params.end());
        REQUIRE(cit->second == Catch::Approx(0.50f).margin(1.0e-3f));
    }

    // Unlock and apply B cleanly
    nm->lockedParams.clear();
    REQUIRE(ModulePackager::applyModulePreset(doc, modId, pb, true));
    REQUIRE(nm->params["voices"] == Catch::Approx(12.0f));
    if (!childKey.empty())
        REQUIRE(nm->subgraph->nodes().front().params.at(childKey) == Catch::Approx(0.80f).margin(1.0e-3f));

    std::filesystem::remove_all(tmpDir, ec);
}

TEST_CASE("Phase 6D Assets, Device Presets, 2D States XY Morph & Per-Project Fold State", "[phase6d][assets][devpreset][states]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    const auto tmpDir = std::filesystem::temp_directory_path() / "plugit_6d_assets_devpreset";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir, ec);

    // 1. Asset collection across nested subgraph
    const auto fakeWav = tmpDir / "lead_loop.wav";
    { std::ofstream os(fakeWav); os << "RIFF_DUMMY_AUDIO"; }

    PatchDocument doc;
    doc.clear(false);
    const uint64_t groupId = doc.addNode(reg, "core.macro_group", 120.0f, 100.0f, false);
    auto* grp = doc.findNode(groupId);
    REQUIRE(grp != nullptr);
    REQUIRE(grp->subgraph != nullptr);
    const uint64_t sampId = grp->subgraph->addNode(reg, "gen.sampler", 80.0f, 80.0f, false);
    if (auto* sn = grp->subgraph->findNode(sampId))
        sn->state["assetPath"] = fakeWav.string();

    const auto destAssetsDir = tmpDir / "collected_files";
    std::vector<std::filesystem::path> copied;
    REQUIRE(ModulePackager::collectModuleAssets(*grp, destAssetsDir, copied));
    REQUIRE(copied.size() == 1);
    REQUIRE(std::filesystem::exists(copied.front()));

    // 2. Scene Widgets + 2D States XY Morph + .plugdevpreset Round-Trip & Device-ID Check
    doc.scene().deviceId = "com.plugit.emerald_poly_6d";
    const uint64_t oscId = doc.addNode(reg, "osc.basic", 200.0f, 200.0f, false);

    SceneWidgetModel knob;
    knob.kind = SceneWidgetKind::RotaryKnob;
    knob.label = "Cutoff";
    knob.x = 40.0f; knob.y = 40.0f; knob.w = 80.0f; knob.h = 90.0f;
    knob.binding.targetNodeId = oscId;
    knob.binding.targetParamName = "freqHz";
    knob.binding.minValue = 20.0f; knob.binding.maxValue = 2000.0f;
    const uint64_t wId = doc.addSceneWidget(knob, false);

    doc.setNodeParam(oscId, "freqHz", 200.0f, false);
    const size_t s1 = doc.captureStatesSnapshot("Warm Dark", false);
    doc.scene().states[s1].statePosX = 0.0f;
    doc.scene().states[s1].statePosY = 0.0f;

    doc.setNodeParam(oscId, "freqHz", 1000.0f, false);
    const size_t s2 = doc.captureStatesSnapshot("Bright Edge", false);
    doc.scene().states[s2].statePosX = 1.0f;
    doc.scene().states[s2].statePosY = 1.0f;

    const auto weights = doc.computeStateMorphWeightsXY(0.5f, 0.5f);
    REQUIRE(weights.size() == 2);
    REQUIRE(weights[0] == Catch::Approx(0.5f).margin(1.0e-3f));
    REQUIRE(weights[1] == Catch::Approx(0.5f).margin(1.0e-3f));
    REQUIRE(doc.morphStatesXY(0.5f, 0.5f, true));
    REQUIRE(doc.findNode(oscId)->params.at("freqHz") == Catch::Approx(600.0f).margin(2.0f));

    // CRUD: rename & replace & delete
    REQUIRE(doc.renameStatesSnapshot(s2, "Crystal Top"));
    REQUIRE(doc.scene().states[s2].name == "Crystal Top");
    REQUIRE(doc.replaceStatesSnapshot(s1, false));
    REQUIRE(doc.deleteStatesSnapshot(s2, false));
    REQUIRE(doc.scene().states.size() == 1);

    // .plugdevpreset save/load + mismatch rejection
    const auto dpPath = ModulePackager::resolveDevicePresetPath(tmpDir, doc.scene().deviceId, "Bass", "Sub Lead");
    auto dp = ModulePackager::captureDevicePresetFromScene(doc, doc.scene().deviceId, "Sub Lead", "Bass", "Tester");
    REQUIRE(ModulePackager::saveDevicePreset(dp, dpPath));

    DevicePresetArchive loadedDp;
    REQUIRE(ModulePackager::loadDevicePreset(dpPath, loadedDp));
    REQUIRE(loadedDp.deviceId == doc.scene().deviceId);
    REQUIRE(loadedDp.controlValues.count(wId) == 1);

    doc.scene().deviceId = "com.plugit.other_synth";
    std::string mismatchErr;
    REQUIRE_FALSE(ModulePackager::applyDevicePresetToScene(doc, loadedDp, false, &mismatchErr));
    REQUIRE_FALSE(mismatchErr.empty());

    // 3. Per-project modulesDrawerFoldState round-trip in .plugit JSON
    doc.setModulesCollectionFolded("factory:plugit_pack_synths", false);
    doc.setModulesCollectionFolded("factory:plugit_pack_reverbs", true);
    const auto patchJson = doc.toJson();
    PatchDocument reloaded;
    REQUIRE(reloaded.fromJson(patchJson, reg));
    REQUIRE_FALSE(reloaded.isModulesCollectionFolded("factory:plugit_pack_synths", true));
    REQUIRE(reloaded.isModulesCollectionFolded("factory:plugit_pack_reverbs", false));

    std::filesystem::remove_all(tmpDir, ec);
}
