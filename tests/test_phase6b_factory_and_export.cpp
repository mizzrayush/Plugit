#include <catch2/catch_test_macros.hpp>
#include "AllocGuard.h"
#include "plugit/core/BusBank.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/export/ManifestCodegen.h"
#include "plugit/model/FactoryModuleLibrary6B.h"
#include "plugit/model/ModulePackager.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>

using namespace plugit::core;
using namespace plugit::exporter;
using namespace plugit::model;
using namespace plugit::nodes;

TEST_CASE("Phase 6B Factory: All FactoryModuleLibrary6B modules pack, roundtrip & extract cleanly", "[phase6b][factory]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    const auto& specs = FactoryModuleLibrary6B::allSpecs();
    REQUIRE(specs.size() >= 64);

    for (const auto& s : specs) {
        INFO("Spec id=" << s.id);
        REQUIRE(FactoryModuleLibrary6B::findSpec(s.id) != nullptr);
        REQUIRE(reg.contains(s.primaryNodeTypeId));
        if (!s.secondaryNodeTypeId.empty())
            REQUIRE(reg.contains(s.secondaryNodeTypeId));

        auto entry = FactoryModuleLibrary6B::buildModuleEntry(s.id, reg);
        REQUIRE(entry.meta.id == s.id);
        REQUIRE(entry.meta.name == s.name);
        REQUIRE_FALSE(entry.nodePayloadJson.is_null());
    }

    const auto tmpDir = std::filesystem::temp_directory_path() / "plugit_6b_factory_pack_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    REQUIRE(FactoryModuleLibrary6B::exportFactoryLibraryToDirectory(tmpDir, reg));
    REQUIRE(std::filesystem::exists(tmpDir / "PlugitStudioProMaster.plugmodpack"));
    REQUIRE(std::filesystem::exists(tmpDir / "Synths and Vintage Keys" / "_pack.json"));

    ModulePackager::PackManifest manifest;
    REQUIRE(ModulePackager::loadPackManifest(tmpDir / "Synths and Vintage Keys", manifest));
    REQUIRE(manifest.isRackPack);
    REQUIRE(manifest.moduleFiles.size() == 8);

    std::filesystem::remove_all(tmpDir, ec);
}

TEST_CASE("Phase 6B Showcases: All 12 new factory patches serialize, compile & execute zero-alloc", "[phase6b][presets]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    static constexpr const char* kIds[12] = {
        "poly_convolver_studio",
        "parallel_shimmer_pad",
        "wireless_bus_dub_rack",
        "spectral_freeze_ambient",
        "microtonal_19edo_harp",
        "tonnetz_adaptive_score",
        "groove_circle_drums",
        "buchla_westcoast_lpg",
        "mastering_lr4_console",
        "clip_track_live_rig",
        "vocoder_16_choir",
        "eurorack_19param_studio",
    };

    const auto allList = PatchDocument::factoryPresets();
    BusBank globalBus;
    globalBus.reset();

    for (const char* pid : kIds) {
        INFO("Testing showcase preset: " << pid);
        bool listed = false;
        for (const auto& entry : allList) {
            if (entry.id == pid) { listed = true; break; }
        }
        REQUIRE(listed);

        PatchDocument doc;
        REQUIRE(doc.loadFactoryPreset(pid, reg));
        REQUIRE_FALSE(doc.nodes().empty());

        // JSON v2 serialization roundtrip
        const auto json = doc.toJson();
        PatchDocument reloaded;
        REQUIRE(reloaded.fromJson(json, reg));
        REQUIRE(reloaded.nodes().size() == doc.nodes().size());

        auto comp = reloaded.compile(48000.0, kSubBlockSize, reg);
        REQUIRE(comp.success);
        REQUIRE(comp.tape != nullptr);

        std::array<float, kSubBlockSize> outL{}, outR{};
        std::array<MidiEvent, 4> midi{MidiEvent{0x90, 60, 100, 0}};
        ProcessContext ctx{};
        ctx.sampleRate = 48000.0;
        ctx.numSamples = kSubBlockSize;
        ctx.isPlaying = true;
        ctx.bpm = 120.0;
        ctx.hostAudioOutLeft = outL.data();
        ctx.hostAudioOutRight = outR.data();
        ctx.hostMidiIn = midi;
        ctx.globalBusBank = &globalBus;

        for (int b = 0; b < 6; ++b) {
            globalBus.beginSubBlock();
            plugit::testing::ScopedNoAllocs guard;
            comp.tape->executeSubBlock(ctx);
            REQUIRE(guard.count() == 0);
            ctx.hostMidiIn = {};
        }

        for (size_t i = 0; i < kSubBlockSize; ++i) {
            REQUIRE(std::isfinite(outL[i]));
            REQUIRE(std::isfinite(outR[i]));
        }
    }
}

TEST_CASE("Phase 6B ExportCodegen: poly_convolver_studio emits selective symbols & valid manifest", "[phase6b][export]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    REQUIRE(doc.loadFactoryPreset("poly_convolver_studio", reg));

    const auto tmpRoot = std::filesystem::temp_directory_path() / "plugit_6b_codegen_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpRoot, ec);

    ExportRequest req;
    req.outputDir = tmpRoot;
    req.sdkRootDir = "D:/MyApps/Plugit";
    req.formats = {ExportFormat::Standalone, ExportFormat::VST3, ExportFormat::CLAP};

    const auto report = ExportValidator::validate(doc, req);
    REQUIRE(report.valid);
    REQUIRE(report.usedNodeTypeIds.contains("mod.poly_module"));
    REQUIRE(report.usedNodeTypeIds.contains("fx.convolver"));
    REQUIRE(report.usedNodeTypeIds.contains("fx.waveshaper_curve"));
    REQUIRE(report.usedNodeTypeIds.contains("fx.sidechain_ducker"));
    REQUIRE(report.usedNodeTypeIds.contains("fx.fdn_reverb"));
    REQUIRE(report.usedNodeTypeIds.contains("core.sidechain_in"));
    REQUIRE(report.usedNodeTypeIds.contains("flt.moog_ladder_nl"));

    const auto gen = ManifestCodegen::generate(doc, report, req);
    REQUIRE(gen.success);

    std::ifstream regFile(gen.nodesRegisterPath);
    const std::string regText((std::istreambuf_iterator<char>(regFile)), std::istreambuf_iterator<char>());
    REQUIRE(regText.find("register_mod_poly_module(registry);") != std::string::npos);
    REQUIRE(regText.find("register_fx_convolver(registry);") != std::string::npos);
    REQUIRE(regText.find("register_fx_waveshaper_curve(registry);") != std::string::npos);
    REQUIRE(regText.find("register_fx_sidechain_ducker(registry);") != std::string::npos);
    REQUIRE(regText.find("register_core_sidechain_in(registry);") != std::string::npos);
    REQUIRE(regText.find("register_flt_moog_ladder_nl(registry);") != std::string::npos);
    REQUIRE(regText.find("register_fx_paul_stretch") == std::string::npos);

    std::filesystem::remove_all(tmpRoot, ec);
}
