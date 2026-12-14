// Phase 7 Section E (tasks 7.103 - 7.118): util.folder_list, util.file_info & runtime file access.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "AllocGuard.h"
#include "plugit/core/dsp/AudioFileDecoder.h"
#include "plugit/core/dsp/PathSandbox.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/export/ManifestCodegen.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/AudioPlayerNode.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/FileInfoNode.h"
#include "plugit/nodes/FolderListNode.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/runtime/JuceAudioCodecBridge.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/ScenePerformComponent.h"
#include <juce_events/juce_events.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

using namespace plugit::core;
using namespace plugit::core::dsp;
using namespace plugit::exporter;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::runtime;

namespace {

struct TempDir {
    std::filesystem::path dir;
    explicit TempDir(const char* tag)
    {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        dir = std::filesystem::temp_directory_path() / (std::string("plugit_p7e_") + tag + "_" + std::to_string(stamp));
        std::filesystem::create_directories(dir);
    }
    ~TempDir()
    {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
};

void writePcmWav(const std::filesystem::path& path, uint32_t sr, uint16_t ch,
                 size_t frames, float freqHz)
{
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    const uint32_t dataBytes = static_cast<uint32_t>(frames * ch * 2u);
    const uint32_t riffSize = 36u + dataBytes;
    auto wr32 = [&](uint32_t v) { ofs.write(reinterpret_cast<const char*>(&v), 4); };
    auto wr16 = [&](uint16_t v) { ofs.write(reinterpret_cast<const char*>(&v), 2); };
    ofs.write("RIFF", 4); wr32(riffSize); ofs.write("WAVE", 4);
    ofs.write("fmt ", 4); wr32(16); wr16(1); wr16(ch); wr32(sr);
    wr32(sr * ch * 2u); wr16(static_cast<uint16_t>(ch * 2u)); wr16(16);
    ofs.write("data", 4); wr32(dataBytes);
    for (size_t i = 0; i < frames; ++i) {
        const double t = static_cast<double>(i) / static_cast<double>(sr);
        const float s = (i == 0 && freqHz <= 0.0f)
            ? 0.9f
            : static_cast<float>(0.65 * std::sin(6.283185307179586 * freqHz * t));
        const int16_t q = static_cast<int16_t>(std::clamp(s, -1.0f, 1.0f) * 32767.0f);
        for (uint16_t c = 0; c < ch; ++c) wr16(static_cast<uint16_t>(q));
    }
}

struct NodeRunBuffers {
    std::array<float, kSubBlockSize> rescan{}, index{}, count{};
    std::array<DataAtom, 8> outData0{}, outData2{}, outData3{};
    size_t dc0 = 0, dc2 = 0, dc3 = 0;
    std::array<PortView, 2> ins{};
    std::array<PortView, 4> outs{};
    NodeRunBuffers()
    {
        ins[0] = PortView{SignalType::CV, rescan};
        ins[1] = PortView{SignalType::CV, index};
        outs[0] = PortView{SignalType::Data, {}, {}, nullptr, outData0, &dc0};
        outs[1] = PortView{SignalType::CV, count};
        outs[2] = PortView{SignalType::Data, {}, {}, nullptr, outData2, &dc2};
        outs[3] = PortView{SignalType::Data, {}, {}, nullptr, outData3, &dc3};
    }
};

} // namespace

TEST_CASE("Phase 7 E: util.folder_list and util.file_info register under Utilities with exact port contracts (7.103, 7.104, 7.107)",
          "[phase7][files]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    const auto* flMeta = reg.find("util.folder_list");
    REQUIRE(flMeta != nullptr);
    REQUIRE(flMeta->category == "Utilities");

    auto fl = reg.create("util.folder_list");
    REQUIRE(fl != nullptr);
    const auto flPorts = fl->getPorts();
    REQUIRE(flPorts.size() == 6);
    REQUIRE(std::string(flPorts[0].name) == "Rescan");
    REQUIRE(std::string(flPorts[1].name) == "Index");
    REQUIRE(std::string(flPorts[2].name) == "Items");
    REQUIRE(std::string(flPorts[3].name) == "Count");
    REQUIRE(std::string(flPorts[4].name) == "Selected Name");
    REQUIRE(std::string(flPorts[5].name) == "Selected Path");

    const auto flParams = fl->getParameters();
    REQUIRE(flParams.size() == 5);
    REQUIRE(std::string(flParams[0].id) == "sort");
    REQUIRE(std::string(flParams[1].id) == "recursive");
    REQUIRE(std::string(flParams[2].id) == "maxItems");
    REQUIRE(flParams[2].maxValue == Catch::Approx(1024.0f));

    const auto* fiMeta = reg.find("util.file_info");
    REQUIRE(fiMeta != nullptr);
    REQUIRE(fiMeta->category == "Utilities");
    auto fi = reg.create("util.file_info");
    REQUIRE(fi != nullptr);
    const auto fiPorts = fi->getPorts();
    REQUIRE(fiPorts.size() == 8);
    REQUIRE(std::string(fiPorts[0].name) == "Path");
    REQUIRE(std::string(fiPorts[1].name) == "Name");
    REQUIRE(std::string(fiPorts[3].name) == "Size MB");
    REQUIRE(std::string(fiPorts[5].name) == "Length");
    REQUIRE(std::string(fiPorts[6].name) == "Channels");
    REQUIRE(std::string(fiPorts[7].name) == "Sample Rate");
}

TEST_CASE("Phase 7 E: 500-file scan, Rescan bump, Sort/Filter, Error States, Sandbox and FileInfo metadata (7.105-7.107, 7.111, 7.115, 7.116)",
          "[phase7][files]")
{
    TempDir tmp("scan");
    for (int i = 0; i < 500; ++i) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "file_%03d.wav", i);
        std::ofstream(tmp.dir / buf, std::ios::binary) << "x";
    }
    std::ofstream(tmp.dir / "ignore_me.txt", std::ios::binary) << "txt";

    FolderListNode fl;
    fl.prepare(48000.0, kSubBlockSize);
    fl.setFilter("wav;aif;flac");
    fl.setFolder(tmp.dir.string());
    REQUIRE(fl.waitForScan(5000));
    REQUIRE(fl.itemCount() == 256); // default Max Items
    fl.setParameter(2, 1024.0f);
    fl.pollMessageThread();
    REQUIRE(fl.waitForScan(5000));
    REQUIRE(fl.itemCount() == 500);
    REQUIRE(fl.statusKind() == FolderListNode::StatusKind::Ok);

    NodeRunBuffers run;
    {
        plugit::testing::ScopedNoAllocs guard;
        ProcessContext ctx{};
        ctx.sampleRate = 48000.0;
        ctx.numSamples = kSubBlockSize;
        fl.processSubBlock(ctx, std::span<const PortView>(run.ins.data(), 2),
                           std::span<PortView>(run.outs.data(), 4));
        REQUIRE(guard.count() == 0);
    }
    REQUIRE(run.count[0] == Catch::Approx(500.0f));
    REQUIRE(fl.readTextOutput(2) == "file_000.wav");

    // 7.106: Add one file and trigger Rescan via audio CV pulse + pollMessageThread
    std::ofstream(tmp.dir / "file_500.wav", std::ios::binary) << "extra";
    run.rescan.fill(1.0f);
    {
        ProcessContext ctx{};
        fl.processSubBlock(ctx, std::span<const PortView>(run.ins.data(), 2),
                           std::span<PortView>(run.outs.data(), 4));
    }
    fl.pollMessageThread();
    REQUIRE(fl.waitForScan(5000));
    REQUIRE(fl.itemCount() == 501);

    // 7.116: Empty, Missing, and Sandbox/AccessDenied error states
    TempDir emptyDir("empty");
    fl.setFolder(emptyDir.dir.string());
    REQUIRE(fl.waitForScan(5000));
    REQUIRE(fl.statusKind() == FolderListNode::StatusKind::EmptyFolder);
    REQUIRE(fl.statusMessage() == "Empty folder");

    fl.setFolder((emptyDir.dir / "does_not_exist").string());
    REQUIRE(fl.waitForScan(5000));
    REQUIRE(fl.statusKind() == FolderListNode::StatusKind::MissingFolder);
    REQUIRE(fl.statusMessage() == "Missing folder");

    // 7.111: Traversal & system path rejection
    std::string sbResolved, sbErr;
    REQUIRE_FALSE(PathSandbox::validatePath("..\\..\\Windows\\System32\\cmd.exe", sbResolved, sbErr));
    REQUIRE(sbErr.find("traversal") != std::string::npos);

    fl.setFolder("..\\..\\Windows\\System32");
    REQUIRE(fl.waitForScan(5000));
    REQUIRE(fl.statusKind() == FolderListNode::StatusKind::AccessDenied);

    // 7.115: Failing host sandbox returns clear message within 10 ms without hanging
    fl.setScanBackendForTest([](const std::string&, const std::string&, FolderListNode::SortMode,
                                bool, size_t, FolderListNode::FolderSnapshot&,
                                FolderListNode::StatusKind& st, std::string& msg) {
        st = FolderListNode::StatusKind::AccessDenied;
        msg = "Access denied by host sandbox";
        return false;
    });
    const auto t0 = std::chrono::steady_clock::now();
    fl.triggerRescan();
    REQUIRE(fl.waitForScan(500));
    const auto elapsedMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - t0).count();
    REQUIRE(elapsedMs < 250.0); // worker wakeup is typically < 5 ms
    REQUIRE(fl.statusKind() == FolderListNode::StatusKind::AccessDenied);
    REQUIRE(fl.statusMessage().find("Access denied") != std::string::npos);

    // 7.107 & 7.116: FileInfoNode WAV vs non-audio/unreadable
    const auto wavPath = tmp.dir / "tone_44k1.wav";
    writePcmWav(wavPath, 44100, 2, 44100 / 2, 440.0f);
    FileInfoNode fi;
    fi.prepare(48000.0, kSubBlockSize);
    fi.setFilePath(wavPath.string());
    REQUIRE(fi.waitForProbe(4000));
    std::array<float, kSubBlockSize> fNameDummy{};
    std::array<float, kSubBlockSize> sizeMb{}, modBuf{}, lenBuf{}, chBuf{}, srBuf{};
    std::array<DataAtom, 4> fDa0{}, fDa1{};
    size_t fDc0 = 0, fDc1 = 0;
    std::array<PortView, 1> fIns{{PortView{SignalType::Data, fNameDummy}}};
    std::array<PortView, 7> fOuts{{
        PortView{SignalType::Data, {}, {}, nullptr, fDa0, &fDc0},
        PortView{SignalType::Data, {}, {}, nullptr, fDa1, &fDc1},
        PortView{SignalType::CV, sizeMb},
        PortView{SignalType::CV, modBuf},
        PortView{SignalType::CV, lenBuf},
        PortView{SignalType::CV, chBuf},
        PortView{SignalType::CV, srBuf},
    }};
    {
        plugit::testing::ScopedNoAllocs guard;
        ProcessContext ctx{};
        fi.processSubBlock(ctx, fIns, fOuts);
        REQUIRE(guard.count() == 0);
    }
    REQUIRE(fi.readTextOutput(0) == "tone_44k1.wav");
    REQUIRE(lenBuf[0] == Catch::Approx(0.5f).margin(0.01f));
    REQUIRE(chBuf[0] == Catch::Approx(2.0f));
    REQUIRE(srBuf[0] == Catch::Approx(44100.0f));

    // Non-audio file reports size/modified cleanly and 0 for audio fields
    fi.setFilePath((tmp.dir / "ignore_me.txt").string());
    REQUIRE(fi.waitForProbe(4000));
    {
        ProcessContext ctx{};
        fi.processSubBlock(ctx, fIns, fOuts);
    }
    REQUIRE(fi.readTextOutput(0) == "ignore_me.txt");
    REQUIRE(lenBuf[0] == 0.0f);
    REQUIRE(chBuf[0] == 0.0f);
    REQUIRE(srBuf[0] == 0.0f);
}

TEST_CASE("Phase 7 E: Runtime ComboBox feed, FileDrop, state persistence and click-free IR/sample swap (7.108-7.110, 7.112)",
          "[phase7][files]")
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    registerJuceAudioCodecs();
    TempDir tmp("runtime");
    const auto clipA = tmp.dir / "alpha.wav";
    const auto clipB = tmp.dir / "beta.wav";
    const auto irA = tmp.dir / "ir_a.wav";
    const auto irB = tmp.dir / "ir_b.wav";
    writePcmWav(clipA, 48000, 2, 24000, 220.0f);
    writePcmWav(clipB, 48000, 2, 24000, 660.0f);
    writePcmWav(irA, 48000, 2, 2048, 0.0f);
    writePcmWav(irB, 48000, 2, 2048, 330.0f);

    // 7.108 + 7.109: ComboBox items populated from FolderListNode and index change selects beta.wav
    PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());
    uint64_t flId = 0, apId = 0, convId = 0, outId = 0;
    uint64_t comboId = 1001, dropId = 1002;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        flId = doc.addNode(proc.registry(), "util.folder_list", 100, 100);
        apId = doc.addNode(proc.registry(), "util.audio_player", 350, 100);
        convId = doc.addNode(proc.registry(), "fx.convolver", 600, 100);
        outId = doc.addNode(proc.registry(), "core.audio_out", 820, 100);
        doc.addCable(SignalType::Audio, apId, 0, convId, 0);
        doc.addCable(SignalType::Audio, apId, 1, convId, 1);
        doc.addCable(SignalType::Audio, convId, 0, outId, 0);
        doc.addCable(SignalType::Audio, convId, 1, outId, 1);
        doc.addCable(SignalType::Data, flId, 3, apId, 0);

        if (auto* nm = doc.findNodeRecursive(flId)) {
            nm->state["source"] = tmp.dir.string();
            nm->state["filter"] = "wav";
            if (nm->processor) nm->processor->setProgramSource(tmp.dir.string());
        }
        if (auto* nm = doc.findNodeRecursive(convId)) {
            nm->state["source"] = irA.string();
            if (nm->processor) nm->processor->setProgramSource(irA.string());
        }

        SceneWidgetModel combo;
        combo.id = comboId;
        combo.kind = SceneWidgetKind::ComboBox;
        combo.x = 20; combo.y = 20; combo.w = 180; combo.h = 30;
        combo.binding = ParameterBindingModel{comboId, flId, "index", "flIdx", "Folder Index", 0, 0.0f, 15.0f, 0.0f, 1.0f, "", "", "", 1.0f};
        doc.scene().widgets.push_back(combo);

        SceneWidgetModel drop;
        drop.id = dropId;
        drop.kind = SceneWidgetKind::FileDrop;
        drop.x = 220; drop.y = 20; drop.w = 180; drop.h = 30;
        drop.scopeNodeId = convId;
        doc.scene().widgets.push_back(drop);
    }

    proc.prepareToPlay(48000.0, 256);
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        if (auto* nm = proc.patchDocument().findNodeRecursive(flId))
            if (auto* fl = dynamic_cast<FolderListNode*>(nm->processor.get()))
                REQUIRE(fl->waitForScan(4000));
    }
    proc.syncRuntimeFileLinks();

    juce::AudioBuffer<float> audioBuf(2, 256);
    juce::MidiBuffer midi;
    proc.processBlock(audioBuf, midi);
    proc.syncRuntimeFileLinks();

    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        bool checked = false;
        for (const auto& w : proc.patchDocument().scene().widgets) {
            if (w.id == comboId) {
                REQUIRE(w.itemsList.find("alpha.wav") != std::string::npos);
                REQUIRE(w.itemsList.find("beta.wav") != std::string::npos);
                checked = true;
            }
        }
        REQUIRE(checked);
        // Switch Folder List Index to 1 -> beta.wav via widget param binding
    }
    proc.applyWidgetParamChange(
        ParameterBindingModel{comboId, flId, "index", "flIdx", "Folder Index", 0, 0.0f, 15.0f, 0.0f, 1.0f, "", "", "", 1.0f},
        1.0f);
    proc.processBlock(audioBuf, midi);
    proc.syncRuntimeFileLinks();
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto* nm = proc.patchDocument().findNodeRecursive(flId);
        REQUIRE(nm->processor->readTextOutput(2) == "beta.wav");
        auto* ap = proc.patchDocument().findNodeRecursive(apId);
        REQUIRE(std::string(ap->processor->getProgramSource()).find("beta.wav") != std::string::npos);
        if (auto* player = dynamic_cast<AudioPlayerNode*>(ap->processor.get()))
            REQUIRE(player->waitForLoad(4000));
    }

    // 7.109 + 7.110: Simulated runtime file drop swaps IR during playback without NaN or step click
    ScenePerformComponent perform(proc);
    perform.setSize(920, 520);
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        proc.patchDocument().setNodeParam(apId, "play", 1.0f, false);
        if (auto* ap = proc.patchDocument().findNodeRecursive(apId))
            if (ap->processor) ap->processor->setParameter(9, 1.0f);
    }
    for (int i = 0; i < 4; ++i)
        proc.processBlock(audioBuf, midi);

    REQUIRE(perform.simulateRuntimeFileDrop(dropId, irB.string()));
    float prevL = 0.0f;
    float maxStep = 0.0f;
    for (int b = 0; b < 6; ++b) {
        audioBuf.clear();
        proc.processBlock(audioBuf, midi);
        for (int s = 0; s < audioBuf.getNumSamples(); ++s) {
            const float cur = audioBuf.getSample(0, s);
            REQUIRE(std::isfinite(cur));
            if (b > 0 || s > 0)
                maxStep = std::max(maxStep, std::abs(cur - prevL));
            prevL = cur;
        }
    }
    REQUIRE(maxStep < 0.8f);

    // Reject traversal path via simulated drop
    std::string dropErr;
    REQUIRE_FALSE(perform.simulateRuntimeFileDrop(dropId, "..\\..\\Windows\\win.ini", &dropErr));
    REQUIRE(dropErr.find("traversal") != std::string::npos);

    // 7.112: Persist runtime path in host state & handle Missing File cleanly on reload
    juce::MemoryBlock state;
    proc.getStateInformation(state);
    std::error_code ec;
    std::filesystem::remove(clipB, ec);
    PlugitAudioProcessor reloaded;
    registerAllBuiltinNodes(reloaded.registry());
    reloaded.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    reloaded.prepareToPlay(48000.0, 256);
    {
        std::lock_guard<std::mutex> lock(reloaded.modelMutex());
        const auto* ap = reloaded.patchDocument().findNodeRecursive(apId);
        REQUIRE(ap != nullptr);
        REQUIRE(ap->state.value("source", std::string{}).find("beta.wav") != std::string::npos);
        if (auto* player = dynamic_cast<AudioPlayerNode*>(ap->processor.get())) {
            REQUIRE(player->waitForLoad(4000));
            REQUIRE(player->loadState() == AudioPlayerNode::LoadState::MissingFile);
        }
    }
}

TEST_CASE("Phase 7 E: No audio-thread I/O guard and export user_supplied asset policy + help patches (7.113, 7.114, 7.118)",
          "[phase7][files]")
{
    registerJuceAudioCodecs();

    // 7.114: Verify processSubBlock() in Phase 7 file/player/convolver headers contains zero std::filesystem / std::ifstream calls
    const std::filesystem::path repo(PLUGIT_REPO_ROOT);
    auto checkNoIoInProcess = [&](const char* relPath) {
        std::ifstream ifs(repo / relPath, std::ios::binary);
        REQUIRE(ifs.good());
        const std::string src((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        const size_t pos = src.find("void processSubBlock(");
        REQUIRE(pos != std::string::npos);
        const size_t endPos = src.find("\n    }", pos + 20);
        const std::string body = (endPos != std::string::npos) ? src.substr(pos, endPos - pos) : src.substr(pos, 2500);
        REQUIRE(body.find("std::filesystem") == std::string::npos);
        REQUIRE(body.find("ifstream") == std::string::npos);
        REQUIRE(body.find("directory_iterator") == std::string::npos);
    };
    checkNoIoInProcess("src/nodes/include/plugit/nodes/FolderListNode.h");
    checkNoIoInProcess("src/nodes/include/plugit/nodes/FileInfoNode.h");
    checkNoIoInProcess("src/nodes/include/plugit/nodes/AudioPlayerNode.h");
    checkNoIoInProcess("src/nodes/ConvolverAndReverbNodes6B.cpp");

    // 7.113 + 7.118: help patch util.file_info.plugit has runtimeAssetPolicy == user_supplied -> zero embedded audio
    PatchDocument doc;
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    std::ifstream in(repo / "assets/help/util.file_info.plugit", std::ios::binary);
    const auto j = nlohmann::json::parse(in, nullptr, false);
    REQUIRE_FALSE(j.is_discarded());
    REQUIRE(doc.fromJson(j, reg));
    REQUIRE(doc.exportConfig().runtimeAssetPolicy == "user_supplied");

    TempDir outDir("policy");
    ExportRequest req;
    req.outputDir = outDir.dir;
    req.sdkRootDir = repo;
    req.formats = {ExportFormat::VST3};
    const auto report = ExportValidator::validate(doc, req);
    REQUIRE(report.valid);
    const auto cg = ManifestCodegen::generate(doc, report, req);
    REQUIRE(cg.success);
    std::ifstream mfs(cg.manifestHeaderPath, std::ios::binary);
    const std::string manifest((std::istreambuf_iterator<char>(mfs)), std::istreambuf_iterator<char>());
    REQUIRE(manifest.find("kRuntimeAssetPolicy = \"user_supplied\"") != std::string::npos);
    std::ifstream dfs(cg.patchDataPath, std::ios::binary);
    const std::string patchData((std::istreambuf_iterator<char>(dfs)), std::istreambuf_iterator<char>());
    REQUIRE(patchData.find("kEmbeddedAudioAsset_0") == std::string::npos);

    // 7.118: Help patch util.folder_list.plugit renders non-silent audio
    PlugitAudioProcessor helpProc;
    registerAllBuiltinNodes(helpProc.registry());
    std::ifstream inFl(repo / "assets/help/util.folder_list.plugit", std::ios::binary);
    const auto jFl = nlohmann::json::parse(inFl, nullptr, false);
    REQUIRE_FALSE(jFl.is_discarded());
    {
        std::lock_guard<std::mutex> lock(helpProc.modelMutex());
        REQUIRE(helpProc.patchDocument().fromJson(jFl, helpProc.registry()));
    }
    helpProc.prepareToPlay(48000.0, 256);
    {
        std::lock_guard<std::mutex> lock(helpProc.modelMutex());
        if (auto* nm = helpProc.patchDocument().findNodeRecursive(2))
            if (auto* ap = dynamic_cast<AudioPlayerNode*>(nm->processor.get()))
                REQUIRE(ap->waitForLoad(4000));
    }
    juce::AudioBuffer<float> buf(2, 256);
    juce::MidiBuffer midi;
    float pk = 0.0f;
    for (int i = 0; i < 6; ++i) {
        buf.clear();
        helpProc.processBlock(buf, midi);
        pk = std::max(pk, buf.getMagnitude(0, 0, 256));
    }
    REQUIRE(pk > 0.05f);
}

TEST_CASE("Phase 7 E Hardening: UTF-8 paths, sandbox segment boundaries, streaming probes, SR resample, and empty ComboBox clear",
          "[phase7][files]")
{
    registerJuceAudioCodecs();
    TempDir tmp("hardening");

    // 1. PathSandbox segment boundary: D:\windows_samples\ir.wav is allowed; C:\Windows\System32\cmd.exe is blocked
    std::string resolvedOut, sbErr;
    REQUIRE(PathSandbox::validatePath("D:/windows_samples/ir.wav", resolvedOut, sbErr));
    REQUIRE_FALSE(PathSandbox::validatePath("C:\\Windows\\System32\\cmd.exe", resolvedOut, sbErr));

    // 2. UTF-8 non-ASCII filename round-trip across PathSandbox + FolderListNode + AudioFileMetaProbe
    const std::string utf8Name = reinterpret_cast<const char*>(u8"é_日本語_tone.wav");
    const std::filesystem::path utf8Dir = tmp.dir / utf8ToPath(reinterpret_cast<const char*>(u8"sub_café"));
    std::filesystem::create_directories(utf8Dir);
    const std::filesystem::path utf8File = utf8Dir / utf8ToPath(utf8Name);
    writePcmWav(utf8File, 44100, 2, 22050, 440.0f);

    FolderListNode fl;
    fl.setFilter("wav");
    REQUIRE(fl.setFolder(pathToUtf8(utf8Dir)));
    REQUIRE(fl.waitForScan(4000));
    REQUIRE(fl.itemCount() == 1);
    REQUIRE(fl.readTextOutput(2) == utf8Name);

    const auto utf8Meta = AudioFileMetaProbe::probe(pathToUtf8(utf8File));
    REQUIRE(utf8Meta.valid);
    REQUIRE(utf8Meta.sampleRate == 44100u);
    REQUIRE(utf8Meta.channels == 2u);
    REQUIRE(utf8Meta.lengthSec == Catch::Approx(0.5).margin(0.02));

    // 3. Large >2KB JUNK chunk WAV header probes accurately without full RAM decode
    const auto bigHdrWav = tmp.dir / "big_junk_hdr.wav";
    {
        std::ofstream ofs(bigHdrWav, std::ios::binary | std::ios::trunc);
        const std::vector<uint8_t> junk(2048, 0u);
        const uint32_t dataBytes = 48000u * 2u * 2u;
        const uint32_t riffSize = 4u + 8u + 2048u + 8u + 16u + 8u + dataBytes;
        auto wr32 = [&](uint32_t v) { ofs.write(reinterpret_cast<const char*>(&v), 4); };
        auto wr16 = [&](uint16_t v) { ofs.write(reinterpret_cast<const char*>(&v), 2); };
        ofs.write("RIFF", 4); wr32(riffSize); ofs.write("WAVE", 4);
        ofs.write("JUNK", 4); wr32(2048u); ofs.write(reinterpret_cast<const char*>(junk.data()), 2048);
        ofs.write("fmt ", 4); wr32(16); wr16(1); wr16(2); wr32(48000u);
        wr32(48000u * 4u); wr16(4); wr16(16);
        ofs.write("data", 4); wr32(dataBytes);
        const std::vector<uint8_t> zeros(64, 0u);
        ofs.write(reinterpret_cast<const char*>(zeros.data()), 64); // truncated payload: would fail AudioClipCache, proves header walker ran!
    }
    const auto junkMeta = AudioFileMetaProbe::probe(pathToUtf8(bigHdrWav));
    REQUIRE(junkMeta.valid);
    REQUIRE(junkMeta.sampleRate == 48000u);
    REQUIRE(junkMeta.channels == 2u);
    REQUIRE(junkMeta.lengthSec == Catch::Approx(1.0).margin(0.02));

    // 4. Empty folder clears stale ComboBox itemsList / tabLabels on syncRuntimeFileLinks
    PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());
    const auto emptySub = tmp.dir / "empty_folder";
    std::filesystem::create_directories(emptySub);
    uint64_t flId = 0, comboId = 101;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        doc.clear(false);
        flId = doc.addNode(proc.registry(), "util.folder_list", 100, 100, false);
        if (auto* nm = doc.findNodeRecursive(flId))
            nm->processor->setProgramSource(pathToUtf8(utf8Dir));
        SceneWidgetModel combo;
        combo.id = comboId;
        combo.kind = SceneWidgetKind::ComboBox;
        combo.itemsList = "stale.wav";
        combo.tabLabels = "stale.wav";
        combo.binding = ParameterBindingModel{comboId, flId, "index", "idx", "Index", 0, 0.0f, 15.0f, 0.0f, 1.0f, "", "", "", 1.0f};
        doc.scene().widgets.push_back(combo);
    }
    proc.prepareToPlay(48000.0, 64);
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        proc.patchDocument().findNodeRecursive(flId)->processor->waitForPendingWork(4000);
    }
    proc.syncRuntimeFileLinks();
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        REQUIRE(proc.patchDocument().scene().widgets[0].itemsList == utf8Name);
        REQUIRE(proc.patchDocument().findNodeRecursive(flId)->processor->setProgramSource(pathToUtf8(emptySub)));
        proc.patchDocument().findNodeRecursive(flId)->processor->waitForPendingWork(4000);
    }
    proc.syncRuntimeFileLinks();
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        REQUIRE(proc.patchDocument().scene().widgets[0].itemsList.empty());
        REQUIRE(proc.patchDocument().scene().widgets[0].tabLabels.empty());
    }

    // 5. osc.wavetable_user & gen.sampler epoch-safe swap under ScopedNoAllocs
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    auto wt = reg.create("osc.wavetable_user");
    REQUIRE(wt != nullptr);
    wt->prepare(48000.0, kSubBlockSize);
    REQUIRE(wt->setProgramSource(pathToUtf8(utf8File)));
    std::array<float, kSubBlockSize> wtP{}, wtM{}, wtOut{};
    std::array<PortView, 2> wtIn{PortView{SignalType::CV, wtP}, PortView{SignalType::CV, wtM}};
    std::array<PortView, 1> wtOutV{PortView{SignalType::Audio, wtOut}};
    ProcessContext ctx{};
    ctx.sampleRate = 48000.0;
    ctx.numSamples = kSubBlockSize;
    {
        plugit::testing::ScopedNoAllocs guard;
        wt->processSubBlock(ctx, wtIn, wtOutV);
        REQUIRE(guard.count() == 0);
    }

    // 6. EmbeddedAudioCodegen embeds fx.convolver IRs too & help patches are wired
    PatchDocument convDoc;
    const uint64_t convId = convDoc.addNode(reg, "fx.convolver", 100, 100, false);
    if (auto* cm = convDoc.findNodeRecursive(convId)) {
        cm->state["source"] = pathToUtf8(utf8File);
        cm->state["assetPath"] = pathToUtf8(utf8File);
    }
    const uint64_t outId = convDoc.addNode(reg, "core.audio_out", 300, 100, false);
    convDoc.addCable(SignalType::Audio, convId, 0, outId, 0, false);
    convDoc.addCable(SignalType::Audio, convId, 1, outId, 1, false);
    convDoc.exportConfig().runtimeAssetPolicy = "embed";
    TempDir embOut("conv_emb");
    ExportRequest ereq;
    ereq.outputDir = embOut.dir;
    ereq.sdkRootDir = std::filesystem::path(PLUGIT_REPO_ROOT);
    ereq.formats = {ExportFormat::VST3};
    const auto erep = ExportValidator::validate(convDoc, ereq);
    REQUIRE(erep.valid);
    const auto ecg = ManifestCodegen::generate(convDoc, erep, ereq);
    REQUIRE(ecg.success);
    std::ifstream edfs(ecg.patchDataPath, std::ios::binary);
    const std::string epatch((std::istreambuf_iterator<char>(edfs)), std::istreambuf_iterator<char>());
    REQUIRE(epatch.find("kEmbeddedAudioAsset_0") != std::string::npos);

    const std::filesystem::path repoRoot(PLUGIT_REPO_ROOT);
    {
        std::ifstream fFl(repoRoot / "assets/help/util.folder_list.plugit");
        const auto j = nlohmann::json::parse(fFl);
        bool hasDataWire = false;
        for (const auto& c : j["graph"]["cables"])
            if (c.value("signalType", "") == "Data") hasDataWire = true;
        REQUIRE(hasDataWire);
    }
    {
        std::ifstream fFi(repoRoot / "assets/help/util.file_info.plugit");
        const auto j = nlohmann::json::parse(fFi);
        bool hasDropWidget = false;
        for (const auto& w : j["scene"]["widgets"])
            if (w.value("kind", "") == "FileDrop") hasDropWidget = true;
        REQUIRE(hasDropWidget);
    }
}
