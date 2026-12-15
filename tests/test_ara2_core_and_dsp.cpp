// ARA2 Core Offline Analysis, Render Engine, Lock-Free Shared Clip Store & DSP Node Tests
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "AllocGuard.h"
#include "plugit/core/ara/AraClipRenderEngine.h"
#include "plugit/core/ara/AraPitchAnalyzer.h"
#include "plugit/core/ara/AraSharedClipStore.h"
#include "plugit/core/ara/AraTransientDetector.h"
#include "plugit/core/ara/AraTypes.h"
#include "plugit/nodes/AraNodes.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/NodeRegistry.h"
#include <array>
#include <chrono>
#include <cmath>
#include <thread>
#include <vector>

using namespace plugit::core;
using namespace plugit::core::ara;
using namespace plugit::nodes;

namespace {

std::vector<float> makeSineTone(double sr, double freqHz, double durationSec, float amp = 0.6f)
{
    const size_t n = static_cast<size_t>(std::llround(sr * durationSec));
    std::vector<float> out(n, 0.0f);
    for (size_t i = 0; i < n; ++i)
        out[i] = amp * std::sin(static_cast<float>(2.0 * 3.14159265358979323846 * freqHz * static_cast<double>(i) / sr));
    return out;
}

std::vector<float> makeImpulseTrain(double sr, double bpm, double durationSec)
{
    const size_t n = static_cast<size_t>(std::llround(sr * durationSec));
    std::vector<float> out(n, 0.0f);
    const size_t step = static_cast<size_t>(std::llround((60.0 / bpm) * sr));
    for (size_t base = static_cast<size_t>(sr * 0.1); base < n; base += step) {
        for (size_t j = 0; j < 240 && base + j < n; ++j) {
            const float env = std::exp(-static_cast<float>(j) / 36.0f);
            out[base + j] = env * ((j % 2 == 0) ? 0.9f : -0.7f);
        }
    }
    return out;
}

} // namespace

TEST_CASE("ARA2 Core: YIN pitch track, segmentation, key detection & scale quantize", "[ara2][core]")
{
    const double sr = 48000.0;
    const auto clip = AraPitchAnalyzer::generateSyntheticVocalClip(sr, 4.0);
    REQUIRE(clip.numSamples() == 192000);

    std::vector<float> mono(clip.left.size(), 0.0f);
    for (size_t i = 0; i < mono.size(); ++i)
        mono[i] = 0.5f * (clip.left[i] + clip.right[i]);

    const auto frames = AraPitchAnalyzer::extractPitchTrack(mono, sr);
    REQUIRE(frames.size() > 50);

    const auto notes = AraPitchAnalyzer::segmentNotes(mono, frames, sr);
    REQUIRE(notes.size() >= 6);
    for (const auto& n : notes) {
        REQUIRE(n.endSample > n.startSample);
        REQUIRE(n.detectedMidiPitch >= 54.0f);
        REQUIRE(n.detectedMidiPitch <= 74.0f);
        REQUIRE(n.confidence > 0.5f);
    }

    int root = -1;
    AraScaleType scale = AraScaleType::Chromatic;
    AraPitchAnalyzer::estimateKeyAndScale(notes, root, scale);
    REQUIRE(root >= 0);
    REQUIRE(root < 12);

    const auto chords = AraPitchAnalyzer::detectChords(notes, clip.numSamples(), sr, 120.0);
    REQUIRE(!chords.empty());

    // Pure A4 (440 Hz = MIDI 69) accurate detection check
    const auto a4 = makeSineTone(sr, 440.0, 0.5);
    const auto a4Frames = AraPitchAnalyzer::extractPitchTrack(a4, sr);
    REQUIRE(!a4Frames.empty());
    float voicedSum = 0.0f;
    int voicedCnt = 0;
    for (const auto& f : a4Frames) {
        if (f.confidence > 0.6f) {
            voicedSum += f.midiPitch;
            ++voicedCnt;
        }
    }
    REQUIRE(voicedCnt > 3);
    REQUIRE(voicedSum / static_cast<float>(voicedCnt) == Catch::Approx(69.0f).margin(0.15f));

    // Scale quantize C# (61) -> C or D in C Major
    const float q = AraPitchAnalyzer::quantizeMidiToScale(61.2f, 0, AraScaleType::Major);
    REQUIRE((q == Catch::Approx(60.0f) || q == Catch::Approx(62.0f)));
}

TEST_CASE("ARA2 Core: Transient onset detector, tempo estimate, grid quantize & dub alignment", "[ara2][core]")
{
    const double sr = 48000.0;
    const auto guide = makeImpulseTrain(sr, 120.0, 3.0);
    auto markers = AraTransientDetector::detectTransients(guide, sr, 0.6f);
    REQUIRE(markers.size() >= 4);

    const double estBpm = AraTransientDetector::estimateTempoBpm(markers, static_cast<int64_t>(guide.size()), sr);
    REQUIRE(estBpm == Catch::Approx(120.0).margin(3.0));

    // Shift markers slightly off-grid then quantize to 16th grid
    for (auto& m : markers)
        m.sourceSample += 600;
    AraTransientDetector::quantizeWarpMarkersToGrid(markers, sr, 120.0, 4, 1.0f);
    int64_t prevTarget = -1;
    for (const auto& m : markers) {
        REQUIRE(m.targetSample >= prevTarget);
        prevTarget = m.targetSample;
    }

    // Guide-to-Dub transient alignment pulls delayed dub markers toward guide
    std::vector<float> dub(guide.size(), 0.0f);
    for (size_t i = 1500; i < guide.size(); ++i)
        dub[i] = guide[i - 1500];
    const auto aligned = AraTransientDetector::alignDubToGuide(guide, dub, sr, 1.0f);
    REQUIRE(!aligned.empty());
    bool anyPulledEarlier = false;
    for (const auto& wm : aligned) {
        if (wm.targetSample < wm.sourceSample)
            anyPulledEarlier = true;
    }
    REQUIRE(anyPulledEarlier);
}

TEST_CASE("ARA2 Core: Signalsmith ClipRenderEngine & lock-free AraSharedClipStore epoch safety", "[ara2][core]")
{
    const double sr = 48000.0;
    const auto src = AraPitchAnalyzer::generateSyntheticVocalClip(sr, 1.5);
    AraAnalysisResult analysis;
    std::vector<float> mono(src.left.size(), 0.0f);
    for (size_t i = 0; i < mono.size(); ++i)
        mono[i] = 0.5f * (src.left[i] + src.right[i]);

    const auto frames = AraPitchAnalyzer::extractPitchTrack(mono, sr);
    analysis.sampleRate = sr;
    analysis.totalSamples = src.numSamples();
    analysis.notes = AraPitchAnalyzer::segmentNotes(mono, frames, sr);
    analysis.warpMarkers = AraTransientDetector::detectTransients(mono, sr, 0.55f);
    REQUIRE(!analysis.notes.empty());
    analysis.notes[0].pitchOffsetSemitones = 3.0f;
    analysis.notes[0].formantShiftSemitones = -2.0f;

    AraMusicalContext ctx{};
    AraRenderSettings set{};
    set.globalPitchSnap = 0.85f;
    set.preserveFormants = true;

    auto rendered = AraClipRenderEngine::renderClip(src, analysis, ctx, set, 1);
    REQUIRE(rendered != nullptr);
    REQUIRE(rendered->numSamples() == src.numSamples());

    double energy = 0.0;
    for (int64_t i = 0; i < rendered->numSamples(); ++i) {
        REQUIRE(std::isfinite(rendered->left[static_cast<size_t>(i)]));
        REQUIRE(std::isfinite(rendered->right[static_cast<size_t>(i)]));
        energy += std::abs(rendered->left[static_cast<size_t>(i)]);
    }
    REQUIRE(energy > 5.0);

    AraSharedClipStore store;
    store.publishClip(std::move(rendered));
    REQUIRE(store.publishedVersion() == 1);

    std::array<float, kSubBlockSize> outL{};
    std::array<float, kSubBlockSize> outR{};
    float pitch = 0.0f;
    bool gate = false;
    bool trig = false;
    {
        plugit::testing::ScopedNoAllocs guard;
        store.readStereoBlock(2400.0, 1.0, kSubBlockSize, true, 0, 0,
                              outL.data(), outR.data(), pitch, gate, trig);
        REQUIRE(guard.count() == 0);
    }

    // Background worker async analyze + render completes cleanly
    AraAnalysisWorker worker(store);
    worker.submitAnalyzeAndRender(src, ctx, set);
    for (int iter = 0; iter < 150 && (worker.isBusy() || store.publishedVersion() < 2); ++iter)
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    REQUIRE(store.publishedVersion() >= 2);
    REQUIRE(store.reclaimRetired() >= 1);
}

TEST_CASE("ARA2 DSP Nodes: ara.clip_reader, ara.pitch_editor, ara.time_align RT safety", "[ara2][nodes]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    REQUIRE(reg.contains("ara.clip_reader"));
    REQUIRE(reg.contains("ara.pitch_editor"));
    REQUIRE(reg.contains("ara.time_align"));

    const double sr = 48000.0;
    AraSharedClipStore store;
    const auto src = AraPitchAnalyzer::generateSyntheticVocalClip(sr, 1.0);
    AraAnalysisResult an;
    an.sampleRate = sr;
    an.totalSamples = src.numSamples();
    std::vector<float> mono(src.left.size(), 0.0f);
    for (size_t i = 0; i < mono.size(); ++i)
        mono[i] = 0.5f * (src.left[i] + src.right[i]);
    an.notes = AraPitchAnalyzer::segmentNotes(mono, AraPitchAnalyzer::extractPitchTrack(mono, sr), sr);
    an.warpMarkers = AraTransientDetector::detectTransients(mono, sr, 0.55f);
    store.publishClip(AraClipRenderEngine::renderClip(src, an, {}, {}, 1));
    store.setAuditionPlaying(true);

    auto runRtNodeCheck = [&](const char* typeId, const std::array<float, kSubBlockSize>& inL) {
        auto node = reg.create(typeId);
        REQUIRE(node != nullptr);
        auto* araIface = dynamic_cast<AraNodeInterface*>(node.get());
        REQUIRE(araIface != nullptr);
        araIface->setSharedClipStore(&store);
        node->prepare(sr, kSubBlockSize);

        const auto ports = node->getPorts();
        std::vector<std::array<float, kSubBlockSize>> inBufs;
        std::vector<std::array<float, kSubBlockSize>> outBufs;
        for (const auto& p : ports) {
            if (!p.isOutput) inBufs.emplace_back(inL);
            else outBufs.emplace_back();
        }
        std::vector<PortView> inViews;
        std::vector<PortView> outViews;
        size_t inIdx = 0, outIdx = 0;
        for (const auto& p : ports) {
            if (!p.isOutput)
                inViews.push_back(PortView{p.type, inBufs[inIdx++]});
            else
                outViews.push_back(PortView{p.type, outBufs[outIdx++]});
        }

        ProcessContext ctx;
        ctx.sampleRate = sr;
        ctx.numSamples = kSubBlockSize;
        ctx.isPlaying = true;

        {
            plugit::testing::ScopedNoAllocs guard;
            node->processSubBlock(ctx, inViews, outViews);
            REQUIRE(guard.count() == 0);
        }
        for (size_t i = 0; i < kSubBlockSize; ++i) {
            REQUIRE(std::isfinite(outViews[0].audioOrCv[i]));
            REQUIRE(std::isfinite(outViews[1].audioOrCv[i]));
        }
    };

    std::array<float, kSubBlockSize> sineIn{};
    for (size_t i = 0; i < kSubBlockSize; ++i)
        sineIn[i] = 0.35f * std::sin(static_cast<float>(i) * 0.1f);

    runRtNodeCheck("ara.clip_reader", sineIn);
    runRtNodeCheck("ara.pitch_editor", sineIn);
    runRtNodeCheck("ara.time_align", sineIn);
}
