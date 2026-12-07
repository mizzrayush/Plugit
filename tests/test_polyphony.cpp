#include <catch2/catch_test_macros.hpp>
#include "AllocGuard.h"
#include "plugit/core/VoiceAllocator.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/PolyContainerNode.h"
#include <algorithm>
#include <array>
#include <cmath>

using namespace plugit::core;
using namespace plugit::model;
using namespace plugit::nodes;

TEST_CASE("VoiceAllocator allocates 16 voices, handles sustain pedal, steals oldest, and culls idle", "[phase2][poly]")
{
    VoiceAllocator alloc;
    std::array<std::array<MidiEvent, 32>, kMaxPolyVoices> perVoice{};
    std::array<size_t, kMaxPolyVoices> counts{};

    // Allocate all 16 voices
    std::vector<MidiEvent> chord16;
    for (uint8_t n = 48; n < 64; ++n)
        chord16.push_back(MidiEvent{0x90, n, 100, 0});
    alloc.processSubBlockMidi(chord16, perVoice, counts);
    REQUIRE(alloc.activeVoiceCount() == 16);

    // 17th note steals oldest (note 48 -> voice 0)
    const MidiEvent note17[] = {MidiEvent{0x90, 72, 110, 0}};
    alloc.processSubBlockMidi(note17, perVoice, counts);
    REQUIRE(alloc.activeVoiceCount() == 16);
    REQUIRE(alloc.voice(0).note == 72);

    // Sustain pedal holds note-off until pedal released
    const MidiEvent susDown[] = {
        MidiEvent{0xB0, 64, 127, 0},
        MidiEvent{0x80, 72, 0, 1},
    };
    alloc.processSubBlockMidi(susDown, perVoice, counts);
    REQUIRE(alloc.voice(0).sustained);
    REQUIRE(alloc.voice(0).gate);

    const MidiEvent susUp[] = {MidiEvent{0xB0, 64, 0, 0}};
    alloc.processSubBlockMidi(susUp, perVoice, counts);
    REQUIRE_FALSE(alloc.voice(0).gate);
    REQUIRE_FALSE(alloc.voice(0).sustained);

    // 8 silent blocks cull voice 0 back to idle
    for (int b = 0; b < 8; ++b)
        alloc.reportVoiceEnergy(0, 0.0f);
    REQUIRE_FALSE(alloc.voice(0).allocated);
}

TEST_CASE("PolyContainer 16-voice subgraph processes chords with ZERO heap allocations", "[phase2][poly][realtime]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    REQUIRE(doc.loadFactoryPreset("init_poly_sub", reg));

    auto res = doc.compile(48000.0, kSubBlockSize, reg);
    REQUIRE(res.success);
    REQUIRE(res.tape != nullptr);

    PolyContainerNode* polyNode = nullptr;
    for (const auto& n : doc.nodes()) {
        if (n.typeId == "core.poly_container")
            polyNode = dynamic_cast<PolyContainerNode*>(n.processor.get());
    }
    REQUIRE(polyNode != nullptr);

    std::array<float, kSubBlockSize> outL{};
    std::array<float, kSubBlockSize> outR{};
    const MidiEvent chord4[] = {
        MidiEvent{0x90, 60, 110, 0},
        MidiEvent{0x90, 64, 110, 0},
        MidiEvent{0x90, 67, 110, 0},
        MidiEvent{0x90, 71, 110, 0},
    };

    float peak = 0.0f;
    {
        plugit::testing::ScopedNoAllocs guard;
        for (int b = 0; b < 8; ++b) {
            ProcessContext ctx{};
            ctx.sampleRate = 48000.0;
            ctx.numSamples = kSubBlockSize;
            ctx.hostAudioOutLeft = outL.data();
            ctx.hostAudioOutRight = outR.data();
            if (b == 0)
                ctx.hostMidiIn = chord4;
            res.tape->executeSubBlock(ctx);
            for (size_t s = 0; s < kSubBlockSize; ++s) {
                REQUIRE(std::isfinite(outL[s]));
                REQUIRE(std::isfinite(outR[s]));
                peak = std::max(peak, std::abs(outL[s]));
            }
        }
        REQUIRE(guard.count() == 0);
    }

    REQUIRE(polyNode->activeVoices() == 4);
    REQUIRE(peak > 0.05f);
}

TEST_CASE("All 6 Factory Presets compile, serialize SceneModel/subgraphs, and render finite audio", "[phase2][presets]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    const auto presets = PatchDocument::factoryPresets();
    REQUIRE(presets.size() >= 9);

    for (const auto& entry : presets) {
        PatchDocument doc;
        REQUIRE(doc.loadFactoryPreset(entry.id, reg));
        REQUIRE_FALSE(doc.scene().widgets.empty());

        // JSON v1 roundtrip including Scene widgets and nested subgraphs
        const auto json = doc.toJson();
        PatchDocument reloaded;
        std::string err;
        REQUIRE(reloaded.fromJson(json, reg, &err));
        REQUIRE(err.empty());
        REQUIRE(reloaded.toJson() == json);

        auto res = reloaded.compile(48000.0, kSubBlockSize, reg);
        REQUIRE(res.success);

        std::array<float, kSubBlockSize> inL{};
        std::array<float, kSubBlockSize> inR{};
        std::array<float, kSubBlockSize> outL{};
        std::array<float, kSubBlockSize> outR{};
        inL.fill(0.25f);
        inR.fill(-0.25f);
        const MidiEvent noteOn[] = {MidiEvent{0x90, 60, 100, 0}};

        for (int b = 0; b < 6; ++b) {
            ProcessContext ctx{};
            ctx.sampleRate = 48000.0;
            ctx.numSamples = kSubBlockSize;
            ctx.isPlaying = true;
            ctx.hostAudioInLeft = inL.data();
            ctx.hostAudioInRight = inR.data();
            ctx.hostAudioOutLeft = outL.data();
            ctx.hostAudioOutRight = outR.data();
            if (b == 0)
                ctx.hostMidiIn = noteOn;
            res.tape->executeSubBlock(ctx);
            for (float s : outL) REQUIRE(std::isfinite(s));
            for (float s : outR) REQUIRE(std::isfinite(s));
        }
    }
}
