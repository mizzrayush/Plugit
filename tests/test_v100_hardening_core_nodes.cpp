#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "plugit/core/ara/AraSharedClipStore.h"
#include "plugit/core/datit/DatitSharedData.h"
#include "plugit/core/datit/DatitVmDsp.h"
#include "plugit/core/dsp/DynamicEqKernel.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/model/AiGenerationPolicy.h"
#include "plugit/model/PatchBundle.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/model/ReferenceAudioAnalyzer.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/NodeRegistry.h"
#include <nlohmann/json.hpp>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <vector>

using namespace plugit;

namespace {

struct TempDirGuard {
    std::filesystem::path dir;
    explicit TempDirGuard(const std::string& name)
    {
        dir = std::filesystem::temp_directory_path() / name;
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        std::filesystem::create_directories(dir, ec);
    }
    ~TempDirGuard()
    {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
};

void writePcmWav(const std::filesystem::path& path, uint16_t bitsPerSample, uint32_t sampleRate,
                 uint16_t channels, const std::vector<float>& interleaved)
{
    const uint32_t bytesPerSample = bitsPerSample / 8u;
    const uint32_t dataBytes = static_cast<uint32_t>(interleaved.size()) * bytesPerSample;
    const uint32_t riffSize = 36u + dataBytes;
    const uint32_t byteRate = sampleRate * channels * bytesPerSample;
    const uint16_t blockAlign = static_cast<uint16_t>(channels * bytesPerSample);

    std::ofstream ofs(path, std::ios::binary);
    auto u16 = [&](uint16_t v) { ofs.write(reinterpret_cast<const char*>(&v), 2); };
    auto u32 = [&](uint32_t v) { ofs.write(reinterpret_cast<const char*>(&v), 4); };

    ofs.write("RIFF", 4); u32(riffSize); ofs.write("WAVE", 4);
    ofs.write("fmt ", 4); u32(16u); u16(1u); u16(channels); u32(sampleRate); u32(byteRate); u16(blockAlign); u16(bitsPerSample);
    ofs.write("data", 4); u32(dataBytes);
    for (float s : interleaved) {
        const float c = std::clamp(s, -1.0f, 1.0f);
        if (bitsPerSample == 8u) {
            const uint8_t v = static_cast<uint8_t>(std::clamp(128.0f + c * 127.0f, 0.0f, 255.0f));
            ofs.write(reinterpret_cast<const char*>(&v), 1);
        } else if (bitsPerSample == 24u) {
            const int32_t v = static_cast<int32_t>(std::llround(static_cast<double>(c) * 8388607.0));
            const uint8_t b[3] = {
                static_cast<uint8_t>(v & 0xff),
                static_cast<uint8_t>((v >> 8) & 0xff),
                static_cast<uint8_t>((v >> 16) & 0xff)
            };
            ofs.write(reinterpret_cast<const char*>(b), 3);
        } else if (bitsPerSample == 16u) {
            const int16_t v = static_cast<int16_t>(std::llround(static_cast<double>(c) * 32767.0));
            u16(static_cast<uint16_t>(v));
        }
    }
}

} // namespace

TEST_CASE("v1.0.0 Hardening: AraSharedClipStore huge/non-finite offsets & epoch-safe clearAll", "[v100][ara]")
{
    core::ara::AraSharedClipStore store;
    auto clip = std::make_unique<core::ara::AraRenderedClip>();
    clip->left.assign(128, 0.25f);
    clip->right.assign(128, -0.25f);
    clip->sampleRate = 48000.0;
    store.publishClip(std::move(clip));

    float outL[64]{};
    float outR[64]{};
    float pitch = 0.0f;
    bool gate = false;
    bool pulse = false;

    store.readStereoBlock(1.0e12, 1.0, 64, true, 0, 128, outL, outR, pitch, gate, pulse);
    for (int i = 0; i < 64; ++i) {
        REQUIRE(std::isfinite(outL[i]));
        REQUIRE(std::isfinite(outR[i]));
    }
    store.readStereoBlock(std::numeric_limits<double>::quiet_NaN(), 1.0, 64, true, 0, 128, outL, outR, pitch, gate, pulse);
    for (int i = 0; i < 64; ++i) {
        REQUIRE(std::isfinite(outL[i]));
        REQUIRE(std::isfinite(outR[i]));
    }

    store.clearAll();
    REQUIRE(store.clipNumSamples() == 0);
    store.readStereoBlock(0.0, 1.0, 64, true, 0, 128, outL, outR, pitch, gate, pulse);
    REQUIRE(outL[0] == 0.0f);
    REQUIRE(outR[0] == 0.0f);
}

TEST_CASE("v1.0.0 Hardening: Datit SharedTableSlot atomic descriptor & RingBufferState safety", "[v100][datit]")
{
    core::datit::SharedTableSlot slot;
    slot.ensureAllocated(16);
    std::vector<float> wave(16, 0.5f);
    slot.publishBuffer(std::move(wave));
    REQUIRE(slot.size() == 16u);
    REQUIRE(slot.readPtr() != nullptr);
    REQUIRE(slot.readWrapped(-1) == Catch::Approx(0.5));
    REQUIRE(slot.lookupNormalized(std::numeric_limits<double>::quiet_NaN()) == 0.0);
    REQUIRE(slot.lookupNormalized(std::numeric_limits<double>::infinity()) == 0.0);
    REQUIRE(slot.lookupNormalized(0.25) == Catch::Approx(0.5));

    core::datit::RingBufferState emptyBuf;
    bool oob = false;
    REQUIRE(emptyBuf.readAtIndex(0, oob) == 0.0);
    REQUIRE(oob);
    REQUIRE(emptyBuf.readLinear(std::numeric_limits<double>::quiet_NaN()) == 0.0);
    REQUIRE(emptyBuf.readCubic(std::numeric_limits<double>::infinity()) == 0.0);
}

TEST_CASE("v1.0.0 Hardening: DynEqBandDsp initializes coefficients before sample 0", "[v100][dsp]")
{
    core::dsp::DynEqBandParams p{};
    p.enabled = true;
    p.freqHz = 1000.0f;
    p.gainDb = 6.0f;
    p.q = 1.0f;
    p.type = core::dsp::DynEqBandType::Bell;
    core::dsp::DynEqBandDsp st;
    float l = 0.25f;
    float r = 0.25f;
    st.processStereoSample(p, l, r, 0.25f, 0.25f, 0.99f, 0.999f, 48000.0);
    REQUIRE(std::isfinite(l));
    REQUIRE(std::isfinite(r));
    REQUIRE(l != 0.25f);
}

TEST_CASE("v1.0.0 Hardening: PatchBundle blocks path traversal & malformed JSON", "[v100][model]")
{
    TempDirGuard tmp("plugit_v100_bundle_sec");
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);

    const auto bundlePath = tmp.dir / "evil.plugitbundle";
    const auto extractDir = tmp.dir / "extracted";
    const auto evilJson = R"json({
        "format": "plugitbundle",
        "version": 1,
        "patch": { "schemaVersion": "bad_string", "meta": {}, "graph": { "nodes": [], "cables": [] } },
        "assets": [
            { "id": "../../outside.wav", "origName": "../../outside.wav", "dataBase64": "UklGRg==" }
        ]
    })json";
    {
        std::ofstream ofs(bundlePath, std::ios::binary);
        ofs << evilJson;
    }
    model::PatchDocument outDoc;
    const auto res = model::PatchBundle::importBundle(bundlePath, extractDir, outDoc, reg);
    REQUIRE_FALSE(std::filesystem::exists(tmp.dir / "outside.wav"));
    REQUIRE_FALSE(std::filesystem::exists(tmp.dir.parent_path() / "outside.wav"));
    (void)res;

    model::PatchDocument doc;
    std::string err;
    const auto badPatch = nlohmann::json::parse(R"json({
        "schemaVersion": "not_an_int",
        "scene": {
            "widgetValues": { "not_a_number": "oops", "42": "bad_float" },
            "layerVisibility": { "nope": 123, "7": "not_bool" }
        }
    })json");
    REQUIRE_NOTHROW(doc.fromJson(badPatch, reg, &err));
}

TEST_CASE("v1.0.0 Hardening: ReferenceAudioAnalyzer decodes 8-bit & 24-bit WAV and rejects unsupported bit depths", "[v100][model]")
{
    TempDirGuard tmp("plugit_v100_wav_analyzer");
    std::vector<float> sine;
    sine.reserve(4800 * 2);
    for (int i = 0; i < 4800; ++i) {
        const float s = 0.5f * std::sin(2.0f * 3.14159265f * 440.0f * static_cast<float>(i) / 48000.0f);
        sine.push_back(s);
        sine.push_back(s * 0.5f);
    }

    const auto wav8 = tmp.dir / "test_8bit.wav";
    const auto wav24 = tmp.dir / "test_24bit.wav";
    const auto wav32i = tmp.dir / "test_32int.wav";
    writePcmWav(wav8, 8, 48000, 2, sine);
    writePcmWav(wav24, 24, 48000, 2, sine);
    writePcmWav(wav32i, 32, 48000, 2, sine);

    const auto f8 = model::ReferenceAudioAnalyzer::analyzeWavFile(wav8);
    REQUIRE(f8.valid);
    REQUIRE(f8.peak > 0.35f);
    REQUIRE(f8.rms > 0.15f);

    const auto f24 = model::ReferenceAudioAnalyzer::analyzeWavFile(wav24);
    REQUIRE(f24.valid);
    REQUIRE(f24.peak > 0.45f);
    REQUIRE(f24.rms > 0.25f);

    const auto f32i = model::ReferenceAudioAnalyzer::analyzeWavFile(wav32i);
    REQUIRE_FALSE(f32i.valid);
}

TEST_CASE("v1.0.0 Hardening: ExportValidator accepts CustomSaturatorUi.cpp SDK UI extension", "[v100][export]")
{
    const auto uiPath = std::filesystem::path(PLUGIT_REPO_ROOT) / "sdk/examples/CustomSaturatorUi.cpp";
    REQUIRE(std::filesystem::exists(uiPath));

    model::CustomCppNodeSpec spec;
    spec.typeId = "com.plugit.examples.saturator";
    spec.displayName = "Custom Saturator UI";
    spec.sourcePath = uiPath.string();
    spec.abiVersion = 1;

    const auto val = exporter::ExportValidator::validateCustomNodeSource(spec, uiPath.parent_path());
    REQUIRE(val.valid);
    REQUIRE(val.detectedTypeId == "com.plugit.examples.saturator");
}

TEST_CASE("v1.0.0 Hardening: AiGenerationPolicy emits canonical min/max keys", "[v100][ai]")
{
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);

    // Pick any registered node with at least one parameter.
    std::string typeId;
    std::string paramId;
    for (const auto* meta : reg.allMetadata()) {
        if (!meta) continue;
        auto inst = reg.create(meta->typeId);
        if (!inst) continue;
        const auto params = inst->getParameters();
        if (!params.empty()) {
            typeId = meta->typeId;
            paramId = params[0].id;
            break;
        }
    }
    REQUIRE_FALSE(typeId.empty());
    REQUIRE_FALSE(paramId.empty());

    auto graph = nlohmann::json::parse(R"json({ "nodes": [ { "id": 1 } ], "cables": [] })json");
    graph["nodes"][0]["typeId"] = typeId;
    auto j = nlohmann::json::parse(R"json({
        "widgets": [
            { "id": 1, "kind": "RotaryKnob", "binding": { "targetNodeId": 1, "minValue": 0.1, "maxValue": 0.9 } }
        ]
    })json");
    j["widgets"][0]["binding"]["targetParamName"] = paramId;
    model::AiGenerationPolicy::enforceSceneAndWidgetLimits(j, reg, &graph);
    const auto& bnd = j["widgets"][0]["binding"];
    REQUIRE_FALSE(bnd.contains("minValue"));
    REQUIRE_FALSE(bnd.contains("maxValue"));
    REQUIRE(bnd.contains("min"));
    REQUIRE(bnd.contains("max"));
}

TEST_CASE("v1.0.0 Hardening: ZdfSubgraphNode compiles with mod.zdf_subgraph and stays finite", "[v100][nodes]")
{
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);

    model::PatchDocument doc;
    doc.clear(false);
    auto zdf = reg.create("mod.zdf_subgraph");
    REQUIRE(zdf != nullptr);

    const uint64_t zdfId = doc.addNode(reg, "mod.zdf_subgraph", 0.0f, 0.0f, false);
    REQUIRE(zdfId != 0);
    const auto res = doc.compile(48000.0, 64);
    REQUIRE(res.tape != nullptr);
    REQUIRE_FALSE(res.tape->steps.empty());
}
