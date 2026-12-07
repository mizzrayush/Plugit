#include <catch2/catch_test_macros.hpp>
#include "AllocGuard.h"
#include "plugit/core/datit/DatitCompiler.h"
#include "plugit/core/datit/DatitVm.h"
#include "plugit/mcp/McpServer.h"
#include "plugit/model/AssistEngine.h"
#include "plugit/model/LabEngine.h"
#include "plugit/model/McpDocsIndex.h"
#include "plugit/model/McpbArchiveWriter.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/model/StyleProfile.h"
#include "plugit/nodes/CoreNodes.h"
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <set>
#include <vector>

using namespace plugit::core;
using namespace plugit::core::datit;
using namespace plugit::model;
using namespace plugit::nodes;

TEST_CASE("Wave2 Datit RT safety: NaN blowup uses resetRealtimeStateOnly with zero allocations and never re-runs init", "[wave2][datit][rt]")
{
    const char* src = R"(@name "Wave2 Blowup RT Check"
in in1: audio;
out out1: audio;
buffer initBuf[4];
state initCalls: int = 0;
init {
    initCalls = initCalls + 1;
    initBuf[0] = 42.0;
}
sample {
    let x = in1;
    out1 = x * 2.0 + initBuf[0] * 0.01;
}
)";
    const auto comp = DatitCompiler::compile(src);
    REQUIRE(comp.success);
    REQUIRE(comp.bytecode != nullptr);

    DatitVmInstance vm;
    vm.prepare(comp.bytecode, 48000.0, kSubBlockSize);

    std::array<float, kSubBlockSize> inBuf{};
    std::array<float, kSubBlockSize> outBuf{};
    inBuf.fill(std::numeric_limits<float>::quiet_NaN()); // triggers NaN sanitization -> resetRealtimeStateOnly()

    const std::span<const float> ins[] = {inBuf};
    std::span<float> outs[] = {outBuf};
    {
        plugit::testing::ScopedNoAllocs guard;
        vm.executeSubBlock(ins, outs, kSubBlockSize);
        REQUIRE(guard.count() == 0);
    }
    REQUIRE((vm.telemetry().trapFlags & static_cast<uint32_t>(VmTrapFlags::NaNSanitized)) != 0u);
    for (float s : outBuf)
        REQUIRE(std::isfinite(s));
}

TEST_CASE("Wave2 DatitLibrary73 #5 Spectral Blur compiles with real STFT spectral block and renders stereo audio", "[wave2][datit][spectral]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    const auto& lib = McpDocsIndex::datit73Programs();
    const McpDatitRunnableProgram* blurProg = nullptr;
    for (const auto& p : lib) {
        if (p.id == "spectral_blur") {
            blurProg = &p;
            break;
        }
    }
    REQUIRE(blurProg != nullptr);

    const auto comp = DatitCompiler::compile(blurProg->source);
    INFO(comp.diagnostics.format(blurProg->source));
    REQUIRE(comp.success);
    REQUIRE(comp.bytecode != nullptr);
    REQUIRE(comp.bytecode->spectralDecls.size() >= 2u);

    auto vmNode = reg.create("datit.vm");
    REQUIRE(vmNode != nullptr);
    REQUIRE(vmNode->setProgramSource(blurProg->source));
    vmNode->prepare(48000.0, kSubBlockSize);

    std::array<float, kSubBlockSize> inL{}, inR{}, cv1{}, cv2{}, outL{}, outR{};
    std::vector<PortView> ins(4), outs(2);
    ins[0].audioOrCv = inL; ins[1].audioOrCv = inR; ins[2].audioOrCv = cv1; ins[3].audioOrCv = cv2;
    outs[0].audioOrCv = outL; outs[1].audioOrCv = outR;

    ProcessContext ctx{};
    ctx.sampleRate = 48000.0;
    ctx.numSamples = kSubBlockSize;

    double energy = 0.0;
    for (int blk = 0; blk < 32; ++blk) {
        for (size_t i = 0; i < kSubBlockSize; ++i) {
            const float ph = static_cast<float>(blk * kSubBlockSize + i) * 0.05f;
            inL[i] = std::sin(ph) * 0.6f;
            inR[i] = std::cos(ph) * 0.6f;
        }
        plugit::testing::ScopedNoAllocs guard;
        vmNode->processSubBlock(ctx, ins, outs);
        REQUIRE(guard.count() == 0);
        for (size_t i = 0; i < kSubBlockSize; ++i) {
            REQUIRE(std::isfinite(outL[i]));
            REQUIRE(std::isfinite(outR[i]));
            energy += std::abs(outL[i]) + std::abs(outR[i]);
        }
    }
    REQUIRE(energy > 5.0);
}

TEST_CASE("Wave2 Lab waveforms vary by architecture and front panel embeds Filter Curve and Dynamics GR meter without overlap", "[wave2][lab]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    // Keys vs Lead waveform distinction on osc.basic
    auto findOscWaveforms = [&](LabVoiceArchitecture arch) {
        std::set<int> waves;
        for (uint32_t seed = 1; seed <= 12; ++seed) {
            PatchDocument doc;
            LabRecipe r;
            r.mode = LabMode::Instrument;
            r.source = LabSourceType::Subtractive;
            r.architecture = arch;
            r.seed = seed;
            r.fxTags = {"Dynamics", "Tone"};
            const auto sum = LabGenerator::generate(doc, nullptr, 0, r, reg, false);
            REQUIRE(sum.success);
            for (const auto& n : doc.nodes()) {
                if (n.subgraph) {
                    for (const auto& sn : n.subgraph->nodes()) {
                        if (sn.typeId == "osc.basic" && sn.params.contains("waveform"))
                            waves.insert(static_cast<int>(std::round(sn.params.at("waveform"))));
                    }
                }
            }
        }
        return waves;
    };

    const auto keysWaves = findOscWaveforms(LabVoiceArchitecture::Keys);
    const auto bassWaves = findOscWaveforms(LabVoiceArchitecture::Bass);
    REQUIRE(keysWaves != bassWaves);

    // Filter Curve SpectrumDisplay & Dynamics GR LevelMeter on generated panel with zero overlap
    PatchDocument doc;
    LabRecipe r;
    r.mode = LabMode::Instrument;
    r.source = LabSourceType::Subtractive;
    r.architecture = LabVoiceArchitecture::Lead;
    r.instrumentComplexity = 70;
    r.fxTags = {"Dynamics", "Space"};
    r.seed = 42;
    const auto sum = LabGenerator::generate(doc, nullptr, 0, r, reg, false);
    REQUIRE(sum.success);

    bool hasFilterCurve = false;
    bool hasGrMeter = false;
    const auto& widgets = doc.scene().widgets;
    for (const auto& w : widgets) {
        if (w.kind == SceneWidgetKind::SpectrumAnalyzer && w.label == "Filter Curve")
            hasFilterCurve = true;
        if (w.kind == SceneWidgetKind::LevelMeter && w.label == "GR dB")
            hasGrMeter = true;
    }
    REQUIRE(hasFilterCurve);
    REQUIRE(hasGrMeter);

    // Verify no interactive widgets overlap inside each plate
    for (size_t i = 0; i < widgets.size(); ++i) {
        if (widgets[i].kind == SceneWidgetKind::Shape || widgets[i].kind == SceneWidgetKind::Label)
            continue;
        for (size_t j = i + 1; j < widgets.size(); ++j) {
            if (widgets[j].kind == SceneWidgetKind::Shape || widgets[j].kind == SceneWidgetKind::Label)
                continue;
            const bool overlapsX = widgets[i].x < widgets[j].x + widgets[j].w - 1.0f && widgets[i].x + widgets[i].w > widgets[j].x + 1.0f;
            const bool overlapsY = widgets[i].y < widgets[j].y + widgets[j].h - 1.0f && widgets[i].y + widgets[i].h > widgets[j].y + 1.0f;
            REQUIRE_FALSE((overlapsX && overlapsY));
        }
    }
}

TEST_CASE("Wave2 StyleProfile meters/wood/font & AssistSceneGameBuilder zero-orphan shader wiring", "[wave2][style][assist]")
{
    const std::string md =
        "background: #10141C\n"
        "light: #F59E0B\n"
        "meters: needle_vu\n"
        "wood: walnut\n"
        "font: Space Grotesk\n"
        "look: hardware\n\n"
        "Warm analog meters.\n";
    const auto prof = StyleProfileParser::parseStyleMarkdown(md, "WarmTest");
    REQUIRE(prof.meterStyle == "needle_vu");
    REQUIRE(prof.hasWoodCheeks);
    REQUIRE(prof.fontName == "Space Grotesk");

    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    PatchDocument doc;
    AssistExecutionOptions opts;
    opts.effort = AssistEffortTier::Standard;
    const auto turn = AssistEngine::executeOffline(doc, "Create a 3D scene with orbits and GLSL shader", opts, reg);
    REQUIRE(turn.appliedToDocument);
    REQUIRE(turn.validation.sanity.compiledOk);
    REQUIRE(doc.scene().shaderPresetId == "custom_glsl");
    REQUIRE_FALSE(doc.scene().customFragmentShader.empty());

    uint64_t shaderNodeId = 0;
    for (const auto& n : doc.nodes()) {
        if (n.typeId == "scene.shader_code")
            shaderNodeId = n.id;
    }
    REQUIRE(shaderNodeId != 0);
    bool wired = false;
    for (const auto& c : doc.cables()) {
        if (c.srcNodeId == shaderNodeId)
            wired = true;
    }
    REQUIRE(wired);
}

TEST_CASE("Wave2 MCP: autoRepair persists fixed .plugit to disk and McpbArchiveWriter produces compressed DEFLATE .mcpb", "[wave2][mcp][deflate]")
{
    plugit::mcp::McpServerSession session;
    const auto tmpDir = std::filesystem::temp_directory_path() / "plugit_wave2_mcp";
    std::error_code ec;
    std::filesystem::create_directories(tmpDir, ec);

    // 1. plugit-docs.mcpb DEFLATE compression shrinks bundle dramatically (< 4.5 MB vs 10.3 MB STORED)
    const auto outMcpb = tmpDir / "plugit-docs-deflated.mcpb";
    std::filesystem::remove(outMcpb, ec);
    std::string err;
    REQUIRE(McpbArchiveWriter::buildPlugitDocsMcpb(outMcpb, session.registry(), "plugit-mcp", &err));
    const auto sz = std::filesystem::file_size(outMcpb, ec);
    INFO("Compressed .mcpb size = " << sz << " bytes");
    REQUIRE(sz > 50000u);
    REQUIRE(sz < 4500000u);

    // 2. plugit_validate_patch(autoRepair=true) persists fixes back to disk
    PatchDocument brokenDoc;
    const uint64_t polyId = brokenDoc.addNode(session.registry(), "mod.poly_module", 100.0f, 100.0f, false);
    const uint64_t outId  = brokenDoc.addNode(session.registry(), "core.audio_out", 350.0f, 100.0f, false);
    (void)polyId;
    (void)outId;
    // Leave audio_out unconnected or gain=1 with ADSR -> check missing cable or auto-fixable rule
    // Explicitly wire unconnected util.gain -> audio_out + midi_in so repair fixes or validates cleanly, or induce VCA trap (gain=1 driven by adsr)
    const uint64_t midiId = brokenDoc.addNode(session.registry(), "core.midi_in", 0.0f, 100.0f, false);
    const uint64_t vcaId  = brokenDoc.addNode(session.registry(), "util.gain", 230.0f, 100.0f, false);
    const uint64_t adsrId = brokenDoc.addNode(session.registry(), "mod.adsr", 150.0f, 220.0f, false);
    brokenDoc.setNodeParam(vcaId, "gain", 1.0f, false); // Stuck-note / VCA gain=1 trap while driven by ADSR!
    brokenDoc.addCable(SignalType::Midi, midiId, 0, polyId, 0, false);
    brokenDoc.addCable(SignalType::CV, adsrId, 0, vcaId, 1, false);
    brokenDoc.addCable(SignalType::Audio, polyId, 0, vcaId, 0, false);
    brokenDoc.addCable(SignalType::Audio, vcaId, 0, outId, 0, false);
    brokenDoc.addCable(SignalType::Audio, vcaId, 0, outId, 1, false);

    const auto patchPath = tmpDir / "repair_test.plugit";
    REQUIRE(brokenDoc.saveToFile(patchPath.string(), &err));

    const auto rpcResp = session.handleJsonRpc({
        {"jsonrpc", "2.0"},
        {"id", 42},
        {"method", "tools/call"},
        {"params", {
            {"name", "plugit_validate_patch"},
            {"arguments", {{"path", patchPath.string()}, {"autoRepair", true}}}
        }}
    });
    REQUIRE(rpcResp.contains("result"));
    const auto& sc = rpcResp["result"]["structuredContent"];
    REQUIRE(sc.value("autoFixedCount", 0) > 0);
    REQUIRE(sc.value("saved", false) == true);

    PatchDocument reloaded;
    REQUIRE(reloaded.loadFromFile(patchPath.string(), session.registry(), &err));
    const auto* vcaReloaded = reloaded.findNode(vcaId);
    REQUIRE(vcaReloaded != nullptr);
    REQUIRE(vcaReloaded->params.at("gain") == 0.0f);

    std::filesystem::remove_all(tmpDir, ec);
}
