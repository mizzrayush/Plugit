#include <catch2/catch_test_macros.hpp>
#include "AllocGuard.h"
#include "plugit/core/ExecutionTape.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include <array>
#include <cmath>
#include <filesystem>
#include <random>
#include <vector>

using namespace plugit;
using namespace plugit::core;
using namespace plugit::model;
using namespace plugit::nodes;

namespace {

std::filesystem::path findAssetsHelpDir()
{
#ifdef PLUGIT_TEST_FIXTURES_DIR
    const auto p = std::filesystem::path(PLUGIT_TEST_FIXTURES_DIR).parent_path().parent_path() / "assets" / "help";
    if (std::filesystem::is_directory(p)) return p;
#endif
    const std::filesystem::path fb("D:/MyApps/Plugit/assets/help");
    if (std::filesystem::is_directory(fb)) return fb;
    return std::filesystem::current_path() / "assets" / "help";
}

} // namespace

TEST_CASE("Phase 6E Stress 6.127: Audio fuzz & live tape hot-swap under ScopedNoAllocs", "[phase6e][stress]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    static constexpr const char* kPresets[5] = {
        "rhythm_808", "nacre_reverb", "orbits_planetary", "solstice_warm", "spectral_glass"
    };

    std::mt19937 rng(6127u);
    std::uniform_real_distribution<float> audioDist(-0.85f, 0.85f);
    std::uniform_int_distribution<int> noteDist(36, 96);

    std::vector<PatchDocument> docs(5);
    std::vector<std::unique_ptr<CompiledExecutionTape>> tapes;
    for (size_t i = 0; i < 5; ++i) {
        REQUIRE(docs[i].loadFactoryPreset(kPresets[i], reg));
        auto compiled = docs[i].compile(48000.0, kSubBlockSize, reg);
        REQUIRE(compiled.success);
        REQUIRE(compiled.tape != nullptr);
        tapes.push_back(std::move(compiled.tape));
    }

    std::array<float, kSubBlockSize> inL{}, inR{}, outL{}, outR{};
    const std::span<const MidiEvent> emptyMidi{};
    for (int block = 0; block < 3200; ++block) {
        for (size_t i = 0; i < kSubBlockSize; ++i) {
            inL[i] = audioDist(rng);
            inR[i] = audioDist(rng);
        }
        const std::array<MidiEvent, 2> ev{{{0x90, static_cast<uint8_t>(noteDist(rng)), 112, 0},
                                           {0x80, static_cast<uint8_t>(noteDist(rng)), 0, 32}}};
        auto& active = *tapes[static_cast<size_t>((block / 640) % tapes.size())];

        plugit::testing::ScopedNoAllocs allocGuard;
        ProcessContext ctx{};
        ctx.sampleRate = 48000.0;
        ctx.numSamples = kSubBlockSize;
        ctx.bpm = 125.0;
        ctx.isPlaying = true;
        ctx.hostAudioInLeft = inL.data();
        ctx.hostAudioInRight = inR.data();
        ctx.hostAudioOutLeft = outL.data();
        ctx.hostAudioOutRight = outR.data();
        ctx.hostMidiIn = (block % 8 == 0) ? std::span<const MidiEvent>(ev) : emptyMidi;
        active.executeSubBlock(ctx);

        for (size_t i = 0; i < kSubBlockSize; ++i) {
            REQUIRE(std::isfinite(outL[i]));
            REQUIRE(std::isfinite(outR[i]));
        }
        REQUIRE(allocGuard.count() == 0);
    }
}

TEST_CASE("Phase 6E Gate 6.128: Multi-sample-rate (44.1k, 48k, 96k, 192k) 599-node smoke gate", "[phase6e][multisr]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    REQUIRE(reg.count() >= 599);

    static constexpr double kRates[4] = {44100.0, 48000.0, 96000.0, 192000.0};
    std::array<float, kSubBlockSize> inL{}, inR{}, outL{}, outR{};
    inL.fill(0.12f);
    inR.fill(-0.12f);

    for (double sr : kRates) {
        INFO("Sample rate: " << sr);
        for (const auto* metaPtr : reg.allMetadata()) {
            const auto& meta = *metaPtr;
            PatchDocument doc;
            const uint64_t nid = doc.addNode(reg, meta.typeId, 200.0f, 150.0f, false);
            const uint64_t outId = doc.addNode(reg, "core.audio_out", 450.0f, 150.0f, false);
            REQUIRE(nid != 0);

            int firstAudIn = -1, firstAudOut = -1;
            int inIdx = 0, outIdx = 0;
            for (const auto& p : meta.ports) {
                if (p.isOutput) {
                    if (p.type == SignalType::Audio && firstAudOut < 0) firstAudOut = outIdx;
                    ++outIdx;
                } else {
                    if (p.type == SignalType::Audio && firstAudIn < 0) firstAudIn = inIdx;
                    ++inIdx;
                }
            }
            if (firstAudIn >= 0) {
                const uint64_t inId = doc.addNode(reg, "core.audio_in", 40.0f, 150.0f, false);
                doc.addCable(SignalType::Audio, inId, 0, nid, static_cast<uint32_t>(firstAudIn), false);
            }
            if (firstAudOut >= 0 && meta.typeId != "core.audio_out")
                doc.addCable(SignalType::Audio, nid, static_cast<uint32_t>(firstAudOut), outId, 0, false);

            auto compiled = doc.compile(sr, kSubBlockSize, reg);
            REQUIRE(compiled.success);
            REQUIRE(compiled.tape != nullptr);

            ProcessContext ctx{};
            ctx.sampleRate = sr;
            ctx.numSamples = kSubBlockSize;
            ctx.hostAudioInLeft = inL.data();
            ctx.hostAudioInRight = inR.data();
            ctx.hostAudioOutLeft = outL.data();
            ctx.hostAudioOutRight = outR.data();
            compiled.tape->executeSubBlock(ctx);

            for (size_t i = 0; i < kSubBlockSize; ++i) {
                REQUIRE(std::isfinite(outL[i]));
                REQUIRE(std::isfinite(outR[i]));
            }
        }
    }
}

TEST_CASE("Phase 6E Gate 6.129: Exhaustive 599 assets/help/*.plugit load, compile & render CI smoke", "[phase6e][help_ci]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    const auto helpDir = findAssetsHelpDir();
    REQUIRE(std::filesystem::is_directory(helpDir));

    size_t count = 0;
    std::array<float, kSubBlockSize> inL{}, inR{}, outL{}, outR{};
    inL.fill(0.1f);
    inR.fill(0.1f);

    for (const auto& entry : std::filesystem::directory_iterator(helpDir)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".plugit")
            continue;
        PatchDocument doc;
        std::string err;
        INFO("Help patch: " << entry.path().filename().string());
        REQUIRE(doc.loadFromFile(entry.path().string(), reg, &err));

        auto compiled = doc.compile(48000.0, kSubBlockSize, reg);
        REQUIRE(compiled.success);
        REQUIRE(compiled.tape != nullptr);

        ProcessContext ctx{};
        ctx.sampleRate = 48000.0;
        ctx.numSamples = kSubBlockSize;
        ctx.hostAudioInLeft = inL.data();
        ctx.hostAudioInRight = inR.data();
        ctx.hostAudioOutLeft = outL.data();
        ctx.hostAudioOutRight = outR.data();
        compiled.tape->executeSubBlock(ctx);

        for (size_t i = 0; i < kSubBlockSize; ++i) {
            REQUIRE(std::isfinite(outL[i]));
            REQUIRE(std::isfinite(outR[i]));
        }
        ++count;
    }
    REQUIRE(count >= 599);
}
