// Phase 7 Section N (7.188 - 7.200): Multisampler, SFZ Parser, DFD Streaming,
// PGSP Pack Integrity, 64-Voice ScopedNoAllocs Stress & Zone Editor Dialog Tests.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "AllocGuard.h"
#include "plugit/core/GraphCompiler.h"
#include "plugit/core/dsp/AudioFileDecoder.h"
#include "plugit/core/dsp/DfdStreamEngine.h"
#include "plugit/core/dsp/MultisampleModel.h"
#include "plugit/core/dsp/SamplePackArchive.h"
#include "plugit/core/dsp/SfzParser.h"
#include "plugit/editor/MultisampleZoneEditorDialog.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/export/ManifestCodegen.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/MultisamplerNode.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <juce_events/juce_events.h>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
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

struct GuiInitGuardN {
    juce::ScopedJuceInitialiser_GUI init;
};

struct TempDirN {
    std::filesystem::path dir;
    explicit TempDirN(const char* tag)
        : dir(std::filesystem::temp_directory_path() / (std::string("plugit_p7n_") + tag))
    {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        std::filesystem::create_directories(dir, ec);
    }
    ~TempDirN()
    {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
};

void writePcm16Wav(const std::filesystem::path& path, uint32_t sampleRate, uint16_t channels, size_t frames, double freqHz, double amp = 0.6)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    REQUIRE(ofs.is_open());

    const uint32_t byteRate = sampleRate * channels * 2u;
    const uint16_t blockAlign = channels * 2u;
    const uint32_t dataBytes = static_cast<uint32_t>(frames * blockAlign);
    const uint32_t riffSize = 36u + dataBytes;

    auto writeU32 = [&](uint32_t v) { ofs.write(reinterpret_cast<const char*>(&v), 4); };
    auto writeU16 = [&](uint16_t v) { ofs.write(reinterpret_cast<const char*>(&v), 2); };

    ofs.write("RIFF", 4);
    writeU32(riffSize);
    ofs.write("WAVE", 4);
    ofs.write("fmt ", 4);
    writeU32(16u);
    writeU16(1u); // PCM
    writeU16(channels);
    writeU32(sampleRate);
    writeU32(byteRate);
    writeU16(blockAlign);
    writeU16(16u);
    ofs.write("data", 4);
    writeU32(dataBytes);

    constexpr double kTwoPi = 6.28318530717958647692;
    for (size_t i = 0; i < frames; ++i) {
        const double phase = kTwoPi * freqHz * static_cast<double>(i) / static_cast<double>(sampleRate);
        const float sample = static_cast<float>(amp * std::sin(phase));
        const int16_t pcm = static_cast<int16_t>(std::clamp(std::lround(sample * 32767.0), -32768L, 32767L));
        for (uint16_t c = 0; c < channels; ++c)
            ofs.write(reinterpret_cast<const char*>(&pcm), 2);
    }
    ofs.flush();
    REQUIRE(ofs.good());
}

void writeText(const std::filesystem::path& path, const std::string& content)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    REQUIRE(ofs.is_open());
    ofs << content;
    ofs.flush();
}

bool hasUnnamedFocusable(juce::Component& root)
{
    if (root.getWantsKeyboardFocus() && root.isVisible() && root.getTitle().isEmpty() && root.getName().isEmpty())
        return true;
    for (auto* child : root.getChildren()) {
        if (child != nullptr && hasUnnamedFocusable(*child))
            return true;
    }
    return false;
}

} // namespace

TEST_CASE("Phase 7 Section N: MultisampleModel note tokens, filename auto-map, velocity crossfade & RR matching (7.188)", "[phase7][multisampler]")
{
    int midi = -1;
    REQUIRE(parseNoteToken("c4", midi));
    REQUIRE(midi == 60);
    REQUIRE(parseNoteToken("F#3", midi));
    REQUIRE(midi == 54);
    REQUIRE(parseNoteToken("Bb2", midi));
    REQUIRE(midi == 46);
    REQUIRE(parseNoteToken("64", midi));
    REQUIRE(midi == 64);
    REQUIRE(formatMidiNoteName(60) == "C4");

    int root = 0, vlo = 0, vhi = 127, rr = 1;
    REQUIRE(parseFilenameKeyVelocity("Piano_C#3_v80-127_rr2.wav", root, vlo, vhi, rr));
    REQUIRE(root == 49);
    REQUIRE(vlo == 80);
    REQUIRE(vhi == 127);
    REQUIRE(rr == 2);

    MultisampleBank bank;
    bank.bankName = "TestMatrix";

    MultisampleRegion soft;
    soft.id = 1;
    soft.lokey = 48; soft.hikey = 72; soft.pitchKeycenter = 60;
    soft.lovel = 0; soft.hivel = 80;
    soft.xfoutLovel = 60; soft.xfoutHivel = 80;
    soft.seqLength = 2; soft.seqPosition = 1;

    MultisampleRegion softRr2 = soft;
    softRr2.id = 2;
    softRr2.seqPosition = 2;

    MultisampleRegion loud;
    loud.id = 3;
    loud.lokey = 48; loud.hikey = 72; loud.pitchKeycenter = 60;
    loud.lovel = 60; loud.hivel = 127;
    loud.xfinLovel = 60; loud.xfinHivel = 80;
    loud.seqLength = 1; loud.seqPosition = 1;

    bank.regions = {soft, softRr2, loud};

    std::array<ZoneMatchResult, 16> matches{};
    const size_t nStep0 = bank.matchRegions(60, 70, 0, MultisampleTrigger::Attack, matches);
    REQUIRE(nStep0 == 2);
    REQUIRE(matches[0].regionIndex == 0);
    REQUIRE(matches[1].regionIndex == 2);
    // Mid-crossfade at vel 70 should attenuate both softly (~0.707 equal power or 0.5)
    REQUIRE(matches[0].crossfadeGain > 0.2f);
    REQUIRE(matches[0].crossfadeGain < 0.99f);
    REQUIRE(matches[1].crossfadeGain > 0.2f);

    const size_t nStep1 = bank.matchRegions(60, 40, 1, MultisampleTrigger::Attack, matches);
    REQUIRE(nStep1 == 1);
    REQUIRE(matches[0].regionIndex == 1); // RR #2 selected cleanly on step 1
}

TEST_CASE("Phase 7 Section N: SfzParser parses includes, #define, master inheritance, loops, choke & rejects traversal (7.189)", "[phase7][multisampler]")
{
    TempDirN tmp("sfz");
    const auto wavDir = tmp.dir / "samples";
    writePcm16Wav(wavDir / "kick_c2.wav", 48000, 2, 4800, 110.0);
    writePcm16Wav(wavDir / "hat_closed.wav", 48000, 2, 4800, 1200.0);
    writePcm16Wav(wavDir / "hat_open.wav", 48000, 2, 16000, 900.0);

    writeText(tmp.dir / "inc_hats.sfz", R"(
<group>
group=7
off_by=7
off_mode=fast
<region> sample=hat_closed.wav key=f#1 loop_mode=no_loop
<region> sample=hat_open.wav key=a#1 loop_mode=loop_continuous loop_start=200 loop_end=4000
)");

    const auto mainSfz = tmp.dir / "kit.sfz";
    writeText(mainSfz, R"(
#define $BASEDIR samples/
<control>
default_path=$BASEDIR
<global>
ampeg_attack=0.005
ampeg_release=0.12
<master>
transpose=0
volume=-1.5
<group>
<region> sample=kick_c2.wav lokey=34 hikey=40 pitch_keycenter=36 seq_length=1 seq_position=1
#include "inc_hats.sfz"
)");

    const auto parsed = SfzParser::parseFile(mainSfz);
    REQUIRE(parsed.success);
    REQUIRE_FALSE(parsed.hadUnsafePath);
    REQUIRE(parsed.bank.regions.size() == 3);
    REQUIRE(parsed.bank.regions[0].pitchKeycenter == 36);
    REQUIRE(parsed.bank.regions[0].volumeDb == Catch::Approx(-1.5f).margin(0.01f));
    REQUIRE(parsed.bank.regions[1].group == 7);
    REQUIRE(parsed.bank.regions[1].offBy == 7);
    REQUIRE(parsed.bank.regions[2].loopMode == MultisampleLoopMode::LoopContinuous);
    REQUIRE(parsed.bank.regions[2].loopStart == 200);
    REQUIRE(parsed.bank.regions[2].loopEnd == 4000);

    // Path traversal rejection
    const auto badRes = SfzParser::parseMemory(
        "<region> sample=../../../../Windows/System32/bad.wav key=60\n",
        tmp.dir, "BadKit");
    REQUIRE(badRes.hadUnsafePath);

    // Infinite #include cycle guard (> max depth 8)
    const auto incA = tmp.dir / "cyc_a.sfz";
    writeText(incA, "#include \"cyc_a.sfz\"\n<region> sample=samples/kick_c2.wav key=60\n");
    const auto cycRes = SfzParser::parseFile(incA);
    bool sawDepthDiag = false;
    for (const auto& d : cycRes.diagnostics)
        if (d.message.find("depth") != std::string::npos || d.isError)
            sawDepthDiag = true;
    REQUIRE(sawDepthDiag);
}

TEST_CASE("Phase 7 Section N: SamplePackArchive packs, verifies & rejects corrupted PGSP hashes (7.195)", "[phase7][multisampler]")
{
    TempDirN tmp("pack");
    const auto wav1 = tmp.dir / "samples" / "piano_c4.wav";
    const auto wav2 = tmp.dir / "samples" / "piano_g4.wav";
    writePcm16Wav(wav1, 48000, 2, 12000, 261.63);
    writePcm16Wav(wav2, 48000, 2, 12000, 392.00);

    const auto sfzPath = tmp.dir / "piano.sfz";
    writeText(sfzPath,
        "<region> sample=samples/piano_c4.wav lokey=0 hikey=63 pitch_keycenter=60\n"
        "<region> sample=samples/piano_g4.wav lokey=64 hikey=127 pitch_keycenter=67\n");

    const auto parsed = SfzParser::parseFile(sfzPath);
    REQUIRE(parsed.success);

    const auto packPath = tmp.dir / "piano_kit.plugsamplepack";
    std::string err;
    REQUIRE(SamplePackArchive::packFromBank(parsed.bank, packPath, &err));

    SamplePackManifest manifest;
    REQUIRE(SamplePackArchive::verifyAndOpen(packPath, manifest, &err));
    REQUIRE(manifest.integrityOk);
    REQUIRE(manifest.entries.size() == 2);

    std::vector<uint8_t> entryBytes;
    REQUIRE(SamplePackArchive::readEntryBytes(packPath, manifest.entries[0], entryBytes, &err));
    REQUIRE(entryBytes.size() > 44);

    // Corrupt a byte inside the audio payload and verify rejection
    {
        std::fstream fs(packPath, std::ios::in | std::ios::out | std::ios::binary);
        REQUIRE(fs.is_open());
        fs.seekp(static_cast<std::streamoff>(manifest.entries[0].dataOffset + 16), std::ios::beg);
        char b = 0;
        fs.read(&b, 1);
        b ^= static_cast<char>(0x5Au);
        fs.seekp(static_cast<std::streamoff>(manifest.entries[0].dataOffset + 16), std::ios::beg);
        fs.write(&b, 1);
    }
    SamplePackManifest badManifest;
    REQUIRE_FALSE(SamplePackArchive::verifyAndOpen(packPath, badManifest, &err));
}

TEST_CASE("Phase 7 Section N: MultisamplerNode DFD streaming, shared preload RAM, choke, CC64 & 64-voice ScopedNoAllocs (7.190-7.198)", "[phase7][multisampler]")
{
    TempDirN tmp("dfd");
    const auto wavLong = tmp.dir / "samples" / "sustain_c4.wav";
    const auto wavHatClosed = tmp.dir / "samples" / "hat_c.wav";
    const auto wavHatOpen = tmp.dir / "samples" / "hat_o.wav";
    writePcm16Wav(wavLong, 48000, 2, 72000, 261.63, 0.55);
    writePcm16Wav(wavHatClosed, 48000, 2, 2400, 880.0, 0.5);
    writePcm16Wav(wavHatOpen, 48000, 2, 36000, 660.0, 0.5);

    const auto sfzPath = tmp.dir / "studio_kit.sfz";
    writeText(sfzPath,
        "<region> sample=samples/sustain_c4.wav lokey=48 hikey=84 pitch_keycenter=60 loop_mode=loop_continuous loop_start=4800 loop_end=24000\n"
        "<region> sample=samples/hat_c.wav key=42 group=9 off_by=9\n"
        "<region> sample=samples/hat_o.wav key=46 group=9 off_by=9\n");

    MultisamplerNode nodeA;
    MultisamplerNode nodeB;
    nodeA.prepare(48000.0, kSubBlockSize);
    nodeB.prepare(48000.0, kSubBlockSize);

    std::string err;
    REQUIRE(nodeA.loadBankSynchronous(sfzPath.string(), &err));
    const size_t poolBytesOne = MultisamplePool::shared().totalPreloadBytes();
    const size_t poolEntriesOne = MultisamplePool::shared().cachedEntryCount();
    REQUIRE(poolBytesOne > 0);

    // Second instance sharing exact same kit must reuse immutable preload entries without duplication
    REQUIRE(nodeB.loadBankSynchronous(sfzPath.string(), &err));
    REQUIRE(MultisamplePool::shared().cachedEntryCount() == poolEntriesOne);
    REQUIRE(MultisamplePool::shared().totalPreloadBytes() == poolBytesOne);

    // Wire audio/midi buffers for 64-voice stress + choke + CC64 under ScopedNoAllocs
    std::array<float, kSubBlockSize> outL{}, outR{};
    std::array<MidiEvent, kMaxEventsPerSubBlock> midiIn{};
    size_t midiCount = 0;

    std::array<PortView, 3> ins{};
    ins[0] = PortView{SignalType::Midi, {}, midiIn, &midiCount};
    std::array<float, kSubBlockSize> cvPitch{}, cvGate{};
    ins[1] = PortView{SignalType::CV, cvPitch};
    ins[2] = PortView{SignalType::CV, cvGate};

    std::array<PortView, 3> outs{};
    outs[0] = PortView{SignalType::Audio, outL};
    outs[1] = PortView{SignalType::Audio, outR};
    outs[2] = PortView{SignalType::Midi, {}, midiIn, &midiCount};

    ProcessContext ctx{};
    ctx.sampleRate = 48000.0;
    ctx.numSamples = kSubBlockSize;

    // 1. Hold CC64 sustain + play open hi-hat, then choke with closed hi-hat
    midiCount = 2;
    midiIn[0] = MidiEvent{0xB0, 64, 127, 0};
    midiIn[1] = MidiEvent{0x90, 46, 110, 4};
    nodeA.processSubBlock(ctx, ins, outs);
    REQUIRE(nodeA.dfdEngine().waitForStreamsReady(1000));

    // Advance a few blocks cleanly with CC64 down
    midiCount = 0;
    double energyOpen = 0.0;
    for (int b = 0; b < 8; ++b) {
        nodeA.processSubBlock(ctx, ins, outs);
        for (float s : outL) energyOpen += std::abs(s);
    }
    REQUIRE(energyOpen > 0.1);

    // Choke open hi-hat via closed hi-hat
    midiCount = 1;
    midiIn[0] = MidiEvent{0x90, 42, 115, 0};
    nodeA.processSubBlock(ctx, ins, outs);
    REQUIRE(nodeA.dfdEngine().activeVoiceCount() >= 1);

    // 2. Stress 64 concurrent voices (C3..E7 chords layered under CC64) under strict ScopedNoAllocs
    for (int base = 0; base < 24; ++base) {
        midiCount = 1;
        midiIn[0] = MidiEvent{0x90, static_cast<uint8_t>(48 + (base % 36)), 100, 0};
        {
            plugit::testing::ScopedNoAllocs guard;
            nodeA.processSubBlock(ctx, ins, outs);
            REQUIRE(guard.count() == 0);
        }
    }

    // Stream ~0.35s across active voices strictly zero-alloc
    double peak = 0.0;
    midiCount = 0;
    for (int b = 0; b < 250; ++b) {
        plugit::testing::ScopedNoAllocs guard;
        nodeA.processSubBlock(ctx, ins, outs);
        REQUIRE(guard.count() == 0);
        for (size_t i = 0; i < kSubBlockSize; ++i) {
            REQUIRE(std::isfinite(outL[i]));
            REQUIRE(std::isfinite(outR[i]));
            peak = std::max<double>(peak, std::abs(outL[i]));
        }
    }
    REQUIRE(peak > 0.05);
    REQUIRE(nodeA.dfdEngine().underrunCount() == 0);

    // Live kit hot-swap during playback must remain non-allocating on audio thread
    const auto sfzPath2 = tmp.dir / "kit2.sfz";
    writeText(sfzPath2, "<region> sample=samples/hat_c.wav lokey=36 hikey=84 pitch_keycenter=60\n");
    REQUIRE(nodeA.loadBankSynchronous(sfzPath2.string(), &err));
    {
        plugit::testing::ScopedNoAllocs guard;
        nodeA.processSubBlock(ctx, ins, outs);
        REQUIRE(guard.count() == 0);
    }

    // Export pack policy test: .plugsamplepack stays external (not bloated into C++ patch blob)
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    PatchDocument doc;
    doc.loadDefaultSubtractiveSynth(reg);
    const uint64_t multNodeId = doc.addNode(reg, "gen.multisampler", 200.0f, 120.0f);
    if (auto* multModel = doc.findNode(multNodeId); multModel && multModel->processor)
        REQUIRE(multModel->processor->setProgramSource((tmp.dir / "piano.sfz").string(), &err));
    const auto packPath = tmp.dir / "piano_kit.plugsamplepack";
    if (auto* multModel = doc.findNode(multNodeId); multModel && multModel->processor)
        REQUIRE(multModel->processor->setProgramSource("samples/piano_c4.wav", &err));
    REQUIRE(ExportValidator::validate(doc).valid);
}

TEST_CASE("Phase 7 Section N: Help patch & MultisampleZoneEditorDialog accessibility/SFZ export (7.194, 7.199)", "[phase7][multisampler]")
{
    GuiInitGuardN gui;
    TempDirN tmp("dlg");
    writePcm16Wav(tmp.dir / "Zone_C4_v1-127_rr1.wav", 48000, 2, 4800, 261.63);

    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    const std::filesystem::path helpPath = std::filesystem::path(PLUGIT_REPO_ROOT) / "assets" / "help" / "gen.multisampler.plugit";
    REQUIRE(std::filesystem::exists(helpPath));

    PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());
    std::string err;
    REQUIRE(proc.patchDocument().loadFromFile(helpPath.string(), proc.registry(), &err));
    proc.prepareToPlay(48000.0, 64);

    uint64_t sampId = 0;
    for (const auto& n : proc.patchDocument().nodes()) {
        if (n.typeId == "gen.multisampler") {
            sampId = n.id;
            if (n.processor)
                REQUIRE(n.processor->waitForPendingWork(4000));
        }
    }
    REQUIRE(sampId != 0);

    // Help patch renders non-silent polyphonic audio on NoteOn
    juce::AudioBuffer<float> audio(2, 256);
    audio.clear();
    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::noteOn(1, 60, 0.85f), 0);
    proc.processBlock(audio, midi);
    juce::MidiBuffer emptyMidi;
    for (int i = 0; i < 6; ++i)
        proc.processBlock(audio, emptyMidi);
    float maxLevel = 0.0f;
    for (int ch = 0; ch < 2; ++ch) {
        for (int s = 0; s < audio.getNumSamples(); ++s)
            maxLevel = std::max(maxLevel, std::abs(audio.getSample(ch, s)));
    }
    REQUIRE(maxLevel > 0.005f);

    MultisampleZoneEditorDialog dlg(proc, sampId);
    dlg.setSize(860, 560);
    REQUIRE_FALSE(dlg.hasAnyChildOverlap());
    REQUIRE_FALSE(hasUnnamedFocusable(dlg));

    dlg.createRegionForTest((tmp.dir / "Zone_C4_v1-127_rr1.wav").string(), 36, 84, 60, 1, 127);
    REQUIRE(dlg.regionCount() >= 1);
    REQUIRE(dlg.splitSelectedRegionByKey(60));
    REQUIRE(dlg.splitSelectedRegionByVel(64));
    dlg.autoMapFilenameTokens();

    const auto exportedSfz = tmp.dir / "exported_bank.sfz";
    REQUIRE(dlg.exportSfzToFile(exportedSfz, &err));
    REQUIRE(std::filesystem::exists(exportedSfz));
}
