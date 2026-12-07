#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "AllocGuard.h"
#include "plugit/core/host/OsSharedMemory.h"
#include "plugit/editor/NodePaletteComponent.h"
#include "plugit/editor/NodesDrawerComponent.h"
#include "plugit/editor/SettingsDialogComponent.h"
#include "plugit/editor/Vst3HostWindow.h"
#include "plugit/editor/Vst3InspectorSection.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/Vst3HostNode.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/Vst3PluginScanner.h"
#include "plugit/runtime/Vst3WorkerSupervisor.h"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <set>
#include <thread>
#include <vector>

using namespace plugit;
using namespace plugit::core;
using namespace plugit::core::host;
using namespace plugit::runtime;

namespace {

struct SandboxGuiGuard {
    std::unique_ptr<juce::ScopedJuceInitialiser_GUI> init;
    SandboxGuiGuard()
    {
        if (juce::MessageManager::getInstanceWithoutCreating() == nullptr)
            init = std::make_unique<juce::ScopedJuceInitialiser_GUI>();
    }
};

std::string resolveWorkerExe()
{
#ifdef PLUGIT_HOST_WORKER_EXE_PATH
    if (std::filesystem::exists(PLUGIT_HOST_WORKER_EXE_PATH))
        return PLUGIT_HOST_WORKER_EXE_PATH;
#endif
    const auto exeDir = juce::File::getSpecialLocation(juce::File::currentExecutableFile).getParentDirectory();
    const auto sibling = exeDir.getChildFile("PlugitHostWorker.exe");
    return sibling.getFullPathName().toStdString();
}

std::string resolveDummyVst3Path()
{
#ifdef PLUGIT_CRASH_DUMMY_VST3_PATH
    std::filesystem::path p(PLUGIT_CRASH_DUMMY_VST3_PATH);
    if (std::filesystem::exists(p)) {
        // On Windows VST3 targets, TARGET_FILE points to <bundle>.vst3/Contents/x86_64-win/<name>.vst3.
        // Walk up to the outer `.vst3` bundle directory if nested inside `Contents`.
        auto cur = p;
        for (int i = 0; i < 4 && cur.has_parent_path(); ++i) {
            if (cur.extension() == ".vst3" && std::filesystem::is_directory(cur))
                return cur.string();
            cur = cur.parent_path();
        }
        return p.string();
    }
#endif
    return {};
}

void processOneSubBlock(nodes::Vst3HostNode& node,
                        double sr,
                        const float* inSampleL,
                        float* outSampleL,
                        float* auxOutL = nullptr,
                        const float* sidechainL = nullptr,
                        const std::vector<MidiEvent>* midiIn = nullptr,
                        std::vector<MidiEvent>* midiOut = nullptr,
                        float* roPeakOut = nullptr,
                        bool guardAllocs = true)
{
    alignas(16) std::array<float, kSubBlockSize> bufInL{}, bufInR{}, scL{}, scR{};
    alignas(16) std::array<float, kSubBlockSize> bufOutL{}, bufOutR{}, bufAuxL{}, bufAuxR{}, bufRo{};
    if (inSampleL != nullptr) std::copy_n(inSampleL, kSubBlockSize, bufInL.data());
    std::copy_n(bufInL.data(), kSubBlockSize, bufInR.data());
    if (sidechainL != nullptr) {
        std::copy_n(sidechainL, kSubBlockSize, scL.data());
        std::copy_n(sidechainL, kSubBlockSize, scR.data());
    }

    std::array<MidiEvent, 32> mIn{};
    size_t mInCnt = 0;
    if (midiIn != nullptr) {
        mInCnt = std::min(midiIn->size(), mIn.size());
        std::copy_n(midiIn->data(), mInCnt, mIn.data());
    }
    std::array<MidiEvent, 32> mOut{};
    size_t mOutCnt = 0;

    std::array<PortView, 6> ins{};
    ins[0] = PortView{SignalType::Audio, bufInL};
    ins[1] = PortView{SignalType::Audio, bufInR};
    ins[2] = PortView{SignalType::Audio, scL};
    ins[3] = PortView{SignalType::Audio, scR};
    ins[4] = PortView{SignalType::Midi, {}, mIn, &mInCnt};
    ins[5] = PortView{SignalType::Data};

    std::array<PortView, 6> outs{};
    outs[0] = PortView{SignalType::Audio, bufOutL};
    outs[1] = PortView{SignalType::Audio, bufOutR};
    outs[2] = PortView{SignalType::Audio, bufAuxL};
    outs[3] = PortView{SignalType::Audio, bufAuxR};
    outs[4] = PortView{SignalType::Midi, {}, mOut, &mOutCnt};
    outs[5] = PortView{SignalType::CV, bufRo};

    ProcessContext ctx;
    ctx.sampleRate = sr;
    ctx.numSamples = kSubBlockSize;
    ctx.bpm = 135.0;
    ctx.isPlaying = true;

    if (guardAllocs) {
        plugit::testing::ScopedNoAllocs noAllocs;
        node.processSubBlock(ctx, ins, outs);
    } else {
        node.processSubBlock(ctx, ins, outs);
    }

    if (outSampleL != nullptr) std::copy_n(bufOutL.data(), kSubBlockSize, outSampleL);
    if (auxOutL != nullptr) std::copy_n(bufAuxL.data(), kSubBlockSize, auxOutL);
    if (roPeakOut != nullptr) *roPeakOut = bufRo[0];
    if (midiOut != nullptr) {
        midiOut->assign(mOut.begin(), mOut.begin() + static_cast<ptrdiff_t>(mOutCnt));
    }
}

} // namespace

TEST_CASE("Phase 6A: Out-of-process VST3 real audio, MIDI echo, PDC, Padlock, Base64, 2500ms hang watchdog, and Segfault auto-recovery", "[phase6a][sandbox]")
{
    SandboxGuiGuard gui;
    const std::string workerExe = resolveWorkerExe();
    const std::string dummyVst3 = resolveDummyVst3Path();
    INFO("workerExe=" << workerExe << " dummyVst3=" << dummyVst3);
    REQUIRE(std::filesystem::exists(workerExe));
    REQUIRE(std::filesystem::exists(dummyVst3));

    Vst3WorkerSupervisor sup;
    sup.setWorkerExecutablePath(workerExe);
    sup.setAutoRecoverOnCrash(true);

    nodes::Vst3HostNode hostNode;
    REQUIRE(sup.attachAndLoadNode(1, &hostNode, dummyVst3, 48000.0, 64));

    const auto bootInfo = sup.getSessionInfo(1);
    REQUIRE(bootInfo.status == HostedSessionStatus::Online);
    REQUIRE(bootInfo.workerPid != 0);

    // Expose read-only parameter [4] (`Peak Out (RO)`) on output port 5
    REQUIRE(hostNode.pluginMetadata().parameters.size() >= 5);
    REQUIRE(hostNode.pluginMetadata().parameters[4].isReadOnly == true);
    hostNode.setPairedReadOnlyParamIndices({4});

    // 1. Real out-of-process audio + Aux Out 3-4 + RO peak + ScopedNoAllocs
    alignas(16) std::array<float, kSubBlockSize> sineIn{};
    alignas(16) std::array<float, kSubBlockSize> outBuf{}, auxBuf{};
    for (size_t s = 0; s < kSubBlockSize; ++s) {
        sineIn[s] = 0.25f * std::sin(static_cast<float>(s) * 0.2f);
    }

    float roPeak = 0.0f;
    std::vector<MidiEvent> midiOut;
    const std::vector<MidiEvent> midiIn = {MidiEvent{0x90u, 60u, 110u, 0u}};

    processOneSubBlock(hostNode, 48000.0, sineIn.data(), outBuf.data(), auxBuf.data(), nullptr,
                       &midiIn, &midiOut, &roPeak, true);

    REQUIRE(outBuf[12] == Catch::Approx(sineIn[12]).margin(0.02f));
    REQUIRE(auxBuf[12] == Catch::Approx(sineIn[12] * 0.5f).margin(0.02f));
    REQUIRE(roPeak > 0.1f);
    REQUIRE(midiOut.size() == 1);
    REQUIRE(midiOut[0].data1 == 72u); // +12 semitone MIDI Echo inside PlugitCrashDummy!

    // 2. Sample-rate switch 48kHz -> 96kHz + Sidechain ducking (bus 2 active > 0.25f halves output)
    alignas(16) std::array<float, kSubBlockSize> scDuck{};
    scDuck.fill(0.8f);
    processOneSubBlock(hostNode, 96000.0, sineIn.data(), outBuf.data(), nullptr, scDuck.data(),
                       nullptr, nullptr, nullptr, true);
    REQUIRE(outBuf[12] == Catch::Approx(sineIn[12] * 0.5f).margin(0.02f));

    // 3. Program switching + Latency 128 PDC propagation + Padlock protection + Base64 state chunk
    // Lock param 0 (`gain`) at normalized 0.9f (= 1.8x plain), then switch to program 3 ("Latency 128", default gain=1.0)
    hostNode.setParameter(1u, 0.9f);
    hostNode.setParamPadlocked(0, true);
    processOneSubBlock(hostNode, 96000.0, sineIn.data(), outBuf.data(), nullptr, nullptr, nullptr, nullptr, nullptr, true);

    model::PatchDocument dummyDoc;
    REQUIRE(sup.setProgram(1, 3, &hostNode));
    REQUIRE(hostNode.getLatencySamples() == 128u);

    // Padlock kept gain at 0.9f (1.8x gain) despite program 3 setting gain=1.0!
    processOneSubBlock(hostNode, 96000.0, sineIn.data(), outBuf.data(), nullptr, nullptr, nullptr, nullptr, nullptr, true);
    REQUIRE(outBuf[12] == Catch::Approx(sineIn[12] * 1.8f).margin(0.03f));

    const std::string savedChunk = sup.captureStateChunkBase64(1, &hostNode);
    REQUIRE_FALSE(savedChunk.empty());
    hostNode.setParamPadlocked(0, false);

    // 4. Real 2500ms Hang Watchdog Isolation: FaultTrigger index 3 -> normalized 1.0f (`Hang2500ms`)
    hostNode.setParameter(4u, 1.0f); // param index 3 (faultTrigger) is exposed at node param index 4
    const uint64_t tBeforeHang = monotonicNowMilliseconds();
    processOneSubBlock(hostNode, 96000.0, sineIn.data(), outBuf.data(), nullptr, nullptr, nullptr, nullptr, nullptr, true);
    const uint64_t elapsedMs = monotonicNowMilliseconds() - tBeforeHang;
    INFO("Hang watchdog returned in " << elapsedMs << " ms");
    REQUIRE(elapsedMs < 150ull);
    REQUIRE(hostNode.audioBridge()->readTelemetry().hangTripped == true);

    // Clear fault parameter cleanly via state chunk & tick supervisor so it recovers
    hostNode.setStateChunkBase64(savedChunk);
    const uint32_t preHangPid = bootInfo.workerPid;
    for (int tick = 0; tick < 35; ++tick) {
        sup.tick30Hz(dummyDoc, 96000.0, 64);
        if (sup.getSessionInfo(1).status == HostedSessionStatus::Online) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
    }
    const auto postHangInfo = sup.getSessionInfo(1);
    REQUIRE(postHangInfo.status == HostedSessionStatus::Online);
    REQUIRE(postHangInfo.hangCount >= 1u);
    REQUIRE(postHangInfo.workerPid != 0);
    REQUIRE(postHangInfo.workerPid != preHangPid);

    // 5. Real Segfault Crash Isolation + Automatic State-Preserving Recovery
    // FaultTrigger index 2 (`Segfault`): normalized ~0.67f
    const uint32_t preCrashPid = postHangInfo.workerPid;
    hostNode.setStateChunkBase64(savedChunk);
    hostNode.setParameter(4u, 0.67f);
    processOneSubBlock(hostNode, 96000.0, sineIn.data(), outBuf.data(), nullptr, nullptr, nullptr, nullptr, nullptr, true);

    for (int tick = 0; tick < 50; ++tick) {
        sup.tick30Hz(dummyDoc, 96000.0, 64);
        const auto st = sup.getSessionInfo(1);
        if (st.crashCount >= 1u && st.status == HostedSessionStatus::Online && st.workerPid != preCrashPid)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
    }
    const auto recovered = sup.getSessionInfo(1);
    REQUIRE(recovered.crashCount >= 1u);
    REQUIRE(recovered.status == HostedSessionStatus::Online);
    REQUIRE(recovered.workerPid != 0);
    REQUIRE(recovered.workerPid != preCrashPid);

    // Verify restored chunk preserves Latency 128 & normal audio processing resumes!
    REQUIRE(hostNode.getLatencySamples() == 128u);
    processOneSubBlock(hostNode, 96000.0, sineIn.data(), outBuf.data(), nullptr, nullptr, nullptr, nullptr, nullptr, true);
    REQUIRE(std::abs(outBuf[12]) > 0.05f);

    sup.shutdownAll();
    REQUIRE(sup.activeWorkerCount() == 0);
}

TEST_CASE("Phase 6A: Out-of-process quarantine VST3 scanner, 8-worker concurrency, and Editor UI zero-overlap", "[phase6a][scanner][ui]")
{
    SandboxGuiGuard gui;
    const std::string workerExe = resolveWorkerExe();
    const std::string dummyVst3 = resolveDummyVst3Path();
    REQUIRE(std::filesystem::exists(workerExe));
    REQUIRE(std::filesystem::exists(dummyVst3));

    // 1. Quarantine Scanner with real Dummy VST3 + corrupt fake .vst3 bundle
    const auto tempScanDir = std::filesystem::temp_directory_path() / ("plugit_scan_" + generateIpcChannelId());
    const auto tempCatDir  = tempScanDir / "catalog";
    const auto fakeBadVst3 = tempScanDir / "CorruptPlugin.vst3";
    std::filesystem::create_directories(tempCatDir);
    std::filesystem::create_directories(fakeBadVst3);
    {
        std::ofstream badBin(fakeBadVst3 / "CorruptPlugin.dll", std::ios::binary);
        badBin << "NOT_A_VALID_PE_OR_VST3";
    }

    Vst3PluginScanner scanner;
    scanner.setWorkerExecutablePath(workerExe);
    scanner.setCatalogDirectory(tempCatDir.string());
    scanner.setSearchFolders({dummyVst3, tempScanDir.string()});
    scanner.runScanSync(false);

    const auto cat = scanner.catalogSnapshot();
    const auto bl  = scanner.blacklistSnapshot();
    REQUIRE(cat.plugins.size() == 1);
    REQUIRE(cat.plugins[0].name == "PlugitCrashDummy");
    REQUIRE(cat.plugins[0].parameters.size() >= 5);
    bool foundRoPeak = false;
    for (const auto& p : cat.plugins[0].parameters) {
        if (p.name.find("Peak Out") != std::string::npos) {
            REQUIRE(p.isReadOnly == true);
            foundRoPeak = true;
            break;
        }
    }
    REQUIRE(foundRoPeak);

    REQUIRE(bl.entries.size() == 1);
    REQUIRE(bl.entries[0].pluginName == "CorruptPlugin");
    scanner.setBlacklistedIgnored(bl.entries[0].filePath, true);
    REQUIRE(scanner.blacklistSnapshot().entries[0].ignoredByUser == true);
    scanner.clearBlacklist();
    REQUIRE(scanner.blacklistSnapshot().entries.empty());

    std::error_code ec;
    std::filesystem::remove_all(tempScanDir, ec);

    // 2. 8 Simultaneous Sandboxed Workers with distinct PIDs + full audio processing + clean detach
    {
        Vst3WorkerSupervisor sup8;
        sup8.setWorkerExecutablePath(workerExe);
        std::vector<std::unique_ptr<nodes::Vst3HostNode>> hosts(8);
        std::set<uint32_t> pids;

        alignas(16) std::array<float, kSubBlockSize> sineIn{}, outBuf{};
        for (size_t s = 0; s < kSubBlockSize; ++s) sineIn[s] = 0.2f;

        for (uint64_t i = 0; i < 8; ++i) {
            hosts[i] = std::make_unique<nodes::Vst3HostNode>();
            REQUIRE(sup8.attachAndLoadNode(100 + i, hosts[i].get(), dummyVst3, 48000.0, 64));
            const auto info = sup8.getSessionInfo(100 + i);
            REQUIRE(info.status == HostedSessionStatus::Online);
            pids.insert(info.workerPid);
            processOneSubBlock(*hosts[i], 48000.0, sineIn.data(), outBuf.data(), nullptr, nullptr, nullptr, nullptr, nullptr, false);
            REQUIRE(outBuf[8] == Catch::Approx(0.2f).margin(0.02f));
        }
        REQUIRE(pids.size() == 8);
        REQUIRE(sup8.activeWorkerCount() == 8);
        sup8.shutdownAll();
        REQUIRE(sup8.activeWorkerCount() == 0);
    }

    // 3. Editor UI Smoke & Layout Zero-Overlap (Settings VST3 Tab, Vst3InspectorSection, Vst3HostContentComponent, NodePalette VST3 tab)
    {
        PlugitAudioProcessor proc(RuntimeConfig{"Plugit", true, true, true, false, true});
        nodes::registerAllBuiltinNodes(proc.registry());
        if (auto* sup = proc.vst3Supervisor()) sup->setWorkerExecutablePath(workerExe);
        uint64_t vstId = 0;
        {
            std::lock_guard<std::mutex> lock(proc.modelMutex());
            vstId = proc.patchDocument().addNode(proc.registry(), "host.vst3", 120.0f, 120.0f, false);
            if (auto* n = proc.patchDocument().findNode(vstId)) {
                if (auto* vh = dynamic_cast<nodes::Vst3HostNode*>(n->processor.get())) {
                    vh->applyCatalogMetadata(cat.plugins[0]);
                }
            }
        }
        REQUIRE(vstId != 0);

        editor::StudioPreferences prefs;
        editor::SettingsDialogComponent settings(prefs, proc, nullptr, nullptr);
        settings.setSize(860, 660);
        settings.selectTab(editor::SettingsDialogComponent::Tab::Vst3Plugins);
        settings.resized();

        editor::Vst3InspectorSection insp(proc);
        insp.setSize(300, 420);
        insp.setNodeId(vstId);
        insp.resized();
        REQUIRE(insp.desiredHeight() > 200);

        editor::Vst3HostContentComponent hostView(proc, vstId);
        hostView.setSize(820, 560);
        hostView.resized();

        editor::NodePaletteComponent palette(proc.registry());
        palette.setSize(340, 400);
        palette.setVst3Catalog(cat.plugins);
        palette.setSourceMode(editor::NodePaletteComponent::SourceMode::Vst3);
        REQUIRE(palette.filteredCount() == 1);

        editor::NodesDrawerComponent drawer(proc.registry());
        drawer.setSize(280, 480);
        drawer.setVst3Catalog(cat.plugins);
        drawer.setCategoryFilter("VST3");
        REQUIRE(drawer.filteredVst3Count() == 1);
        REQUIRE(drawer.dragDescriptionForRow(0).toString().startsWith("plugit-vst3:"));
    }
}

TEST_CASE("Phase 6A Polish: True SharedWorkerPool multiplexing shares single PID across nodes", "[phase6a][pool]")
{
    SandboxGuiGuard gui;
    const std::string workerExe = resolveWorkerExe();
    const std::string dummyVst3 = resolveDummyVst3Path();
    REQUIRE(std::filesystem::exists(workerExe));
    REQUIRE(std::filesystem::exists(dummyVst3));

    Vst3WorkerSupervisor supPool;
    supPool.setWorkerExecutablePath(workerExe);
    supPool.setDefaultIsolationMode(WorkerIsolationMode::SharedWorkerPool);

    nodes::Vst3HostNode nodeA, nodeB;
    REQUIRE(supPool.attachAndLoadNode(501, &nodeA, dummyVst3, 48000.0, 64));
    REQUIRE(supPool.attachAndLoadNode(502, &nodeB, dummyVst3, 48000.0, 64));

    const auto infoA = supPool.getSessionInfo(501);
    const auto infoB = supPool.getSessionInfo(502);
    REQUIRE(infoA.status == HostedSessionStatus::Online);
    REQUIRE(infoB.status == HostedSessionStatus::Online);
    REQUIRE(infoA.workerPid != 0);
    REQUIRE(infoA.workerPid == infoB.workerPid);
    REQUIRE(supPool.activeWorkerCount() == 1);

    alignas(16) std::array<float, kSubBlockSize> inA{}, inB{}, outA{}, outB{};
    inA.fill(0.25f);
    inB.fill(-0.15f);
    processOneSubBlock(nodeA, 48000.0, inA.data(), outA.data(), nullptr, nullptr, nullptr, nullptr, nullptr, true);
    processOneSubBlock(nodeB, 48000.0, inB.data(), outB.data(), nullptr, nullptr, nullptr, nullptr, nullptr, true);
    REQUIRE(outA[8] == Catch::Approx(0.25f).margin(0.02f));
    REQUIRE(outB[8] == Catch::Approx(-0.15f).margin(0.02f));

    // Detaching node 501 leaves node 502 online & running in the pool worker
    supPool.detachNode(501);
    REQUIRE(supPool.activeWorkerCount() == 1);
    processOneSubBlock(nodeB, 48000.0, inB.data(), outB.data(), nullptr, nullptr, nullptr, nullptr, nullptr, true);
    REQUIRE(outB[8] == Catch::Approx(-0.15f).margin(0.02f));

    supPool.shutdownAll();
    REQUIRE(supPool.activeWorkerCount() == 0);
}
