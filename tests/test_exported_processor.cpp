#include <catch2/catch_test_macros.hpp>
#include <juce_events/juce_events.h>
#include "AllocGuard.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/runtime/PlugitExportedProcessor.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <new>
#include <vector>

void* operator new(std::size_t size)
{
    if (plugit::testing::g_trackAudioAllocs)
        ++plugit::testing::g_audioAllocCount;
    if (size == 0)
        size = 1;
    if (void* p = std::malloc(size))
        return p;
    throw std::bad_alloc();
}

void operator delete(void* ptr) noexcept
{
    std::free(ptr);
}

void operator delete(void* ptr, std::size_t) noexcept
{
    std::free(ptr);
}

using namespace plugit::exporter;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::runtime;

namespace {

void registerGlassFmNodes(NodeRegistry& reg)
{
    register_core_midi_in(reg);
    register_core_poly_container(reg);
    register_poly_voice_info(reg);
    register_osc_fm2(reg);
    register_mod_adsr(reg);
    register_util_gain(reg);
    register_poly_audio_out(reg);
    register_fx_ping_pong_delay(reg);
    register_fx_reverb(reg);
    register_util_scope_tap(reg);
    register_core_audio_out(reg);
}

void registerStereoShaperNodes(NodeRegistry& reg)
{
    register_core_audio_in(reg);
    register_flt_tilt(reg);
    register_fx_compressor(reg);
    register_fx_bitcrusher(reg);
    register_fx_ping_pong_delay(reg);
    register_fx_limiter(reg);
    register_util_scope_tap(reg);
    register_core_audio_out(reg);
}

float computeRms(const juce::AudioBuffer<float>& buf)
{
    double sumSq = 0.0;
    const int nCh = buf.getNumChannels();
    const int nSmps = buf.getNumSamples();
    for (int ch = 0; ch < nCh; ++ch) {
        const float* p = buf.getReadPointer(ch);
        for (int i = 0; i < nSmps; ++i)
            sumSq += static_cast<double>(p[i]) * static_cast<double>(p[i]);
    }
    return static_cast<float>(std::sqrt(sumSq / std::max(1, nCh * nSmps)));
}

} // namespace

TEST_CASE("PlugitExportedProcessor instrument builds exact params, renders zero-alloc audio, and roundtrips state", "[phase3b][runtime][export]")
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    NodeRegistry fullReg;
    registerAllBuiltinNodes(fullReg);
    PatchDocument sourceDoc;
    REQUIRE(sourceDoc.loadFactoryPreset("glass_fm_pluck", fullReg));
    const auto report = ExportValidator::validate(sourceDoc);
    REQUIRE(report.valid);
    REQUIRE_FALSE(report.exposedParameters.empty());

    ExportedPluginSpec spec;
    spec.pluginName = "GlassFmTest";
    spec.isSynth = report.resolvedConfig.isSynth;
    spec.acceptsMidi = report.resolvedConfig.needsMidiInput;
    spec.producesMidi = report.resolvedConfig.needsMidiOutput;
    spec.isMidiEffect = report.resolvedConfig.isMidiEffect;
    const std::string patchJsonStr = sourceDoc.toJson().dump();
    spec.patchJson = patchJsonStr;
    spec.registerNodesFn = &registerGlassFmNodes;
    for (const auto& p : report.exposedParameters) {
        spec.parameters.push_back(ExportedParamDesc{
            p.exposedParamId.c_str(),
            p.label.c_str(),
            p.targetNodeId,
            p.targetParamName.c_str(),
            p.minValue,
            p.maxValue,
            p.defaultValue,
            p.skew,
            p.unit.c_str(),
        });
    }

    PlugitExportedProcessor proc(std::move(spec));

    // Selective registry: only exported patch's nodes are registered
    REQUIRE(proc.registry().contains("osc.fm2"));
    REQUIRE_FALSE(proc.registry().contains("fx.bitcrusher"));

    // Exact DAW parameters: NO 128 studio slots!
    REQUIRE(proc.getParameters().size() == static_cast<int>(report.exposedParameters.size()));
    REQUIRE(proc.getParameters().size() < 32);

    // Perform-only editor instantiation succeeds cleanly
    {
        std::unique_ptr<juce::AudioProcessorEditor> ed(proc.createEditor());
        REQUIRE(ed != nullptr);
        REQUIRE(ed->getWidth() > 0);
        REQUIRE(ed->getHeight() > 0);
    }

    proc.prepareToPlay(48000.0, 256);

    // Render note-on + sustain under strict audio-thread zero-allocation guard
    juce::AudioBuffer<float> audio(2, 256);
    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<uint8_t>(110)), 0);

    {
        plugit::testing::ScopedNoAllocs guard;
        audio.clear();
        proc.processBlock(audio, midi);
        midi.clear();
        for (int b = 0; b < 4; ++b)
            proc.processBlock(audio, midi);
        REQUIRE(guard.count() == 0);
    }
    REQUIRE(computeRms(audio) > 0.005f);

    // State save & reload preserves modified parameter value
    auto* p0 = proc.getParameters()[0];
    REQUIRE(p0 != nullptr);
    p0->setValueNotifyingHost(0.25f);
    juce::MemoryBlock saved;
    proc.getStateInformation(saved);
    REQUIRE(saved.getSize() > 32);

    p0->setValueNotifyingHost(0.85f);
    proc.setStateInformation(saved.getData(), static_cast<int>(saved.getSize()));
    REQUIRE(std::abs(p0->getValue() - 0.25f) < 0.02f);

    proc.releaseResources();
}

TEST_CASE("PlugitExportedProcessor FX processes external stereo audio with zero heap allocations", "[phase3b][runtime][export]")
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    NodeRegistry fullReg;
    registerAllBuiltinNodes(fullReg);
    PatchDocument sourceDoc;
    REQUIRE(sourceDoc.loadFactoryPreset("stereo_shaper_fx", fullReg));
    const auto report = ExportValidator::validate(sourceDoc);
    REQUIRE(report.valid);
    REQUIRE_FALSE(report.resolvedConfig.isSynth);

    ExportedPluginSpec spec;
    spec.pluginName = "StereoShaperTest";
    spec.isSynth = report.resolvedConfig.isSynth;
    spec.acceptsMidi = report.resolvedConfig.needsMidiInput;
    spec.producesMidi = report.resolvedConfig.needsMidiOutput;
    spec.isMidiEffect = report.resolvedConfig.isMidiEffect;
    const std::string patchJsonStr = sourceDoc.toJson().dump();
    spec.patchJson = patchJsonStr;
    spec.registerNodesFn = &registerStereoShaperNodes;
    for (const auto& p : report.exposedParameters) {
        spec.parameters.push_back(ExportedParamDesc{
            p.exposedParamId.c_str(),
            p.label.c_str(),
            p.targetNodeId,
            p.targetParamName.c_str(),
            p.minValue,
            p.maxValue,
            p.defaultValue,
            p.skew,
            p.unit.c_str(),
        });
    }

    PlugitExportedProcessor proc(std::move(spec));
    REQUIRE_FALSE(proc.acceptsMidi());
    REQUIRE(proc.getParameters().size() == static_cast<int>(report.exposedParameters.size()));

    proc.prepareToPlay(48000.0, 128);
    juce::AudioBuffer<float> audio(2, 128);
    for (int i = 0; i < 128; ++i) {
        const float v = 0.25f * std::sin(2.0f * 3.14159265f * 440.0f * static_cast<float>(i) / 48000.0f);
        audio.setSample(0, i, v);
        audio.setSample(1, i, v);
    }
    juce::MidiBuffer midi;
    {
        plugit::testing::ScopedNoAllocs guard;
        proc.processBlock(audio, midi);
        REQUIRE(guard.count() == 0);
    }
    REQUIRE(computeRms(audio) > 0.01f);
    proc.releaseResources();
}

TEST_CASE("PlugitExportedProcessor reports Datit spectral PDC latency immediately at construction and enforces step intervals", "[phase5c][runtime][export][latency][step]")
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    NodeRegistry fullReg;
    registerAllBuiltinNodes(fullReg);
    PatchDocument doc;
    doc.clear(false);
    const uint64_t inId  = doc.addNode(fullReg, "core.audio_in", 40.0f, 120.0f, false);
    const uint64_t vmId  = doc.addNode(fullReg, "datit.vm", 240.0f, 120.0f, false);
    const uint64_t outId = doc.addNode(fullReg, "core.audio_out", 440.0f, 120.0f, false);
    doc.addCable(plugit::core::SignalType::Audio, inId, 0, vmId, 0, false);
    doc.addCable(plugit::core::SignalType::Audio, inId, 1, vmId, 1, false);
    doc.addCable(plugit::core::SignalType::Audio, vmId, 0, outId, 0, false);
    doc.addCable(plugit::core::SignalType::Audio, vmId, 1, outId, 1, false);

    const std::string specSrc = R"(
        param bandSteps(min=0.0, max=10.0, default=4.0, step=2.0);
        spectral tiltSpec(1024, 4) {
            mag = mag * 0.9;
        }
        out1 = tiltSpec(in1) + bandSteps * 0.0;
        out2 = tiltSpec(in2);
    )";
    auto* vmNm = doc.findNode(vmId);
    REQUIRE(vmNm != nullptr);
    vmNm->state = nlohmann::json{{"source", specSrc}};
    REQUIRE(vmNm->processor->setProgramSource(specSrc));

    ParameterBindingModel b;
    b.targetNodeId = vmId;
    b.targetParamName = "p0";
    b.exposedParamId = "bandSteps";
    b.label = "Band Steps";
    b.dawSlotIndex = 0;
    b.minValue = 0.0f;
    b.maxValue = 1.0f;
    b.defaultValue = 0.4f;
    b.skew = 1.0f;
    b.step = 0.2f;
    doc.addOrUpdateBinding(b, false);

    ExportedPluginSpec spec;
    spec.pluginName = "SpectralLatencyCtorCheck";
    spec.isSynth = false;
    spec.acceptsMidi = false;
    spec.producesMidi = false;
    const std::string jsonStr = doc.toJson().dump();
    spec.patchJson = jsonStr;
    spec.registerNodesFn = [](NodeRegistry& r) {
        register_core_audio_in(r);
        register_datit_vm(r);
        register_core_audio_out(r);
    };
    spec.parameters.push_back(ExportedParamDesc{
        "bandSteps", "Band Steps", vmId, "p0", 0.0f, 1.0f, 0.4f, 1.0f, "", 0.2f,
    });

    PlugitExportedProcessor proc(std::move(spec));
    // Must report 1024 immediately BEFORE prepareToPlay()!
    REQUIRE(proc.getLatencySamples() == 1024);

    auto* param = dynamic_cast<juce::AudioParameterFloat*>(proc.getParameters()[0]);
    REQUIRE(param != nullptr);
    REQUIRE(std::abs(param->getNormalisableRange().interval - 0.2f) < 1.0e-5f);
}
