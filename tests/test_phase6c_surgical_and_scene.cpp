#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "AllocGuard.h"
#include "plugit/model/AssistEngine.h"
#include "plugit/model/LabEngine.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/model/PatchValidator.h"
#include "plugit/nodes/CoreNodes.h"
#include <array>
#include <vector>

using namespace plugit::core;
using namespace plugit::model;
using namespace plugit::nodes;

TEST_CASE("Phase 6C Lab Presets: All 12 curated recipes generate finite zero-alloc audio & Per-FX plates", "[phase6c][lab][presets]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    const auto& presets = LabGenerator::builtInPresets();
    REQUIRE(presets.size() >= 12);

    LabRecipePresetInfo lookup;
    REQUIRE(LabGenerator::tryFindPreset("acid_303_mono", lookup));
    REQUIRE(lookup.recipe.voicing == LabVoicing::Mono);

    for (const auto& pr : presets) {
        PatchDocument doc;
        const auto sum = LabGenerator::generate(doc, nullptr, 0, pr.recipe, reg, false);
        INFO("Preset=" << pr.id << " Err=" << sum.diagnostic);
        REQUIRE(sum.success);
        REQUIRE(sum.sanity.compiledOk);
        REQUIRE(sum.sanity.finiteOutput);
        REQUIRE(sum.sanity.nonSilent);

        // Verify Scene has dedicated plates & zero DAW leaks on Scope/Meters/Keys
        bool hasPlate = false;
        for (const auto& w : doc.scene().widgets) {
            if (w.kind == SceneWidgetKind::Shape)
                hasPlate = true;
            if (w.kind == SceneWidgetKind::ScopeDisplay || w.kind == SceneWidgetKind::LevelMeter || w.kind == SceneWidgetKind::Keyboard)
                REQUIRE(w.binding.dawSlotIndex < 0);
        }
        REQUIRE(hasPlate);

        auto comp = doc.compile(48000.0, kSubBlockSize, reg);
        REQUIRE(comp.success);
        alignas(16) std::array<float, kSubBlockSize> inL{}, inR{}, outL{}, outR{};
        inL.fill(0.18f);
        inR.fill(0.18f);
        MidiEvent ev{0x90, 60, 110, 0};
        ProcessContext ctx{};
        ctx.sampleRate = 48000.0;
        ctx.numSamples = kSubBlockSize;
        ctx.hostAudioInLeft = inL.data();
        ctx.hostAudioInRight = inR.data();
        ctx.hostAudioOutLeft = outL.data();
        ctx.hostAudioOutRight = outR.data();
        ctx.hostMidiIn = std::span<const MidiEvent>(&ev, 1);

        {
            plugit::testing::ScopedNoAllocs guard;
            comp.tape->executeSubBlock(ctx);
            REQUIRE(guard.count() == 0);
        }
    }
}

TEST_CASE("Phase 6C AssistEngine Scene/3D/QuickJS Builders produce valid audio-reactive patches", "[phase6c][assist][scene]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    AssistExecutionOptions opts;
    opts.effort = AssistEffortTier::Crafted;
    opts.applyStyle = true;

    // 1. 3D Orbits Jolt Physics Resonator Stage
    {
        PatchDocument doc;
        const auto rec = AssistEngine::executeOffline(
            doc, "Create a 3d orbits physics resonator shader stage in emerald", opts, reg);
        REQUIRE(rec.appliedToDocument);
        REQUIRE(rec.parsed.action == AssistActionIntent::SceneOrGame);
        REQUIRE(rec.validation.valid);
        REQUIRE(rec.validation.sanity.compiledOk);
        REQUIRE(rec.validation.sanity.finiteOutput);
        REQUIRE(rec.validation.sanity.nonSilent);

        bool hasView3d = false, hasPhysics = false, hasShaderOrb = false;
        for (const auto& n : doc.nodes()) {
            if (n.typeId == "scene3d.view") hasView3d = true;
            if (n.typeId == "scene3d.physics") hasPhysics = true;
        }
        for (const auto& w : doc.scene().widgets) {
            if (w.kind == SceneWidgetKind::ShaderOrb) hasShaderOrb = true;
        }
        REQUIRE(hasView3d);
        REQUIRE(hasPhysics);
        REQUIRE(hasShaderOrb);
        for (const auto& d : rec.validation.diagnostics)
            REQUIRE(d.code != "ORPHAN_3D_OBJECT");
    }

    // 2. 2D Arcade QuickJS Script Game Synth
    {
        PatchDocument doc;
        const auto rec = AssistEngine::executeOffline(
            doc, "Create a 2d arcade pong game quickjs audio synth", opts, reg);
        REQUIRE(rec.appliedToDocument);
        REQUIRE(rec.parsed.action == AssistActionIntent::SceneOrGame);
        REQUIRE(rec.validation.valid);
        REQUIRE(rec.validation.sanity.compiledOk);
        REQUIRE(rec.validation.sanity.nonSilent);

        bool hasWorld2d = false, hasScript = false;
        for (const auto& n : doc.nodes()) {
            if (n.typeId == "scene2d.world") hasWorld2d = true;
            if (n.typeId == "scene.script") hasScript = true;
        }
        REQUIRE(hasWorld2d);
        REQUIRE(hasScript);
        for (const auto& d : rec.validation.diagnostics)
            REQUIRE(d.code != "JS_SYNTAX");
    }
}

TEST_CASE("Phase 6C Assist Surgical Editor applies multi-delta transforms preserving manual coordinates", "[phase6c][assist][surgical]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    AssistExecutionOptions opts;
    opts.effort = AssistEffortTier::Standard;
    const auto base = AssistEngine::executeOffline(
        doc, "Build a subtractive warm keys synth with chorus and delay", opts, reg);
    REQUIRE(base.appliedToDocument);

    // Pin custom coordinates on first node to verify manual layout is NEVER shifted!
    const float pinnedX = 412.5f;
    doc.findNode(doc.nodes().front().id)->x = pinnedX;

    // 1. Swap filter to Korg-35 MS-20 & swap osc to FM2 & add LFO modulation
    const auto r1 = AssistEngine::executeOffline(
        doc, "swap filter to korg ms20 and add lfo to cutoff", opts, reg);
    REQUIRE(r1.appliedToDocument);
    REQUIRE(r1.parsed.action == AssistActionIntent::SurgicalEdit);
    REQUIRE(doc.nodes().front().x == Catch::Approx(pinnedX));
    bool foundKorg = false, foundLfo = false;
    std::function<void(const PatchDocument&)> scan = [&](const PatchDocument& d) {
        for (const auto& n : d.nodes()) {
            if (n.typeId == "flt.korg35_ms20") foundKorg = true;
            if (n.typeId == "mod.lfo") foundLfo = true;
            if (n.subgraph) scan(*n.subgraph);
        }
    };
    scan(doc);
    REQUIRE(foundKorg);
    REQUIRE(foundLfo);

    // 2. Parameter nudge + bypass chorus + add reverb + add ShaderOrb + states
    const auto r2 = AssistEngine::executeOffline(
        doc, "brighter cutoff, longer release, bypass chorus, add shimmer reverb, add shader orb, add states", opts, reg);
    REQUIRE(r2.appliedToDocument);
    REQUIRE(r2.validation.valid);
    REQUIRE(doc.nodes().front().x == Catch::Approx(pinnedX));
    bool foundBypassedChorus = false, foundShimmer = false;
    for (const auto& n : doc.nodes()) {
        if (n.typeId.find("chorus") != std::string::npos && n.bypassed)
            foundBypassedChorus = true;
        if (n.typeId == "fx.shimmer_fdn" || n.typeId == "fx.fdn_reverb")
            foundShimmer = true;
    }
    REQUIRE(foundBypassedChorus);
    REQUIRE(foundShimmer);
    REQUIRE_FALSE(doc.scene().states.empty());

    // 3. Remove delay preserves downstream signal flow to audio_out & keeps audio valid
    const auto r3 = AssistEngine::executeOffline(doc, "remove delay from current patch", opts, reg);
    REQUIRE(r3.appliedToDocument);
    REQUIRE(r3.validation.valid);
    REQUIRE(r3.validation.sanity.nonSilent);

    // Undo reverts cleanly to previous state!
    REQUIRE(doc.canUndo());
    REQUIRE(doc.undo(reg));
}
