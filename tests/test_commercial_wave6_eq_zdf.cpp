#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "AllocGuard.h"
#include "plugit/core/dsp/DynamicEqKernel.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/export/ManifestCodegen.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/DynamicEqNode.h"
#include "plugit/nodes/NodeRegistry.h"
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace plugit::core;
using namespace plugit::core::dsp;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::exporter;

TEST_CASE("Wave 2.1: flt.dynamic_eq_24 24-band EQ, M/S, dynamic reduction, solo, spectrum & zero RT allocs", "[commercial][wave2]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    REQUIRE(reg.contains("flt.dynamic_eq_24"));

    auto raw = reg.create("flt.dynamic_eq_24");
    REQUIRE(raw != nullptr);
    auto* eq = dynamic_cast<DynamicEqNode*>(raw.get());
    REQUIRE(eq != nullptr);
    REQUIRE(eq->getParameters().size() == DynamicEqNode::kTotalParams);
    eq->prepare(48000.0, kSubBlockSize);

    // Enable band 0: +12 dB Bell @ 1000 Hz, Q = 1.0
    eq->setParameter(DynamicEqNode::bandParamIndex(0, 0), 1.0f);    // enable
    eq->setParameter(DynamicEqNode::bandParamIndex(0, 1), 0.0f);    // Bell
    eq->setParameter(DynamicEqNode::bandParamIndex(0, 2), 1000.0f); // freq
    eq->setParameter(DynamicEqNode::bandParamIndex(0, 3), 12.0f);   // gain dB
    eq->setParameter(DynamicEqNode::bandParamIndex(0, 4), 1.0f);    // Q

    // Enable band 23 (full 24-band pool): dynamic cut -12 dB @ 1000 Hz, thresh -24 dB
    eq->setParameter(DynamicEqNode::bandParamIndex(23, 0), 1.0f);
    eq->setParameter(DynamicEqNode::bandParamIndex(23, 2), 1000.0f);
    eq->setParameter(DynamicEqNode::bandParamIndex(23, 3), 0.0f);
    eq->setParameter(DynamicEqNode::bandParamIndex(23, 4), 1.2f);
    eq->setParameter(DynamicEqNode::bandParamIndex(23, 5), -12.0f);
    eq->setParameter(DynamicEqNode::bandParamIndex(23, 6), -24.0f);

    std::array<float, kSubBlockSize> inL{}, inR{}, outL{}, outR{};
    std::array<PortView, 4> ins{{
        PortView{SignalType::Audio, inL, {}, nullptr, {}, nullptr},
        PortView{SignalType::Audio, inR, {}, nullptr, {}, nullptr},
        PortView{SignalType::Audio, inL, {}, nullptr, {}, nullptr},
        PortView{SignalType::Audio, inR, {}, nullptr, {}, nullptr},
    }};
    std::array<PortView, 2> outs{{
        PortView{SignalType::Audio, outL, {}, nullptr, {}, nullptr},
        PortView{SignalType::Audio, outR, {}, nullptr, {}, nullptr},
    }};
    ProcessContext ctx;
    ctx.sampleRate = 48000.0;
    ctx.numSamples = kSubBlockSize;

    double phase = 0.0;
    const double inc = 2.0 * kDynEqPi * 1000.0 / 48000.0;
    float maxOut = 0.0f;
    {
        plugit::testing::ScopedNoAllocs guard;
        for (int b = 0; b < 32; ++b) {
            for (size_t i = 0; i < kSubBlockSize; ++i) {
                const float s = 0.4f * static_cast<float>(std::sin(phase));
                inL[i] = s;
                inR[i] = s;
                phase += inc;
            }
            eq->processSubBlock(ctx, ins, outs);
            for (float y : outL)
                maxOut = std::max(maxOut, std::abs(y));
        }
        REQUIRE(guard.count() == 0);
    }
    REQUIRE(maxOut > 0.1f);

    std::array<DynEqBandSnapshot, DynamicEqNode::kNumBands> snaps{};
    eq->readBandSnapshot(snaps);
    REQUIRE(snaps[0].params.enabled);
    REQUIRE(snaps[23].params.enabled);
    REQUIRE(snaps[23].activeDynGainDb < -1.0f); // Loud 1 kHz tone triggered dynamic attenuation

    // Analytical magnitude curve check
    const double mag1k = dynEqBandMagnitudeDb(snaps[0].params, 1000.0, 48000.0);
    REQUIRE(mag1k == Catch::Approx(12.0).margin(0.25));

    // Live FFT spectrum ring produces non-floor energy at 1 kHz
    std::array<float, 128> spec{};
    REQUIRE(eq->readSpectrumDb(spec) == 128u);
    float specPeak = -120.0f;
    for (float v : spec) specPeak = std::max(specPeak, v);
    REQUIRE(specPeak > -40.0f);

    // Side-only mode leaves centered mono signal unaffected on L/R
    eq->reset();
    eq->setParameter(DynamicEqNode::bandParamIndex(23, 0), 0.0f);
    eq->setParameter(DynamicEqNode::bandParamIndex(0, 7), static_cast<float>(DynEqStereoMode::Side));
    for (size_t i = 0; i < kSubBlockSize; ++i) {
        inL[i] = 0.25f;
        inR[i] = 0.25f;
    }
    eq->processSubBlock(ctx, ins, outs);
    REQUIRE(outL[16] == Catch::Approx(0.25f).margin(1e-5f));
    REQUIRE(outR[16] == Catch::Approx(0.25f).margin(1e-5f));

    // Solo mode isolates band 0
    eq->setParameter(DynamicEqNode::bandParamIndex(0, 8), 1.0f);
    eq->processSubBlock(ctx, ins, outs);
    REQUIRE(std::isfinite(outL[kSubBlockSize - 1]));

    // 6..48 dB/oct filter slopes: verify 48 dB/oct LowCut attenuates far more than 12 dB/oct below cutoff
    eq->reset();
    DynEqBandParams cut12{};
    cut12.enabled = true; cut12.type = DynEqBandType::LowCut; cut12.freqHz = 400.0f; cut12.q = 0.707f; cut12.slope = DynEqSlope::Db12;
    DynEqBandParams cut48 = cut12;
    cut48.slope = DynEqSlope::Db48;
    const double mag12 = dynEqBandMagnitudeDb(cut12, 100.0, 48000.0);
    const double mag48 = dynEqBandMagnitudeDb(cut48, 100.0, 48000.0);
    REQUIRE(mag48 < mag12 - 24.0);

    // Pre / Post / Sidechain spectrum rings + tilt support
    std::array<float, 128> specPre{}, specPost{}, specSc{};
    REQUIRE(eq->readSpectrumDb(DynEqSpectrumSource::Pre, specPre, 0.0f) == 128u);
    REQUIRE(eq->readSpectrumDb(DynEqSpectrumSource::Post, specPost, 3.0f) == 128u);
    REQUIRE(eq->readSpectrumDb(DynEqSpectrumSource::Sidechain, specSc, 4.5f) == 128u);
}

TEST_CASE("Wave 2.2: Opt-in JUCE_USE_CURL & licensingUi codegen + JSON round-trip (default OFF)", "[commercial][wave2]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    doc.clear(false);
    const uint64_t inId = doc.addNode(reg, "core.audio_in", 40, 80, false);
    const uint64_t outId = doc.addNode(reg, "core.audio_out", 240, 80, false);
    doc.addCable(SignalType::Audio, inId, 0, outId, 0, false);
    doc.addCable(SignalType::Audio, inId, 1, outId, 1, false);
    doc.exportConfig().isSynth = false;

    const auto tmpDir = std::filesystem::temp_directory_path() / "plugit_wave2_net_lic";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);

    // 1. Default strictly OFF
    {
        REQUIRE_FALSE(doc.exportConfig().enableNetworking);
        REQUIRE_FALSE(doc.exportConfig().licensingUi.enabled);
        ExportRequest req;
        req.outputDir = tmpDir / "off";
        req.sdkRootDir = std::filesystem::path(PLUGIT_REPO_ROOT);
        req.formats = {ExportFormat::VST3};
        const auto rep = ExportValidator::validate(doc, req);
        REQUIRE(rep.valid);
        const auto cg = ManifestCodegen::generate(doc, rep, req);
        REQUIRE(cg.success);
        std::ifstream ifs(cg.cmakeListsPath);
        const std::string cm((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        REQUIRE(cm.find("JUCE_USE_CURL=0") != std::string::npos);
        REQUIRE(cm.find("option(PLUGIT_CUSTOM_LICENSING \"Enable custom maker licensing hooks\" OFF)") != std::string::npos);
    }

    // 2. Opt-in ON round-trips through JSON and emits JUCE_USE_CURL=1 + PLUGIT_CUSTOM_LICENSING ON
    {
        doc.exportConfig().enableNetworking = true;
        doc.exportConfig().licensingUi.enabled = true;
        doc.exportConfig().licensingUi.vendorName = "Acme Audio";
        doc.exportConfig().licensingUi.purchaseUrl = "https://acme.example.com/buy";
        doc.exportConfig().licensingUi.trialDays = 21;

        PatchDocument restored;
        REQUIRE(restored.fromJson(doc.toJson(), reg));
        REQUIRE(restored.exportConfig().enableNetworking);
        REQUIRE(restored.exportConfig().licensingUi.enabled);
        REQUIRE(restored.exportConfig().licensingUi.vendorName == "Acme Audio");
        REQUIRE(restored.exportConfig().licensingUi.trialDays == 21);

        ExportRequest req;
        req.outputDir = tmpDir / "on";
        req.sdkRootDir = std::filesystem::path(PLUGIT_REPO_ROOT);
        req.formats = {ExportFormat::VST3};
        const auto rep = ExportValidator::validate(restored, req);
        REQUIRE(rep.valid);
        const auto cg = ManifestCodegen::generate(restored, rep, req);
        REQUIRE(cg.success);
        std::ifstream cmIn(cg.cmakeListsPath);
        const std::string cm((std::istreambuf_iterator<char>(cmIn)), std::istreambuf_iterator<char>());
        REQUIRE(cm.find("JUCE_USE_CURL=1") != std::string::npos);
        REQUIRE(cm.find("option(PLUGIT_CUSTOM_LICENSING \"Enable custom maker licensing hooks\" ON)") != std::string::npos);
        std::ifstream mhIn(cg.manifestHeaderPath);
        const std::string mh((std::istreambuf_iterator<char>(mhIn)), std::istreambuf_iterator<char>());
        REQUIRE(mh.find("kEnableNetworking = true") != std::string::npos);
        REQUIRE(mh.find("kLicensingUiEnabled = true") != std::string::npos);
        REQUIRE(mh.find("kLicensingTrialDays = 21") != std::string::npos);
    }

    std::filesystem::remove_all(tmpDir, ec);
}

TEST_CASE("Wave 2.3: mod.zdf_subgraph executes exact 1-sample (z^-1) inter-node feedback zero-alloc", "[commercial][wave2]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    REQUIRE(reg.contains("mod.zdf_subgraph"));

    PatchDocument doc;
    doc.clear(false);
    const uint64_t inId = doc.addNode(reg, "core.audio_in", 40, 120, false);
    const uint64_t zdfId = doc.addNode(reg, "mod.zdf_subgraph", 260, 120, false);
    const uint64_t outId = doc.addNode(reg, "core.audio_out", 500, 120, false);
    doc.setNodeParam(outId, "gain", 1.0f, false);
    doc.setNodeParam(zdfId, "gain", 1.0f, false);
    doc.setNodeParam(zdfId, "dryWet", 1.0f, false);
    doc.setNodeParam(zdfId, "dcBlock", 0.0f, false);
    REQUIRE(doc.addCable(SignalType::Audio, inId, 0, zdfId, 1, false) != 0);
    REQUIRE(doc.addCable(SignalType::Audio, inId, 1, zdfId, 2, false) != 0);
    REQUIRE(doc.addCable(SignalType::Audio, zdfId, 0, outId, 0, false) != 0);
    REQUIRE(doc.addCable(SignalType::Audio, zdfId, 1, outId, 1, false) != 0);

    // Replace inner subgraph with: AudioIn -> Add -> AudioOut, with Add -> Gain(0.5) -> Add (1-sample z^-1 feedback!)
    auto* zdfNodeModel = doc.findNodeRecursive(zdfId);
    REQUIRE(zdfNodeModel != nullptr);
    REQUIRE(zdfNodeModel->subgraph != nullptr);
    auto& sub = *zdfNodeModel->subgraph;
    sub.clear(false);
    const uint64_t sIn   = sub.addNode(reg, "core.audio_in", 40, 120, false);
    const uint64_t sAdd  = sub.addNode(reg, "math.add", 220, 120, false);
    const uint64_t sGain = sub.addNode(reg, "util.gain", 220, 260, false);
    const uint64_t sOut  = sub.addNode(reg, "core.audio_out", 420, 120, false);
    sub.setNodeParam(sGain, "gain", 0.5f, false);
    sub.setNodeParam(sOut, "gain", 1.0f, false);
    REQUIRE(sub.addCable(SignalType::Audio, sIn, 0, sAdd, 0, false) != 0);
    REQUIRE(sub.addCable(SignalType::Audio, sAdd, 0, sGain, 0, false) != 0);
    REQUIRE(sub.addCable(SignalType::Audio, sGain, 0, sAdd, 1, false) != 0);
    REQUIRE(sub.addCable(SignalType::Audio, sAdd, 0, sOut, 0, false) != 0);
    REQUIRE(sub.addCable(SignalType::Audio, sAdd, 0, sOut, 1, false) != 0);

    auto res = doc.compile(48000.0, kSubBlockSize, reg);
    REQUIRE(res.success);
    REQUIRE(res.tape != nullptr);
    // Reset smoothers after compile so OnePoleSmoothers start at exact target gains (1.0 / 0.5)
    for (uint64_t nid : {outId}) {
        if (auto* nm = doc.findNodeRecursive(nid); nm && nm->processor) nm->processor->reset();
    }
    for (uint64_t nid : {sGain, sOut}) {
        if (auto* nm = sub.findNodeRecursive(nid); nm && nm->processor) nm->processor->reset();
    }

    std::array<float, kSubBlockSize> hostIn{}, hostOutL{}, hostOutR{};
    hostIn[0] = 1.0f; // Unit impulse at sample 0
    ProcessContext ctx;
    ctx.sampleRate = 48000.0;
    ctx.numSamples = kSubBlockSize;
    ctx.hostAudioInLeft = hostIn.data();
    ctx.hostAudioInRight = hostIn.data();
    ctx.hostAudioIn[0] = hostIn.data();
    ctx.hostAudioIn[1] = hostIn.data();
    ctx.hostAudioOutLeft = hostOutL.data();
    ctx.hostAudioOutRight = hostOutR.data();
    ctx.hostAudioOut[0] = hostOutL.data();
    ctx.hostAudioOut[1] = hostOutR.data();

    {
        plugit::testing::ScopedNoAllocs guard;
        res.tape->executeSubBlock(ctx);
        REQUIRE(guard.count() == 0);
    }

    // Exact 1-sample feedback impulse response: y[n] = 0.5^n (NOT 64-sample delay!)
    CAPTURE(hostOutL[0], hostOutL[1], hostOutL[2], hostOutL[3], hostOutL[4]);
    REQUIRE(hostOutL[0] == Catch::Approx(1.0f).margin(1e-4f));
    REQUIRE(hostOutL[1] == Catch::Approx(0.5f).margin(1e-4f));
    REQUIRE(hostOutL[2] == Catch::Approx(0.25f).margin(1e-4f));
    REQUIRE(hostOutL[3] == Catch::Approx(0.125f).margin(1e-4f));
    REQUIRE(hostOutL[4] == Catch::Approx(0.0625f).margin(1e-4f));
}
