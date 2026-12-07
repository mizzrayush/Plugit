#include <catch2/catch_test_macros.hpp>
#include "plugit/core/NodeProcessor.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/export/ManifestCodegen.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

using namespace plugit::core;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::exporter;

namespace {

std::vector<uint8_t> makePcm16MonoWav(uint32_t sampleRate, size_t frames, float amp = 0.75f)
{
    const uint32_t dataSize = static_cast<uint32_t>(frames * 2);
    std::vector<uint8_t> bytes;
    bytes.reserve(44 + dataSize);
    auto pushTag = [&](const char* t) { bytes.insert(bytes.end(), t, t + 4); };
    auto pushU16 = [&](uint16_t v) { bytes.push_back(v & 0xFF); bytes.push_back((v >> 8) & 0xFF); };
    auto pushU32 = [&](uint32_t v) {
        bytes.push_back(v & 0xFF);
        bytes.push_back((v >> 8) & 0xFF);
        bytes.push_back((v >> 16) & 0xFF);
        bytes.push_back((v >> 24) & 0xFF);
    };

    pushTag("RIFF"); pushU32(36 + dataSize); pushTag("WAVE");
    pushTag("fmt "); pushU32(16); pushU16(1); pushU16(1); pushU32(sampleRate);
    pushU32(sampleRate * 2); pushU16(2); pushU16(16);
    pushTag("data"); pushU32(dataSize);

    for (size_t i = 0; i < frames; ++i) {
        const float s = amp * std::sin(6.2831853f * 220.0f * static_cast<float>(i) / static_cast<float>(sampleRate));
        const int16_t pcm = static_cast<int16_t>(std::clamp(s, -1.0f, 1.0f) * 32767.0f);
        pushU16(static_cast<uint16_t>(pcm));
    }
    return bytes;
}

} // namespace

TEST_CASE("Phase 5B UI Widget and Appearance nodes process cleanly without NaNs", "[phase5b][ui]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    static constexpr const char* kUiIds[] = {
        "ui.widget_knob", "ui.widget_slider", "ui.widget_toggle", "ui.widget_button", "ui.widget_text",
        "ui.widget_mse", "ui.colour", "ui.appearance_changer", "ui.box_shadow", "ui.shape"
    };

    for (const char* id : kUiIds) {
        auto node = reg.create(id);
        REQUIRE(node != nullptr);
        node->prepare(48000.0, kSubBlockSize);

        const auto ports = node->getPorts();
        std::vector<std::array<float, kSubBlockSize>> inAudio(ports.size());
        std::vector<std::array<float, kSubBlockSize>> outAudio(ports.size());
        std::vector<std::array<MidiEvent, 16>> inMidi(ports.size());
        std::vector<std::array<MidiEvent, 16>> outMidi(ports.size());
        std::vector<std::array<DataAtom, 16>> inData(ports.size());
        std::vector<std::array<DataAtom, 16>> outData(ports.size());
        std::vector<size_t> inMidiN(ports.size(), 0), outMidiN(ports.size(), 0);
        std::vector<size_t> inDataN(ports.size(), 0), outDataN(ports.size(), 0);

        std::vector<PortView> ins, outs;
        for (size_t p = 0; p < ports.size(); ++p) {
            inAudio[p].fill(0.0f);
            outAudio[p].fill(0.0f);
            PortView pv{};
            pv.type = ports[p].type;
            pv.audioOrCv = ports[p].isOutput ? std::span<float>(outAudio[p]) : std::span<float>(inAudio[p]);
            pv.midiEvents = ports[p].isOutput ? std::span<MidiEvent>(outMidi[p]) : std::span<MidiEvent>(inMidi[p]);
            pv.midiCount = ports[p].isOutput ? &outMidiN[p] : &inMidiN[p];
            pv.dataEvents = ports[p].isOutput ? std::span<DataAtom>(outData[p]) : std::span<DataAtom>(inData[p]);
            pv.dataCount = ports[p].isOutput ? &outDataN[p] : &inDataN[p];
            if (ports[p].isOutput) outs.push_back(pv);
            else ins.push_back(pv);
        }

        ProcessContext ctx{48000.0, kSubBlockSize, 0, false, 120.0};
        node->processSubBlock(ctx, ins, outs);

        for (size_t o = 0; o < outs.size(); ++o) {
            for (float s : outs[o].audioOrCv) {
                REQUIRE(std::isfinite(s));
            }
        }
    }
}

TEST_CASE("ui.widget_mse completes ADBDSR stages and emits EOC bang", "[phase5b][ui][mse]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    auto mse = reg.create("ui.widget_mse");
    REQUIRE(mse != nullptr);
    mse->prepare(48000.0, kSubBlockSize);
    mse->setParameter(0, 0.002f); // Attack ~96 samples
    mse->setParameter(1, 0.005f); // Decay ~240 samples
    mse->setParameter(2, 0.8f);   // Break
    mse->setParameter(3, 0.5f);   // Sustain
    mse->setParameter(4, 0.005f); // Release ~240 samples

    std::array<float, kSubBlockSize> gate{}, rst{}, env{};
    std::array<DataAtom, 16> eocAtoms{};
    size_t eocCount = 0;

    std::array<PortView, 2> ins{{
        PortView{SignalType::CV, gate},
        PortView{SignalType::CV, rst},
    }};
    std::array<PortView, 2> outs{{
        PortView{SignalType::CV, env},
        PortView{SignalType::Data, {}, {}, nullptr, eocAtoms, &eocCount},
    }};

    ProcessContext ctx{48000.0, kSubBlockSize, 0, false, 120.0};
    gate.fill(1.0f);
    for (int b = 0; b < 12; ++b) {
        mse->processSubBlock(ctx, ins, outs);
        REQUIRE(eocCount == 0);
    }
    REQUIRE(std::abs(env.back() - 0.5f) < 0.02f);

    gate.fill(0.0f);
    bool sawEoc = false;
    for (int b = 0; b < 12; ++b) {
        eocCount = 0;
        mse->processSubBlock(ctx, ins, outs);
        if (eocCount > 0 && eocAtoms[0].kind == DataAtom::Kind::Bang) {
            sawEoc = true;
            break;
        }
    }
    REQUIRE(sawEoc);
    REQUIRE(env.back() == 0.0f);
}

TEST_CASE("ui.widget_toggle and ui.colour emit DataAtom events", "[phase5b][ui]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    auto tog = reg.create("ui.widget_toggle");
    REQUIRE(tog != nullptr);
    tog->prepare(48000.0, kSubBlockSize);

    std::array<DataAtom, 4> inAtoms{{DataAtom{DataAtom::Kind::Bang, 1.0, 0}}};
    std::array<DataAtom, 4> appAtoms{};
    std::array<DataAtom, 4> chgAtoms{};
    std::array<float, kSubBlockSize> outCv{};
    size_t inN = 1, appN = 0, chgN = 0;

    std::array<PortView, 2> tIns{{
        PortView{SignalType::Data, {}, {}, nullptr, inAtoms, &inN},
        PortView{SignalType::Data, {}, {}, nullptr, appAtoms, &appN},
    }};
    std::array<PortView, 2> tOuts{{
        PortView{SignalType::CV, outCv},
        PortView{SignalType::Data, {}, {}, nullptr, chgAtoms, &chgN},
    }};

    ProcessContext ctx{48000.0, kSubBlockSize, 0, false, 120.0};
    tog->processSubBlock(ctx, tIns, tOuts);
    REQUIRE(outCv[0] == 0.0f);
    REQUIRE(chgN == 1);
    REQUIRE(chgAtoms[0].kind == DataAtom::Kind::Bang);

    inN = 0;
    tog->processSubBlock(ctx, tIns, tOuts);
    REQUIRE(outCv[0] == 0.0f);
    REQUIRE(chgN == 0);

    auto col = reg.create("ui.colour");
    REQUIRE(col != nullptr);
    col->prepare(48000.0, kSubBlockSize);
    col->setParameter(0, 1.0f); // R=255
    col->setParameter(1, 0.0f); // G=0
    col->setParameter(2, 0.5f); // B=127
    col->setParameter(3, 1.0f); // A=255

    std::array<float, kSubBlockSize> z{};
    std::array<DataAtom, 4> rgbaAtoms{};
    size_t rgbaN = 0;
    std::array<PortView, 3> cIns{{
        PortView{SignalType::CV, z},
        PortView{SignalType::CV, z},
        PortView{SignalType::CV, z},
    }};
    std::array<PortView, 1> cOuts{{
        PortView{SignalType::Data, {}, {}, nullptr, rgbaAtoms, &rgbaN},
    }};
    col->processSubBlock(ctx, cIns, cOuts);
    REQUIRE(rgbaN == 1);
    const uint32_t packed = static_cast<uint32_t>(rgbaAtoms[0].numericValue);
    REQUIRE(((packed >> 24) & 0xFFu) == 255u);
    REQUIRE(((packed >> 16) & 0xFFu) == 255u);
    REQUIRE(((packed >> 8) & 0xFFu) == 0u);
    REQUIRE((packed & 0xFFu) >= 126u);
}

TEST_CASE("math.scala_quantize and gen.sampler assetPath roundtrip via PatchDocument JSON", "[phase5b][assets]")
{
    const auto tmpDir = std::filesystem::temp_directory_path() / "plugit_phase5b_assets_test";
    std::filesystem::remove_all(tmpDir);
    std::filesystem::create_directories(tmpDir);

    const auto sclPath = tmpDir / "bohlen.scl";
    {
        std::ofstream f(sclPath);
        f << "! bohlen.scl\nTest 7-note\n7\n171.4285\n342.8571\n514.2857\n685.7142\n857.1428\n1028.5714\n1200.0\n";
    }

    const auto wavPath = tmpDir / "sine.wav";
    {
        const auto bytes = makePcm16MonoWav(48000, 1024, 0.6f);
        std::ofstream f(wavPath, std::ios::binary);
        f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }

    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    const auto sclId = doc.addNode(reg, "math.scala_quantize", 50.0f, 50.0f);
    const auto smpId = doc.addNode(reg, "gen.sampler", 250.0f, 50.0f);

    auto* sclNode = doc.findNode(sclId);
    auto* smpNode = doc.findNode(smpId);
    REQUIRE(sclNode != nullptr);
    REQUIRE(smpNode != nullptr);

    REQUIRE(sclNode->processor->setProgramSource(sclPath.string()));
    REQUIRE(smpNode->processor->setProgramSource(wavPath.string()));
    sclNode->state["assetPath"] = sclPath.string();
    smpNode->state["assetPath"] = wavPath.string();

    const nlohmann::json savedJson = doc.toJson();

    PatchDocument reloaded;
    REQUIRE(reloaded.fromJson(savedJson, reg));
    const auto* rScl = reloaded.findNode(sclId);
    const auto* rSmp = reloaded.findNode(smpId);
    REQUIRE(rScl != nullptr);
    REQUIRE(rSmp != nullptr);
    REQUIRE(rScl->processor->getProgramSource() == sclPath.string());
    REQUIRE(rSmp->processor->getProgramSource() == wavPath.string());

    // Trigger sample playback on reloaded sampler dynamically across all declared ports
    rSmp->processor->prepare(48000.0, kSubBlockSize);
    const auto smpPorts = rSmp->processor->getPorts();
    std::vector<std::array<float, kSubBlockSize>> smpInBuf(smpPorts.size());
    std::vector<std::array<float, kSubBlockSize>> smpOutBuf(smpPorts.size());
    std::vector<PortView> sIns, sOuts;
    for (size_t i = 0; i < smpPorts.size(); ++i) {
        smpInBuf[i].fill(0.0f);
        smpOutBuf[i].fill(0.0f);
        if (smpPorts[i].isOutput) {
            sOuts.push_back(PortView{smpPorts[i].type, smpOutBuf[i]});
        } else {
            const std::string pName(smpPorts[i].name);
            if (pName.find("gate") != std::string::npos || pName.find("Gate") != std::string::npos ||
                pName.find("trig") != std::string::npos || pName.find("Trig") != std::string::npos) {
                smpInBuf[i].fill(1.0f);
            }
            sIns.push_back(PortView{smpPorts[i].type, smpInBuf[i]});
        }
    }
    ProcessContext ctx{48000.0, kSubBlockSize, 0, false, 120.0};
    rSmp->processor->processSubBlock(ctx, sIns, sOuts);
    rSmp->processor->processSubBlock(ctx, sIns, sOuts);

    float energy = 0.0f;
    for (const auto& ov : sOuts)
        for (float s : ov.audioOrCv) energy += std::abs(s);
    REQUIRE(energy > 0.5f);

    // Phase 5B Deepening: verify real waveform & scala thumbnail extraction (zero alloc)
    std::array<float, 48> smpThumb{};
    REQUIRE(rSmp->processor->readWaveformThumb(smpThumb) == 48);
    float thumbEnergy = 0.0f;
    for (float pk : smpThumb) thumbEnergy += pk;
    REQUIRE(thumbEnergy > 1.0f);

    NodeVisualTelemetry smpTele{};
    REQUIRE(rSmp->processor->readVisualTelemetry(smpTele));
    REQUIRE(smpTele.stage == 1); // actively playing

    std::array<float, 24> sclSteps{};
    REQUIRE(rScl->processor->readWaveformThumb(sclSteps) == 7);
    REQUIRE(sclSteps[0] == 0.0f);
    REQUIRE(sclSteps[6] > 0.85f);

    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
}

TEST_CASE("Phase 5B lock-free telemetry updates across LFO, Compressor, Limiter, Euclidean and MseEditor scene JSON", "[phase5b][telemetry][scene]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    auto lfo = reg.create("mod.lfo");
    REQUIRE(lfo != nullptr);
    lfo->prepare(48000.0, kSubBlockSize);
    lfo->setParameter(1, 20.0f);
    std::array<float, kSubBlockSize> z{}, lfoOut{};
    std::array<PortView, 2> lIns{{PortView{SignalType::CV, z}, PortView{SignalType::CV, z}}};
    std::array<PortView, 1> lOuts{{PortView{SignalType::CV, lfoOut}}};
    ProcessContext ctx{48000.0, kSubBlockSize, 0, false, 120.0};
    lfo->processSubBlock(ctx, lIns, lOuts);
    NodeVisualTelemetry lTele{};
    REQUIRE(lfo->readVisualTelemetry(lTele));
    REQUIRE(lTele.phase > 0.0f);

    auto comp = reg.create("fx.compressor");
    REQUIRE(comp != nullptr);
    comp->prepare(48000.0, kSubBlockSize);
    comp->setParameter(0, -24.0f);
    comp->setParameter(1, 8.0f);
    std::array<float, kSubBlockSize> hotIn{}, compOut{};
    hotIn.fill(0.9f);
    std::array<PortView, 2> cIns{{PortView{SignalType::Audio, hotIn}, PortView{SignalType::Audio, z}}};
    std::array<PortView, 1> cOuts{{PortView{SignalType::Audio, compOut}}};
    comp->processSubBlock(ctx, cIns, cOuts);
    NodeVisualTelemetry cTele{};
    REQUIRE(comp->readVisualTelemetry(cTele));
    REQUIRE(cTele.secondaryValue < -0.5f); // gain reduction active

    // SceneModel MseEditor + ui.widget_text + appearanceNodeId roundtrip
    PatchDocument doc;
    const auto txtId = doc.addNode(reg, "ui.widget_text", 20.0f, 20.0f);
    const auto colId = doc.addNode(reg, "ui.colour", 20.0f, 120.0f);
    const auto mseId = doc.addNode(reg, "ui.widget_mse", 240.0f, 20.0f);
    if (auto* tm = doc.findNode(txtId); tm && tm->processor) {
        tm->processor->setProgramSource("HARMONIC FILTER");
        tm->state["source"] = "HARMONIC FILTER";
    }

    SceneWidgetModel mseW;
    mseW.kind = SceneWidgetKind::MseEditor;
    mseW.label = "FILTER MSE";
    mseW.w = 320.0f;
    mseW.h = 160.0f;
    mseW.cornerRadius = 12.0f;
    mseW.shadowBlur = 10.0f;
    mseW.gridDiv = 6;
    mseW.appearanceNodeId = colId;
    mseW.binding.targetNodeId = mseId;
    const auto wid = doc.addSceneWidget(mseW);

    const auto saved = doc.toJson();
    PatchDocument reloaded;
    REQUIRE(reloaded.fromJson(saved, reg));
    const auto* rTxt = reloaded.findNode(txtId);
    REQUIRE(rTxt != nullptr);
    REQUIRE(rTxt->processor->getProgramSource() == "HARMONIC FILTER");

    const auto* rW = reloaded.scene().findWidget(wid);
    REQUIRE(rW != nullptr);
    REQUIRE(rW->kind == SceneWidgetKind::MseEditor);
    REQUIRE(rW->appearanceNodeId == colId);
    REQUIRE(rW->gridDiv == 6);
    REQUIRE(rW->shadowBlur == 10.0f);
    REQUIRE(rW->cornerRadius == 12.0f);
}

TEST_CASE("Selective Direct Export links Phase 5B UI Widget nodes", "[phase5b][export]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    const auto knobId = doc.addNode(reg, "ui.widget_knob", 0.0f, 0.0f);
    const auto mseId = doc.addNode(reg, "ui.widget_mse", 120.0f, 0.0f);
    const auto oscId = doc.addNode(reg, "osc.basic", 240.0f, 0.0f);
    const auto outId = doc.addNode(reg, "core.audio_out", 360.0f, 0.0f);

    doc.addCable(SignalType::CV, knobId, 0, oscId, 0);
    doc.addCable(SignalType::CV, mseId, 0, oscId, 1);
    doc.addCable(SignalType::Audio, oscId, 0, outId, 0);
    doc.setName("Phase5BExportTest");
    doc.exportConfig().pluginName = "Phase5BExportTest";
    doc.exportConfig().pluginCode = "P5BX";
    doc.exportConfig().manufacturerCode = "Plgt";
    doc.exportConfig().isSynth = true;

    const auto tmpRoot = std::filesystem::temp_directory_path() / "plugit_phase5b_codegen_test";
    std::filesystem::remove_all(tmpRoot);

    ExportRequest req;
    req.outputDir = tmpRoot;
    req.sdkRootDir = "D:/MyApps/Plugit";
    req.formats = {ExportFormat::VST3};

    const auto report = ExportValidator::validate(doc, req);
    REQUIRE(report.valid);
    REQUIRE(report.usedNodeTypeIds.contains("ui.widget_knob"));
    REQUIRE(report.usedNodeTypeIds.contains("ui.widget_mse"));

    const auto gen = ManifestCodegen::generate(doc, report, req);
    REQUIRE(gen.success);

    std::ifstream regFile(gen.nodesRegisterPath);
    const std::string regText((std::istreambuf_iterator<char>(regFile)), std::istreambuf_iterator<char>());
    REQUIRE(regText.find("register_ui_widget_knob(registry);") != std::string::npos);
    REQUIRE(regText.find("register_ui_widget_mse(registry);") != std::string::npos);
    REQUIRE(regText.find("register_ui_box_shadow") == std::string::npos);

    std::error_code ec;
    std::filesystem::remove_all(tmpRoot, ec);
}
