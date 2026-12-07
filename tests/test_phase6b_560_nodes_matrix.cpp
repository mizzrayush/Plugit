#include <catch2/catch_test_macros.hpp>
#include "AllocGuard.h"
#include "plugit/core/BusBank.h"
#include "plugit/core/GraphCompiler.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_set>

using namespace plugit::core;
using namespace plugit::nodes;

TEST_CASE("Phase 6B: NodeRegistry contains 590+ unique commercial nodes & Selective Export symbols", "[phase6b][catalog][registry]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    REQUIRE(reg.count() >= 590);

    std::unordered_set<std::string> seenIds;
    for (const auto* meta : reg.allMetadata()) {
        REQUIRE(meta != nullptr);
        REQUIRE_FALSE(meta->typeId.empty());
        REQUIRE_FALSE(meta->displayName.empty());
        REQUIRE_FALSE(meta->category.empty());
        REQUIRE(seenIds.insert(meta->typeId).second);

        const std::string sym = typeIdToRegisterSymbol(meta->typeId);
        REQUIRE(sym.rfind("register_", 0) == 0);
        REQUIRE(sym.find('.') == std::string::npos);

        auto inst = reg.create(meta->typeId);
        REQUIRE(inst != nullptr);
        REQUIRE(std::string(inst->getTypeId()) == meta->typeId);
    }

    // Selective export lookup succeeds for flagship Phase 6B nodes
    NodeRegistry sel;
    for (const char* id : {
             "mod.poly_module", "mod.parallel_module", "bus.send_audio", "sub.recv_cv",
             "fx.convolver", "fx.shimmer_fdn", "fx.freq_shifter", "fx.paul_stretch",
             "flt.spatial_pan", "flt.formant_vowel", "inst.additive", "sampler.clip_track",
             "comp.chord_lattice", "comp.adaptive_music", "route.vector_mix4", "sys.dither_tpdf"
         }) {
        REQUIRE(registerNodeById(sel, id));
    }
    REQUIRE(sel.count() == 16);
}

TEST_CASE("Phase 6B: All 591 built-in nodes process 44.1k..192k Hz & slices {1, 17, 64} with zero NaNs & zero allocs", "[phase6b][matrix][noalloc]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    BusBank bus;
    bus.reset();

    for (const double sr : {44100.0, 48000.0, 96000.0, 192000.0}) {
        for (const auto* meta : reg.allMetadata()) {
            auto node = reg.create(meta->typeId);
            REQUIRE(node != nullptr);
            node->prepare(sr, kSubBlockSize);

            const GraphNodeDesc nodes[] = {{1, node.get()}};
            auto res = GraphCompiler::compile(nodes, {}, 0);
            REQUIRE(res.success);

            // Seed stimulus across audio/CV/MIDI/Data buffers in the compiled arena
            for (size_t k = 0; k < res.tape->audioArena.size(); ++k) {
                res.tape->audioArena[k] = 0.35f * std::sin(static_cast<float>(k) * 0.17f);
            }
            for (auto& pv : res.tape->portPool) {
                if (pv.type == SignalType::Midi && pv.midiCount != nullptr && pv.midiEvents.size() >= 2) {
                    *pv.midiCount = 2;
                    pv.midiEvents[0] = MidiEvent{0x90, 60, 100, 0};
                    pv.midiEvents[1] = MidiEvent{0x80, 60, 0, 16};
                } else if (isDataLikeSignal(pv.type) && pv.dataCount != nullptr && !pv.dataEvents.empty()) {
                    *pv.dataCount = 1;
                    pv.dataEvents[0] = DataAtom{DataAtom::Kind::Bang, 1.0, 0u};
                }
            }

            for (const size_t blockLen : {size_t{1}, size_t{17}, kSubBlockSize}) {
                bus.beginSubBlock();
                ProcessContext ctx{};
                ctx.sampleRate = sr;
                ctx.numSamples = blockLen;
                ctx.isPlaying = true;
                ctx.bpm = 124.0;
                ctx.globalBusBank = &bus;
                ctx.localBusBank = &bus;

                size_t allocs = 0;
                {
                    plugit::testing::ScopedNoAllocs guard;
                    res.tape->executeSubBlock(ctx);
                    allocs = guard.count();
                }
                INFO("Node=" << meta->typeId << " sr=" << sr << " blockLen=" << blockLen);
                REQUIRE(allocs == 0);
            }

            for (const float s : res.tape->audioArena) {
                INFO("Finite check failed on Node=" << meta->typeId << " sr=" << sr);
                REQUIRE(std::isfinite(s));
            }
        }
    }
}
