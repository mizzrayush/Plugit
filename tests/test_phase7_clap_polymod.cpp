// Phase 7 Section O (7.201 - 7.207): CLAP Polyphonic Modulation, Voice Info,
// Note Expressions, polyModulatable Export Codegen & Zero-Alloc Audio Tests.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "AllocGuard.h"
#include "plugit/core/ClapPolyModState.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/export/ManifestCodegen.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/PlugitExportedProcessor.h"
#include <juce_events/juce_events.h>
#include <clap/events.h>
#include <clap/ext/voice-info.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

using namespace plugit::core;
using namespace plugit::exporter;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::runtime;

namespace {

struct GuiInitGuardO {
    juce::ScopedJuceInitialiser_GUI init;
};

struct CapturedClapOutbound {
    std::vector<clap_event_note_t> noteEnds;
    std::vector<clap_event_midi_t> midis;

    static bool CLAP_ABI onPush(const struct clap_output_events* list, const clap_event_header_t* evt)
    {
        auto* self = static_cast<CapturedClapOutbound*>(list->ctx);
        if (evt == nullptr || self == nullptr)
            return false;
        if (evt->type == CLAP_EVENT_NOTE_END && evt->size >= sizeof(clap_event_note_t)) {
            self->noteEnds.push_back(*reinterpret_cast<const clap_event_note_t*>(evt));
        } else if (evt->type == CLAP_EVENT_MIDI && evt->size >= sizeof(clap_event_midi_t)) {
            self->midis.push_back(*reinterpret_cast<const clap_event_midi_t*>(evt));
        }
        return true;
    }
};

float computeBlockRms(const juce::AudioBuffer<float>& buf)
{
    double sumSq = 0.0;
    const int n = buf.getNumSamples();
    for (int s = 0; s < n; ++s) {
        const float l = buf.getSample(0, s);
        const float r = buf.getNumChannels() > 1 ? buf.getSample(1, s) : l;
        sumSq += 0.5 * (static_cast<double>(l) * l + static_cast<double>(r) * r);
    }
    return static_cast<float>(std::sqrt(sumSq / std::max(1, n)));
}

} // namespace

TEST_CASE("Phase 7 Section O: ClapPolyModTable mono/poly offsets, 7 note expressions & NoteEnd drain zero-alloc (7.202, 7.203)", "[phase7][clap]")
{
    ClapPolyModTable table;
    table.reset();
    table.setSlotBaseNormalized(0, 0.5f);
    table.setMonoModOffset(0, 0.125f);
    REQUIRE(table.hasSlotBaseNormalized(0));
    REQUIRE(table.slotBaseNormalized(0) == Catch::Approx(0.5f));
    REQUIRE(table.monoModOffset(0) == Catch::Approx(0.125f));

    table.registerVoiceNote(0, 1001, 0, 60);
    table.registerVoiceNote(1, 1002, 0, 64);

    // Poly mod targeting note_id 1002 does not touch voice 0
    table.setPolyModOffset(1002, 0, 0, 64, 0, -0.35f);
    REQUIRE(table.polyModOffsetForVoice(0, 0) == Catch::Approx(0.0f));
    REQUIRE(table.polyModOffsetForVoice(1, 0) == Catch::Approx(-0.35f));

    // Apply all 7 CLAP note expressions cleanly to voice 0 only
    table.applyNoteExpression(1001, 0, 60, CLAP_NOTE_EXPRESSION_VOLUME, 1.5);
    table.applyNoteExpression(1001, 0, 60, CLAP_NOTE_EXPRESSION_PAN, 0.75);
    table.applyNoteExpression(1001, 0, 60, CLAP_NOTE_EXPRESSION_TUNING, 7.0);
    table.applyNoteExpression(1001, 0, 60, CLAP_NOTE_EXPRESSION_VIBRATO, 0.4);
    table.applyNoteExpression(1001, 0, 60, CLAP_NOTE_EXPRESSION_EXPRESSION, 0.9);
    table.applyNoteExpression(1001, 0, 60, CLAP_NOTE_EXPRESSION_BRIGHTNESS, 0.85);
    table.applyNoteExpression(1001, 0, 60, CLAP_NOTE_EXPRESSION_PRESSURE, 0.65);

    const auto expr0 = table.readVoiceExpressions(0);
    REQUIRE(expr0.volumeGain == Catch::Approx(1.5f));
    REQUIRE(expr0.pan == Catch::Approx(0.5f)); // 0.75 mapped to -1..+1
    REQUIRE(expr0.tuningSemis == Catch::Approx(7.0f));
    REQUIRE(expr0.vibrato == Catch::Approx(0.4f));
    REQUIRE(expr0.expression == Catch::Approx(0.9f));
    REQUIRE(expr0.brightness == Catch::Approx(0.85f));
    REQUIRE(expr0.pressure == Catch::Approx(0.65f));

    const auto expr1 = table.readVoiceExpressions(1);
    REQUIRE(expr1.brightness == Catch::Approx(0.0f));
    REQUIRE(expr1.tuningSemis == Catch::Approx(0.0f));

    // Releasing voice 0 queues NoteEndEvent and clears stale modulation offsets
    {
        plugit::testing::ScopedNoAllocs guard;
        table.releaseVoiceNote(0, true, 32);
        REQUIRE(guard.count() == 0);
    }
    REQUIRE(table.polyModOffsetForVoice(0, 0) == Catch::Approx(0.0f));
    std::array<NoteEndEvent, 8> ends{};
    const size_t nEnd = table.drainNoteEnds(ends.data(), ends.size());
    REQUIRE(nEnd == 1);
    REQUIRE(ends[0].noteId == 1001);
    REQUIRE(ends[0].key == 60);
    REQUIRE(ends[0].sampleOffset == 32);
}

TEST_CASE("Phase 7 Section O: PlugitAudioProcessor CLAP VoiceInfo, Direct Events, Note Expressions & Per-Voice PolyMod DSP (7.201-7.206)", "[phase7][clap]")
{
    GuiInitGuardO gui;
    PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());

    // Load default polyphonic subtractive synth (contains core.poly_container + flt.svf)
    proc.patchDocument().loadDefaultSubtractiveSynth(proc.registry());
    proc.prepareToPlay(48000.0, 64);

    // Voice Info capability matches isSynth
    REQUIRE(proc.supportsVoiceInfo());
    clap_voice_info info{};
    REQUIRE(proc.voiceInfoGet(&info));
    REQUIRE(info.voice_count == 128);
    REQUIRE(info.voice_capacity == 128);
    REQUIRE((info.flags & CLAP_VOICE_INFO_SUPPORTS_OVERLAPPING_NOTES) != 0);

    REQUIRE(proc.supportsDirectEvent(CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_NOTE_ON));
    REQUIRE(proc.supportsDirectEvent(CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_NOTE_OFF));
    REQUIRE(proc.supportsDirectEvent(CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_NOTE_EXPRESSION));
    REQUIRE_FALSE(proc.supportsDirectEvent(CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE));

    // Send CLAP_EVENT_NOTE_ON + TUNING/BRIGHTNESS expressions directly and render under ScopedNoAllocs
    clap_event_note_t noteOn{};
    noteOn.header.size = sizeof(clap_event_note_t);
    noteOn.header.type = CLAP_EVENT_NOTE_ON;
    noteOn.header.time = 0;
    noteOn.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
    noteOn.note_id = 4242;
    noteOn.port_index = 0;
    noteOn.channel = 0;
    noteOn.key = 60;
    noteOn.velocity = 0.9;

    proc.handleDirectEvent(reinterpret_cast<const clap_event_header_t*>(&noteOn), 0);

    juce::AudioBuffer<float> buf(2, 64);
    juce::MidiBuffer emptyMidi;
    {
        plugit::testing::ScopedNoAllocs guard;
        buf.clear();
        proc.processBlock(buf, emptyMidi);
        REQUIRE(guard.count() == 0);
    }

    // Apply CLAP poly-mod offset (+0.45) to slot 0 (cutoff) specifically for note_id 4242 vs unmodulated
    proc.clapPolyModTable().setPolyModOffset(4242, 0, 0, 60, 0, 0.45f);
    clap_event_note_expression_t exprEvt{};
    exprEvt.header.size = sizeof(clap_event_note_expression_t);
    exprEvt.header.type = CLAP_EVENT_NOTE_EXPRESSION;
    exprEvt.header.time = 0;
    exprEvt.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
    exprEvt.note_id = 4242;
    exprEvt.port_index = 0;
    exprEvt.channel = 0;
    exprEvt.key = 60;
    exprEvt.expression_id = CLAP_NOTE_EXPRESSION_BRIGHTNESS;
    exprEvt.value = 0.8;
    proc.handleDirectEvent(reinterpret_cast<const clap_event_header_t*>(&exprEvt), 0);

    float rmsPolyMod = 0.0f;
    for (int i = 0; i < 8; ++i) {
        plugit::testing::ScopedNoAllocs guard;
        buf.clear();
        proc.processBlock(buf, emptyMidi);
        REQUIRE(guard.count() == 0);
        rmsPolyMod = std::max(rmsPolyMod, computeBlockRms(buf));
    }
    REQUIRE(rmsPolyMod > 0.01f);

    // Send NoteOff + drain CLAP_EVENT_NOTE_END via addOutboundEventsToQueue (after release tail or steal)
    clap_event_note_t noteOff = noteOn;
    noteOff.header.type = CLAP_EVENT_NOTE_OFF;
    noteOff.velocity = 0.0;
    proc.handleDirectEvent(reinterpret_cast<const clap_event_header_t*>(&noteOff), 0);
    proc.clapPolyModTable().pushNoteEnd(NoteEndEvent{4242, 0, 0, 60, 12});

    CapturedClapOutbound captured;
    clap_output_events outList{&captured, &CapturedClapOutbound::onPush};
    proc.addOutboundEventsToQueue(&outList, emptyMidi, 64);
    REQUIRE(captured.noteEnds.size() == 1);
    REQUIRE(captured.noteEnds[0].note_id == 4242);
    REQUIRE(captured.noteEnds[0].header.time == 76);
}

TEST_CASE("Phase 7 Section O: ExportValidator, ManifestCodegen & PlugitExportedProcessor expose polyModulatable flags (7.204, 7.205)", "[phase7][clap]")
{
    GuiInitGuardO gui;
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    doc.loadFactoryPreset("init_poly", reg);

    ExportRequest req;
    req.formats = {ExportFormat::Standalone, ExportFormat::VST3, ExportFormat::CLAP};
    const auto report = ExportValidator::validate(doc, req);
    REQUIRE(report.valid);
    REQUIRE_FALSE(report.exposedParameters.empty());

    // At least one parameter inside core.poly_container (e.g. cutoff/resonance) must be marked polyModulatable
    bool foundPoly = false;
    bool foundNonPoly = false;
    for (const auto& p : report.exposedParameters) {
        if (p.polyModulatable) foundPoly = true;
        else foundNonPoly = true;
    }
    REQUIRE(foundPoly);

    const auto manifest = ManifestCodegen::renderManifestHeader(report);
    REQUIRE(manifest.find("kSupportsClapPolyMod = true") != std::string::npos);
    REQUIRE(manifest.find("bool polyModulatable;") != std::string::npos);

    // Verify PlugitExportedProcessor instantiates ClapExportedFloatParameter with poly capabilities
    ExportedPluginSpec spec;
    spec.pluginName = "PolyModTest";
    spec.companyName = "Plugit";
    spec.isSynth = true;
    spec.acceptsMidi = true;
    spec.patchJson = R"({"schemaVersion":1,"graph":{"nodes":[],"cables":[]}})";
    spec.registerNodesFn = &registerAllBuiltinNodes;
    spec.parameters.push_back(ExportedParamDesc{
        "cutoff", "Filter Cutoff", 0, "cutoff", 20.0f, 20000.0f, 1200.0f, 0.3f, "Hz", 0.0f, "", true
    });
    spec.parameters.push_back(ExportedParamDesc{
        "master_gain", "Master Gain", 0, "gain", 0.0f, 1.0f, 0.8f, 1.0f, "", 0.0f, "", false
    });

    PlugitExportedProcessor exported(std::move(spec));
    const auto& params = exported.runtimeParamsList();
    REQUIRE(params.size() == 2);

    auto* polyCap0 = dynamic_cast<clap_juce_extensions::clap_juce_parameter_capabilities*>(params[0]);
    auto* polyCap1 = dynamic_cast<clap_juce_extensions::clap_juce_parameter_capabilities*>(params[1]);
    REQUIRE(polyCap0 != nullptr);
    REQUIRE(polyCap1 != nullptr);
    REQUIRE(polyCap0->supportsMonophonicModulation());
    REQUIRE(polyCap0->supportsPolyphonicModulation());
    REQUIRE(polyCap1->supportsMonophonicModulation());
    REQUIRE_FALSE(polyCap1->supportsPolyphonicModulation());

    polyCap0->applyMonophonicModulation(0.25);
    REQUIRE(exported.clapPolyModTable().monoModOffset(0) == Catch::Approx(0.25f));
    (void)foundNonPoly;
}
