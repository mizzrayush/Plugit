#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "AllocGuard.h"
#include "plugit/core/GraphCompiler.h"
#include "plugit/core/host/OsSharedMemory.h"
#include "plugit/core/host/Vst3CatalogTypes.h"
#include "plugit/core/host/Vst3IpcProtocol.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/Vst3AudioBridge.h"
#include "plugit/nodes/Vst3HostNode.h"

#include <array>
#include <filesystem>
#include <vector>

using namespace plugit;
using namespace plugit::core;
using namespace plugit::core::host;

TEST_CASE("Phase 6A: Shared memory, named signals, and reaper job round-trip", "[phase6a][ipc]")
{
    const std::string chId = generateIpcChannelId();
    OsSharedMemoryRegion creator;
    REQUIRE(creator.create(chId + "_shm", sizeof(SharedWorkerSessionMemory)));
    REQUIRE(creator.isValid());
    auto* memA = creator.as<SharedWorkerSessionMemory>();
    REQUIRE(memA != nullptr);
    memA->audio.header.magic = kVst3IpcMagic;
    memA->audio.header.workerPid.store(12345u, std::memory_order_release);
    memA->audio.inputAudio[0][0] = 0.42f;

    OsSharedMemoryRegion viewer;
    REQUIRE(viewer.open(chId + "_shm", sizeof(SharedWorkerSessionMemory)));
    const auto* memB = viewer.as<SharedWorkerSessionMemory>();
    REQUIRE(memB != nullptr);
    REQUIRE(memB->audio.header.magic == kVst3IpcMagic);
    REQUIRE(memB->audio.header.workerPid.load(std::memory_order_acquire) == 12345u);
    REQUIRE(memB->audio.inputAudio[0][0] == Catch::Approx(0.42f));

    OsNamedSignal sigCreate, sigOpen;
    REQUIRE(sigCreate.create(chId + "_sig"));
    REQUIRE(sigOpen.open(chId + "_sig"));
    REQUIRE_FALSE(sigOpen.waitForMs(5));
    sigCreate.signal();
    REQUIRE(sigOpen.waitForMs(500));

    OsOrphanReaperJob reaper;
    REQUIRE(reaper.initialize());
    REQUIRE(reaper.isValid());
    reaper.shutdown();
}

TEST_CASE("Phase 6A: Vst3CatalogStore JSON & Base64 round-trips", "[phase6a][catalog]")
{
    // Base64 edge cases: 0B, 1B, 2B, 3B, 256B binary pattern
    {
        std::vector<uint8_t> decoded;
        REQUIRE(Vst3CatalogStore::encodeBase64(nullptr, 0).empty());
        REQUIRE(Vst3CatalogStore::decodeBase64("", decoded));
        REQUIRE(decoded.empty());

        for (size_t sz : {size_t{1}, size_t{2}, size_t{3}, size_t{256}}) {
            std::vector<uint8_t> raw(sz);
            for (size_t i = 0; i < sz; ++i) raw[i] = static_cast<uint8_t>((i * 37u + 13u) & 0xFFu);
            const std::string b64 = Vst3CatalogStore::encodeBase64(raw.data(), raw.size());
            REQUIRE_FALSE(b64.empty());
            REQUIRE(Vst3CatalogStore::decodeBase64(b64, decoded));
            REQUIRE(decoded == raw);
        }
    }

    ScannedVst3Plugin pl;
    pl.pluginUid = "VST3-TEST-UID-001";
    pl.name = "Test Synth";
    pl.manufacturer = "Plugit Labs";
    pl.category = "Instrument|Synth";
    pl.version = "1.2.3";
    pl.filePath = "C:\\Program Files\\Common Files\\VST3\\TestSynth.vst3";
    pl.isInstrument = true;
    pl.acceptsMidi = true;
    pl.producesMidi = true;
    pl.hasEditor = true;
    pl.numInputChannels = 4;
    pl.numOutputChannels = 4;
    pl.initialLatencySamples = 64;
    pl.buses.push_back(HostedBusLayout{"Main In", 2, true, true});
    pl.buses.push_back(HostedBusLayout{"Sidechain", 2, true, false});
    pl.parameters.push_back(HostedParamDescriptor{0, 100, "Cutoff", "Hz", 0.5f, 0.75f, 0, false, false, false, true});
    pl.parameters.push_back(HostedParamDescriptor{1, 101, "Peak Out", "", 0.0f, 0.25f, 0, false, false, true, false});
    pl.programs.push_back(HostedProgramInfo{0, "Init"});
    pl.programs.push_back(HostedProgramInfo{1, "Bright"});

    Vst3CatalogData cat;
    cat.plugins.push_back(pl);

    Vst3BlacklistData bl;
    bl.entries.push_back(BlacklistedVst3Entry{
        "C:\\Bad\\Crashy.vst3", "Crashy", "SEH 0xC0000005", "SCAN_CRASHED", 1700000000, 2, true
    });

    const auto tmpDir = std::filesystem::temp_directory_path() / ("plugit_6a_cat_" + generateIpcChannelId());
    std::filesystem::create_directories(tmpDir);
    const auto catFile = (tmpDir / "vst3_catalog.json").string();
    const auto blFile  = (tmpDir / "vst3_blacklist.json").string();

    REQUIRE(Vst3CatalogStore::saveCatalogFile(catFile, cat));
    REQUIRE(Vst3CatalogStore::saveBlacklistFile(blFile, bl));

    Vst3CatalogData loadedCat;
    Vst3BlacklistData loadedBl;
    REQUIRE(Vst3CatalogStore::loadCatalogFile(catFile, loadedCat));
    REQUIRE(Vst3CatalogStore::loadBlacklistFile(blFile, loadedBl));

    REQUIRE(loadedCat.plugins.size() == 1);
    REQUIRE(loadedCat.plugins[0].name == "Test Synth");
    REQUIRE(loadedCat.plugins[0].parameters.size() == 2);
    REQUIRE(loadedCat.plugins[0].parameters[1].isReadOnly == true);
    REQUIRE(loadedCat.plugins[0].programs.size() == 2);

    REQUIRE(loadedBl.entries.size() == 1);
    REQUIRE(loadedBl.entries[0].lastErrorCode == "SCAN_CRASHED");
    REQUIRE(loadedBl.entries[0].ignoredByUser == true);

    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
}

TEST_CASE("Phase 6A: Vst3HostNode dynamic pins, padlocks, JSON round-trip, ScopedNoAllocs, and ExportValidator", "[phase6a][nodes]")
{
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);
    REQUIRE(reg.contains("host.vst3"));

    model::PatchDocument doc;
    const uint64_t outId = doc.addNode(reg, "core.audio_out", 500.0f, 100.0f, false);
    const uint64_t vstId = doc.addNode(reg, "host.vst3", 200.0f, 100.0f, false);
    REQUIRE(outId != 0);
    REQUIRE(vstId != 0);

    auto* nm = doc.findNode(vstId);
    REQUIRE(nm != nullptr);
    auto* vh = dynamic_cast<nodes::Vst3HostNode*>(nm->processor.get());
    REQUIRE(vh != nullptr);

    ScannedVst3Plugin meta;
    meta.name = "MySandboxSynth";
    meta.filePath = "C:\\VST3\\MySandboxSynth.vst3";
    meta.initialLatencySamples = 64;
    meta.parameters.push_back(HostedParamDescriptor{0, 0, "Gain", "", 0.5f, 0.8f, 0, false, false, false, true});
    meta.parameters.push_back(HostedParamDescriptor{1, 1, "Tone", "Hz", 0.4f, 0.6f, 0, false, false, false, true});
    meta.parameters.push_back(HostedParamDescriptor{2, 2, "PeakOut", "", 0.0f, 0.3f, 0, false, false, true, false});
    vh->applyCatalogMetadata(meta);
    vh->setPairedInputParamIndices({0, 1});
    vh->setPairedReadOnlyParamIndices({2});
    vh->setParamPadlocked(1, true);
    vh->setBypassTailMode(BypassTailMode::Cut);
    vh->setUnusedOutputMode(UnusedOutputMode::Pass);
    vh->setStateChunkBase64("UExVR0lUX1RFU1RfQ0hVTks=");

    REQUIRE(vh->getLatencySamples() == 64u);
    REQUIRE(vh->isParamPadlocked(1));
    REQUIRE_FALSE(vh->isParamPadlocked(0));

    // Verify dynamic ports: 6 base inputs + 2 paired CV inputs = 8 inputs; 5 base outputs + 1 RO out = 6 outputs
    const auto ports = vh->getPorts();
    size_t inCount = 0, outCount = 0;
    for (const auto& p : ports) {
        if (p.isOutput) ++outCount;
        else ++inCount;
    }
    REQUIRE(inCount == 8);
    REQUIRE(outCount == 6);

    REQUIRE(doc.addCable(SignalType::Audio, vstId, 0, outId, 0, false) != 0);
    REQUIRE(doc.addCable(SignalType::Audio, vstId, 1, outId, 1, false) != 0);

    // JSON round-trip preserves VST3 host state & padlocks
    const auto savedJson = doc.toJson();
    model::PatchDocument reloaded;
    std::string errStr;
    REQUIRE(reloaded.fromJson(savedJson, reg, &errStr));
    auto* rNode = reloaded.findNode(vstId);
    REQUIRE(rNode != nullptr);
    auto* rVst = dynamic_cast<nodes::Vst3HostNode*>(rNode->processor.get());
    REQUIRE(rVst != nullptr);
    REQUIRE(rVst->pluginDisplayName() == "MySandboxSynth");
    REQUIRE(rVst->stateChunkBase64() == "UExVR0lUX1RFU1RfQ0hVTks=");
    REQUIRE(rVst->bypassTailMode() == BypassTailMode::Cut);
    REQUIRE(rVst->unusedOutputMode() == UnusedOutputMode::Pass);
    REQUIRE(rVst->isParamPadlocked(1));

    // ExportValidator MUST block third-party hosted VST3 nodes cleanly with specific plugin name
    exporter::ExportRequest req;
    const auto valReport = exporter::ExportValidator::validate(doc, req);
    REQUIRE_FALSE(valReport.valid);
    bool foundError = false;
    for (const auto& issue : valReport.issues) {
        if (issue.code == "UNSUPPORTED_HOSTED_VST3") {
            foundError = true;
            REQUIRE(issue.message.find("MySandboxSynth") != std::string::npos);
        }
    }
    REQUIRE(foundError);

    // ScopedNoAllocs audio-thread safety test for Vst3HostNode::processSubBlock (detached/fallback & Editor In)
    auto compRes = doc.compile(48000.0, kSubBlockSize, reg);
    REQUIRE(compRes.success);
    REQUIRE(compRes.tape != nullptr);

    alignas(16) std::array<float, kSubBlockSize> inL{}, inR{}, outL{}, outR{};
    std::array<DataAtom, 4> inData{};
    size_t inDataCnt = 1;
    inData[0] = DataAtom{DataAtom::Kind::Float, 1.0, 0};

    std::array<PortView, 8> ins{};
    for (size_t i = 0; i < 4; ++i) ins[i] = PortView{SignalType::Audio, i == 0 ? inL : inR};
    ins[5] = PortView{SignalType::Data, {}, {}, nullptr, inData, &inDataCnt};

    alignas(16) std::array<float, kSubBlockSize> auxL{}, auxR{}, roOut{};
    std::array<MidiEvent, 8> midiOut{};
    size_t midiOutCnt = 0;
    std::array<PortView, 6> outs{};
    outs[0] = PortView{SignalType::Audio, outL};
    outs[1] = PortView{SignalType::Audio, outR};
    outs[2] = PortView{SignalType::Audio, auxL};
    outs[3] = PortView{SignalType::Audio, auxR};
    outs[4] = PortView{SignalType::Midi, {}, midiOut, &midiOutCnt};
    outs[5] = PortView{SignalType::CV, roOut};

    ProcessContext ctx;
    ctx.sampleRate = 48000.0;
    ctx.numSamples = kSubBlockSize;

    {
        plugit::testing::ScopedNoAllocs noAllocs;
        vh->processSubBlock(ctx, ins, outs);
    }

    bool reqOpen = false;
    REQUIRE(vh->consumeEditorInEdge(reqOpen));
    REQUIRE(reqOpen);
}
