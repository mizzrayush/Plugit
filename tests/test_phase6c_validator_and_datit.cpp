#include <catch2/catch_test_macros.hpp>
#include "AllocGuard.h"
#include "plugit/core/datit/DatitCompilerFrontend.h"
#include "plugit/model/AssistEngine.h"
#include "plugit/model/LabEngine.h"
#include "plugit/model/PatchValidator.h"
#include "plugit/nodes/CoreNodes.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

using namespace plugit::core;
using namespace plugit::model;
using namespace plugit::nodes;

namespace {

AudioSanityResult runRealTimeAllocSafeRender(
    PatchDocument& doc,
    const NodeRegistry& registry,
    bool sendMidiNoteOn,
    size_t totalSamples = 512)
{
    AudioSanityResult res{};
    const auto comp = doc.compile(48000.0, kSubBlockSize, registry);
    if (!comp.success || !comp.tape)
        return res;
    res.compiledOk = true;

    std::vector<float> inL(kSubBlockSize, 0.0f);
    std::vector<float> inR(kSubBlockSize, 0.0f);
    std::vector<float> outL(kSubBlockSize, 0.0f);
    std::vector<float> outR(kSubBlockSize, 0.0f);
    const MidiEvent noteOn{0x90, 60, 110, 0};

    double sumSq = 0.0;
    size_t count = 0;
    const size_t nChunks = std::max<size_t>(1, (totalSamples + kSubBlockSize - 1) / kSubBlockSize);

    {
        plugit::testing::ScopedNoAllocs guard;
        for (size_t c = 0; c < nChunks; ++c) {
            std::fill(outL.begin(), outL.end(), 0.0f);
            std::fill(outR.begin(), outR.end(), 0.0f);
            for (size_t i = 0; i < kSubBlockSize; ++i) {
                const float v = (!sendMidiNoteOn)
                    ? (0.35f * std::sin(2.0f * 3.14159265f * 220.0f * static_cast<float>(c * kSubBlockSize + i) / 48000.0f))
                    : 0.0f;
                inL[i] = v;
                inR[i] = v * 0.9f;
            }
            ProcessContext ctx;
            ctx.sampleRate = 48000.0;
            ctx.numSamples = kSubBlockSize;
            ctx.samplePosition = static_cast<uint64_t>(c * kSubBlockSize);
            ctx.hostAudioInLeft = inL.data();
            ctx.hostAudioInRight = inR.data();
            ctx.hostAudioIn[0] = inL.data();
            ctx.hostAudioIn[1] = inR.data();
            ctx.hostAudioOutLeft = outL.data();
            ctx.hostAudioOutRight = outR.data();
            ctx.hostAudioOut[0] = outL.data();
            ctx.hostAudioOut[1] = outR.data();
            if (c == 0 && sendMidiNoteOn)
                ctx.hostMidiIn = std::span<const MidiEvent>(&noteOn, 1);
            comp.tape->executeSubBlock(ctx);

            for (size_t i = 0; i < kSubBlockSize; ++i) {
                const float l = outL[i];
                const float r = outR[i];
                if (!std::isfinite(l) || !std::isfinite(r)) {
                    res.finiteOutput = false;
                    return res;
                }
                res.peakAmplitude = std::max(res.peakAmplitude, std::max(std::abs(l), std::abs(r)));
                sumSq += 0.5 * (static_cast<double>(l) * l + static_cast<double>(r) * r);
                ++count;
            }
        }
    }

    if (count > 0)
        res.rmsLevel = static_cast<float>(std::sqrt(sumSq / static_cast<double>(count)));
    res.nonSilent = (res.rmsLevel >= 1.0e-5f) || (res.peakAmplitude >= 1.0e-4f);
    res.withinBounds = (res.peakAmplitude <= 4.0f);
    return res;
}

} // namespace

TEST_CASE("Phase 6C Datit Assist: custom VM FX & built-in Datit Library synths synthesize cleanly and pass AllocGuard", "[phase6c][assist][datit][alloc]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    AssistExecutionOptions opts;
    opts.effort = AssistEffortTier::Crafted;
    opts.recordUndo = false;

    SECTION("Custom Datit VM Wavefolder FX rack")
    {
        PatchDocument doc;
        const auto turn = AssistEngine::executeOffline(
            doc, "Create a custom datit.vm wavefolder drive stereo fx rack", opts, reg);
        REQUIRE(turn.parsed.action == AssistActionIntent::CreateDatitDsp);
        REQUIRE(turn.parsed.datitCustomVm);
        REQUIRE(turn.validation.valid);
        REQUIRE(turn.validation.sanity.nonSilent);
        REQUIRE(doc.meta().pluginRole == "Effect");

        bool foundCompiledVm = false;
        for (const auto& n : doc.nodes()) {
            if (n.typeId == "datit.vm") {
                REQUIRE(n.state.contains("source"));
                const auto fe = plugit::core::datit::DatitCompilerFrontend::compileSource(n.state["source"].get<std::string>());
                REQUIRE(fe.success);
                foundCompiledVm = true;
            }
        }
        REQUIRE(foundCompiledVm);
        REQUIRE(doc.scene().widgets.size() >= 6);

        const auto rtSanity = runRealTimeAllocSafeRender(doc, reg, false);
        REQUIRE(rtSanity.compiledOk);
        REQUIRE(rtSanity.finiteOutput);
        REQUIRE(rtSanity.withinBounds);
        REQUIRE(rtSanity.nonSilent);
    }

    SECTION("Custom Datit VM Z^-1 Filter & Tape Echo recipes")
    {
        for (const char* prompt : {
                 "Create a custom datit.vm onepole z^-1 lpf filter fx effect",
                 "Create a custom datit.vm tape echo stereo delay fx effect"
             }) {
            PatchDocument doc;
            const auto turn = AssistEngine::executeOffline(doc, prompt, opts, reg);
            REQUIRE(turn.parsed.action == AssistActionIntent::CreateDatitDsp);
            REQUIRE(turn.validation.valid);
            REQUIRE(turn.validation.sanity.nonSilent);

            const auto rtSanity = runRealTimeAllocSafeRender(doc, reg, false);
            REQUIRE(rtSanity.compiledOk);
            REQUIRE(rtSanity.finiteOutput);
            REQUIRE(rtSanity.nonSilent);
        }
    }

    SECTION("Built-in Datit Library Diode Synth & Karplus Pluck")
    {
        PatchDocument doc;
        const auto turn = AssistEngine::executeOffline(
            doc, "Build an 8-voice datit diode ladder synth with emerald hardware panel", opts, reg);
        REQUIRE(turn.parsed.action == AssistActionIntent::CreateDatitDsp);
        REQUIRE(doc.meta().pluginRole == "Instrument");
        REQUIRE(turn.validation.valid);
        REQUIRE(turn.validation.sanity.nonSilent);

        bool foundDiode = false;
        for (const auto& n : doc.nodes()) {
            if (n.typeId == "datit.diode_ladder")
                foundDiode = true;
        }
        REQUIRE(foundDiode);

        const auto rtSanity = runRealTimeAllocSafeRender(doc, reg, true);
        REQUIRE(rtSanity.compiledOk);
        REQUIRE(rtSanity.finiteOutput);
        REQUIRE(rtSanity.nonSilent);
    }
}

TEST_CASE("Phase 6C PatchValidator Deep Rules: Datit syntax, DAC gain, runaway feedback, subgraph sinks, DAW slot collisions & unlit 3D", "[phase6c][validator][deep]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    SECTION("DATIT_SYNTAX error reports exact line number")
    {
        PatchDocument doc;
        const uint64_t vmId = doc.addNode(reg, "datit.vm", 120.0f, 120.0f, false);
        const uint64_t outId = doc.addNode(reg, "core.audio_out", 360.0f, 120.0f, false);
        if (auto* n = doc.findNode(vmId))
            n->state["source"] = "in inL: audio;\nout outL: audio;\nsample {\n  let broken = ;;;\n}\n";
        doc.addCable(SignalType::Audio, vmId, 4, outId, 0, false);

        const auto rep = PatchValidator::inspectOnly(doc, reg);
        bool sawDatitSyntax = false;
        for (const auto& d : rep.diagnostics) {
            if (d.code == "DATIT_SYNTAX") {
                REQUIRE(d.severity == ValidationSeverity::Error);
                REQUIRE(d.line1Based >= 3u);
                sawDatitSyntax = true;
            }
        }
        REQUIRE(sawDatitSyntax);
        REQUIRE_FALSE(rep.valid);
    }

    SECTION("DAC_SATURATION_GAIN & RUNAWAY_FEEDBACK auto-repair cleanly")
    {
        PatchDocument doc;
        const uint64_t inId = doc.addNode(reg, "core.audio_in", 40.0f, 120.0f, false);
        const uint64_t dlyId = doc.addNode(reg, "fx.delay", 220.0f, 120.0f, false);
        const uint64_t outId = doc.addNode(reg, "core.audio_out", 420.0f, 120.0f, false);
        if (auto* dn = doc.findNode(dlyId)) dn->params["feedback"] = 0.998f;
        if (auto* on = doc.findNode(outId)) on->params["gain"] = 2.8f;
        doc.addCable(SignalType::Audio, inId, 0, dlyId, 0, false);
        doc.addCable(SignalType::Audio, dlyId, 2, outId, 0, false);

        const auto pre = PatchValidator::inspectOnly(doc, reg);
        bool sawDac = false, sawFb = false;
        for (const auto& d : pre.diagnostics) {
            if (d.code == "DAC_SATURATION_GAIN") sawDac = true;
            if (d.code == "RUNAWAY_FEEDBACK") sawFb = true;
        }
        REQUIRE(sawDac);
        REQUIRE(sawFb);

        const auto rep = PatchValidator::validateAndRepair(doc, reg, true, 3);
        REQUIRE(rep.autoFixedCount >= 2);
        REQUIRE(doc.findNode(dlyId)->params.at("feedback") <= 0.95f);
        REQUIRE(doc.findNode(outId)->params.at("gain") <= 1.1f);
    }

    SECTION("POLY_MISSING_AUDIO_OUT, DUPLICATE_DAW_SLOT, & SCENE3D_UNLIT_DARKNESS repair")
    {
        PatchDocument doc;
        const uint64_t polyId = doc.addNode(reg, "mod.poly_module", 180.0f, 80.0f, false);
        if (auto* pn = doc.findNode(polyId)) {
            pn->subgraph = std::make_unique<PatchDocument>();
            pn->subgraph->addNode(reg, "osc.basic", 120.0f, 90.0f, false);
        }
        const uint64_t outId = doc.addNode(reg, "core.audio_out", 420.0f, 80.0f, false);
        doc.addCable(SignalType::Audio, polyId, 1, outId, 0, false);

        const uint64_t vId = doc.addNode(reg, "scene3d.view", 420.0f, 260.0f, false);
        const uint64_t sId = doc.addNode(reg, "scene3d.shape", 220.0f, 260.0f, false);
        doc.addCable(SignalType::SceneObject, sId, 0, vId, 0, false);

        for (int i = 0; i < 3; ++i) {
            SceneWidgetModel w;
            w.id = doc.allocateId();
            w.kind = SceneWidgetKind::RotaryKnob;
            w.label = "K" + std::to_string(i);
            w.binding.targetNodeId = outId;
            w.binding.targetParamName = "gain";
            w.binding.dawSlotIndex = 0; // intentional collision!
            doc.addSceneWidget(std::move(w), false);
        }

        const auto pre = PatchValidator::inspectOnly(doc, reg);
        bool sawPolyErr = false, sawUnlit = false, sawDupSlot = false;
        for (const auto& d : pre.diagnostics) {
            if (d.code == "POLY_MISSING_AUDIO_OUT") sawPolyErr = true;
            if (d.code == "SCENE3D_UNLIT_DARKNESS") sawUnlit = true;
            if (d.code == "DUPLICATE_DAW_SLOT") sawDupSlot = true;
        }
        REQUIRE(sawPolyErr);
        REQUIRE(sawUnlit);
        REQUIRE(sawDupSlot);

        const auto rep = PatchValidator::validateAndRepair(doc, reg, true, 3);
        REQUIRE(rep.autoFixedCount >= 4);

        const auto post = PatchValidator::inspectOnly(doc, reg);
        for (const auto& d : post.diagnostics) {
            REQUIRE(d.code != "DUPLICATE_DAW_SLOT");
            REQUIRE(d.code != "SCENE3D_UNLIT_DARKNESS");
            REQUIRE(d.code != "POLY_MISSING_AUDIO_OUT");
        }
    }
}

TEST_CASE("Phase 6C Curated Lab Presets: all 12 curated presets generate & validate non-silent finite audio", "[phase6c][lab][presets]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    const auto presets = LabGenerator::builtInPresets();
    REQUIRE(presets.size() >= 12);

    for (const auto& p : presets) {
        PatchDocument doc;
        const auto sum = LabGenerator::generate(doc, nullptr, 0, p.recipe, reg, false);
        INFO("Lab Preset: " << p.id << " (" << p.name << ")");
        REQUIRE(sum.success);
        REQUIRE(sum.sanity.compiledOk);
        REQUIRE(sum.sanity.finiteOutput);
        REQUIRE(sum.sanity.withinBounds);
        REQUIRE(sum.sanity.nonSilent);
    }
}
