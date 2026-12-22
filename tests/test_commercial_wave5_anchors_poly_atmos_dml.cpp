#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "AllocGuard.h"
#include "plugit/core/ClapPolyModState.h"
#include "plugit/core/CoreVersion.h"
#include "plugit/core/NodeProcessor.h"
#include "plugit/core/VoiceAllocator.h"
#include "plugit/export/ExportTypes.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/model/SceneModel.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/NodeRegistry.h"
#include "plugit/core/dsp/AudioFileDecoder.h"
#include <plugit_sdk/PlugitNodeSdk.h>
#include <array>
#include <filesystem>
#include <memory>
#include <string>

using namespace plugit::core;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::exporter;

TEST_CASE("Wave 1.1: Responsive layout anchors, viewport solver, and JSON round-trip", "[commercial][wave1]")
{
    SceneModel scene;
    scene.width = 920.0f;
    scene.height = 520.0f;
    REQUIRE_FALSE(scene.usesResponsiveLayout());

    // Legacy fixed-aspect centering when responsiveLayout is false and all anchors are default (L+T)
    float scale = 0.0f, offX = 0.0f, offY = 0.0f, logW = 0.0f, logH = 0.0f;
    scene.computeViewportTransform(1840.0f, 520.0f, scale, offX, offY, logW, logH);
    REQUIRE(scale == Catch::Approx(1.0f));
    REQUIRE(offX == Catch::Approx(460.0f));
    REQUIRE(offY == Catch::Approx(0.0f));
    REQUIRE(logW == Catch::Approx(920.0f));
    REQUIRE(logH == Catch::Approx(520.0f));

    // Enable responsive layout and test wide viewport (dx = +280, dy = +180)
    scene.responsiveLayout = true;
    REQUIRE(scene.usesResponsiveLayout());
    scene.computeViewportTransform(1200.0f, 700.0f, scale, offX, offY, logW, logH);
    REQUIRE(scale == Catch::Approx(1.0f));
    REQUIRE(offX == Catch::Approx(0.0f));
    REQUIRE(offY == Catch::Approx(0.0f));
    REQUIRE(logW == Catch::Approx(1200.0f));
    REQUIRE(logH == Catch::Approx(700.0f));

    const float dx = 280.0f;
    const float dy = 180.0f;
    auto mk = [](bool l, bool r, bool t, bool b) {
        SceneWidgetModel w;
        w.x = 100.0f; w.y = 80.0f; w.w = 200.0f; w.h = 100.0f;
        w.anchorLeft = l; w.anchorRight = r; w.anchorTop = t; w.anchorBottom = b;
        return w;
    };

    // 1. L+T fixed
    {
        const auto rc = scene.resolveWidgetRect(mk(true, false, true, false), logW, logH);
        REQUIRE(rc.x == Catch::Approx(100.0f));
        REQUIRE(rc.y == Catch::Approx(80.0f));
        REQUIRE(rc.w == Catch::Approx(200.0f));
        REQUIRE(rc.h == Catch::Approx(100.0f));
    }
    // 2. R+T pinned right
    {
        const auto rc = scene.resolveWidgetRect(mk(false, true, true, false), logW, logH);
        REQUIRE(rc.x == Catch::Approx(100.0f + dx));
        REQUIRE(rc.y == Catch::Approx(80.0f));
        REQUIRE(rc.w == Catch::Approx(200.0f));
        REQUIRE(rc.h == Catch::Approx(100.0f));
    }
    // 3. L+B pinned bottom
    {
        const auto rc = scene.resolveWidgetRect(mk(true, false, false, true), logW, logH);
        REQUIRE(rc.x == Catch::Approx(100.0f));
        REQUIRE(rc.y == Catch::Approx(80.0f + dy));
        REQUIRE(rc.w == Catch::Approx(200.0f));
        REQUIRE(rc.h == Catch::Approx(100.0f));
    }
    // 4. R+B pinned bottom-right
    {
        const auto rc = scene.resolveWidgetRect(mk(false, true, false, true), logW, logH);
        REQUIRE(rc.x == Catch::Approx(100.0f + dx));
        REQUIRE(rc.y == Catch::Approx(80.0f + dy));
        REQUIRE(rc.w == Catch::Approx(200.0f));
        REQUIRE(rc.h == Catch::Approx(100.0f));
    }
    // 5. L+R+T stretch horizontally
    {
        const auto rc = scene.resolveWidgetRect(mk(true, true, true, false), logW, logH);
        REQUIRE(rc.x == Catch::Approx(100.0f));
        REQUIRE(rc.w == Catch::Approx(200.0f + dx));
        REQUIRE(rc.h == Catch::Approx(100.0f));
    }
    // 6. L+T+B stretch vertically
    {
        const auto rc = scene.resolveWidgetRect(mk(true, false, true, true), logW, logH);
        REQUIRE(rc.y == Catch::Approx(80.0f));
        REQUIRE(rc.w == Catch::Approx(200.0f));
        REQUIRE(rc.h == Catch::Approx(100.0f + dy));
    }
    // 7. L+R+T+B stretch both axes
    {
        const auto rc = scene.resolveWidgetRect(mk(true, true, true, true), logW, logH);
        REQUIRE(rc.x == Catch::Approx(100.0f));
        REQUIRE(rc.y == Catch::Approx(80.0f));
        REQUIRE(rc.w == Catch::Approx(200.0f + dx));
        REQUIRE(rc.h == Catch::Approx(100.0f + dy));
    }
    // 8. Neither L nor R floats centered horizontally
    {
        const auto rc = scene.resolveWidgetRect(mk(false, false, true, false), logW, logH);
        REQUIRE(rc.x == Catch::Approx(100.0f + dx * 0.5f));
    }
    // 9. Neither T nor B floats centered vertically
    {
        const auto rc = scene.resolveWidgetRect(mk(true, false, false, false), logW, logH);
        REQUIRE(rc.y == Catch::Approx(80.0f + dy * 0.5f));
    }

    // Serialization round-trip
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    PatchDocument doc;
    doc.clear(false);
    doc.scene().responsiveLayout = true;
    SceneWidgetModel w = mk(true, true, false, true);
    w.id = doc.allocateId();
    w.label = "BottomBar";
    doc.scene().widgets.push_back(w);

    const auto json = doc.toJson();
    PatchDocument restored;
    REQUIRE(restored.fromJson(json, reg));
    REQUIRE(restored.scene().responsiveLayout);
    REQUIRE(restored.scene().widgets.size() == 1);
    const auto& rw = restored.scene().widgets[0];
    REQUIRE(rw.anchorLeft);
    REQUIRE(rw.anchorRight);
    REQUIRE_FALSE(rw.anchorTop);
    REQUIRE(rw.anchorBottom);
}

TEST_CASE("Wave 1.2: 128-voice polyphony, 128 CLAP mod slots, 64 custom params, 2MB manifest cap", "[commercial][wave1]")
{
    REQUIRE(kMaxPolyVoices == 128u);
    REQUIRE(kMaxClapModSlots == 128u);
    REQUIRE(plugit::sdk::CustomNodeBase::kMaxCustomParams == 64u);
    REQUIRE(kMaxRenderedManifestBytes == 2u * 1024u * 1024u);

    auto alloc = std::make_unique<VoiceAllocator>();
    alloc->reset();
    alloc->setNumVoices(128);
    REQUIRE(alloc->numVoices() == 128u);

    auto perVoice = std::make_unique<std::array<std::array<MidiEvent, 32>, kMaxPolyVoices>>();
    auto counts = std::make_unique<std::array<size_t, kMaxPolyVoices>>();

    // Trigger 128 distinct note-on events (cycling MIDI notes 0..127)
    for (int i = 0; i < 128; ++i) {
        MidiEvent ev{};
        ev.sampleOffset = 0;
        ev.status = static_cast<uint8_t>(0x90u | (i % 16));
        ev.data1 = static_cast<uint8_t>(i);
        ev.data2 = 100;
        alloc->processSubBlockMidi({&ev, 1}, *perVoice, *counts);
    }

    size_t activeCount = 0;
    for (size_t v = 0; v < 128; ++v) {
        if (alloc->voice(v).allocated)
            ++activeCount;
    }
    REQUIRE(activeCount == 128u);

    // 129th note steals cleanly without exceeding 128 voices
    MidiEvent stealEv{};
    stealEv.sampleOffset = 0;
    stealEv.status = 0x90u;
    stealEv.data1 = 60;
    stealEv.data2 = 127;
    alloc->processSubBlockMidi({&stealEv, 1}, *perVoice, *counts);
    REQUIRE(alloc->voice(0).allocated);

    // CLAP poly-mod table handles slot 127 and voice 127 on heap
    auto tbl = std::make_unique<ClapPolyModTable>();
    tbl->setSlotBaseNormalized(127, 0.75f);
    REQUIRE(tbl->hasSlotBaseNormalized(127));
    REQUIRE(tbl->slotBaseNormalized(127) == Catch::Approx(0.75f));
    tbl->setMonoModOffset(127, -0.25f);
    REQUIRE(tbl->monoModOffset(127) == Catch::Approx(-0.25f));
    tbl->registerVoiceNote(127, 999, 0, 64);
    tbl->setPolyModOffset(999, 0, 0, 64, 127, 0.4f);
    REQUIRE(tbl->polyModOffsetForVoice(127, 127) == Catch::Approx(0.4f));
}

TEST_CASE("Wave 1.3: 16-channel Atmos/Ambisonics surround nodes pass all channels zero-alloc", "[commercial][wave1]")
{
    REQUIRE(kMaxMainAudioChannels == 16u);

    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    REQUIRE(reg.contains("core.surround_in"));
    REQUIRE(reg.contains("core.surround_out"));

    auto inNode = reg.create("core.surround_in");
    auto outNode = reg.create("core.surround_out");
    REQUIRE(inNode != nullptr);
    REQUIRE(outNode != nullptr);
    REQUIRE(inNode->getPorts().size() == 16u);
    REQUIRE(outNode->getPorts().size() == 16u);

    inNode->prepare(48000.0, kSubBlockSize);
    outNode->prepare(48000.0, kSubBlockSize);
    outNode->setParameter(0, 1.0f);
    outNode->reset();

    std::array<std::array<float, kSubBlockSize>, 16> hostIn{};
    std::array<std::array<float, kSubBlockSize>, 16> hostOut{};
    std::array<std::array<float, kSubBlockSize>, 16> midBuf{};

    ProcessContext ctx;
    ctx.sampleRate = 48000.0;
    ctx.numSamples = kSubBlockSize;
    ctx.hostNumAudioInChannels = 16;
    ctx.hostNumAudioOutChannels = 16;
    for (size_t ch = 0; ch < 16; ++ch) {
        const float marker = 0.05f * static_cast<float>(ch + 1);
        hostIn[ch].fill(marker);
        ctx.hostAudioIn[ch] = hostIn[ch].data();
        ctx.hostAudioOut[ch] = hostOut[ch].data();
    }

    std::array<PortView, 16> inNodeOuts{};
    std::array<PortView, 16> outNodeIns{};
    for (size_t ch = 0; ch < 16; ++ch) {
        inNodeOuts[ch] = PortView{SignalType::Audio, midBuf[ch], {}, nullptr, {}, nullptr};
        outNodeIns[ch] = PortView{SignalType::Audio, midBuf[ch], {}, nullptr, {}, nullptr};
    }

    {
        plugit::testing::ScopedNoAllocs guard;
        inNode->processSubBlock(ctx, {}, inNodeOuts);
        outNode->processSubBlock(ctx, outNodeIns, {});
        REQUIRE(guard.count() == 0);
    }

    for (size_t ch = 0; ch < 16; ++ch) {
        const float expected = 0.05f * static_cast<float>(ch + 1);
        REQUIRE(hostOut[ch][0] == Catch::Approx(expected).margin(1e-6f));
        REQUIRE(hostOut[ch][kSubBlockSize - 1] == Catch::Approx(expected).margin(1e-6f));
    }

    // ExportValidator recognizes core.surround_in and core.surround_out as valid I/O
    PatchDocument doc;
    doc.clear(false);
    const uint64_t inId = doc.addNode(reg, "core.surround_in", 100, 100, false);
    const uint64_t outId = doc.addNode(reg, "core.surround_out", 400, 100, false);
    for (uint32_t ch = 0; ch < 12; ++ch)
        doc.addCable(SignalType::Audio, inId, ch, outId, ch, false);
    doc.exportConfig().isSynth = false;
    ExportRequest req;
    req.outputDir = std::filesystem::temp_directory_path() / "plugit_atmos_val";
    req.sdkRootDir = std::filesystem::path(PLUGIT_REPO_ROOT);
    req.formats = {ExportFormat::VST3};
    const auto rep = ExportValidator::validate(doc, req);
    REQUIRE(rep.valid);
    REQUIRE(rep.errorCount() == 0u);
    REQUIRE(rep.usedNodeTypeIds.contains("core.surround_in"));
    REQUIRE(rep.usedNodeTypeIds.contains("core.surround_out"));
}

#if PLUGIT_HAS_ONNX
TEST_CASE("Wave 1.4: ml.onnx_runtime device preference Auto/CPU/DirectML with safe fallback", "[commercial][wave1][onnx]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    const auto modelPath = plugit::core::dsp::pathToUtf8(
        std::filesystem::path(PLUGIT_TEST_FIXTURES_DIR) / "onnx" / "gain_half.onnx");

    const auto* meta = reg.find("ml.onnx_runtime");
    REQUIRE(meta != nullptr);
    REQUIRE(meta->parameters.size() == 7u);
    REQUIRE(std::string(meta->parameters[6].id) == "device");

    for (float devIdx : {0.0f, 1.0f, 2.0f}) {
        auto node = reg.create("ml.onnx_runtime");
        node->setParameter(0, 0.0f); // frameSize 256
        node->setParameter(1, 0.0f); // Mono
        node->setParameter(6, devIdx);
        node->prepare(48000.0, kSubBlockSize);
        REQUIRE(node->setProgramSource(modelPath));
        REQUIRE(node->waitForPendingWork(5000));
        const std::string status = node->readTextOutput(2);
        const bool okProvider = (status == "Ready [CPU]") || (status == "Ready [DirectML GPU]");
        REQUIRE(okProvider);
    }
}
#endif
