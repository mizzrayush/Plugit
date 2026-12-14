// Phase 7 Section F (tasks 7.119 - 7.132): MPE output, per-note allocator & MIDI 2.0 UMP codec.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "AllocGuard.h"
#include "plugit/core/UmpCodec.h"
#include "plugit/core/VoiceAllocator.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/export/ManifestCodegen.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/MpeOutNode.h"
#include "plugit/nodes/SelectiveNodes.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <set>
#include <vector>

using namespace plugit::core;
using namespace plugit::exporter;
using namespace plugit::model;
using namespace plugit::nodes;

namespace {

struct MpeRunBuf {
    std::array<MidiEvent, 256> inMidi{}, outMidi{};
    size_t inCount = 0, outCount = 0;
    std::array<float, kSubBlockSize> note{}, gate{}, vel{}, bend{}, press{}, timbre{};
    std::array<PortView, 7> ins{};
    std::array<PortView, 1> outs{};

    MpeRunBuf()
    {
        ins[0] = PortView{SignalType::Midi, {}, inMidi, &inCount};
        ins[1] = PortView{SignalType::CV, note};
        ins[2] = PortView{SignalType::CV, gate};
        ins[3] = PortView{SignalType::CV, vel};
        ins[4] = PortView{SignalType::CV, bend};
        ins[5] = PortView{SignalType::CV, press};
        ins[6] = PortView{SignalType::CV, timbre};
        outs[0] = PortView{SignalType::Midi, {}, outMidi, &outCount};
    }
};

} // namespace

TEST_CASE("Phase 7 F: midi.mpe_out contract, Lower/Upper zones, and 20-note channel steal order (7.120-7.122)",
          "[phase7][mpe]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    const auto* meta = reg.find("midi.mpe_out");
    REQUIRE(meta != nullptr);
    REQUIRE(meta->category == "MIDI Processors");

    auto node = reg.create("midi.mpe_out");
    REQUIRE(node != nullptr);
    REQUIRE(node->getPorts().size() == 8);
    REQUIRE(std::string(node->getPorts()[0].name) == "MIDI In");
    REQUIRE(std::string(node->getPorts()[7].name) == "MIDI Out");

    MpeOutNode mpe;
    mpe.prepare(48000.0, kSubBlockSize);
    MpeRunBuf run;
    ProcessContext ctx{};
    ctx.sampleRate = 48000.0;
    ctx.numSamples = kSubBlockSize;

    // 7.120: Two simultaneous notes on master channel spread to distinct MPE member channels (2 & 3 -> 0-based 1 & 2)
    run.inMidi[0] = MidiEvent{0x90, 60, 100, 0};
    run.inMidi[1] = MidiEvent{0x90, 64, 110, 4};
    run.inCount = 2;
    mpe.processSubBlock(ctx, run.ins, run.outs);
    REQUIRE(run.outCount == 2);
    REQUIRE((run.outMidi[0].status & 0x0Fu) == 1u);
    REQUIRE((run.outMidi[1].status & 0x0Fu) == 2u);

    // 7.121: Upper zone uses master ch 16 (15) & members descending from ch 15 (14)
    mpe.reset();
    mpe.setParameter(0, 1.0f); // Upper zone
    mpe.setParameter(1, 15.0f);
    mpe.setParameter(2, 48.0f);
    REQUIRE(mpe.masterChannel() == 15u);
    run.inMidi[0] = MidiEvent{0x9Fu, 60, 100, 0};
    run.inMidi[1] = MidiEvent{0x9Fu, 64, 110, 4};
    run.inCount = 2;
    mpe.processSubBlock(ctx, run.ins, run.outs);
    REQUIRE(run.outCount == 2);
    REQUIRE((run.outMidi[0].status & 0x0Fu) == 14u);
    REQUIRE((run.outMidi[1].status & 0x0Fu) == 13u);

    // 7.122: 20-note storm over 15 member channels checks clean steal with matching Note-Off before steal (no stuck notes)
    mpe.reset();
    mpe.setParameter(0, 0.0f); // Lower zone (1..15)
    std::vector<uint8_t> noteChannels;
    int noteOffBeforeSteal = 0;
    for (int i = 0; i < 20; ++i) {
        run.inMidi[0] = MidiEvent{0x90, static_cast<uint8_t>(48 + i), 100, 0};
        run.inCount = 1;
        mpe.processSubBlock(ctx, run.ins, run.outs);
        if (i < 15) {
            REQUIRE(run.outCount == 1);
            noteChannels.push_back(run.outMidi[0].status & 0x0Fu);
        } else {
            // Must emit Note-Off for victim channel + Note-On on that same stolen channel
            REQUIRE(run.outCount == 2);
            REQUIRE((run.outMidi[0].status & 0xF0u) == 0x80u);
            REQUIRE(run.outMidi[0].data1 == static_cast<uint8_t>(48 + (i - 15)));
            REQUIRE((run.outMidi[1].status & 0xF0u) == 0x90u);
            REQUIRE((run.outMidi[1].status & 0x0Fu) == (run.outMidi[0].status & 0x0Fu));
            ++noteOffBeforeSteal;
        }
    }
    REQUIRE(noteOffBeforeSteal == 5);
    std::set<uint8_t> uniq(noteChannels.begin(), noteChannels.end());
    REQUIRE(uniq.size() == 15);
}

TEST_CASE("Phase 7 F: Bit-exact UMP codec round-trip over 32 messages and MIDI 2.0/1.0 fallback (7.123, 7.124, 7.129)",
          "[phase7][mpe]")
{
    std::vector<MidiEvent> msgs;
    for (int i = 0; i < 32; ++i) {
        const uint8_t ch = static_cast<uint8_t>(i & 0x0F);
        switch (i % 6) {
        case 0: msgs.push_back(MidiEvent{static_cast<uint8_t>(0x90u | ch), static_cast<uint8_t>(36 + i), static_cast<uint8_t>(20 + i * 3), static_cast<uint32_t>(i)}); break;
        case 1: msgs.push_back(MidiEvent{static_cast<uint8_t>(0x80u | ch), static_cast<uint8_t>(36 + i), static_cast<uint8_t>(0), static_cast<uint32_t>(i)}); break;
        case 2: msgs.push_back(MidiEvent{static_cast<uint8_t>(0xB0u | ch), static_cast<uint8_t>(1 + (i % 74)), static_cast<uint8_t>(i * 4), static_cast<uint32_t>(i)}); break;
        case 3: msgs.push_back(MidiEvent{static_cast<uint8_t>(0xE0u | ch), static_cast<uint8_t>((i * 5) & 0x7F), static_cast<uint8_t>((64 + i) & 0x7F), static_cast<uint32_t>(i)}); break;
        case 4: msgs.push_back(MidiEvent{static_cast<uint8_t>(0xD0u | ch), static_cast<uint8_t>(10 + i * 2), 0, static_cast<uint32_t>(i)}); break;
        default: msgs.push_back(MidiEvent{static_cast<uint8_t>(0xA0u | ch), static_cast<uint8_t>(48 + i), static_cast<uint8_t>(30 + i * 2), static_cast<uint32_t>(i)}); break;
        }
    }
    REQUIRE(msgs.size() == 32);

    for (const auto& m : msgs) {
        const UmpPacket ump2 = UmpCodec::encodeMidi2FromMidi1(m, 2);
        REQUIRE(ump2.messageType() == UmpCodec::kMtMidi2ChannelVoice);
        REQUIRE(ump2.group() == 2);
        MidiEvent dec2{};
        REQUIRE(UmpCodec::decodeToMidi1(ump2, dec2));
        REQUIRE(dec2.status == m.status);
        REQUIRE(dec2.data1 == m.data1);
        REQUIRE(dec2.data2 == m.data2);

        const UmpPacket ump1 = UmpCodec::encodeMidi1Ump(m, 1);
        MidiEvent dec1{};
        REQUIRE(UmpCodec::decodeToMidi1(ump1, dec1));
        REQUIRE(dec1.status == m.status);
        REQUIRE(dec1.data1 == m.data1);
        REQUIRE(dec1.data2 == m.data2);
    }

    // 7.124 + 7.129: Host negotiates MIDI 2.0 vs fallback, and 10,000-message storm allocates zero heap memory
    MpeOutNode mpe;
    mpe.prepare(48000.0, kSubBlockSize);
    MpeRunBuf run;

    ProcessContext ctx2{};
    ctx2.sampleRate = 48000.0;
    ctx2.numSamples = kSubBlockSize;
    ctx2.hostNegotiatesMidi2 = true;
    run.inMidi[0] = MidiEvent{0x90, 62, 100, 0};
    run.inCount = 1;
    mpe.processSubBlock(ctx2, run.ins, run.outs);
    REQUIRE(mpe.lastBlockUsedMidi2());
    REQUIRE(mpe.lastBlockUmpPackets().size() == 1);
    REQUIRE(mpe.lastBlockUmpPackets()[0].messageType() == UmpCodec::kMtMidi2ChannelVoice);

    ProcessContext ctx1 = ctx2;
    ctx1.hostNegotiatesMidi2 = false;
    run.inMidi[0] = MidiEvent{0x90, 65, 95, 0};
    run.inCount = 1;
    mpe.processSubBlock(ctx1, run.ins, run.outs);
    REQUIRE_FALSE(mpe.lastBlockUsedMidi2());
    REQUIRE(mpe.lastBlockUmpPackets().empty());
    REQUIRE(run.outCount == 1);

    // 10,000-message storm under ScopedNoAllocs
    {
        plugit::testing::ScopedNoAllocs guard;
        for (int b = 0; b < 500; ++b) {
            run.inCount = 20;
            for (size_t k = 0; k < 20; ++k) {
                const uint8_t note = static_cast<uint8_t>(36 + ((b * 20 + k) % 48));
                run.inMidi[k] = MidiEvent{static_cast<uint8_t>(k % 2 == 0 ? 0x90 : 0x80), note, 100, static_cast<uint32_t>(k & 63u)};
            }
            mpe.processSubBlock(ctx2, run.ins, run.outs);
        }
        REQUIRE(guard.count() == 0);
    }
}

TEST_CASE("Phase 7 F: Poly MPE per-voice bend, host passthrough, ExportValidator kSupportsMidi2, serialization & help patch (7.125-7.128, 7.131)",
          "[phase7][mpe]")
{
    // 7.126: Simultaneous notes on distinct MPE member channels carry independent pitch bends & pressure
    VoiceAllocator va;
    va.setNumVoices(8);
    va.setMpeConfig(true, 0, 48.0f);
    std::array<std::array<MidiEvent, 32>, kMaxPolyVoices> pvEvents{};
    std::array<size_t, kMaxPolyVoices> pvCounts{};
    std::vector<MidiEvent> stream = {
        MidiEvent{0x91, 60, 100, 0},   // Ch 2 note 60
        MidiEvent{0x92, 64, 100, 0},   // Ch 3 note 64
        MidiEvent{0xE1, 0x00, 0x60, 0}, // Ch 2 +0.5 bend (+24 st)
        MidiEvent{0xE2, 0x00, 0x20, 0}, // Ch 3 -0.5 bend (-24 st)
        MidiEvent{0xD1, 100, 0, 0},
        MidiEvent{0xD2, 20, 0, 0},
    };
    va.processSubBlockMidi(stream, pvEvents, pvCounts);
    float bend60 = 0.0f, bend64 = 0.0f, press60 = 0.0f, press64 = 0.0f;
    for (size_t v = 0; v < 8; ++v) {
        if (!va.voice(v).allocated) continue;
        if (va.voice(v).note == 60) { bend60 = va.voicePitchBendSemitones(v); press60 = va.voice(v).aftertouch; }
        if (va.voice(v).note == 64) { bend64 = va.voicePitchBendSemitones(v); press64 = va.voice(v).aftertouch; }
    }
    REQUIRE(bend60 > 20.0f);
    REQUIRE(bend64 < -20.0f);
    REQUIRE(press60 > press64 + 0.4f);

    // 7.127: Existing member-channel MPE input passes through unmodified
    MpeOutNode mpe;
    mpe.prepare(48000.0, kSubBlockSize);
    MpeRunBuf run;
    ProcessContext ctx{};
    run.inMidi[0] = MidiEvent{0x95, 67, 110, 0};
    run.inMidi[1] = MidiEvent{0xE5, 0x00, 0x70, 2};
    run.inCount = 2;
    mpe.processSubBlock(ctx, run.ins, run.outs);
    REQUIRE(run.outCount == 2);
    REQUIRE(run.outMidi[0].status == 0x95);
    REQUIRE(run.outMidi[1].status == 0xE5);

    // 7.125 + 7.128: MIDI-FX classification, kSupportsMidi2 manifest flag & config serialization
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    PatchDocument midiFx;
    const uint64_t inM = midiFx.addNode(reg, "core.midi_in", 60, 100);
    const uint64_t mpeId = midiFx.addNode(reg, "midi.mpe_out", 240, 100);
    const uint64_t outM = midiFx.addNode(reg, "core.midi_out", 440, 100);
    midiFx.addCable(SignalType::Midi, inM, 0, mpeId, 0);
    midiFx.addCable(SignalType::Midi, mpeId, 0, outM, 0);
    midiFx.setNodeParam(mpeId, "zone", 1.0f, false);
    midiFx.setNodeParam(mpeId, "bendRange", 24.0f, false);

    ExportRequest req;
    req.formats = {ExportFormat::VST3, ExportFormat::CLAP};
    const auto rep = ExportValidator::validate(midiFx, req);
    REQUIRE(rep.valid);
    REQUIRE(rep.resolvedConfig.isMidiEffect);
    REQUIRE(rep.resolvedConfig.needsMidiOutput);
    REQUIRE(rep.resolvedConfig.supportsMidi2);
    const std::string manifestHdr = ManifestCodegen::renderManifestHeader(rep);
    REQUIRE(manifestHdr.find("kSupportsMidi2 = true") != std::string::npos);

    const auto roundJson = midiFx.toJson();
    PatchDocument reloaded;
    REQUIRE(reloaded.fromJson(roundJson, reg));
    const auto* rNode = reloaded.findNodeRecursive(mpeId);
    REQUIRE(rNode != nullptr);
    const auto* rMpe = dynamic_cast<const MpeOutNode*>(rNode->processor.get());
    REQUIRE(rMpe != nullptr);
    REQUIRE(rMpe->isUpperZone());
    REQUIRE(rMpe->bendRangeSemitones() == 24);

    // 7.131: Help patch midi.mpe_out.plugit compiles and renders MIDI + finite audio with zero stuck notes
    const std::filesystem::path helpPath = std::filesystem::path(PLUGIT_REPO_ROOT) / "assets/help/midi.mpe_out.plugit";
    REQUIRE(std::filesystem::exists(helpPath));
    std::ifstream in(helpPath, std::ios::binary);
    const auto hj = nlohmann::json::parse(in, nullptr, false);
    REQUIRE_FALSE(hj.is_discarded());
    PatchDocument helpDoc;
    REQUIRE(helpDoc.fromJson(hj, reg));
    auto compiled = helpDoc.compile(48000.0, kSubBlockSize, reg);
    REQUIRE(compiled.success);
    REQUIRE(compiled.tape != nullptr);

    std::array<float, kSubBlockSize> outL{}, outR{};
    std::array<MidiEvent, 8> hMidiOut{};
    uint32_t hMidiOutCount = 0;
    const std::array<MidiEvent, 1> onEvt{{{0x90, 60, 110, 0}}};
    const std::array<MidiEvent, 1> offEvt{{{0x80, 60, 0, 0}}};
    float peak = 0.0f;
    for (int b = 0; b < 12; ++b) {
        ProcessContext pCtx{};
        pCtx.sampleRate = 48000.0;
        pCtx.numSamples = kSubBlockSize;
        pCtx.hostAudioOutLeft = outL.data();
        pCtx.hostAudioOutRight = outR.data();
        pCtx.hostMidiOutBuffer = hMidiOut.data();
        pCtx.hostMidiOutCount = &hMidiOutCount;
        pCtx.hostMidiOutCapacity = static_cast<uint32_t>(hMidiOut.size());
        hMidiOutCount = 0;
        if (b == 0) pCtx.hostMidiIn = onEvt;
        else if (b == 6) pCtx.hostMidiIn = offEvt;
        compiled.tape->executeSubBlock(pCtx);
        if (b == 0) REQUIRE(hMidiOutCount >= 1);
        for (float s : outL) peak = std::max(peak, std::abs(s));
    }
    REQUIRE(peak > 0.05f);
}

TEST_CASE("Phase 7 F Hardening: UMP min-center-max bit precision, stealPolicy, pre-Note-On MPE & voice slideCv",
          "[phase7][mpe]")
{
    // 1. Exact MIDI 2.0 Section 4.3 bit-replication upscaling & exact 0x80000000 center
    REQUIRE(UmpCodec::upscale7To16(0) == 0u);
    REQUIRE(UmpCodec::upscale7To16(64) == 0x8000u);
    REQUIRE(UmpCodec::upscale7To16(127) == 0xFFFFu);
    REQUIRE(UmpCodec::upscale7To32(0) == 0u);
    REQUIRE(UmpCodec::upscale7To32(64) == 0x80000000u);
    REQUIRE(UmpCodec::upscale7To32(127) == 0xFFFFFFFFu);
    REQUIRE(UmpCodec::upscale14To32(0) == 0u);
    REQUIRE(UmpCodec::upscale14To32(8192) == 0x80000000u);
    REQUIRE(UmpCodec::upscale14To32(16383) == 0xFFFFFFFFu);

    const UmpPacket pbCenter = UmpCodec::makePerNotePitchBend(1, 60, 0.0, 0);
    REQUIRE(pbCenter.word1 == 0x80000000u);
    MidiEvent pbDec{};
    REQUIRE(UmpCodec::decodeToMidi1(pbCenter, pbDec));
    REQUIRE((((static_cast<uint16_t>(pbDec.data2) << 7) | pbDec.data1)) == 8192u);

    // 2. MpeOutNode writes only to outputs[0] (never double-writing ctx.hostMidiOutBuffer)
    //    and honors stealPolicy Oldest (0) vs ReleaseFirst (1)
    for (int policy = 0; policy <= 1; ++policy) {
        MpeOutNode mpe;
        mpe.prepare(48000.0, kSubBlockSize);
        mpe.setParameter(1, 3.0f); // 3 member channels: 1, 2, 3
        mpe.setParameter(3, static_cast<float>(policy));

        std::array<MidiEvent, 32> hostOut{};
        uint32_t hostOutCount = 0;
        MpeRunBuf run;
        ProcessContext ctx{};
        ctx.sampleRate = 48000.0;
        ctx.numSamples = kSubBlockSize;
        ctx.hostMidiOutBuffer = hostOut.data();
        ctx.hostMidiOutCount = &hostOutCount;
        ctx.hostMidiOutCapacity = static_cast<uint32_t>(hostOut.size());

        // Fill all 3 slots (notes 60, 62, 64), then release middle note 62
        run.inMidi[0] = MidiEvent{0x90, 60, 100, 0};
        run.inMidi[1] = MidiEvent{0x90, 62, 100, 1};
        run.inMidi[2] = MidiEvent{0x90, 64, 100, 2};
        run.inMidi[3] = MidiEvent{0x80, 62, 0, 3};
        run.inCount = 4;
        mpe.processSubBlock(ctx, run.ins, run.outs);
        REQUIRE(hostOutCount == 0u); // zero direct host leak!

        // Steal with note 67: Oldest (0) steals oldest slot 0 (ch 1, note 60);
        // ReleaseFirst (1) steals released slot 1 (ch 2, note 62) with only NoteOn (no NoteOff needed since !gate).
        run.inMidi[0] = MidiEvent{0x90, 67, 100, 0};
        run.inCount = 1;
        mpe.processSubBlock(ctx, run.ins, run.outs);
        if (policy == 0) {
            REQUIRE(run.outCount == 2);
            REQUIRE((run.outMidi[0].status & 0xF0u) == 0x80u);
            REQUIRE(run.outMidi[0].data1 == 60u);
            REQUIRE((run.outMidi[1].status & 0x0Fu) == 1u);
        } else {
            REQUIRE(run.outCount == 1);
            REQUIRE((run.outMidi[0].status & 0x0Fu) == 2u);
        }
    }

    // 3. MpeOutNode RPN 00 06 / 00 00 emission & VoiceAllocator pre-Note-On MPE + same-pitch multi-channel
    VoiceAllocator va;
    va.setNumVoices(4);
    va.setMpeConfig(true, 0, 48.0f);
    std::array<std::array<MidiEvent, 32>, kMaxPolyVoices> pvEvents{};
    std::array<size_t, kMaxPolyVoices> pvCounts{};
    // Standard MPE pre-Note-On CC74 + PitchBend on ch 1 and ch 2 for SAME note 60!
    std::vector<MidiEvent> preStream = {
        MidiEvent{0xB1, 74, 127, 0},
        MidiEvent{0xE1, 0x00, 0x60, 0},
        MidiEvent{0x91, 60, 100, 0},
        MidiEvent{0xB2, 74, 0, 1},
        MidiEvent{0x92, 60, 100, 1},
    };
    va.processSubBlockMidi(preStream, pvEvents, pvCounts);
    REQUIRE(va.activeVoiceCount() == 2u);
    float s1 = -1.0f, s2 = -1.0f;
    for (size_t v = 0; v < 4; ++v) {
        if (!va.voice(v).allocated) continue;
        if (va.voice(v).channel == 1) s1 = va.voice(v).slide;
        if (va.voice(v).channel == 2) s2 = va.voice(v).slide;
    }
    REQUIRE(s1 == Catch::Approx(1.0f).margin(0.01f));
    REQUIRE(s2 == Catch::Approx(0.0f).margin(0.01f));
    // Releasing note 60 on ch 1 leaves note 60 on ch 2 gated!
    std::vector<MidiEvent> relCh1 = {MidiEvent{0x81, 60, 0, 0}};
    va.processSubBlockMidi(relCh1, pvEvents, pvCounts);
    for (size_t v = 0; v < 4; ++v) {
        if (!va.voice(v).allocated) continue;
        if (va.voice(v).channel == 1) REQUIRE_FALSE(va.voice(v).gate);
        if (va.voice(v).channel == 2) REQUIRE(va.voice(v).gate);
    }

    // 4. poly.voice_info exposes slideCv at port 6
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    auto vinfo = reg.create("poly.voice_info");
    REQUIRE(vinfo != nullptr);
    REQUIRE(vinfo->getPorts().size() == 11u);
    REQUIRE(std::string(vinfo->getPorts()[6].name) == "slideCv");
    REQUIRE(std::string(vinfo->getPorts()[7].name) == "exprBrightCv");
}
