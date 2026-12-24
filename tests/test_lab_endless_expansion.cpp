#include <catch2/catch_test_macros.hpp>
#include "AllocGuard.h"
#include "plugit/model/LabEngine.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include <array>
#include <cmath>
#include <string>
#include <vector>

using namespace plugit::core;
using namespace plugit::model;
using namespace plugit::nodes;

namespace {

bool hasNodeTypeRecursive(const PatchDocument& doc, std::string_view typeId)
{
    for (const auto& n : doc.nodes()) {
        if (n.typeId == typeId) return true;
        if (n.subgraph && hasNodeTypeRecursive(*n.subgraph, typeId)) return true;
    }
    return false;
}

bool hasOverlappingInteractiveWidgets(const SceneModel& sc)
{
    for (size_t i = 0; i < sc.widgets.size(); ++i) {
        if (sc.widgets[i].kind == SceneWidgetKind::Shape || sc.widgets[i].kind == SceneWidgetKind::Label)
            continue;
        for (size_t j = i + 1; j < sc.widgets.size(); ++j) {
            if (sc.widgets[j].kind == SceneWidgetKind::Shape || sc.widgets[j].kind == SceneWidgetKind::Label)
                continue;
            const bool ox = sc.widgets[i].x < sc.widgets[j].x + sc.widgets[j].w - 1.0f
                         && sc.widgets[i].x + sc.widgets[i].w > sc.widgets[j].x + 1.0f;
            const bool oy = sc.widgets[i].y < sc.widgets[j].y + sc.widgets[j].h - 1.0f
                         && sc.widgets[i].y + sc.widgets[i].h > sc.widgets[j].y + 1.0f;
            if (ox && oy)
                return true;
        }
    }
    return false;
}

} // namespace

TEST_CASE("Lab Endless: all 7 modes generate finite zero-alloc patches across multiple seeds", "[lab][endless]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    constexpr LabMode kModes[] = {
        LabMode::Instrument, LabMode::FxChain, LabMode::DrumKit,
        LabMode::MidiFx, LabMode::Granular, LabMode::Mastering, LabMode::ZdfPhysical
    };

    for (LabMode mode : kModes) {
        for (uint32_t s = 1; s <= 4; ++s) {
            PatchDocument doc;
            LabRecipe r;
            r.mode = mode;
            r.seed = s * 733u + static_cast<uint32_t>(mode) * 19u;
            r.instrumentComplexity = (s % 2 == 0) ? 78 : 42;
            r.fxComplexity = (s % 2 == 0) ? 72 : 45;
            r.creativity = 60;
            r.instrumentFlavourTags = {"Warm", "Bright"};
            r.fxTags = {"Drive", "Space"};
            r.autoPlayClock = (mode == LabMode::DrumKit);

            const auto sum = LabGenerator::generate(doc, nullptr, 0, r, reg, false);
            INFO("Mode=" << static_cast<int>(mode) << " Seed=" << r.seed << " Err=" << sum.diagnostic);
            REQUIRE(sum.success);
            REQUIRE(sum.sanity.compiledOk);
            REQUIRE(sum.sanity.finiteOutput);
            REQUIRE(sum.sanity.withinBounds);
            REQUIRE(sum.sanity.nonSilent);
            REQUIRE_FALSE(hasOverlappingInteractiveWidgets(doc.scene()));

            if (mode == LabMode::MidiFx)
                REQUIRE(hasNodeTypeRecursive(doc, "core.midi_out"));
            if (mode == LabMode::Mastering)
                REQUIRE(hasNodeTypeRecursive(doc, "fx.brickwall_limiter"));

            auto comp = doc.compile(48000.0, kSubBlockSize, reg);
            REQUIRE(comp.success);
            alignas(16) std::array<float, kSubBlockSize> inL{}, inR{}, outL{}, outR{};
            inL.fill(0.18f);
            inR.fill(0.18f);
            MidiEvent ev{0x90, 60, 108, 0};
            ProcessContext ctx{};
            ctx.sampleRate = 48000.0;
            ctx.numSamples = kSubBlockSize;
            ctx.isPlaying = true;
            ctx.bpm = 120.0;
            ctx.hostAudioInLeft = inL.data();
            ctx.hostAudioInRight = inR.data();
            ctx.hostAudioOutLeft = outL.data();
            ctx.hostAudioOutRight = outR.data();
            ctx.hostMidiIn = std::span<const MidiEvent>(&ev, 1);

            plugit::testing::ScopedNoAllocs guard;
            comp.tape->executeSubBlock(ctx);
            REQUIRE(guard.count() == 0);
        }
    }
}

TEST_CASE("Lab Endless: all 22 built-in presets compile & pass acoustic sanity", "[lab][endless][presets]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    const auto& presets = LabGenerator::builtInPresets();
    REQUIRE(presets.size() >= 22u);

    for (const auto& p : presets) {
        PatchDocument doc;
        const auto sum = LabGenerator::generate(doc, nullptr, 0, p.recipe, reg, false);
        INFO("Preset=" << p.id << " Err=" << sum.diagnostic);
        REQUIRE(sum.success);
        REQUIRE(sum.sanity.finiteOutput);
        REQUIRE(sum.sanity.nonSilent);
    }
}

TEST_CASE("Lab Endless: 128 voices, explicit filter/mod/layer modes & multi-tag blending", "[lab][endless][dsp]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    // V128 polyphony
    {
        PatchDocument doc;
        LabRecipe r;
        r.mode = LabMode::Instrument;
        r.voicing = LabVoicing::Poly;
        r.voices = LabVoicesChoice::V128;
        r.filterFamily = LabFilterFamily::Korg35;
        r.modSource = LabModSource::StepLfo16;
        r.layerMode = LabLayerMode::HybridFmSub;
        r.instrumentFlavourTags = {"Warm", "Dirty", "Sub"};
        r.blendFlavourTags = true;
        r.seed = 5555;
        const auto sum = LabGenerator::generate(doc, nullptr, 0, r, reg, false);
        REQUIRE(sum.success);
        REQUIRE(sum.resolvedVoices == 128u);
        REQUIRE(hasNodeTypeRecursive(doc, "flt.korg35_ms20"));
        REQUIRE(hasNodeTypeRecursive(doc, "mod.step_lfo16"));
        REQUIRE(hasNodeTypeRecursive(doc, "osc.sub"));
        REQUIRE(hasNodeTypeRecursive(doc, "osc.fm2"));
    }

    // Oberheim SEM + Sample & Hold + DualDetuned
    {
        PatchDocument doc;
        LabRecipe r;
        r.mode = LabMode::Instrument;
        r.voicing = LabVoicing::Poly;
        r.voices = LabVoicesChoice::V64;
        r.filterFamily = LabFilterFamily::OberheimSem;
        r.modSource = LabModSource::SampleHold;
        r.layerMode = LabLayerMode::DualDetuned;
        r.seed = 7777;
        const auto sum = LabGenerator::generate(doc, nullptr, 0, r, reg, false);
        REQUIRE(sum.success);
        REQUIRE(sum.resolvedVoices == 64u);
        REQUIRE(hasNodeTypeRecursive(doc, "flt.oberheim_sem"));
        REQUIRE(hasNodeTypeRecursive(doc, "mod.sample_hold_pro"));
    }
}

TEST_CASE("Lab Endless: section locks & partial rerollSection preserve locked section seeds", "[lab][endless][locks]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    LabRecipe r;
    r.mode = LabMode::Instrument;
    r.seed = 4242;
    r.panelSkin = LabPanelSkinChoice::Rhythm808Analog;
    r.panelLayout = LabPanelLayoutChoice::SplitCockpit;
    const auto base = LabGenerator::generate(doc, nullptr, 0, r, reg, true);
    REQUIRE(base.success);
    r.sectionSeeds = base.sectionSeedsUsed;
    r.sectionLocks.lockOsc = true;
    r.sectionLocks.lockFilter = true;
    r.sectionLocks.lockPanel = true;

    const auto rerolled = LabGenerator::rerollSection(doc, nullptr, 0, r, LabSectionTarget::Fx, reg, true);
    REQUIRE(rerolled.success);
    REQUIRE(rerolled.sectionSeedsUsed.oscSeed == base.sectionSeedsUsed.oscSeed);
    REQUIRE(rerolled.sectionSeedsUsed.filterSeed == base.sectionSeedsUsed.filterSeed);
    REQUIRE(rerolled.sectionSeedsUsed.fxSeed != base.sectionSeedsUsed.fxSeed);
    REQUIRE(doc.scene().skin == SceneSkinPreset::Rhythm808Analog);
    REQUIRE(doc.scene().hasWoodCheeks);
    REQUIRE(doc.canUndo());
}

TEST_CASE("Lab Endless: recipe JSON round-trip and breeding produce valid hybrid patch", "[lab][endless][breed]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    LabRecipe a;
    a.mode = LabMode::Instrument;
    a.architecture = LabVoiceArchitecture::Pad;
    a.voices = LabVoicesChoice::V32;
    a.source = LabSourceType::Wavetable;
    a.filterFamily = LabFilterFamily::OberheimSem;
    a.modSource = LabModSource::Mseg;
    a.layerMode = LabLayerMode::SubLayer;
    a.instrumentFlavourTags = {"Dreamy", "Lush"};
    a.fxTags = {"Motion", "Space"};
    a.explicitFxStageIds = {"fx.comb_chorus", "fx.shimmer_fdn"};
    a.panelSkin = LabPanelSkinChoice::NacrePearl;
    a.panelLayout = LabPanelLayoutChoice::SplitCockpit;
    a.useWebViewSkin = true;
    a.seed = 1001;

    const auto round = LabGenerator::recipeFromJson(LabGenerator::recipeToJson(a));
    REQUIRE(round.mode == a.mode);
    REQUIRE(round.voices == LabVoicesChoice::V32);
    REQUIRE(round.filterFamily == LabFilterFamily::OberheimSem);
    REQUIRE(round.modSource == LabModSource::Mseg);
    REQUIRE(round.layerMode == LabLayerMode::SubLayer);
    REQUIRE(round.panelSkin == LabPanelSkinChoice::NacrePearl);
    REQUIRE(round.panelLayout == LabPanelLayoutChoice::SplitCockpit);
    REQUIRE(round.useWebViewSkin);
    REQUIRE(round.explicitFxStageIds == a.explicitFxStageIds);

    LabRecipe b;
    b.mode = LabMode::Instrument;
    b.architecture = LabVoiceArchitecture::Bass;
    b.voices = LabVoicesChoice::V8;
    b.source = LabSourceType::Fm;
    b.filterFamily = LabFilterFamily::DiodeLadder;
    b.modSource = LabModSource::ChaosLorenz;
    b.instrumentFlavourTags = {"Dirty", "Punchy"};
    b.fxTags = {"Drive", "Dynamics"};
    b.seed = 2002;

    const auto child = LabGenerator::breedRecipes(a, b, 3003);
    REQUIRE(child.seed != a.seed);
    REQUIRE(child.seed != b.seed);
    REQUIRE(child.instrumentFlavourTags.size() >= 2u);

    PatchDocument doc;
    const auto sum = LabGenerator::generate(doc, nullptr, 0, child, reg, false);
    REQUIRE(sum.success);
}

TEST_CASE("Lab Endless: all panel skins, layouts, DynamicEq widget & offline WebView2 skin", "[lab][endless][panel]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    constexpr LabPanelSkinChoice kSkins[] = {
        LabPanelSkinChoice::ObsidianCyan, LabPanelSkinChoice::Rhythm808Analog,
        LabPanelSkinChoice::NacrePearl, LabPanelSkinChoice::GlassLight,
        LabPanelSkinChoice::RadioDeepNavy
    };
    constexpr LabPanelLayoutChoice kLayouts[] = {
        LabPanelLayoutChoice::BoxedRack, LabPanelLayoutChoice::SplitCockpit,
        LabPanelLayoutChoice::FramelessShader, LabPanelLayoutChoice::PixelFlat
    };

    for (auto skin : kSkins) {
        for (auto layout : kLayouts) {
            PatchDocument doc;
            LabRecipe r;
            r.mode = LabMode::Instrument;
            r.panelSkin = skin;
            r.panelLayout = layout;
            r.seed = 4242;
            const auto sum = LabGenerator::generate(doc, nullptr, 0, r, reg, false);
            REQUIRE(sum.success);
            REQUIRE_FALSE(hasOverlappingInteractiveWidgets(doc.scene()));
        }
    }

    // Mastering embeds DynamicEq widget cleanly
    {
        PatchDocument doc;
        LabRecipe r;
        r.mode = LabMode::Mastering;
        r.panelLayout = LabPanelLayoutChoice::SplitCockpit;
        r.fxComplexity = 55;
        r.seed = 1919;
        const auto sum = LabGenerator::generate(doc, nullptr, 0, r, reg, false);
        REQUIRE(sum.success);
        bool sawDynEq = false;
        for (const auto& w : doc.scene().widgets)
            if (w.kind == SceneWidgetKind::DynamicEq) sawDynEq = true;
        REQUIRE(sawDynEq);
        REQUIRE_FALSE(hasOverlappingInteractiveWidgets(doc.scene()));
    }

    // Offline WebView2 HTML/CSS/JS skin has zero external URLs and keeps DAW bindings
    {
        PatchDocument doc;
        LabRecipe r;
        r.mode = LabMode::Instrument;
        r.useWebViewSkin = true;
        r.panelSkin = LabPanelSkinChoice::RadioDeepNavy;
        r.seed = 8181;
        const auto sum = LabGenerator::generate(doc, nullptr, 0, r, reg, false);
        REQUIRE(sum.success);
        REQUIRE(sum.dawExposedKnobs >= 4u);
        REQUIRE(doc.scene().useWebViewUi);
        REQUIRE(doc.scene().webUiJs.find("window.__PLUGIT__") != std::string::npos);
        auto hasExternalUrl = [](const std::string& src) {
            size_t pos = 0;
            while ((pos = src.find("http://", pos)) != std::string::npos) {
                if (src.compare(pos, 26, "http://www.w3.org/2000/svg") != 0)
                    return true;
                pos += 7;
            }
            return src.find("https://") != std::string::npos;
        };
        REQUIRE_FALSE(hasExternalUrl(doc.scene().webUiHtml));
        REQUIRE_FALSE(hasExternalUrl(doc.scene().webUiCss));
        REQUIRE_FALSE(hasExternalUrl(doc.scene().webUiJs));
    }
}
