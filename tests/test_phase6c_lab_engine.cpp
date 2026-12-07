#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "AllocGuard.h"
#include "plugit/model/LabEngine.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include <array>
#include <cmath>
#include <vector>

using namespace plugit::core;
using namespace plugit::model;
using namespace plugit::nodes;

TEST_CASE("Phase 6C Lab: 100-seed x Complexity combinatorial fuzz sweep generates finite zero-alloc synths & FX", "[phase6c][lab][fuzz]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    const auto& flavours = LabGenerator::availableInstrumentFlavours();
    const auto& fxTags = LabGenerator::availableFxTags();

    for (uint32_t seed = 1; seed <= 100; ++seed) {
        PatchDocument doc;
        LabRecipe r;
        r.mode = (seed % 3 == 0) ? LabMode::FxChain : LabMode::Instrument;
        r.source = static_cast<LabSourceType>(seed % 7);
        r.voicing = static_cast<LabVoicing>(seed % 3);
        r.glide = static_cast<LabGlideChoice>(seed % 3);
        r.instrumentComplexity = static_cast<int>(1 + ((seed * 17u) % 100u));
        r.fxComplexity = static_cast<int>(1 + ((seed * 23u) % 100u));
        r.creativity = static_cast<int>(1 + ((seed * 31u) % 100u));
        r.panelTheme = (seed % 2 == 0) ? LabPanelTheme::Night : LabPanelTheme::Day;
        r.seed = seed * 101u;
        r.instrumentFlavourTags = {flavours[seed % flavours.size()]};
        r.fxTags = {fxTags[seed % fxTags.size()], fxTags[(seed + 3) % fxTags.size()]};

        const auto sum = LabGenerator::generate(doc, nullptr, 0, r, reg, false);
        INFO("Seed=" << seed << " Mode=" << (int)r.mode << " Source=" << (int)r.source << " Err=" << sum.diagnostic);
        REQUIRE(sum.success);
        REQUIRE(sum.sanity.compiledOk);
        REQUIRE(sum.sanity.finiteOutput);
        REQUIRE(sum.sanity.withinBounds);
        REQUIRE(sum.sanity.nonSilent);
        REQUIRE(sum.nodesCreated >= 4);

        // Zero-alloc audio thread verification on generated tape
        auto comp = doc.compile(48000.0, kSubBlockSize, reg);
        REQUIRE(comp.success);
        alignas(16) std::array<float, kSubBlockSize> inL{}, inR{}, outL{}, outR{};
        inL.fill(0.15f);
        inR.fill(0.15f);
        MidiEvent ev{0x90, 60, 100, 0};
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

TEST_CASE("Phase 6C Lab: Mono voicing, DAW exposure rules, Atomic Undo, Row Locks, Subgraph Replace & Regenerate Panel", "[phase6c][lab][rules]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    LabRecipe r;
    r.mode = LabMode::Instrument;
    r.voicing = LabVoicing::Mono;
    r.voices = LabVoicesChoice::V16;
    r.glide = LabGlideChoice::On;
    r.source = LabSourceType::Subtractive;
    r.instrumentFlavourTags = {"Warm"};
    r.seed = 4242;
    REQUIRE_FALSE(r.effectiveVoicesControlEnabled());

    const auto sum = LabGenerator::generate(doc, nullptr, 0, r, reg, true);
    REQUIRE(sum.success);
    REQUIRE(sum.resolvedVoices == 1);
    REQUIRE(sum.resolvedGlide);
    REQUIRE(sum.generatedName == "Warm Glide · Subtractive");
    REQUIRE(doc.scene().panelLocked);
    REQUIRE(sum.dawExposedKnobs >= 4);

    // Displays & Keyboard MUST remain unexposed while Knobs have Expose to DAW = On (Spec 6.70)
    bool sawKb = false, sawScope = false;
    for (const auto& w : doc.scene().widgets) {
        if (w.kind == SceneWidgetKind::Keyboard) { sawKb = true; REQUIRE(w.binding.dawSlotIndex == -1); }
        if (w.kind == SceneWidgetKind::ScopeDisplay || w.kind == SceneWidgetKind::LevelMeter) {
            sawScope = true;
            REQUIRE(w.binding.dawSlotIndex == -1);
        }
        if (w.kind == SceneWidgetKind::RotaryKnob) {
            REQUIRE(w.binding.dawSlotIndex >= 0);
        }
    }
    REQUIRE(sawKb);
    REQUIRE(sawScope);

    // Regenerate Panel preserves ADSR/voice params and Keyboard (Spec 6.70)
    r.panelTheme = LabPanelTheme::Day;
    r.seed = 9999;
    const auto regen = LabGenerator::regenerateFrontPanelOnly(doc, r, reg, true);
    REQUIRE(regen.success);
    REQUIRE(doc.scene().skin == SceneSkinPreset::GlassLight);
    bool stillHasKb = false;
    for (const auto& w : doc.scene().widgets)
        if (w.kind == SceneWidgetKind::Keyboard) stillHasKb = true;
    REQUIRE(stillHasKb);

    // Single-step Atomic Undo reverses generation cleanly
    REQUIRE(doc.canUndo());
    REQUIRE(doc.undo(reg));
    REQUIRE(doc.scene().skin != SceneSkinPreset::GlassLight);

    // Row Lock respects locked param across Lab regeneration (Spec 6.71)
    uint64_t outId = 0;
    for (const auto& n : doc.nodes()) {
        if (n.typeId == "core.audio_out") { outId = n.id; break; }
    }
    REQUIRE(outId != 0);
    doc.setNodeParam(outId, "gain", 0.42f, false);
    doc.toggleParamLock(outId, "gain", false);

    LabRecipe fxWrap;
    fxWrap.mode = LabMode::FxChain;
    fxWrap.createNewPatch = true;
    fxWrap.wrapFxInSubgraph = true;
    fxWrap.fxTags = {}; // Empty falls back to Tone + Space (6.68)
    const auto fxSum = LabGenerator::generate(doc, nullptr, 0, fxWrap, reg, true);
    REQUIRE(fxSum.success);
    bool hasSubgraph = false, hasDryWet = false;
    for (const auto& n : doc.nodes()) {
        if (n.typeId == "mod.subgraph" && n.subgraph) hasSubgraph = true;
        if (n.typeId == "core.audio_out") {
            REQUIRE(n.params.at("gain") == Catch::Approx(0.42f));
        }
    }
    for (const auto& n : doc.nodes()) {
        if (n.subgraph) {
            for (const auto& sn : n.subgraph->nodes())
                if (sn.typeId == "util.xfade") hasDryWet = true;
        }
    }
    REQUIRE(hasSubgraph);
    REQUIRE(hasDryWet);
}
