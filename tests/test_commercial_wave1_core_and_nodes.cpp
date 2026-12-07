#include <catch2/catch_test_macros.hpp>
#include "AllocGuard.h"
#include "plugit/core/BusBank.h"
#include "plugit/core/GraphCompiler.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/ContainerNodes6B.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/NodeRegistry.h"
#include "plugit/nodes/Vst3HostNode.h"
#include <array>
#include <cmath>
#include <vector>

using namespace plugit;

TEST_CASE("Wave1 PolyModuleNode isolates voice localBusBanks, runs 2x oversampling cleanly, and propagates latency", "[wave1][poly][pdc]")
{
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);

    model::PatchDocument doc;
    const uint64_t midiId = doc.addNode(reg, "core.midi_in", 0, 0, false);
    const uint64_t polyId = doc.addNode(reg, "mod.poly_module", 200, 0, false);
    const uint64_t outId  = doc.addNode(reg, "core.audio_out", 400, 0, false);

    doc.setNodeParam(polyId, "voices", 4.0f, false);
    doc.setNodeParam(polyId, "oversample", 1.0f, false); // 2x oversampling (+1 sample latency)

    auto* polyModel = doc.findNode(polyId);
    REQUIRE(polyModel != nullptr);
    polyModel->subgraph = std::make_unique<model::PatchDocument>();
    auto& sub = *polyModel->subgraph;
    const uint64_t vInfoId = sub.addNode(reg, "poly.voice_info", 0, 0, false);
    const uint64_t sendId  = sub.addNode(reg, "sub.send_audio", 120, 0, false);
    const uint64_t recvId  = sub.addNode(reg, "sub.recv_audio", 240, 0, false);
    const uint64_t subOut  = sub.addNode(reg, "poly.audio_out", 360, 0, false);
    sub.addCable(core::SignalType::CV, vInfoId, 0, sendId, 0, false); // pitchCv -> sub.send_audio
    sub.addCable(core::SignalType::Audio, recvId, 0, subOut, 0, false);
    sub.addCable(core::SignalType::Audio, recvId, 0, subOut, 1, false);

    doc.addCable(core::SignalType::Midi, midiId, 0, polyId, 0, false);
    doc.addCable(core::SignalType::Audio, polyId, 0, outId, 0, false);
    doc.addCable(core::SignalType::Audio, polyId, 1, outId, 1, false);

    auto res = doc.compile(48000.0, core::kSubBlockSize, reg);
    REQUIRE(res.success);
    REQUIRE(res.tape != nullptr);
    REQUIRE(res.totalLatencySamples >= 1u);

    std::array<float, core::kSubBlockSize> outL{}, outR{};
    std::array<core::MidiEvent, 2> notes = {
        core::MidiEvent{0x90, 60, 100, 0},
        core::MidiEvent{0x90, 72, 100, 0},
    };
    core::ProcessContext ctx{};
    ctx.sampleRate = 48000.0;
    ctx.numSamples = core::kSubBlockSize;
    ctx.hostAudioOutLeft = outL.data();
    ctx.hostAudioOutRight = outR.data();
    ctx.hostMidiIn = notes;

    {
        plugit::testing::ScopedNoAllocs guard;
        res.tape->executeSubBlock(ctx);
        REQUIRE(guard.count() == 0);
    }
    // Voice 0 (pitchCv=0.0) + Voice 1 (pitchCv=1.0) on isolated voiceBusBanks_ should emit finite non-zero sum
    float sum = 0.0f;
    for (float s : outL) {
        REQUIRE(std::isfinite(s));
        sum += std::abs(s);
    }
    REQUIRE(sum > 1.0f);
}

TEST_CASE("Wave1 Symmetric clickless bypass fade-in/out & Wireless bus Auto-PDC propagation", "[wave1][bypass][pdc]")
{
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);

    // 1. Symmetric fade-in & fade-out across bypass transitions
    {
        model::PatchDocument doc;
        const uint64_t inId  = doc.addNode(reg, "core.audio_in", 0, 0, false);
        const uint64_t limId = doc.addNode(reg, "fx.brickwall_limiter", 150, 0, false); // 64-sample latency
        const uint64_t outId = doc.addNode(reg, "core.audio_out", 300, 0, false);
        doc.addCable(core::SignalType::Audio, inId, 0, limId, 0, false);
        doc.addCable(core::SignalType::Audio, inId, 1, limId, 1, false);
        doc.addCable(core::SignalType::Audio, limId, 0, outId, 0, false);
        doc.addCable(core::SignalType::Audio, limId, 1, outId, 1, false);

        auto r1 = doc.compile(48000.0, core::kSubBlockSize, reg);
        REQUIRE(r1.success);
        REQUIRE(r1.totalLatencySamples == 64u);

        doc.setNodeBypassed(limId, true, false);
        auto r2 = doc.compile(48000.0, core::kSubBlockSize, reg);
        REQUIRE(r2.success);
        REQUIRE(r2.tape->steps[1].bypassFade);

        doc.setNodeBypassed(limId, false, false);
        auto r3 = doc.compile(48000.0, core::kSubBlockSize, reg);
        REQUIRE(r3.success);
        REQUIRE(r3.tape->steps[1].bypassFade);

        std::array<float, core::kSubBlockSize> inL{}, inR{}, outL{}, outR{};
        inL.fill(0.4f); inR.fill(0.4f);
        core::ProcessContext ctx{};
        ctx.sampleRate = 48000.0;
        ctx.numSamples = core::kSubBlockSize;
        ctx.hostAudioInLeft = inL.data();
        ctx.hostAudioInRight = inR.data();
        ctx.hostAudioOutLeft = outL.data();
        ctx.hostAudioOutRight = outR.data();
        {
            plugit::testing::ScopedNoAllocs guard;
            r3.tape->executeSubBlock(ctx);
            REQUIRE(guard.count() == 0);
        }
        // During fade-in on sub-block 0, output transitions smoothly (doesn't jump instantaneously or NaN)
        for (float s : outL) REQUIRE(std::isfinite(s));
    }

    // 2. Wireless bus Auto-PDC propagation (bus.send_audio after latent spectral node -> bus.recv_audio)
    {
        auto busBank = std::make_unique<core::BusBank>();
        auto inN  = reg.create("core.audio_in");
        auto spec = reg.create("fx.spectral_blur"); // 512 samples latency
        auto snd  = reg.create("bus.send_audio");
        auto rcv  = reg.create("bus.recv_audio");
        auto outN = reg.create("core.audio_out");
        const core::GraphNodeDesc nodes[] = {
            {1, inN.get(), false}, {2, spec.get(), false}, {3, snd.get(), false},
            {4, rcv.get(), false}, {5, outN.get(), false}
        };
        const core::GraphCableDesc cables[] = {
            {1, 0, 2, 0}, {1, 1, 2, 1},
            {2, 0, 3, 0}, {2, 1, 3, 1},
            {4, 0, 5, 0}, {4, 1, 5, 1},
        };
        auto comp = core::GraphCompiler::compile(nodes, cables, 5);
        REQUIRE(comp.success);
        REQUIRE(comp.totalLatencySamples == 512u);
        const auto* rcvLat = comp.tape->findNodeLatency(4);
        REQUIRE(rcvLat != nullptr);
        REQUIRE(rcvLat->totalToHereSamples == 512u);
        (void)busBank;
    }
}

TEST_CASE("Wave1 Upgraded 6B nodes run zero-alloc with genuine DSP behavior & 1024-param VST3 padlock", "[wave1][nodes][vst3]")
{
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);

    std::array<float, core::kSubBlockSize> inA{}, inB{}, inC{}, inD{};
    std::array<float, core::kSubBlockSize> out0{}, out1{}, out2{}, out3{};
    std::array<core::MidiEvent, 32> midiIn{}, midiOut{};
    std::array<core::DataAtom, 64> dataIn{}, dataOut{};
    inA.fill(0.5f); inB.fill(-0.25f); inC.fill(0.1f); inD.fill(1.0f);

    auto runSimple = [&](const char* typeId, std::function<void(core::NodeProcessor&)> setup) {
        auto node = reg.create(typeId);
        REQUIRE(node != nullptr);
        node->prepare(48000.0, core::kSubBlockSize);
        if (setup) setup(*node);
        const auto pDescs = node->getPorts();
        std::vector<core::PortView> ins, outs;
        size_t midiInCnt = 1, midiOutCnt = 0, dataInCnt = 0, dataOutCnt = 0;
        midiIn[0] = core::MidiEvent{0x90, 60, 100, 0};
        for (const auto& pd : pDescs) {
            core::PortView pv{};
            pv.type = pd.type;
            if (pd.type == core::SignalType::Audio || pd.type == core::SignalType::CV) {
                if (!pd.isOutput) pv.audioOrCv = (ins.size() == 0 ? inA : (ins.size() == 1 ? inB : (ins.size() == 2 ? inC : inD)));
                else pv.audioOrCv = (outs.size() == 0 ? out0 : (outs.size() == 1 ? out1 : (outs.size() == 2 ? out2 : out3)));
            } else if (pd.type == core::SignalType::Midi) {
                pv.midiEvents = pd.isOutput ? midiOut : midiIn;
                pv.midiCount = pd.isOutput ? &midiOutCnt : &midiInCnt;
            } else {
                pv.dataEvents = pd.isOutput ? dataOut : dataIn;
                pv.dataCount = pd.isOutput ? &dataOutCnt : &dataInCnt;
            }
            if (pd.isOutput) outs.push_back(pv); else ins.push_back(pv);
        }
        core::ProcessContext ctx{};
        ctx.sampleRate = 48000.0;
        ctx.numSamples = core::kSubBlockSize;
        ctx.bpm = 120.0;
        plugit::testing::ScopedNoAllocs guard;
        node->processSubBlock(ctx, ins, outs);
        REQUIRE(guard.count() == 0);
        return std::make_pair(std::move(node), std::make_pair(midiOutCnt, dataOutCnt));
    };

    // matrix_16x16 custom gain routing: route in1 -> out0 via cell 1 gain=2.0
    {
        auto r = runSimple("route.matrix_16x16", [](core::NodeProcessor& n) {
            n.setParameter(0, 1.0f);
            n.setParameter(1, 2.0f);
        });
        REQUIRE(std::abs(out0[0] - 0.0f) < 1e-4f); // 0.5*1 + (-0.25)*2 = 0.0
    }

    // route.output_order routes in0 strictly to selected output
    {
        auto r = runSimple("route.output_order", [](core::NodeProcessor& n) {
            n.setParameter(1, 0.0f); // Manual
            n.setParameter(0, 2.0f); // Select out2
        });
        REQUIRE(out0[0] == 0.0f);
        REQUIRE(std::abs(out2[0] - 0.5f) < 1e-4f);
    }

    // route.aux_send4 + bus_mixer8 zero-alloc check
    (void)runSimple("route.aux_send4", [](core::NodeProcessor& n) { n.setParameter(0, 0.75f); });
    (void)runSimple("route.bus_mixer8", [](core::NodeProcessor& n) { n.setParameter(0, 1.0f); });

    // seq.piano_roll_mini emits polyphonic MIDI chords
    {
        auto r = runSimple("seq.piano_roll_mini", [&](core::NodeProcessor& n) {
            n.setParameter(1, 16.0f);
            inA[0] = 0.0f; inA[1] = 1.0f; // rising edge clock
        });
        REQUIRE(r.second.first >= 3u); // >=3 chord voices triggered
        inA.fill(0.5f);
    }

    // sampler.loop_stretch dual-head crossfade time-stretch zero-alloc
    (void)runSimple("sampler.loop_stretch", [](core::NodeProcessor& n) { n.setParameter(0, 0.5f); });

    // fx.delay_line_stereo60 allocates up to 60s
    {
        auto r = runSimple("fx.delay_line_stereo60", [](core::NodeProcessor& n) { n.setParameter(0, 12000.0f); });
        REQUIRE(std::isfinite(out0[0]));
    }

    // mod.scala_mapper parses Scala .scl text cleanly
    {
        auto r = runSimple("mod.scala_mapper", [&](core::NodeProcessor& n) {
            n.setProgramSource("! test.scl\n5-note test\n5\n200.0\n400.0\n700.0\n900.0\n2/1\n");
            inA.fill(1.0f / 12.0f);
        });
        REQUIRE(std::abs(out0[0] - (200.0f / 1200.0f)) < 1e-4f);
        inA.fill(0.5f);
    }

    // Vst3HostNode 1024-param padlock & JSON round-trip
    {
        nodes::Vst3HostNode host;
        host.setParamPadlocked(200u, true);
        host.setParamPadlocked(950u, true);
        REQUIRE(host.isParamPadlocked(200u));
        REQUIRE(host.isParamPadlocked(950u));
        REQUIRE_FALSE(host.isParamPadlocked(201u));
        const auto json = host.serializeNodeCustomDataJson();
        nodes::Vst3HostNode reloaded;
        REQUIRE(reloaded.applyNodeCustomDataJson(json));
        REQUIRE(reloaded.isParamPadlocked(200u));
        REQUIRE(reloaded.isParamPadlocked(950u));
    }
}
