#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "AllocGuard.h"
#include "plugit/core/SignalTypes.h"
#include "plugit/core/dsp/AudioFileDecoder.h"
#include "plugit/core/dsp/OnnxTensorLayout.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/export/ManifestCodegen.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/NodeRegistry.h"
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace plugit::core;
using namespace plugit::core::dsp;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::exporter;

namespace {

struct TempOnnxDir {
    std::filesystem::path dir;
    explicit TempOnnxDir(const char* tag)
    {
        dir = std::filesystem::temp_directory_path() / (std::string("plugit_onnx_") + tag);
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        std::filesystem::create_directories(dir, ec);
    }
    ~TempOnnxDir()
    {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
};

struct BlockBuffers {
    std::array<float, kSubBlockSize> inL{}, inR{};
    std::array<float, kSubBlockSize> outL{}, outR{};
    std::array<float, kSubBlockSize> cv1{}, cv2{}, cv3{}, cv4{}, ready{};
    size_t dataCount = 0;
    std::array<DataAtom, kMaxEventsPerSubBlock> dataEvents{};

    std::array<PortView, 3> ins() noexcept
    {
        return {{
            PortView{SignalType::Audio, inL, {}, nullptr, {}, nullptr},
            PortView{SignalType::Audio, inR, {}, nullptr, {}, nullptr},
            PortView{SignalType::Data,  {},  {}, nullptr, dataEvents, &dataCount},
        }};
    }

    std::array<PortView, 7> outs() noexcept
    {
        return {{
            PortView{SignalType::Audio, outL,  {}, nullptr, {}, nullptr},
            PortView{SignalType::Audio, outR,  {}, nullptr, {}, nullptr},
            PortView{SignalType::CV,    cv1,   {}, nullptr, {}, nullptr},
            PortView{SignalType::CV,    cv2,   {}, nullptr, {}, nullptr},
            PortView{SignalType::CV,    cv3,   {}, nullptr, {}, nullptr},
            PortView{SignalType::CV,    cv4,   {}, nullptr, {}, nullptr},
            PortView{SignalType::CV,    ready, {}, nullptr, {}, nullptr},
        }};
    }
};

} // namespace

TEST_CASE("OnnxTensorLayout resolves dynamic dims, ranks 1..3, rejects rank 4, classifies Audio vs CV", "[onnx]")
{
    {
        const auto l = resolveOnnxIoLayout({-1}, {-1}, 256, 1);
        REQUIRE(l.valid);
        REQUIRE(l.kind == OnnxIoKind::Audio);
        REQUIRE(l.inputShape == std::vector<int64_t>{256});
        REQUIRE(l.outputShape == std::vector<int64_t>{256});
    }
    {
        const auto l = resolveOnnxIoLayout({-1, -1}, {-1, -1}, 512, 2);
        REQUIRE(l.valid);
        REQUIRE(l.kind == OnnxIoKind::Audio);
        REQUIRE(l.inputShape == std::vector<int64_t>{2, 512});
        REQUIRE(l.outputShape == std::vector<int64_t>{2, 512});
    }
    {
        const auto l = resolveOnnxIoLayout({-1, -1}, {1, -1}, 512, 2);
        REQUIRE(l.valid);
        REQUIRE(l.kind == OnnxIoKind::CvVector);
        REQUIRE(l.outputShape == std::vector<int64_t>{1, 512});
        REQUIRE(l.cvOutCount == 4);
    }
    {
        const auto l = resolveOnnxIoLayout({-1, 1, -1}, {1, 1, -1}, 256, 1);
        REQUIRE(l.valid);
        REQUIRE(l.kind == OnnxIoKind::Audio);
        REQUIRE(l.inputShape == std::vector<int64_t>{1, 1, 256});
        REQUIRE(l.outputShape == std::vector<int64_t>{1, 1, 256});
    }
    {
        const auto l = resolveOnnxIoLayout({1, 1, -1}, {1, 1}, 256, 1);
        REQUIRE(l.valid);
        REQUIRE(l.kind == OnnxIoKind::CvVector);
        REQUIRE(l.cvOutCount == 1);
    }
    {
        const auto l = resolveOnnxIoLayout({1, 2, 3, 4}, {1, 2}, 256, 1);
        REQUIRE_FALSE(l.valid);
        REQUIRE(l.kind == OnnxIoKind::Error);
    }
    {
        const auto l = resolveOnnxIoLayout({-1}, {-1}, 256, 2);
        REQUIRE_FALSE(l.valid);
    }
}

TEST_CASE("ml.onnx_runtime registry metadata, unloaded passthrough, and zero RT allocations", "[onnx]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    REQUIRE(reg.contains("ml.onnx_runtime"));

    const auto* meta = reg.find("ml.onnx_runtime");
    REQUIRE(meta != nullptr);
    REQUIRE(meta->ports.size() == 10);
    REQUIRE(meta->parameters.size() == 7);
    REQUIRE(meta->ports[0].name == std::string("In L"));
    REQUIRE(meta->ports[1].name == std::string("In R"));
    REQUIRE(meta->ports[2].name == std::string("pathData"));
    REQUIRE(meta->ports[3].name == std::string("Out L"));
    REQUIRE(meta->ports[4].name == std::string("Out R"));
    REQUIRE(meta->ports[9].name == std::string("Ready"));

    auto node = reg.create("ml.onnx_runtime");
    REQUIRE(node != nullptr);
    node->prepare(48000.0, kSubBlockSize);
    REQUIRE(node->getLatencySamples() == 1024u);

    BlockBuffers bb;
    ProcessContext ctx;
    ctx.sampleRate = 48000.0;
    ctx.numSamples = kSubBlockSize;
    for (size_t i = 0; i < kSubBlockSize; ++i) {
        bb.inL[i] = 0.25f * std::sin(0.1f * static_cast<float>(i));
        bb.inR[i] = -0.15f * std::cos(0.1f * static_cast<float>(i));
    }

    auto ins = bb.ins();
    auto outs = bb.outs();
    {
        plugit::testing::ScopedNoAllocs guard;
        for (int b = 0; b < 8; ++b)
            node->processSubBlock(ctx, ins, outs);
        REQUIRE(guard.count() == 0);
    }

    for (size_t i = 0; i < kSubBlockSize; ++i) {
        REQUIRE(bb.outL[i] == Catch::Approx(bb.inL[i]).margin(1e-6f));
        REQUIRE(bb.outR[i] == Catch::Approx(bb.inR[i]).margin(1e-6f));
        REQUIRE(bb.ready[i] == 0.0f);
    }
}

#if PLUGIT_HAS_ONNX
TEST_CASE("ml.onnx_runtime executes gain_half.onnx, frame_mean.onnx, and rejects garbage files", "[onnx]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    const std::filesystem::path fixDir = std::filesystem::path(PLUGIT_TEST_FIXTURES_DIR) / "onnx";

    // 1. gain_half.onnx: Audio processing with exact 256-sample latency and zero audio-thread allocs
    {
        auto node = reg.create("ml.onnx_runtime");
        node->setParameter(0, 0.0f); // frameSize = 256
        node->setParameter(1, 0.0f); // Mono
        node->prepare(48000.0, kSubBlockSize);
        REQUIRE(node->getLatencySamples() == 256u);
        REQUIRE(node->setProgramSource(pathToUtf8(fixDir / "gain_half.onnx")));
        REQUIRE(node->waitForPendingWork(5000));
        const std::string readyStatus = node->readTextOutput(2);
        REQUIRE(readyStatus.rfind("Ready", 0) == 0);

        BlockBuffers bb;
        ProcessContext ctx;
        ctx.sampleRate = 48000.0;
        ctx.numSamples = kSubBlockSize;

        constexpr size_t kTotalBlocks = 12; // 768 samples
        std::vector<float> recordedIn(kTotalBlocks * kSubBlockSize, 0.0f);
        std::vector<float> recordedOut(kTotalBlocks * kSubBlockSize, 0.0f);

        for (size_t b = 0; b < kTotalBlocks; ++b) {
            for (size_t i = 0; i < kSubBlockSize; ++i) {
                const size_t t = b * kSubBlockSize + i;
                const float s = 0.6f * std::sin(2.0f * 3.14159265f * 440.0f * static_cast<float>(t) / 48000.0f);
                bb.inL[i] = s;
                bb.inR[i] = s;
                recordedIn[t] = s;
            }
            auto ins = bb.ins();
            auto outs = bb.outs();
            {
                plugit::testing::ScopedNoAllocs guard;
                node->processSubBlock(ctx, ins, outs);
                REQUIRE(guard.count() == 0);
            }
            REQUIRE(bb.ready[0] == 1.0f);
            for (size_t i = 0; i < kSubBlockSize; ++i)
                recordedOut[b * kSubBlockSize + i] = bb.outL[i];
            // Let worker drain any completed 256-sample frame before next block
            REQUIRE(node->waitForPendingWork(2000));
        }

        for (size_t t = 256; t < recordedIn.size(); ++t) {
            const float expected = 0.5f * recordedIn[t - 256];
            REQUIRE(recordedOut[t] == Catch::Approx(expected).margin(1e-4f));
        }
    }

    // 2. frame_mean.onnx: CvVector classification and CV 1 accuracy
    {
        auto node = reg.create("ml.onnx_runtime");
        node->setParameter(0, 0.0f); // frameSize = 256
        node->setParameter(1, 0.0f); // Mono
        node->prepare(48000.0, kSubBlockSize);
        REQUIRE(node->setProgramSource(pathToUtf8(fixDir / "frame_mean.onnx")));
        REQUIRE(node->waitForPendingWork(5000));

        NodeVisualTelemetry tele{};
        REQUIRE(node->readVisualTelemetry(tele));
        REQUIRE(tele.stage == 2); // CvVector

        BlockBuffers bb;
        ProcessContext ctx;
        ctx.sampleRate = 48000.0;
        ctx.numSamples = kSubBlockSize;
        double sum = 0.0;
        for (size_t b = 0; b < 4; ++b) {
            for (size_t i = 0; i < kSubBlockSize; ++i) {
                const float v = 0.2f + 0.001f * static_cast<float>(b * kSubBlockSize + i);
                bb.inL[i] = v;
                bb.inR[i] = v;
                sum += v;
            }
            auto ins = bb.ins();
            auto outs = bb.outs();
            node->processSubBlock(ctx, ins, outs);
        }
        REQUIRE(node->waitForPendingWork(2000));
        auto ins = bb.ins();
        auto outs = bb.outs();
        node->processSubBlock(ctx, ins, outs);
        const float expectedMean = static_cast<float>(sum / 256.0);
        REQUIRE(bb.cv1[0] == Catch::Approx(expectedMean).margin(1e-4f));
    }

    // 3. Garbage .onnx file reports clear error without crashing & passes dry audio through
    {
        TempOnnxDir td("bad");
        const auto badFile = td.dir / "bad.onnx";
        {
            std::ofstream ofs(badFile, std::ios::binary);
            const char junk[] = "NOT_AN_ONNX_PROTOBUF_FILE_1234567890";
            ofs.write(junk, sizeof(junk));
        }
        auto node = reg.create("ml.onnx_runtime");
        node->prepare(48000.0, kSubBlockSize);
        REQUIRE(node->setProgramSource(pathToUtf8(badFile)));
        REQUIRE(node->waitForPendingWork(5000));
        const std::string status = node->readTextOutput(2);
        REQUIRE_FALSE(status.empty());
        REQUIRE(status.rfind("Ready", 0) != 0);
        NodeVisualTelemetry tele{};
        REQUIRE(node->readVisualTelemetry(tele));
        REQUIRE(tele.stage == 3); // Error
        REQUIRE(tele.phase > 0.5f);

        BlockBuffers bb;
        bb.inL.fill(0.42f);
        bb.inR.fill(-0.42f);
        ProcessContext ctx;
        ctx.sampleRate = 48000.0;
        ctx.numSamples = kSubBlockSize;
        auto ins = bb.ins();
        auto outs = bb.outs();
        node->processSubBlock(ctx, ins, outs);
        REQUIRE(bb.outL[0] == Catch::Approx(0.42f).margin(1e-6f));
        REQUIRE(bb.ready[0] == 0.0f);
    }
}
#endif

TEST_CASE("ml.onnx_runtime Direct Export sets PLUGIT_ENABLE_ONNX, copies dll, and embeds model", "[onnx]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    const auto fixModel = std::filesystem::path(PLUGIT_TEST_FIXTURES_DIR) / "onnx" / "gain_half.onnx";

    // Patch WITH ml.onnx_runtime
    {
        PatchDocument doc;
        doc.clear(false);
        const uint64_t inId = doc.addNode(reg, "core.audio_in", 40, 100, false);
        const uint64_t mlId = doc.addNode(reg, "ml.onnx_runtime", 240, 100, false);
        const uint64_t outId = doc.addNode(reg, "core.audio_out", 460, 100, false);
        if (auto* nm = doc.findNodeRecursive(mlId)) {
            nm->state["source"] = pathToUtf8(fixModel);
            nm->state["assetPath"] = pathToUtf8(fixModel);
        }
        doc.addCable(SignalType::Audio, inId, 0, mlId, 0, false);
        doc.addCable(SignalType::Audio, inId, 1, mlId, 1, false);
        doc.addCable(SignalType::Audio, mlId, 0, outId, 0, false);
        doc.addCable(SignalType::Audio, mlId, 1, outId, 1, false);
        doc.exportConfig().isSynth = false;
        doc.exportConfig().runtimeAssetPolicy = "embed";

        TempOnnxDir td("exp_on");
        ExportRequest req;
        req.outputDir = td.dir;
        req.sdkRootDir = std::filesystem::path(PLUGIT_REPO_ROOT);
        req.formats = {ExportFormat::Standalone, ExportFormat::VST3, ExportFormat::CLAP};
        const auto rep = ExportValidator::validate(doc, req);
        REQUIRE(rep.valid);
        REQUIRE(rep.usesOnnxRuntime);
        const auto cg = ManifestCodegen::generate(doc, rep, req);
        REQUIRE(cg.success);

        std::ifstream cmIn(cg.cmakeListsPath);
        const std::string cmText((std::istreambuf_iterator<char>(cmIn)), std::istreambuf_iterator<char>());
        REQUIRE(cmText.find("PLUGIT_ENABLE_ONNX ON") != std::string::npos);
        REQUIRE(cmText.find("plugit_copy_onnxruntime") != std::string::npos);

        std::ifstream epIn(cg.patchDataPath);
        const std::string epText((std::istreambuf_iterator<char>(epIn)), std::istreambuf_iterator<char>());
        REQUIRE(epText.find("embedded://onnx_model/") != std::string::npos);
    }

    // Patch WITHOUT ml.onnx_runtime
    {
        PatchDocument doc;
        doc.clear(false);
        const uint64_t inId = doc.addNode(reg, "core.audio_in", 40, 100, false);
        const uint64_t outId = doc.addNode(reg, "core.audio_out", 260, 100, false);
        doc.addCable(SignalType::Audio, inId, 0, outId, 0, false);
        doc.addCable(SignalType::Audio, inId, 1, outId, 1, false);
        doc.exportConfig().isSynth = false;

        TempOnnxDir td("exp_off");
        ExportRequest req;
        req.outputDir = td.dir;
        req.sdkRootDir = std::filesystem::path(PLUGIT_REPO_ROOT);
        req.formats = {ExportFormat::VST3};
        const auto rep = ExportValidator::validate(doc, req);
        REQUIRE(rep.valid);
        REQUIRE_FALSE(rep.usesOnnxRuntime);
        const auto cg = ManifestCodegen::generate(doc, rep, req);
        REQUIRE(cg.success);

        std::ifstream cmIn(cg.cmakeListsPath);
        const std::string cmText((std::istreambuf_iterator<char>(cmIn)), std::istreambuf_iterator<char>());
        REQUIRE(cmText.find("PLUGIT_ENABLE_ONNX OFF") != std::string::npos);
    }
}
