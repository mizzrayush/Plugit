// Phase 7 Section K (7.164 - 7.171): 8x IIR/FIR oversampling, container/graph PDC & Linear-Phase EQ tests.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "AllocGuard.h"
#include "plugit/core/GraphCompiler.h"
#include "plugit/core/dsp/LinearPhaseEqKernel.h"
#include "plugit/core/dsp/Oversampler.h"
#include "plugit/core/dsp/PartitionedConvolver.h"
#include "plugit/editor/InlineLinearPhaseEqView.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/export/ManifestCodegen.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/PlugitExportedProcessor.h"
#include "plugit/runtime/PlugitPerformEditor.h"
#include <juce_events/juce_events.h>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

using namespace plugit::core;
using namespace plugit::core::dsp;
using namespace plugit::editor;
using namespace plugit::exporter;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::runtime;

namespace {

struct GuiInitGuardK {
    juce::ScopedJuceInitialiser_GUI init;
};

} // namespace

TEST_CASE("Phase 7 K: StereoOversampler 8x IIR vs FIR latency, symmetry and alias rejection (7.164)",
          "[phase7][oversampling]")
{
    REQUIRE(StereoOversampler::latencySamples(1, OversampleFilterMode::MinimumPhaseIIR) == 0u);
    REQUIRE(StereoOversampler::latencySamples(2, OversampleFilterMode::MinimumPhaseIIR) == 1u);
    REQUIRE(StereoOversampler::latencySamples(4, OversampleFilterMode::MinimumPhaseIIR) == 3u);
    REQUIRE(StereoOversampler::latencySamples(8, OversampleFilterMode::MinimumPhaseIIR) == 7u);

    REQUIRE(StereoOversampler::latencySamples(1, OversampleFilterMode::LinearPhaseFIR) == 0u);
    REQUIRE(StereoOversampler::latencySamples(2, OversampleFilterMode::LinearPhaseFIR) == 32u);
    REQUIRE(StereoOversampler::latencySamples(4, OversampleFilterMode::LinearPhaseFIR) == 48u);
    REQUIRE(StereoOversampler::latencySamples(8, OversampleFilterMode::LinearPhaseFIR) == 56u);

    // 1. Verify exact integer impulse peak & linear-phase symmetry for FIR 2x / 4x / 8x
    for (int factor : {2, 4, 8}) {
        StereoOversampler os;
        os.setFilterMode(OversampleFilterMode::LinearPhaseFIR);
        const size_t expectedDelay = os.latencyForFactor(factor);

        std::array<float, 192> impulseResponse{};
        std::array<float, kSubBlockSize> inL{}, inR{}, outL{}, outR{};
        inL[0] = 1.0f;
        inR[0] = 1.0f;
        for (size_t blk = 0; blk < 3; ++blk) {
            if (blk > 0) {
                inL.fill(0.0f);
                inR.fill(0.0f);
            }
            {
                plugit::testing::ScopedNoAllocs guard;
                os.processStereo(factor, kSubBlockSize, inL.data(), inR.data(), outL.data(), outR.data(),
                                 [](size_t, float*, float*) noexcept {});
                REQUIRE(guard.count() == 0);
            }
            std::copy_n(outL.data(), kSubBlockSize, impulseResponse.data() + blk * kSubBlockSize);
        }

        size_t peakIdx = 0;
        float peakVal = 0.0f;
        for (size_t i = 0; i < impulseResponse.size(); ++i) {
            if (std::abs(impulseResponse[i]) > peakVal) {
                peakVal = std::abs(impulseResponse[i]);
                peakIdx = i;
            }
        }
        INFO("FIR factor=" << factor << " expectedDelay=" << expectedDelay << " peakIdx=" << peakIdx);
        REQUIRE(peakIdx == expectedDelay);
        REQUIRE(peakVal > 0.85f);

        // Check symmetry around peakIdx -> linear phase!
        for (size_t k = 1; k <= 16 && peakIdx >= k && peakIdx + k < impulseResponse.size(); ++k) {
            REQUIRE(impulseResponse[peakIdx - k] == Catch::Approx(impulseResponse[peakIdx + k]).margin(1.0e-5f));
        }
    }

    // 2. Verify high stopband rejection (>= 85 dB) on 18 kHz @ 48 kHz tone pushed into out-of-band harmonics vs 1x
    auto measureAliasRms = [](int factor, OversampleFilterMode mode) -> double {
        StereoOversampler os;
        os.setFilterMode(mode);
        const double sr = 48000.0;
        const size_t total = 2048;
        std::array<float, kSubBlockSize> inL{}, inR{}, outL{}, outR{};
        double phase = 0.0;
        const double fTest = 11000.0;
        double aliasPower = 0.0;
        double fundPower = 0.0;
        // Measure folded alias energy on hard cubic x^3 -> 33 kHz folds to 15 kHz at 1x, rejected by FIR/IIR at 4x/8x!
        double aliasRefCos = 0.0, aliasRefSin = 0.0;
        double fundRefCos = 0.0, fundRefSin = 0.0;
        size_t measured = 0;
        for (size_t off = 0; off < total; off += kSubBlockSize) {
            for (size_t i = 0; i < kSubBlockSize; ++i) {
                const double th = phase + 2.0 * 3.141592653589793 * fTest * static_cast<double>(i) / sr;
                inL[i] = static_cast<float>(0.8 * std::sin(th));
                inR[i] = inL[i];
            }
            phase += 2.0 * 3.141592653589793 * fTest * static_cast<double>(kSubBlockSize) / sr;

            os.processStereo(factor, kSubBlockSize, inL.data(), inR.data(), outL.data(), outR.data(),
                             [](size_t osN, float* bL, float* bR) noexcept {
                for (size_t i = 0; i < osN; ++i) {
                    const float x = bL[i];
                    bL[i] = x * x * x; // 3rd harmonic at 33 kHz -> aliases to 15 kHz only if unattenuated at decimation!
                    bR[i] = bL[i];
                }
            });

            if (off >= 512) {
                for (size_t i = 0; i < kSubBlockSize; ++i) {
                    const size_t n = off + i;
                    const float y = outL[i];
                    const double wa = 2.0 * 3.141592653589793 * 15000.0 * static_cast<double>(n) / sr;
                    const double wf = 2.0 * 3.141592653589793 * fTest * static_cast<double>(n) / sr;
                    aliasRefCos += y * std::cos(wa);
                    aliasRefSin += y * std::sin(wa);
                    fundRefCos += y * std::cos(wf);
                    fundRefSin += y * std::sin(wf);
                    ++measured;
                }
            }
        }
        aliasPower = std::hypot(aliasRefCos, aliasRefSin) / static_cast<double>(measured);
        fundPower = std::hypot(fundRefCos, fundRefSin) / static_cast<double>(measured);
        return 20.0 * std::log10(std::max(1.0e-10, aliasPower / std::max(1.0e-10, fundPower)));
    };

    const double alias1x = measureAliasRms(1, OversampleFilterMode::MinimumPhaseIIR);
    const double alias4x = measureAliasRms(4, OversampleFilterMode::MinimumPhaseIIR);
    const double alias8x = measureAliasRms(8, OversampleFilterMode::LinearPhaseFIR);
    INFO("Alias dBc: 1x=" << alias1x << " 4x=" << alias4x << " 8xFIR=" << alias8x);
    REQUIRE(alias1x > -20.0);
    REQUIRE(alias4x < -85.0);
    REQUIRE(alias8x < -85.0);
}

TEST_CASE("Phase 7 K: Graph HQ Oversampling, state persistence, Perform HQ header & Container PDC (7.165-7.167)",
          "[phase7][oversampling]")
{
    GuiInitGuardK gui;

    RuntimeConfig cfg;
    cfg.useStudio128Slots = false;
    cfg.exposeHqOversamplingHeader = true;
    cfg.realtimeOversampling = 1;
    cfg.offlineOversampling = 8;

    PlugitAudioProcessor proc(cfg);
    registerAllBuiltinNodes(proc.registry());
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& d = proc.patchDocument();
        d.clear(false);
        const uint64_t osc = d.addNode(proc.registry(), "osc.basic", 100, 100, false);
        const uint64_t sat = d.addNode(proc.registry(), "fx.saturator", 260, 100, false);
        const uint64_t out = d.addNode(proc.registry(), "core.audio_out", 440, 100, false);
        d.setNodeParam(osc, "freqHz", 4000.0f);
        d.setNodeParam(osc, "waveform", 0.0f);
        d.setNodeParam(sat, "drive", 6.0f);
        d.addCable(SignalType::Audio, osc, 0, sat, 0, false);
        d.addCable(SignalType::Audio, osc, 0, sat, 1, false);
        d.addCable(SignalType::Audio, sat, 0, out, 0, false);
        d.addCable(SignalType::Audio, sat, 1, out, 1, false);
    }

    proc.prepareToPlay(48000.0, 64);
    REQUIRE(proc.realtimeOversampling() == 1);
    REQUIRE(proc.reportedLatencySamples() == 0u);

    // Offline render switches to 8x cleanly
    proc.setNonRealtime(true);
    proc.prepareToPlay(48000.0, 64);
    REQUIRE(proc.effectiveOversamplingFactor() == 8);
    REQUIRE(proc.reportedLatencySamples() == 7u);
    {
        juce::AudioBuffer<float> buf(2, 128);
        juce::MidiBuffer midi;
        plugit::testing::ScopedNoAllocs guard;
        proc.processBlock(buf, midi);
        REQUIRE(guard.count() == 0);
    }

    // Back to real-time 4x via HQ Perform selector + DAW state persistence
    proc.setNonRealtime(false);
    proc.prepareToPlay(48000.0, 64);
    {
        std::unique_ptr<juce::AudioProcessorEditor> baseEd(proc.createEditor());
        auto* ed = dynamic_cast<PlugitPerformEditor*>(baseEd.get());
        REQUIRE(ed != nullptr);
        REQUIRE(ed->isHqSelectorVisible());
        ed->selectHqOversamplingForTest(4);
        REQUIRE(proc.realtimeOversampling() == 4);
        REQUIRE(proc.reportedLatencySamples() == 3u);
    }

    juce::MemoryBlock state;
    proc.getStateInformation(state);

    PlugitAudioProcessor proc2(cfg);
    registerAllBuiltinNodes(proc2.registry());
    proc2.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    REQUIRE(proc2.realtimeOversampling() == 4);

    // Subgraph container 8x oversampling + parallel dry/wet PDC alignment
    PatchDocument pDoc;
    pDoc.clear(false);
    const uint64_t inNode = pDoc.addNode(proc.registry(), "core.audio_in", 40, 100, false);
    const uint64_t macroId = pDoc.addNode(proc.registry(), "core.macro_group", 220, 60, false);
    const uint64_t mixerId = pDoc.addNode(proc.registry(), "util.mixer4", 440, 100, false);
    const uint64_t outId = pDoc.addNode(proc.registry(), "core.audio_out", 620, 100, false);

    if (auto* mn = pDoc.findNodeRecursive(macroId)) {
        REQUIRE(mn->subgraph != nullptr);
        pDoc.setNodeParam(macroId, "oversample", 3.0f); // 8x
        mn->subgraph->clear(false);
        const uint64_t sIn = mn->subgraph->addNode(proc.registry(), "core.audio_in", 40, 100, false);
        const uint64_t sGain = mn->subgraph->addNode(proc.registry(), "util.gain", 200, 100, false);
        const uint64_t sOut = mn->subgraph->addNode(proc.registry(), "core.audio_out", 380, 100, false);
        mn->subgraph->addCable(SignalType::Audio, sIn, 0, sGain, 0, false);
        mn->subgraph->addCable(SignalType::Audio, sGain, 0, sOut, 0, false);
        mn->subgraph->addCable(SignalType::Audio, sGain, 0, sOut, 1, false);
    }
    pDoc.addCable(SignalType::Audio, inNode, 0, macroId, 1, false);
    pDoc.addCable(SignalType::Audio, inNode, 1, macroId, 2, false);
    pDoc.addCable(SignalType::Audio, macroId, 0, mixerId, 0, false); // delayed macro branch
    pDoc.addCable(SignalType::Audio, inNode, 0, mixerId, 1, false);  // parallel dry branch gets DelayComp!
    pDoc.addCable(SignalType::Audio, mixerId, 0, outId, 0, false);
    pDoc.addCable(SignalType::Audio, mixerId, 0, outId, 1, false);

    const auto cRes = pDoc.compile(48000.0, kSubBlockSize, proc.registry());
    REQUIRE(cRes.success);
    REQUIRE(cRes.totalLatencySamples == 7u);
    REQUIRE(cRes.pdcDelaysInserted >= 1u);
}

TEST_CASE("Phase 7 K: flt.linear_phase_eq impulse flatness, EQ response, inline drag UI & help patch (7.168-7.171)",
          "[phase7][oversampling]")
{
    GuiInitGuardK gui;

    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    auto eq = reg.create("flt.linear_phase_eq");
    REQUIRE(eq != nullptr);
    eq->prepare(48000.0, kSubBlockSize);

    // Linear-Phase mode = index 2 (default), exact 256-sample PDC latency
    REQUIRE(eq->getLatencySamples() == 256u);

    // Measure impulse response with +6 dB bell at 1 kHz: must stay symmetric around sample 256!
    eq->setParameter(13, 6.0f); // band 2 gain = +6 dB (freq=220, wait band 4=1800 or b3_gain=650)
    eq->setParameter(12, 1000.0f);
    REQUIRE(eq->waitForPendingWork(3000));

    std::array<float, kSubBlockSize> inL{}, inR{}, outL{}, outR{};
    std::array<PortView, 2> ins{PortView{SignalType::Audio, inL}, PortView{SignalType::Audio, inR}};
    std::array<PortView, 2> outs{PortView{SignalType::Audio, outL}, PortView{SignalType::Audio, outR}};
    ProcessContext ctx{};
    ctx.sampleRate = 48000.0;
    ctx.numSamples = kSubBlockSize;

    std::array<float, 576> ir{};
    for (size_t blk = 0; blk < 9; ++blk) {
        inL.fill(0.0f);
        inR.fill(0.0f);
        if (blk == 0) {
            inL[0] = 1.0f;
            inR[0] = 1.0f;
        }
        {
            plugit::testing::ScopedNoAllocs guard;
            eq->processSubBlock(ctx, ins, outs);
            REQUIRE(guard.count() == 0);
        }
        std::copy_n(outL.data(), kSubBlockSize, ir.data() + blk * kSubBlockSize);
    }

    size_t peakIdx = 0;
    float peakVal = 0.0f;
    for (size_t i = 0; i < ir.size(); ++i) {
        if (std::abs(ir[i]) > peakVal) {
            peakVal = std::abs(ir[i]);
            peakIdx = i;
        }
    }
    REQUIRE(peakIdx == 256u);
    REQUIRE(peakVal > 1.0f);
    for (size_t k = 1; k <= 64; ++k)
        REQUIRE(ir[256u - k] == Catch::Approx(ir[256u + k]).margin(1.0e-4f));

    // Switch dynamically to Zero-Latency (0) & Natural (1)
    eq->setParameter(static_cast<uint32_t>(8 * 5), 0.0f);
    REQUIRE(eq->getLatencySamples() == 0u);
    eq->setParameter(static_cast<uint32_t>(8 * 5), 1.0f);
    REQUIRE(eq->getLatencySamples() == 1u);

    // InlineLinearPhaseEqView drag updates PatchDocument + zero child overlap
    PlugitAudioProcessor uiProc;
    registerAllBuiltinNodes(uiProc.registry());
    uint64_t eqId = 0;
    {
        std::lock_guard<std::mutex> lock(uiProc.modelMutex());
        auto& d = uiProc.patchDocument();
        d.clear(false);
        eqId = d.addNode(uiProc.registry(), "flt.linear_phase_eq", 100, 100, false);
        d.exportConfig().realtimeOversampling = 4;
        d.exportConfig().offlineOversampling = 8;
        d.exportConfig().exposeHqOversamplingHeader = true;
    }
    {
        InlineLinearPhaseEqView view(uiProc, eqId);
        view.setSize(320, 140);
        view.resized();
        REQUIRE_FALSE(view.hasAnyChildOverlap());
        view.dragBandForTest(3, 1250.0f, -7.5f);
        std::lock_guard<std::mutex> lock(uiProc.modelMutex());
        const auto* nm = uiProc.patchDocument().findNodeRecursive(eqId);
        REQUIRE(nm != nullptr);
        REQUIRE(nm->params.at("b3_freq") == Catch::Approx(1250.0f).margin(1.0f));
        REQUIRE(nm->params.at("b3_gain") == Catch::Approx(-7.5f).margin(0.05f));
    }

    // Export manifest codegen & help patch verification
    {
        std::lock_guard<std::mutex> lock(uiProc.modelMutex());
        ExportRequest req;
        req.formats = {ExportFormat::VST3};
        const auto rep = ExportValidator::validate(uiProc.patchDocument(), req);
        const auto hdr = ManifestCodegen::renderManifestHeader(rep);
        REQUIRE(hdr.find("kRealtimeOversampling = 4") != std::string::npos);
        REQUIRE(hdr.find("kOfflineOversampling = 8") != std::string::npos);
        REQUIRE(hdr.find("kExposeHqOversamplingHeader = true") != std::string::npos);
    }

    const std::filesystem::path helpPath = std::filesystem::path(PLUGIT_REPO_ROOT) / "assets/help/flt.linear_phase_eq.plugit";
    std::ifstream hfs(helpPath);
    REQUIRE(hfs.good());
    PatchDocument hDoc;
    REQUIRE(hDoc.fromJson(nlohmann::json::parse(hfs), reg));
    const auto hRes = hDoc.compile(48000.0, kSubBlockSize, reg);
    REQUIRE(hRes.success);
    REQUIRE(hRes.tape != nullptr);
}
