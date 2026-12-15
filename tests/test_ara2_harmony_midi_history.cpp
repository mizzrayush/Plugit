// ARA2 Commercial Depth Tests: Note Operations (Split/Join/Sibilance), 4-Voice Harmony,
// Standard MIDI Extraction, Transactional Undo History, MultiClipBank & ara.harmony_gen RT Guard
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "AllocGuard.h"
#include "plugit/core/ara/AraClipRenderEngine.h"
#include "plugit/core/ara/AraEditHistory.h"
#include "plugit/core/ara/AraHarmonyEngine.h"
#include "plugit/core/ara/AraMidiExtractor.h"
#include "plugit/core/ara/AraMultiClipBank.h"
#include "plugit/core/ara/AraNoteOperations.h"
#include "plugit/core/ara/AraPitchAnalyzer.h"
#include "plugit/core/ara/AraSharedClipStore.h"
#include "plugit/core/ara/AraTransientDetector.h"
#include "plugit/nodes/AraNodes.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/NodeRegistry.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

using namespace plugit::core;
using namespace plugit::core::ara;
using namespace plugit::nodes;

namespace {

std::vector<float> makePitchSine(double sr, double freqHz, double sec)
{
    const size_t n = static_cast<size_t>(std::llround(sr * sec));
    std::vector<float> v(n, 0.0f);
    for (size_t i = 0; i < n; ++i)
        v[i] = 0.5f * std::sin(static_cast<float>(2.0 * 3.14159265358979323846 * freqHz * static_cast<double>(i) / sr));
    return v;
}

std::vector<float> makeHighFreqSibilantNoise(size_t n)
{
    std::vector<float> v(n, 0.0f);
    uint32_t state = 0x12345678u;
    float prev = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        state = state * 1664525u + 1013904223u;
        const float white = (static_cast<float>(state & 0xFFFFu) / 32768.0f) - 1.0f;
        const float hp = white - 0.92f * prev;
        prev = white;
        v[i] = 0.45f * hp;
    }
    return v;
}

} // namespace

TEST_CASE("ARA2 NoteOperations: sibilance classification, split, join & leveling", "[ara2][note_ops]")
{
    const double sr = 48000.0;
    const auto voiced = makePitchSine(sr, 261.63, 0.5);
    const auto fricative = makeHighFreqSibilantNoise(24000);

    const float voicedSib = AraNoteOperations::computeSibilanceRatio(voiced, 0, static_cast<int64_t>(voiced.size()), sr);
    const float fricSib = AraNoteOperations::computeSibilanceRatio(fricative, 0, static_cast<int64_t>(fricative.size()), sr);
    REQUIRE(voicedSib < 0.25f);
    REQUIRE(fricSib > 0.55f);

    std::vector<AraNoteSegment> notes;
    AraNoteSegment n1;
    n1.id = 1;
    n1.startSample = 0;
    n1.endSample = 24000;
    n1.detectedMidiPitch = 60.0f;
    n1.pitchOffsetSemitones = 2.0f;
    for (size_t i = 0; i < 32; ++i)
        n1.pitchCurve[i] = (static_cast<float>(i) / 31.0f) - 0.5f;
    notes.push_back(n1);

    const uint64_t rightId = AraNoteOperations::splitNoteAtSample(notes, 1, 12000, voiced, sr);
    REQUIRE(rightId != 0);
    REQUIRE(notes.size() == 2);
    REQUIRE(notes[0].endSample == 12000);
    REQUIRE(notes[1].startSample == 12000);
    REQUIRE(notes[1].endSample == 24000);
    REQUIRE(notes[1].id == rightId);

    const uint64_t foundNext = AraNoteOperations::findAdjacentRightNoteId(notes, notes[0].id);
    REQUIRE(foundNext == rightId);

    REQUIRE(AraNoteOperations::joinAdjacentNotes(notes, notes[0].id, rightId, voiced, sr));
    REQUIRE(notes.size() == 1);
    REQUIRE(notes[0].startSample == 0);
    REQUIRE(notes[0].endSample == 24000);

    notes[0].sibilanceRatio = 0.05f;
    AraNoteOperations::normalizeNoteGainToTargetRms(voiced, notes, -16.0f);
    REQUIRE(std::isfinite(notes[0].gainDb));
}

TEST_CASE("ARA2 HarmonyEngine: presets, diatonic/chord resolution & 4-voice render", "[ara2][harmony]")
{
    const double sr = 48000.0;
    const auto src = AraPitchAnalyzer::generateSyntheticVocalClip(sr, 1.2);
    std::vector<float> mono(src.left.size(), 0.0f);
    for (size_t i = 0; i < mono.size(); ++i)
        mono[i] = 0.5f * (src.left[i] + src.right[i]);

    AraAnalysisResult an;
    an.sampleRate = sr;
    an.totalSamples = src.numSamples();
    an.notes = AraPitchAnalyzer::segmentNotes(mono, AraPitchAnalyzer::extractPitchTrack(mono, sr), sr);
    an.chords = AraPitchAnalyzer::detectChords(an.notes, an.totalSamples, sr, 120.0);

    // Diatonic Major 3rd above C4 (MIDI 60 -> E4 = +4 semitones)
    const float major3rd = AraHarmonyEngine::computeDiatonicIntervalSemis(60.0f, 0, AraScaleType::Major, 2, 0);
    REQUIRE(major3rd == Catch::Approx(4.0f));
    // Natural Minor 3rd above C4 (MIDI 60 -> Eb4 = +3 semitones)
    const float minor3rd = AraHarmonyEngine::computeDiatonicIntervalSemis(60.0f, 0, AraScaleType::Minor, 2, 0);
    REQUIRE(minor3rd == Catch::Approx(3.0f));

    for (int m = 1; m <= 6; ++m) {
        const auto cfg = AraHarmonyEngine::makePresetConfig(static_cast<AraHarmonyVoicingMode>(m), 0.45f, 0.85f);
        REQUIRE(cfg.mode == static_cast<AraHarmonyVoicingMode>(m));
        REQUIRE(cfg.voices[0].enabled);
    }

    AraMusicalContext ctx;
    ctx.rootPitchClass = 0;
    ctx.scale = AraScaleType::Major;
    ctx.tempoBpm = 120.0;

    const auto gospel = AraHarmonyEngine::makePresetConfig(AraHarmonyVoicingMode::Gospel4, 0.5f, 0.9f);
    std::vector<float> hL, hR;
    AraHarmonyEngine::renderHarmonyOverlay(src, an, ctx, gospel, hL, hR);
    REQUIRE(hL.size() == src.left.size());
    REQUIRE(hR.size() == src.right.size());

    float energyL = 0.0f;
    float energyR = 0.0f;
    float diffLR = 0.0f;
    for (size_t i = 0; i < hL.size(); ++i) {
        REQUIRE(std::isfinite(hL[i]));
        REQUIRE(std::isfinite(hR[i]));
        energyL += std::abs(hL[i]);
        energyR += std::abs(hR[i]);
        diffLR += std::abs(hL[i] - hR[i]);
    }
    REQUIRE(energyL > 1.0f);
    REQUIRE(energyR > 1.0f);
    REQUIRE(diffLR > 0.1f);
}

TEST_CASE("ARA2 MidiExtractor: extracts notes + pitch bends and serializes valid SMF Type-0", "[ara2][midi]")
{
    AraAnalysisResult an;
    an.sampleRate = 48000.0;
    an.totalSamples = 48000;
    an.detectedTempoBpm = 120.0;

    AraNoteSegment n1;
    n1.id = 1; n1.startSample = 0; n1.endSample = 24000;
    n1.detectedMidiPitch = 60.0f; n1.pitchOffsetSemitones = 2.0f; n1.confidence = 0.9f;
    AraNoteSegment n2;
    n2.id = 2; n2.startSample = 24000; n2.endSample = 48000;
    n2.detectedMidiPitch = 64.0f; n2.confidence = 0.85f;
    an.notes = {n1, n2};

    AraMusicalContext ctx;
    ctx.tempoBpm = 120.0;
    ctx.timeSigNum = 4;
    ctx.timeSigDen = 4;

    const auto track = AraMidiExtractor::extractMidiTrack(an, ctx, 480, 0, false, true);
    REQUIRE(!track.events.empty());

    bool sawNote62 = false;
    bool sawNote64 = false;
    bool sawPitchBend = false;
    for (const auto& ev : track.events) {
        if ((ev.status & 0xF0u) == 0x90u && ev.data1 == 62) sawNote62 = true;
        if ((ev.status & 0xF0u) == 0x90u && ev.data1 == 64) sawNote64 = true;
        if (ev.isPitchBend) sawPitchBend = true;
    }
    REQUIRE(sawNote62);
    REQUIRE(sawNote64);
    REQUIRE(sawPitchBend);

    const auto smf = AraMidiExtractor::serializeStandardMidiFile(track);
    REQUIRE(smf.size() > 26);
    // Header MThd + MTrk + trailing FF 2F 00 End-of-Track
    REQUIRE(smf[0] == 'M');
    REQUIRE(smf[1] == 'T');
    REQUIRE(smf[2] == 'h');
    REQUIRE(smf[3] == 'd');
    REQUIRE(smf[14] == 'M');
    REQUIRE(smf[15] == 'T');
    REQUIRE(smf[16] == 'r');
    REQUIRE(smf[17] == 'k');
    REQUIRE(smf[smf.size() - 3] == 0xFFu);
    REQUIRE(smf[smf.size() - 2] == 0x2Fu);
    REQUIRE(smf[smf.size() - 1] == 0x00u);
}

TEST_CASE("ARA2 EditHistory: undo/redo snapshots & continuous drag coalescing", "[ara2][history]")
{
    AraEditHistory hist;
    AraAnalysisResult a0;
    AraNoteSegment seg;
    seg.id = 1; seg.startSample = 0; seg.endSample = 10000; seg.detectedMidiPitch = 60.0f;
    a0.notes.push_back(seg);
    AraRenderSettings s0;
    AraHarmonyConfig h0;
    hist.resetBaseline(a0, s0, h0);

    // Coalesce 4 consecutive drag ticks under same label -> 1 undo step restoring 0.0f
    for (int step = 1; step <= 4; ++step) {
        auto aPrev = a0;
        aPrev.notes[0].pitchOffsetSemitones = static_cast<float>(step - 1);
        auto aNext = a0;
        aNext.notes[0].pitchOffsetSemitones = static_cast<float>(step);
        hist.recordMutation("Pitch Drag", aPrev, s0, h0, aNext, s0, h0, true);
    }
    REQUIRE(hist.undoDepth() == 1);
    REQUIRE(hist.canUndo());
    REQUIRE(hist.undoLabel() == "Pitch Drag");

    AraEditSnapshot restored;
    REQUIRE(hist.undo(restored));
    REQUIRE(restored.analysis.notes[0].pitchOffsetSemitones == Catch::Approx(0.0f));
    REQUIRE(hist.canRedo());

    REQUIRE(hist.redo(restored));
    REQUIRE(restored.analysis.notes[0].pitchOffsetSemitones == Catch::Approx(4.0f));
}

TEST_CASE("ARA2 MultiClipBank: guide designation & cross-clip VocAlign alignment", "[ara2][multiclip]")
{
    const double sr = 48000.0;
    AraMultiClipBank bank;

    AraClipSlot guide;
    guide.clipId = "guide";
    guide.clipName = "Lead Guide";
    guide.source = AraPitchAnalyzer::generateSyntheticVocalClip(sr, 1.0);
    guide.isGuideClip = true;

    AraClipSlot dub;
    dub.clipId = "dub1";
    dub.clipName = "Harmony Dub";
    dub.source = guide.source;
    // Shift dub by 300 samples to simulate slightly late backing double
    std::rotate(dub.source.left.rbegin(), dub.source.left.rbegin() + 300, dub.source.left.rend());
    std::rotate(dub.source.right.rbegin(), dub.source.right.rbegin() + 300, dub.source.right.rend());

    bank.upsertClip(std::move(guide));
    bank.upsertClip(std::move(dub));
    REQUIRE(bank.clipCount() == 2);
    REQUIRE(bank.setGuideClipId("guide"));

    std::vector<AraWarpMarker> aligned;
    REQUIRE(bank.alignClipToGuide("dub1", "guide", 0.9f, aligned));
    REQUIRE(!aligned.empty());

    const auto summary = bank.buildRegionSummary();
    REQUIRE(summary.size() == 2);
}

TEST_CASE("ARA2 Node ara.harmony_gen: zero-alloc RT verification across voicing modes", "[ara2][nodes][harmony]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    REQUIRE(reg.contains("ara.harmony_gen"));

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
    an.chords = AraPitchAnalyzer::detectChords(an.notes, an.totalSamples, sr, 120.0);
    store.publishClip(AraClipRenderEngine::renderClip(src, an, {}, {}, 1));

    auto node = reg.create("ara.harmony_gen");
    REQUIRE(node != nullptr);
    auto* iface = dynamic_cast<AraNodeInterface*>(node.get());
    REQUIRE(iface != nullptr);
    iface->setSharedClipStore(&store);
    node->prepare(sr, kSubBlockSize);

    std::array<float, kSubBlockSize> inL{}, inR{}, pitchCv{}, outL{}, outR{}, rootCv{};
    for (size_t i = 0; i < kSubBlockSize; ++i) {
        inL[i] = 0.35f * std::sin(static_cast<float>(i) * 0.14f);
        inR[i] = inL[i];
    }

    const std::array<PortView, 3> inViews = {{
        {SignalType::Audio, inL},
        {SignalType::Audio, inR},
        {SignalType::CV, pitchCv},
    }};
    std::array<PortView, 3> outViews = {{
        {SignalType::Audio, outL},
        {SignalType::Audio, outR},
        {SignalType::CV, rootCv},
    }};

    ProcessContext ctx;
    ctx.sampleRate = sr;
    ctx.numSamples = kSubBlockSize;
    ctx.isPlaying = true;

    for (int mode = 0; mode <= 6; ++mode) {
        node->setParameter(0, static_cast<float>(mode)); // voicing
        node->setParameter(1, 0.55f);                     // wetMix
        plugit::testing::ScopedNoAllocs guard;
        node->processSubBlock(ctx, inViews, outViews);
        REQUIRE(guard.count() == 0);
        for (float s : outL) REQUIRE(std::isfinite(s));
        for (float s : outR) REQUIRE(std::isfinite(s));
    }
}
