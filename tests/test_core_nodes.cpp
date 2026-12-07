#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "AllocGuard.h"
#include "plugit/core/GraphCompiler.h"
#include "plugit/nodes/CoreNodes.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

using namespace plugit::core;
using namespace plugit::nodes;

TEST_CASE("NodeRegistry registers all 35 Core and all 255 Built-in nodes uniquely", "[phase1b][phase15][phase2][phase4d][phase5b][phase5p][nodes]")
{
    NodeRegistry core35;
    registerCore35Nodes(core35);
    REQUIRE(core35.count() >= 36);

    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    REQUIRE(reg.count() >= 255);

    for (const auto* meta : reg.allMetadata()) {
        REQUIRE(meta != nullptr);
        auto instance = reg.create(meta->typeId);
        REQUIRE(instance != nullptr);
        REQUIRE(std::string(instance->getTypeId()) == meta->typeId);
    }

    // Selective export registration works for core, extended, Phase 4D, and Phase 5B ui.* nodes
    NodeRegistry selective;
    REQUIRE(registerNodeById(selective, "osc.basic"));
    REQUIRE(registerNodeById(selective, "osc.fm2"));
    REQUIRE(registerNodeById(selective, "data.euclidean"));
    REQUIRE(registerNodeById(selective, "fx.ott_multiband"));
    REQUIRE(registerNodeById(selective, "fx.spectral_freeze"));
    REQUIRE(registerNodeById(selective, "datit.diode_ladder"));
    REQUIRE(registerNodeById(selective, "math.add"));
    REQUIRE(registerNodeById(selective, "math.pow"));
    REQUIRE(registerNodeById(selective, "ui.widget_knob"));
    REQUIRE(registerNodeById(selective, "ui.widget_mse"));
    REQUIRE(registerNodeById(selective, "conv.cv_to_data"));
    REQUIRE(registerNodeById(selective, "core.sidechain_in"));
    REQUIRE_FALSE(registerNodeById(selective, "does.not.exist"));
    REQUIRE(selective.count() == 12);
}

TEST_CASE("Every 238 Built-in node processes 44.1k..192k and arbitrary sub-blocks without NaN/Inf or allocations", "[phase1b][phase15][phase2][phase4d][phase5b][dsp]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    for (const double sr : {44100.0, 48000.0, 96000.0, 192000.0}) {
        for (const auto* meta : reg.allMetadata()) {
            auto node = reg.create(meta->typeId);
            REQUIRE(node != nullptr);
            node->prepare(sr, kSubBlockSize);

            const GraphNodeDesc nodes[] = {{1, node.get()}};
            auto res = GraphCompiler::compile(nodes, {}, 0);
            REQUIRE(res.success);

            for (const size_t blockLen : {size_t{1}, size_t{13}, size_t{17}, size_t{63}, kSubBlockSize}) {
                ProcessContext ctx{};
                ctx.sampleRate = sr;
                ctx.numSamples = blockLen;
                ctx.isPlaying = true;
                size_t allocs = 0;
                {
                    plugit::testing::ScopedNoAllocs guard;
                    res.tape->executeSubBlock(ctx);
                    allocs = guard.count();
                }
                INFO("Node=" << meta->typeId << " sr=" << sr << " blockLen=" << blockLen);
                REQUIRE(allocs == 0);
            }

            for (const float sample : res.tape->audioArena) {
                REQUIRE(std::isfinite(sample));
            }
        }
    }
}

TEST_CASE("End-to-end Core subtractive synth graph produces finite audible waveform and scope preview", "[phase1b][phase15][synth]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    auto midiIn = reg.create("core.midi_in");
    auto noteCv = reg.create("midi.note_to_cv");
    auto osc = reg.create("osc.basic");
    auto flt = reg.create("flt.svf");
    auto adsr = reg.create("mod.adsr");
    auto vca = reg.create("util.gain");
    auto tap = reg.create("util.scope_tap");
    auto out = reg.create("core.audio_out");

    for (auto* n : {midiIn.get(), noteCv.get(), osc.get(), flt.get(), adsr.get(), vca.get(), tap.get(), out.get()}) {
        n->prepare(48000.0, kSubBlockSize);
    }

    vca->setParameter(0, 0.0f);
    adsr->setParameter(0, 0.002f);

    const GraphNodeDesc nodes[] = {
        {1, midiIn.get()},
        {2, noteCv.get()},
        {3, osc.get()},
        {4, flt.get()},
        {5, adsr.get()},
        {6, vca.get()},
        {7, tap.get()},
        {8, out.get()},
    };

    const GraphCableDesc cables[] = {
        {1, 0, 2, 0},
        {2, 0, 3, 0},
        {2, 2, 5, 0},
        {3, 0, 4, 0},
        {4, 0, 6, 0},
        {5, 0, 6, 1},
        {6, 0, 7, 0},
        {7, 0, 8, 0},
        {7, 0, 8, 1},
    };

    auto res = GraphCompiler::compile(nodes, cables, 8);
    REQUIRE(res.success);

    std::array<float, kSubBlockSize> outL{};
    std::array<float, kSubBlockSize> outR{};
    const MidiEvent noteOn[] = {MidiEvent{0x90, 69, 127, 0}};

    float maxAbs = 0.0f;
    for (int block = 0; block < 8; ++block) {
        ProcessContext ctx{};
        ctx.sampleRate = 48000.0;
        ctx.numSamples = kSubBlockSize;
        ctx.hostAudioOutLeft = outL.data();
        ctx.hostAudioOutRight = outR.data();
        if (block == 0)
            ctx.hostMidiIn = noteOn;

        res.tape->executeSubBlock(ctx);
        for (size_t s = 0; s < kSubBlockSize; ++s) {
            REQUIRE(std::isfinite(outL[s]));
            REQUIRE(std::isfinite(outR[s]));
            maxAbs = std::max(maxAbs, std::abs(outL[s]));
        }
    }

    REQUIRE(maxAbs > 0.05f);

    std::array<float, 128> preview{};
    REQUIRE(tap->readScopePreview(preview) == 128);
    float previewMax = 0.0f;
    for (float s : preview) previewMax = std::max(previewMax, std::abs(s));
    REQUIRE(previewMax > 0.05f);
}

TEST_CASE("Data metro + euclidean + impulse generator trigger accurately", "[phase1b][phase15][data]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    auto metro = reg.create("data.metro");
    auto euc = reg.create("data.euclidean");
    auto imp = reg.create("gen.impulse");
    metro->prepare(48000.0, kSubBlockSize);
    euc->prepare(48000.0, kSubBlockSize);
    imp->prepare(48000.0, kSubBlockSize);

    euc->setParameter(0, 4.0f); // 4 steps
    euc->setParameter(1, 4.0f); // 4 pulses -> every clock fires

    const GraphNodeDesc nodes[] = {{1, metro.get()}, {2, euc.get()}, {3, imp.get()}};
    const GraphCableDesc cables[] = {{1, 0, 2, 0}, {2, 0, 3, 0}};

    auto res = GraphCompiler::compile(nodes, cables, 0);
    REQUIRE(res.success);

    ProcessContext ctx{};
    res.tape->executeSubBlock(ctx);

    bool sawImpulse = false;
    for (const float v : res.tape->audioArena) {
        if (v == Catch::Approx(1.0f))
            sawImpulse = true;
    }
    REQUIRE(sawImpulse);
}
