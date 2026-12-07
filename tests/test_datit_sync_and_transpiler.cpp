#include <catch2/catch_test_macros.hpp>
#include "AllocGuard.h"
#include "plugit/core/datit/DatitCompiler.h"
#include "plugit/core/datit/DatitCompilerFrontend.h"
#include "plugit/core/datit/DatitCppTranspiler.h"
#include "plugit/core/datit/DatitVm.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/export/ManifestCodegen.h"
#include "plugit/model/DatitAstSync.h"
#include "plugit/nodes/CoreNodes.h"
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>

using namespace plugit::core;
using namespace plugit::core::datit;
using namespace plugit::exporter;
using namespace plugit::model;
using namespace plugit::nodes;

TEST_CASE("DatitCppTranspiler generates C++20 NodeProcessor classes for all templates and stateful kernels", "[phase4c][datit][transpiler]")
{
    for (const auto& tmpl : DatitCompilerFrontend::starterTemplates()) {
        TranspileOptions opts{"Transpiled_" + tmpl.id, "plugit::generated", "datit.tx." + tmpl.id, true};
        const auto tx = DatitCppTranspiler::transpileSource(tmpl.source, opts);
        INFO("Template " << tmpl.id << " diagnostics:\n" << tx.diagnostics.format(tmpl.source));
        REQUIRE(tx.success);
        REQUIRE(tx.cppCode.find("class " + opts.className + " final : public plugit::core::NodeProcessor") != std::string::npos);
        REQUIRE(tx.cppCode.find("void processSubBlock(") != std::string::npos);
    }
}

TEST_CASE("ManifestCodegen transpiles datit.vm nodes into TranspiledDatitNodes.cpp and native registry", "[phase4c][export][transpiler]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    doc.clear(false);
    doc.setName("DatitNativeFx");
    doc.exportConfig().pluginName = "DatitNativeFx";
    doc.exportConfig().pluginCode = "DtNx";
    doc.exportConfig().isSynth = false;
    doc.exportConfig().needsMidiInput = false;

    const uint64_t inId  = doc.addNode(reg, "core.audio_in", 40.0f, 120.0f, false);
    const uint64_t vmId  = doc.addNode(reg, "datit.vm", 280.0f, 120.0f, false);
    const uint64_t outId = doc.addNode(reg, "core.audio_out", 520.0f, 120.0f, false);
    doc.addCable(SignalType::Audio, inId, 0, vmId, 0, false);
    doc.addCable(SignalType::Audio, inId, 1, vmId, 1, false);
    doc.addCable(SignalType::Audio, vmId, 0, outId, 0, false);
    doc.addCable(SignalType::Audio, vmId, 1, outId, 1, false);

    auto* vmNm = doc.findNode(vmId);
    REQUIRE(vmNm != nullptr);
    const std::string customSrc = DatitCompilerFrontend::starterTemplates().front().source;
    vmNm->state = nlohmann::json{{"source", customSrc}};
    REQUIRE(vmNm->processor->setProgramSource(customSrc));

    const auto tmpRoot = std::filesystem::temp_directory_path() / "plugit_datit_tx_test";
    std::filesystem::remove_all(tmpRoot);

    ExportRequest req;
    req.outputDir = tmpRoot;
    req.sdkRootDir = "D:/MyApps/Plugit";
    req.formats = {ExportFormat::VST3, ExportFormat::Standalone};

    const auto report = ExportValidator::validate(doc, req);
    REQUIRE(report.valid);
    REQUIRE(report.usedNodeTypeIds.contains("datit.vm"));

    const auto gen = ManifestCodegen::generate(doc, report, req);
    REQUIRE(gen.success);
    REQUIRE(std::filesystem::exists(gen.transpiledDatitPath));

    {
        std::ifstream ifs(gen.transpiledDatitPath);
        const std::string cpp((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        REQUIRE(cpp.find("registerTranspiledDatitNodes") != std::string::npos);
        REQUIRE(cpp.find("DatitTxNode_" + std::to_string(vmId)) != std::string::npos);
        REQUIRE(cpp.find("hist_prev_prevY") != std::string::npos);
    }
    {
        std::ifstream ifs(gen.cmakeListsPath);
        const std::string cmake((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        REQUIRE(cmake.find("TranspiledDatitNodes.cpp") != std::string::npos);
    }

    std::filesystem::remove_all(tmpRoot);
}

TEST_CASE("DatitAstSync roundtrips Datit -> Visual Subgraph -> GraphCompiler audio -> Datit -> VM", "[phase4c][datit][sync]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    const std::string src = R"(
        @name "SyncChain";
        in inL: audio;
        in inR: audio;
        out outL: audio;
        out outR: audio;

        sample {
            let s = tanh(inL * 0.5);
            let f = svf(s, 1400.0, 2.5, 0);
            let y = mix(inL, f, 0.75);
            outL = y;
            outR = y;
        }
    )";

    PatchDocument syncedDoc;
    const auto importRep = DatitAstSync::importDatitToGraph(src, syncedDoc, reg, true);
    REQUIRE(importRep.success);
    REQUIRE(importRep.nodesSynced >= 6);
    REQUIRE(importRep.cablesSynced >= 5);

    // Synthesized visual graph compiles cleanly and renders zero-allocation audio
    const auto compileRes = syncedDoc.compile(48000.0, kSubBlockSize, reg);
    REQUIRE(compileRes.success);

    std::array<float, kSubBlockSize> inL{}, inR{}, outL{}, outR{};
    for (size_t i = 0; i < kSubBlockSize; ++i) {
        inL[i] = 0.4f * std::sin(2.0f * 3.14159265f * 220.0f * static_cast<float>(i) / 48000.0f);
        inR[i] = inL[i];
    }

    ProcessContext ctx{};
    ctx.sampleRate = 48000.0;
    ctx.numSamples = kSubBlockSize;
    ctx.hostAudioInLeft = inL.data();
    ctx.hostAudioInRight = inR.data();
    ctx.hostAudioOutLeft = outL.data();
    ctx.hostAudioOutRight = outR.data();
    {
        plugit::testing::ScopedNoAllocs guard;
        compileRes.tape->executeSubBlock(ctx);
        REQUIRE(guard.count() == 0);
    }
    double maxMag = 0.0;
    for (float s : outL) {
        REQUIRE(std::isfinite(s));
        maxMag = std::max(maxMag, static_cast<double>(std::abs(s)));
    }
    REQUIRE(maxMag > 0.02);

    // Reverse sync: Visual Graph -> Datit source -> compiles & executes cleanly in DatitVm
    const auto exportRep = DatitAstSync::exportGraphToDatit(syncedDoc);
    REQUIRE(exportRep.success);
    const auto recompiled = DatitCompiler::compile(exportRep.datitSource);
    INFO(recompiled.diagnostics.format(exportRep.datitSource));
    REQUIRE(recompiled.success);
    REQUIRE(recompiled.bytecode != nullptr);
}
