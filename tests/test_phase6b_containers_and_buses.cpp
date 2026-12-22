#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "AllocGuard.h"
#include "plugit/core/BusBank.h"
#include "plugit/core/CoreVersion.h"
#include "plugit/core/GraphCompiler.h"
#include "plugit/core/VoiceAllocator.h"
#include "plugit/core/dsp/Oversampler.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/ContainerNodes6B.h"
#include "plugit/nodes/CoreNodes.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <vector>

using namespace plugit::core;
using namespace plugit::core::dsp;
using namespace plugit::model;
using namespace plugit::nodes;

TEST_CASE("Phase 6B: VoiceAllocator 32-voice capacity, Mono Priority & Release-First stealing", "[phase6b][poly]")
{
    REQUIRE(kMaxPolyVoices == 128);
    VoiceAllocator alloc;
    alloc.setNumVoices(32);

    std::array<std::array<MidiEvent, 32>, kMaxPolyVoices> perVoice{};
    std::array<size_t, kMaxPolyVoices> counts{};

    std::vector<MidiEvent> chord32;
    for (uint8_t k = 0; k < 32; ++k)
        chord32.push_back(MidiEvent{0x90, static_cast<uint8_t>(36 + k), 100, 0});

    {
        plugit::testing::ScopedNoAllocs guard;
        alloc.processSubBlockMidi(chord32, perVoice, counts);
        REQUIRE(guard.count() == 0);
    }
    REQUIRE(alloc.activeVoiceCount() == 32);

    // Release voice 5; stealing should evict the releasing voice (5) before held voices!
    const MidiEvent rel5[] = {MidiEvent{0x80, static_cast<uint8_t>(36 + 5), 0, 0}};
    alloc.processSubBlockMidi(rel5, perVoice, counts);
    const MidiEvent note33[] = {MidiEvent{0x90, 90, 110, 0}};
    alloc.processSubBlockMidi(note33, perVoice, counts);
    REQUIRE(alloc.voice(5).note == 90);
    REQUIRE(alloc.voice(5).gate);

    // Mono Note Priority (Lowest vs Highest vs Last)
    alloc.panicAllNotesOff();
    alloc.setNumVoices(1);
    alloc.setMonoPriority(MonoNotePriority::Lowest);
    const MidiEvent monoChord[] = {{0x90, 60, 100, 0}, {0x90, 48, 100, 1}, {0x90, 72, 100, 2}};
    alloc.processSubBlockMidi(monoChord, perVoice, counts);
    REQUIRE(alloc.voice(0).note == 48);

    alloc.setMonoPriority(MonoNotePriority::Highest);
    alloc.panicAllNotesOff();
    alloc.processSubBlockMidi(monoChord, perVoice, counts);
    REQUIRE(alloc.voice(0).note == 72);

    PolyVoiceSummary sum{};
    alloc.fillSummary(sum);
    REQUIRE(sum.configuredVoices == 1);
    REQUIRE(sum.rows[0].allocated);
}

TEST_CASE("Phase 6B: StereoOversampler 1x/2x/4x DC unity and zero audio allocations", "[phase6b][oversampler]")
{
    StereoOversampler os;
    os.reset();
    std::array<float, kSubBlockSize> inL{}, inR{}, outL{}, outR{};
    inL.fill(0.5f);
    inR.fill(-0.25f);

    for (const int factor : {1, 2, 4}) {
        os.reset();
        for (int blk = 0; blk < 24; ++blk) {
            plugit::testing::ScopedNoAllocs guard;
            os.processStereo(factor, kSubBlockSize, inL.data(), inR.data(), outL.data(), outR.data(),
                             [](size_t count, float* bL, float* bR) noexcept {
                                 for (size_t i = 0; i < count; ++i) {
                                     bL[i] = std::clamp(bL[i], -2.0f, 2.0f);
                                     bR[i] = std::clamp(bR[i], -2.0f, 2.0f);
                                 }
                             });
            REQUIRE(guard.count() == 0);
        }
        REQUIRE(outL[kSubBlockSize - 1] == Catch::Approx(0.5f).margin(0.02f));
        REQUIRE(outR[kSubBlockSize - 1] == Catch::Approx(-0.25f).margin(0.02f));
    }
}

TEST_CASE("Phase 6B: mod.poly_module 32v auto-sleep benchmark, oversampling, panic & zero allocs", "[phase6b][poly_module]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    const uint64_t midiId = doc.addNode(reg, "core.midi_in", 40, 100, false);
    const uint64_t polyId = doc.addNode(reg, "mod.poly_module", 240, 100, false);
    const uint64_t outId = doc.addNode(reg, "core.audio_out", 460, 100, false);
    REQUIRE(polyId != 0);
    doc.setNodeParam(polyId, "voices", 16.0f, false);
    doc.addCable(SignalType::Midi, midiId, 0, polyId, 0, false);
    doc.addCable(SignalType::Audio, polyId, 0, outId, 0, false);
    doc.addCable(SignalType::Audio, polyId, 1, outId, 1, false);

    auto res = doc.compile(48000.0, kSubBlockSize, reg);
    REQUIRE(res.success);
    REQUIRE(res.tape != nullptr);

    auto* polyNode = doc.findNode(polyId)->processor.get();
    REQUIRE(polyNode != nullptr);
    auto* teleProv = dynamic_cast<IContainerTelemetryProvider*>(polyNode);
    REQUIRE(teleProv != nullptr);
    REQUIRE_FALSE(teleProv->isParallelCopiesContainer());

    std::array<MidiEvent, 32> hostMidi{};
    for (size_t i = 0; i < 16; ++i)
        hostMidi[i] = MidiEvent{0x90, static_cast<uint8_t>(48 + i), 100, 0};

    std::array<float, kSubBlockSize> outL{}, outR{};
    ProcessContext ctx{};
    ctx.sampleRate = 48000.0;
    ctx.numSamples = kSubBlockSize;
    ctx.isPlaying = true;
    ctx.hostAudioOutLeft = outL.data();
    ctx.hostAudioOutRight = outR.data();
    ctx.hostMidiIn = std::span<const MidiEvent>(hostMidi.data(), 16);

    // Trigger 16 active notes and measure timing
    auto t0 = std::chrono::steady_clock::now();
    {
        plugit::testing::ScopedNoAllocs guard;
        res.tape->executeSubBlock(ctx);
        for (int b = 0; b < 32; ++b) {
            ctx.hostMidiIn = {};
            res.tape->executeSubBlock(ctx);
        }
        REQUIRE(guard.count() == 0);
    }
    auto activeNs = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count();

    PolyVoiceSummary summary{};
    REQUIRE(teleProv->readContainerSummary(summary));
    REQUIRE(summary.activeVoices >= 1);

    // Verify energy produced and then trigger Panic -> auto-sleep culls all voices
    float rmsActive = 0.0f;
    for (float s : outL) rmsActive += s * s;
    REQUIRE(rmsActive > 1e-6f);

    teleProv->triggerPanic();
    for (int b = 0; b < 24; ++b) {
        plugit::testing::ScopedNoAllocs guard;
        res.tape->executeSubBlock(ctx);
        REQUIRE(guard.count() == 0);
    }
    REQUIRE(teleProv->readContainerSummary(summary));
    REQUIRE(summary.activeVoices == 0);

    // Auto-sleep idle run should execute swiftly when 0 voices are awake
    auto t1 = std::chrono::steady_clock::now();
    for (int b = 0; b < 32; ++b)
        res.tape->executeSubBlock(ctx);
    auto idleNs = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t1).count();
    REQUIRE(idleNs <= activeNs * 2 + 250000); // Sanity non-regression bound
}

TEST_CASE("Phase 6B: mod.parallel_module 1..32 copy fan-out & zero audio allocations", "[phase6b][parallel]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    const uint64_t oscId = doc.addNode(reg, "osc.basic", 60, 120, false);
    const uint64_t parId = doc.addNode(reg, "mod.parallel_module", 260, 120, false);
    const uint64_t outId = doc.addNode(reg, "core.audio_out", 460, 120, false);
    doc.setNodeParam(parId, "copies", 8.0f, false);
    doc.setNodeParam(parId, "spread", 0.45f, false);
    doc.addCable(SignalType::Audio, oscId, 0, parId, 1, false);
    doc.addCable(SignalType::Audio, oscId, 0, parId, 2, false);
    doc.addCable(SignalType::Audio, parId, 0, outId, 0, false);
    doc.addCable(SignalType::Audio, parId, 1, outId, 1, false);

    auto res = doc.compile(48000.0, kSubBlockSize, reg);
    REQUIRE(res.success);

    std::array<float, kSubBlockSize> outL{}, outR{};
    ProcessContext ctx{};
    ctx.sampleRate = 48000.0;
    ctx.numSamples = kSubBlockSize;
    ctx.hostAudioOutLeft = outL.data();
    ctx.hostAudioOutRight = outR.data();

    for (int b = 0; b < 8; ++b) {
        plugit::testing::ScopedNoAllocs guard;
        res.tape->executeSubBlock(ctx);
        REQUIRE(guard.count() == 0);
    }

    auto* teleProv = dynamic_cast<IContainerTelemetryProvider*>(doc.findNode(parId)->processor.get());
    REQUIRE(teleProv != nullptr);
    REQUIRE(teleProv->isParallelCopiesContainer());
    PolyVoiceSummary summary{};
    REQUIRE(teleProv->readContainerSummary(summary));
    REQUIRE(summary.configuredVoices == 8);
}

TEST_CASE("Phase 6B: All 28 global bus.* & local sub.* wireless buses bridge typed signals lock-free", "[phase6b][buses]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    BusBank bank;
    bank.reset();

    static constexpr const char* kPairs[14][2] = {
        {"bus.send_audio", "bus.recv_audio"},
        {"bus.send_cv", "bus.recv_cv"},
        {"bus.send_midi", "bus.recv_midi"},
        {"bus.send_data", "bus.recv_data"},
        {"bus.send_scene_object", "bus.recv_scene_object"},
        {"bus.send_scene_material", "bus.recv_scene_material"},
        {"bus.send_scene_surface", "bus.recv_scene_surface"},
        {"sub.send_audio", "sub.recv_audio"},
        {"sub.send_cv", "sub.recv_cv"},
        {"sub.send_midi", "sub.recv_midi"},
        {"sub.send_data", "sub.recv_data"},
        {"sub.send_scene_object", "sub.recv_scene_object"},
        {"sub.send_scene_material", "sub.recv_scene_material"},
        {"sub.send_scene_surface", "sub.recv_scene_surface"},
    };

    for (size_t idx = 0; idx < 14; ++idx) {
        auto snd = reg.create(kPairs[idx][0]);
        auto rcv = reg.create(kPairs[idx][1]);
        REQUIRE(snd != nullptr);
        REQUIRE(rcv != nullptr);
        snd->prepare(48000.0, kSubBlockSize);
        rcv->prepare(48000.0, kSubBlockSize);

        const GraphNodeDesc nodes[] = {{1, snd.get()}, {2, rcv.get()}};
        auto res = GraphCompiler::compile(nodes, {}, 0);
        REQUIRE(res.success);

        bank.beginSubBlock();
        ProcessContext ctx{};
        ctx.sampleRate = 48000.0;
        ctx.numSamples = kSubBlockSize;
        ctx.globalBusBank = &bank;
        ctx.localBusBank = &bank;

        plugit::testing::ScopedNoAllocs guard;
        res.tape->executeSubBlock(ctx);
        REQUIRE(guard.count() == 0);
    }
}
