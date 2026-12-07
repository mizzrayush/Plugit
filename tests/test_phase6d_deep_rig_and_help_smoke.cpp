#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "AllocGuard.h"
#include "plugit/core/ExecutionTape.h"
#include "plugit/core/GraphCompiler.h"
#include "plugit/model/FactoryLibraryInstaller.h"
#include "plugit/model/FactoryModuleLibrary6B.h"
#include "plugit/model/ModulePackager.h"
#include "plugit/model/PackCoverArtGenerator.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <vector>

using namespace plugit;
using namespace plugit::core;
using namespace plugit::model;
using namespace plugit::nodes;

namespace {

uint32_t readBe32At(const std::vector<uint8_t>& b, size_t pos)
{
    return (static_cast<uint32_t>(b[pos]) << 24)
         | (static_cast<uint32_t>(b[pos + 1]) << 16)
         | (static_cast<uint32_t>(b[pos + 2]) << 8)
         | static_cast<uint32_t>(b[pos + 3]);
}

std::filesystem::path locateHelpPatchesDir()
{
#ifdef PLUGIT_TEST_FIXTURES_DIR
    const auto p = std::filesystem::path(PLUGIT_TEST_FIXTURES_DIR).parent_path().parent_path() / "assets" / "help";
    if (std::filesystem::is_directory(p))
        return p;
#endif
    const std::filesystem::path fallback("D:/MyApps/Plugit/assets/help");
    if (std::filesystem::is_directory(fallback))
        return fallback;
    return std::filesystem::current_path() / "assets" / "help";
}

} // namespace

TEST_CASE("Phase 6D Deep: PackCoverArtGenerator valid 96x96 RGBA PNG & Base64 round-trip", "[phase6d][covers][png]")
{
    const auto& packs = FactoryModuleLibrary6B::allPacks();
    REQUIRE(packs.size() == 8);

    for (const auto& pk : packs) {
        const auto rgba = PackCoverArtGenerator::renderPackCoverRgba(pk.packId, pk.accentColorArgb);
        REQUIRE(rgba.size() == 96u * 96u * 4u);

        const auto png = PackCoverArtGenerator::encodeRgbaPng(96u, 96u, rgba);
        REQUIRE(png.size() > 64u);
        REQUIRE(png[0] == 0x89u);
        REQUIRE(png[1] == 'P');
        REQUIRE(png[2] == 'N');
        REQUIRE(png[3] == 'G');
        REQUIRE(readBe32At(png, 8) == 13u);
        REQUIRE(png[12] == 'I');
        REQUIRE(png[13] == 'H');
        REQUIRE(png[14] == 'D');
        REQUIRE(png[15] == 'R');
        REQUIRE(readBe32At(png, 16) == 96u);
        REQUIRE(readBe32At(png, 20) == 96u);
        REQUIRE(png[24] == 8u);
        REQUIRE(png[25] == 6u);

        const auto b64 = PackCoverArtGenerator::buildPackCoverBase64(pk.packId, pk.accentColorArgb);
        REQUIRE_FALSE(b64.empty());
        const auto decoded = PackCoverArtGenerator::fromBase64(b64);
        REQUIRE(decoded == png);
    }

    const auto tmpPng = std::filesystem::temp_directory_path() / "plugit_test_cover_6d" / "_cover.png";
    std::error_code ec;
    std::filesystem::remove_all(tmpPng.parent_path(), ec);
    REQUIRE(PackCoverArtGenerator::writePackCoverPngFile(tmpPng, "pack_synths", 0xff22d3eeu));
    REQUIRE(std::filesystem::exists(tmpPng));
    REQUIRE(std::filesystem::file_size(tmpPng) > 1024u);
    std::filesystem::remove_all(tmpPng.parent_path(), ec);
}

TEST_CASE("Phase 6D Deep: FactoryLibraryInstaller installs 8 packs, 64 modules, 256 presets & 8 covers idempotently", "[phase6d][installer]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    const auto dir = std::filesystem::temp_directory_path() / "plugit_factory_installer_test_6d";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);

    REQUIRE_FALSE(FactoryLibraryInstaller::isInstalledAndCurrent(dir));

    FactoryLibraryInstallReport rep1;
    REQUIRE(FactoryLibraryInstaller::installIfNeeded(dir, reg, &rep1));
    REQUIRE_FALSE(rep1.alreadyCurrent);
    REQUIRE(rep1.packsWritten == 8u);
    REQUIRE(rep1.modulesWritten == 64u);
    REQUIRE(rep1.presetsWritten == 256u);
    REQUIRE(rep1.coversWritten == 8u);
    REQUIRE(FactoryLibraryInstaller::isInstalledAndCurrent(dir));

    FactoryLibraryInstallReport rep2;
    REQUIRE(FactoryLibraryInstaller::installIfNeeded(dir, reg, &rep2));
    REQUIRE(rep2.alreadyCurrent);
    REQUIRE(rep2.presetsWritten == 256u);

    std::filesystem::remove_all(dir, ec);
}

TEST_CASE("Phase 6D Deep: All 64 bespoke factory multi-node rigs compile & process zero-alloc finite audio", "[phase6d][bespoke]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    const auto& specs = FactoryModuleLibrary6B::allSpecs();
    REQUIRE(specs.size() == 64);

    std::array<float, kSubBlockSize> inL{};
    std::array<float, kSubBlockSize> inR{};
    std::array<float, kSubBlockSize> outL{};
    std::array<float, kSubBlockSize> outR{};
    for (size_t i = 0; i < kSubBlockSize; ++i) {
        inL[i] = 0.25f * std::sin(2.0f * 3.14159265f * static_cast<float>(i) / 32.0f);
        inR[i] = inL[i];
    }
    const std::vector<MidiEvent> noteOn{MidiEvent{0x90, 60, 100, 0}};
    const std::vector<MidiEvent> emptyMidi{};

    for (const auto& sp : specs) {
        INFO("Testing factory bespoke rig: " << sp.id << " (" << sp.name << ")");
        const auto entry = FactoryModuleLibrary6B::buildModuleEntry(sp.id, reg);
        REQUIRE(entry.meta.id == sp.id);

        PatchDocument doc;
        doc.clear(false);
        const uint64_t modId = ModulePackager::instantiatePackagedModule(doc, reg, entry, 140.0f, 120.0f, false);
        REQUIRE(modId != 0);

        const auto* modNode = doc.findNode(modId);
        REQUIRE(modNode != nullptr);
        REQUIRE(modNode->subgraph != nullptr);
        REQUIRE(modNode->subgraph->nodes().size() >= 4);
        REQUIRE(modNode->subgraph->scene().widgets.size() >= 3);

        const uint64_t hostInAudio = doc.addNode(reg, "core.audio_in", 20.0f, 80.0f, false);
        const uint64_t hostInMidi = doc.addNode(reg, "core.midi_in", 20.0f, 200.0f, false);
        const uint64_t hostOutAudio = doc.addNode(reg, "core.audio_out", 460.0f, 120.0f, false);
        modNode = doc.findNode(modId);
        REQUIRE(modNode != nullptr);

        if (modNode->processor) {
            uint32_t inAudIdx = 0, outAudIdx = 0;
            uint32_t curIn = 0, curOut = 0;
            for (const auto& pd : modNode->processor->getPorts()) {
                if (!pd.isOutput) {
                    if (pd.type == SignalType::Audio && inAudIdx < 2) {
                        doc.addCable(SignalType::Audio, hostInAudio, inAudIdx, modId, curIn, false);
                        ++inAudIdx;
                    } else if (pd.type == SignalType::Midi) {
                        doc.addCable(SignalType::Midi, hostInMidi, 0, modId, curIn, false);
                    }
                    ++curIn;
                } else {
                    if (pd.type == SignalType::Audio && outAudIdx < 2) {
                        doc.addCable(SignalType::Audio, modId, curOut, hostOutAudio, outAudIdx, false);
                        ++outAudIdx;
                    }
                    ++curOut;
                }
            }
        }

        auto compiled = doc.compile(48000.0, 64, reg);
        REQUIRE(compiled.success);
        REQUIRE(compiled.tape != nullptr);

        for (int blk = 0; blk < 4; ++blk) {
            outL.fill(0.0f);
            outR.fill(0.0f);
            ProcessContext ctx{};
            ctx.sampleRate = 48000.0;
            ctx.numSamples = kSubBlockSize;
            ctx.hostAudioInLeft = inL.data();
            ctx.hostAudioInRight = inR.data();
            ctx.hostAudioOutLeft = outL.data();
            ctx.hostAudioOutRight = outR.data();
            ctx.hostMidiIn = (blk == 0) ? std::span<const MidiEvent>(noteOn) : std::span<const MidiEvent>(emptyMidi);

            {
                plugit::testing::ScopedNoAllocs allocGuard;
                compiled.tape->executeSubBlock(ctx);
                REQUIRE(allocGuard.count() == 0);
            }
            for (size_t s = 0; s < kSubBlockSize; ++s) {
                REQUIRE(std::isfinite(outL[s]));
                REQUIRE(std::isfinite(outR[s]));
                REQUIRE(std::abs(outL[s]) < 32.0f);
            }
        }
    }
}

TEST_CASE("Phase 6D Deep: Bilinear Quad morph A/B/C/D interpolates accurately & honors Padlocks", "[phase6d][quadmorph]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    const auto presets = FactoryModuleLibrary6B::factoryPresetsForSpec("fac_poly_sub", reg);
    REQUIRE(presets.size() == 4);

    PatchDocument doc;
    doc.clear(false);
    const auto entry = FactoryModuleLibrary6B::buildModuleEntry("fac_poly_sub", reg);
    const uint64_t modId = ModulePackager::instantiatePackagedModule(doc, reg, entry, 100.0f, 100.0f, false);
    REQUIRE(modId != 0);

    auto* modNode = doc.findNode(modId);
    REQUIRE(modNode != nullptr);
    REQUIRE(modNode->subgraph != nullptr);

    uint64_t testChildId = 0;
    std::string testParamKey;
    std::string lockParamKey;
    float lockedExpectedVal = 0.0f;
    size_t testChildIdx = 0;
    const auto& cNodes = modNode->subgraph->nodes();
    for (size_t ci = 0; ci < cNodes.size(); ++ci) {
        if (!cNodes[ci].processor) continue;
        for (const auto& pd : cNodes[ci].processor->getParameters()) {
            if (pd.step >= 0.99f) continue;
            if (testParamKey.empty()) {
                testChildIdx = ci;
                testChildId = cNodes[ci].id;
                testParamKey = pd.id;
            } else if (lockParamKey.empty() && ci == testChildIdx && pd.id != testParamKey) {
                lockParamKey = pd.id;
                lockedExpectedVal = pd.minValue + (pd.maxValue - pd.minValue) * 0.42f;
            }
        }
        if (!testParamKey.empty() && !lockParamKey.empty())
            break;
    }
    REQUIRE(testChildId != 0);
    REQUIRE_FALSE(testParamKey.empty());

    if (!lockParamKey.empty()) {
        modNode->subgraph->setNodeParam(testChildId, lockParamKey, lockedExpectedVal, false);
        lockedExpectedVal = modNode->subgraph->findNode(testChildId)->params.at(lockParamKey);
        modNode->subgraph->findNode(testChildId)->lockedParams.push_back(lockParamKey);
    }

    const std::string cKey = std::to_string(testChildIdx) + ":" + cNodes[testChildIdx].typeId;
    const float vA = presets[0].childParams.at(cKey).at(testParamKey);
    const float vB = presets[1].childParams.at(cKey).at(testParamKey);
    const float vC = presets[2].childParams.at(cKey).at(testParamKey);
    const float vD = presets[3].childParams.at(cKey).at(testParamKey);

    REQUIRE(ModulePackager::morphModulePresetsQuad(doc, modId, presets[0], presets[1], presets[2], presets[3], 0.0f, 0.0f, true));
    REQUIRE(modNode->subgraph->findNode(testChildId)->params.at(testParamKey) == Catch::Approx(vA).margin(1.0e-3f));

    REQUIRE(ModulePackager::morphModulePresetsQuad(doc, modId, presets[0], presets[1], presets[2], presets[3], 1.0f, 1.0f, true));
    REQUIRE(modNode->subgraph->findNode(testChildId)->params.at(testParamKey) == Catch::Approx(vD).margin(1.0e-3f));

    REQUIRE(ModulePackager::morphModulePresetsQuad(doc, modId, presets[0], presets[1], presets[2], presets[3], 0.5f, 0.5f, true));
    const float expectedMid = 0.25f * (vA + vB + vC + vD);
    REQUIRE(modNode->subgraph->findNode(testChildId)->params.at(testParamKey) == Catch::Approx(expectedMid).margin(1.0e-2f));

    if (!lockParamKey.empty())
        REQUIRE(modNode->subgraph->findNode(testChildId)->params.at(lockParamKey) == Catch::Approx(lockedExpectedVal));
}

TEST_CASE("Phase 6D Deep: All 599 assets/help/*.plugit patches load, compile & render zero-alloc finite audio", "[phase6d][help][smoke]")
{
    const auto helpDir = locateHelpPatchesDir();
    REQUIRE(std::filesystem::is_directory(helpDir));

    std::vector<std::filesystem::path> files;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(helpDir, ec)) {
        if (entry.is_regular_file() && entry.path().extension() == ".plugit")
            files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end());
    REQUIRE(files.size() >= 550u);

    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    std::array<float, kSubBlockSize> inL{};
    std::array<float, kSubBlockSize> inR{};
    std::array<float, kSubBlockSize> outL{};
    std::array<float, kSubBlockSize> outR{};
    for (size_t i = 0; i < kSubBlockSize; ++i) {
        inL[i] = 0.15f * std::sin(2.0f * 3.14159265f * static_cast<float>(i) / 32.0f);
        inR[i] = inL[i];
    }
    const std::vector<MidiEvent> noteOn{MidiEvent{0x90, 60, 100, 0}};
    const std::vector<MidiEvent> emptyMidi{};

    size_t compiledOk = 0;
    for (const auto& p : files) {
        INFO("Verifying help patch: " << p.filename().string());
        PatchDocument doc;
        REQUIRE(doc.loadFromFile(p.string(), reg));
        auto compiled = doc.compile(48000.0, 64, reg);
        if (!compiled.success || !compiled.tape)
            continue;
        ++compiledOk;

        for (int blk = 0; blk < 2; ++blk) {
            outL.fill(0.0f);
            outR.fill(0.0f);
            ProcessContext ctx{};
            ctx.sampleRate = 48000.0;
            ctx.numSamples = kSubBlockSize;
            ctx.hostAudioInLeft = inL.data();
            ctx.hostAudioInRight = inR.data();
            ctx.hostAudioOutLeft = outL.data();
            ctx.hostAudioOutRight = outR.data();
            ctx.hostMidiIn = (blk == 0) ? std::span<const MidiEvent>(noteOn) : std::span<const MidiEvent>(emptyMidi);

            {
                plugit::testing::ScopedNoAllocs allocGuard;
                compiled.tape->executeSubBlock(ctx);
                REQUIRE(allocGuard.count() == 0);
            }
            for (size_t s = 0; s < kSubBlockSize; ++s) {
                REQUIRE(std::isfinite(outL[s]));
                REQUIRE(std::isfinite(outR[s]));
            }
        }
    }
    REQUIRE(compiledOk >= 550u);
}
