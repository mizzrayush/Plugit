// Phase 7 Section L (7.172 - 7.178): Signalsmith Stretch pitch/formant & Vocal Auto-Tune tests.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "AllocGuard.h"
#include "plugit/core/dsp/PhysicalModelingKernels.h"
#include "plugit/core/dsp/StretchPitchEngine.h"
#include "plugit/editor/InlineStretchNodeView.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/export/ManifestCodegen.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <juce_events/juce_events.h>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>

using namespace plugit::core;
using namespace plugit::core::dsp;
using namespace plugit::editor;
using namespace plugit::exporter;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::runtime;

namespace {

struct GuiInitGuardL {
    juce::ScopedJuceInitialiser_GUI init;
};

float measureDominantHz(const std::vector<float>& buf, double sr, float minHz, float maxHz)
{
    YinPitchTracker yin;
    yin.prepare(sr);
    for (float s : buf)
        yin.pushSample(s);
    const float f = yin.frequencyHz();
    if (f >= minHz && f <= maxHz)
        return f;
    return f;
}

} // namespace

TEST_CASE("Phase 7 L: fx.stretch_pitch octave/fifth accuracy, YIN scale-lock auto-tune & ScopedNoAllocs (7.172-7.178)",
          "[phase7][stretch]")
{
    GuiInitGuardL gui;

    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    const auto* meta = reg.find("fx.stretch_pitch");
    REQUIRE(meta != nullptr);
    REQUIRE(meta->category == "Effects");

    auto node = reg.create("fx.stretch_pitch");
    REQUIRE(node != nullptr);
    REQUIRE(node->getPorts().size() == 8u);
    REQUIRE(node->getParameters().size() == 11u);

    const double sr = 48000.0;
    node->prepare(sr, kSubBlockSize);
    REQUIRE(node->getLatencySamples() > 0u);

    auto runSinePitchShift = [&](double inHz, float semis, bool autoTune) -> float {
        node->reset();
        node->setParameter(0, semis);                 // semitones
        node->setParameter(3, 1.0f);                  // formantLock On
        node->setParameter(5, 1.0f);                  // mix
        node->setParameter(6, autoTune ? 1.0f : 0.0f);// autoTune
        node->setParameter(7, 1.0f);                  // Major scale
        node->setParameter(8, 0.0f);                  // C root
        node->setParameter(9, 2.0f);                  // fast retune

        std::array<float, kSubBlockSize> inL{}, inR{}, pitchCv{}, fmtCv{};
        std::array<float, kSubBlockSize> outL{}, outR{}, detOut{}, corrOut{};
        std::array<PortView, 4> ins{
            PortView{SignalType::Audio, inL},
            PortView{SignalType::Audio, inR},
            PortView{SignalType::CV, pitchCv},
            PortView{SignalType::CV, fmtCv},
        };
        std::array<PortView, 4> outs{
            PortView{SignalType::Audio, outL},
            PortView{SignalType::Audio, outR},
            PortView{SignalType::CV, detOut},
            PortView{SignalType::CV, corrOut},
        };
        ProcessContext ctx{};
        ctx.sampleRate = sr;
        ctx.numSamples = kSubBlockSize;

        std::vector<float> tail;
        tail.reserve(8192);
        double phase = 0.0;
        const size_t totalBlocks = 400; // ~0.53s so STFT latency & YIN settle cleanly
        for (size_t blk = 0; blk < totalBlocks; ++blk) {
            for (size_t i = 0; i < kSubBlockSize; ++i) {
                const float s = static_cast<float>(0.6 * std::sin(phase));
                inL[i] = s;
                inR[i] = s;
                phase += 2.0 * 3.141592653589793 * inHz / sr;
            }
            // Also sweep semitones/formant slightly mid-run only if manual to prove zero alloc under live sweep
            if (!autoTune && blk == 100)
                node->setParameter(2, 3.0f);

            {
                plugit::testing::ScopedNoAllocs guard;
                node->processSubBlock(ctx, ins, outs);
                REQUIRE(guard.count() == 0);
            }
            if (blk >= totalBlocks - 128) {
                for (float v : outL) {
                    REQUIRE(std::isfinite(v));
                    tail.push_back(v);
                }
            }
        }
        return measureDominantHz(tail, sr, 80.0f, 1200.0f);
    };

    // +12 semitones octave (220 Hz -> 440 Hz)
    const float outOct = runSinePitchShift(220.0, 12.0f, false);
    REQUIRE(outOct == Catch::Approx(440.0f).margin(12.0f));

    // +7 semitones fifth (220 Hz -> 329.63 Hz)
    const float outFifth = runSinePitchShift(220.0, 7.0f, false);
    REQUIRE(outFifth == Catch::Approx(329.63f).margin(10.0f));

    // Vocal auto-tune scale-lock: detuned 450 Hz (+38.9 ct sharp from A4 440 Hz in C Major) snaps within +-5 cents!
    const float tunedHz = runSinePitchShift(450.0, 0.0f, true);
    const float errCents = std::abs(1200.0f * std::log2(std::max(20.0f, tunedHz) / 440.0f));
    INFO("Auto-tuned 450 Hz -> " << tunedHz << " Hz (errCents=" << errCents << ")");
    REQUIRE(errCents <= 5.0f);

    // Multi-sample-rate safety + zero-alloc across 44.1k .. 192k Hz
    for (double testSr : {44100.0, 48000.0, 96000.0, 192000.0}) {
        node->prepare(testSr, kSubBlockSize);
        REQUIRE(node->getLatencySamples() > 0u);
        std::array<float, kSubBlockSize> a{}, b{}, c{}, d{};
        std::array<PortView, 4> ins{PortView{SignalType::Audio, a}, PortView{SignalType::Audio, a}, PortView{SignalType::CV, b}, PortView{SignalType::CV, b}};
        std::array<PortView, 4> outs{PortView{SignalType::Audio, c}, PortView{SignalType::Audio, d}, PortView{SignalType::CV, a}, PortView{SignalType::CV, b}};
        ProcessContext ctx{};
        ctx.sampleRate = testSr;
        ctx.numSamples = kSubBlockSize;
        plugit::testing::ScopedNoAllocs guard;
        node->processSubBlock(ctx, ins, outs);
        REQUIRE(guard.count() == 0);
    }

    // InlineStretchNodeView zero-overlap + Selective export ManifestCodegen + help patch
    PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());
    uint64_t sid = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        doc.clear(false);
        sid = doc.addNode(proc.registry(), "fx.stretch_pitch", 100, 100, false);
        const uint64_t outId = doc.addNode(proc.registry(), "core.audio_out", 340, 100, false);
        doc.addCable(SignalType::Audio, sid, 0, outId, 0, false);
        doc.addCable(SignalType::Audio, sid, 1, outId, 1, false);
    }
    {
        InlineStretchNodeView view(proc, sid);
        view.setSize(280, 78);
        view.resized();
        REQUIRE_FALSE(view.hasAnyChildOverlap());
    }
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        ExportRequest req;
        req.formats = {ExportFormat::VST3};
        const auto rep = ExportValidator::validate(proc.patchDocument(), req);
        REQUIRE(rep.valid);
        const auto regSrc = ManifestCodegen::renderUsedNodesRegister(rep);
        REQUIRE(regSrc.find("register_fx_stretch_pitch") != std::string::npos);
    }

    const std::filesystem::path helpPath = std::filesystem::path(PLUGIT_REPO_ROOT) / "assets/help/fx.stretch_pitch.plugit";
    std::ifstream hfs(helpPath);
    REQUIRE(hfs.good());
    PatchDocument hDoc;
    REQUIRE(hDoc.fromJson(nlohmann::json::parse(hfs), reg));
    const auto hRes = hDoc.compile(48000.0, kSubBlockSize, reg);
    REQUIRE(hRes.success);
    REQUIRE(hRes.tape != nullptr);
}
