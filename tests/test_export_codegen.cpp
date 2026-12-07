#include <catch2/catch_test_macros.hpp>
#include "plugit/export/ExportValidator.h"
#include "plugit/export/ManifestCodegen.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include <filesystem>
#include <fstream>

using namespace plugit::exporter;
using namespace plugit::model;
using namespace plugit::nodes;

TEST_CASE("ExportValidator collects nested PolyContainer nodes, exposed params, and enforces I/O", "[phase3a][export]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    doc.loadFactoryPreset("init_poly_sub", reg);

    ExportRequest req;
    req.outputDir = std::filesystem::temp_directory_path() / "plugit_export_test";

    const auto report = ExportValidator::validate(doc, req);
    REQUIRE(report.valid);
    REQUIRE(report.errorCount() == 0);
    REQUIRE(report.pluginSlug == "PlugitPolySynth");

    // Must include root AND nested PolyContainer nodes
    REQUIRE(report.usedNodeTypeIds.contains("core.midi_in"));
    REQUIRE(report.usedNodeTypeIds.contains("core.poly_container"));
    REQUIRE(report.usedNodeTypeIds.contains("poly.voice_info"));
    REQUIRE(report.usedNodeTypeIds.contains("osc.basic"));
    REQUIRE(report.usedNodeTypeIds.contains("flt.svf"));
    REQUIRE(report.usedNodeTypeIds.contains("core.audio_out"));
    // Unused nodes (e.g., fx.bitcrusher) MUST NOT be pulled in
    REQUIRE_FALSE(report.usedNodeTypeIds.contains("fx.bitcrusher"));

    REQUIRE(report.exposedParameters.size() == 8);
    REQUIRE(report.exposedParameters[0].exposedParamId == "cutoff");
}

TEST_CASE("ExportValidator blocks empty graph and invalid 4-char code adjustment works", "[phase3a][export]")
{
    PatchDocument emptyDoc;
    const auto repEmpty = ExportValidator::validate(emptyDoc);
    REQUIRE_FALSE(repEmpty.valid);
    REQUIRE(repEmpty.errorCount() >= 2); // EMPTY_GRAPH + MISSING_AUDIO_OUT

    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    PatchDocument doc;
    doc.loadFactoryPreset("stereo_shaper_fx", reg);
    doc.exportConfig().manufacturerCode = "bad"; // Invalid length & no uppercase

    const auto repFx = ExportValidator::validate(doc);
    REQUIRE(repFx.valid);
    REQUIRE(repFx.warningCount() >= 1);
    REQUIRE(repFx.resolvedConfig.manufacturerCode.size() == 4);
}

TEST_CASE("ManifestCodegen emits valid ExportManifest, UsedNodesRegister, EmbeddedPatchData, and CMakeLists", "[phase3a][export]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    doc.loadFactoryPreset("glass_fm_pluck", reg);

    const auto tmpRoot = std::filesystem::temp_directory_path() / "plugit_codegen_test";
    std::filesystem::remove_all(tmpRoot);

    ExportRequest req;
    req.outputDir = tmpRoot;
    req.sdkRootDir = "D:/MyApps/Plugit";
    req.formats = {ExportFormat::Standalone, ExportFormat::VST3, ExportFormat::CLAP, ExportFormat::AU};

    const auto report = ExportValidator::validate(doc, req);
    REQUIRE(report.valid);

    const auto gen = ManifestCodegen::generate(doc, report, req);
    REQUIRE(gen.success);
    REQUIRE(std::filesystem::exists(gen.manifestHeaderPath));
    REQUIRE(std::filesystem::exists(gen.nodesRegisterPath));
    REQUIRE(std::filesystem::exists(gen.patchDataPath));
    REQUIRE(std::filesystem::exists(gen.entryCppPath));
    REQUIRE(std::filesystem::exists(gen.cmakeListsPath));
    REQUIRE(std::filesystem::exists(gen.ciWorkflowPath));

    // Inspect generated UsedNodesRegister.cpp only registers used nodes
    {
        std::ifstream regFile(gen.nodesRegisterPath);
        const std::string regText((std::istreambuf_iterator<char>(regFile)), std::istreambuf_iterator<char>());
        REQUIRE(regText.find("register_osc_fm2(registry);") != std::string::npos);
        REQUIRE(regText.find("register_core_poly_container(registry);") != std::string::npos);
        REQUIRE(regText.find("register_fx_bitcrusher") == std::string::npos);
    }

    // Inspect generated ExportManifest.h has exact exposed parameters
    {
        std::ifstream manFile(gen.manifestHeaderPath);
        const std::string manText((std::istreambuf_iterator<char>(manFile)), std::istreambuf_iterator<char>());
        REQUIRE(manText.find("\"GlassFMPluck\"") != std::string::npos);
        REQUIRE(manText.find("\"fmRatio\"") != std::string::npos);
        REQUIRE(manText.find("\"fmIndex\"") != std::string::npos);
    }

    std::error_code ec;
    std::filesystem::remove_all(tmpRoot, ec);
}

TEST_CASE("Selective per-node registration symbols populate NodeRegistry without registerAllBuiltinNodes", "[phase3a][nodes]")
{
    NodeRegistry selective;
    register_core_midi_in(selective);
    register_osc_fm2(selective);
    register_core_audio_out(selective);

    REQUIRE(selective.count() == 3);
    REQUIRE(selective.create("osc.fm2") != nullptr);
    REQUIRE(selective.create("fx.bitcrusher") == nullptr);
}
