#include <catch2/catch_test_macros.hpp>
#include "plugit/editor/LabDrawerComponent.h"
#include "plugit/editor/StudioPreferences.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <juce_events/juce_events.h>
#include <juce_gui_basics/juce_gui_basics.h>

using namespace plugit::editor;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::runtime;

namespace {

bool allVisibleFocusableNamed(const juce::Component& root)
{
    for (int i = 0; i < root.getNumChildComponents(); ++i) {
        const auto* ch = root.getChildComponent(i);
        if (!ch || !ch->isVisible()) continue;
        const bool isInteractive = (dynamic_cast<const juce::Button*>(ch) != nullptr)
            || (dynamic_cast<const juce::Slider*>(ch) != nullptr)
            || (dynamic_cast<const juce::ComboBox*>(ch) != nullptr)
            || (dynamic_cast<const juce::TextEditor*>(ch) != nullptr);
        if (isInteractive) {
            const auto* btn = dynamic_cast<const juce::Button*>(ch);
            const bool hasName = ch->getTitle().isNotEmpty()
                || (btn != nullptr && btn->getButtonText().isNotEmpty());
            if (!hasName)
                return false;
        }
        if (!allVisibleFocusableNamed(*ch))
            return false;
    }
    return true;
}

} // namespace

TEST_CASE("Lab Endless UI: all 7 modes across widths have zero overlaps and accessible controls", "[lab][endless][ui]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 64);

    StudioPreferences prefs;
    prefs.suppressDiskSave = true;

    LabDrawerComponent lab(proc, prefs);
    constexpr LabMode kModes[] = {
        LabMode::Instrument, LabMode::FxChain, LabMode::DrumKit,
        LabMode::MidiFx, LabMode::Granular, LabMode::Mastering, LabMode::ZdfPhysical
    };
    constexpr int kWidths[] = {220, 260, 310, 380};

    for (LabMode m : kModes) {
        lab.setLabMode(m);
        for (int w : kWidths) {
            lab.setSize(w, 820);
            INFO("Mode=" << static_cast<int>(m) << " Width=" << w);
            REQUIRE_FALSE(lab.hasOverlappingVisibleChildren());
            REQUIRE(allVisibleFocusableNamed(lab));
        }
    }

    proc.releaseResources();
}

TEST_CASE("Lab Endless UI: user presets, seed history, favorites, breeding & section re-roll", "[lab][endless][ui]")
{
    juce::ScopedJuceInitialiser_GUI guiInit;
    PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 64);

    StudioPreferences prefs;
    prefs.suppressDiskSave = true;

    LabDrawerComponent lab(proc, prefs);
    lab.setSize(300, 820);

    lab.setLabMode(LabMode::Instrument);
    lab.saveCurrentAsUserPreset("My Endless Test Preset");
    REQUIRE(lab.userPresetCount() >= 1u);

    lab.triggerGenerate();
    INFO("diag=" << lab.lastSummary().diagnostic
         << " compiled=" << lab.lastSummary().sanity.compiledOk
         << " finite=" << lab.lastSummary().sanity.finiteOutput
         << " nonSilent=" << lab.lastSummary().sanity.nonSilent
         << " bounds=" << lab.lastSummary().sanity.withinBounds
         << " peak=" << lab.lastSummary().sanity.peakAmplitude
         << " rms=" << lab.lastSummary().sanity.rmsLevel
         << " mode=" << static_cast<int>(lab.currentRecipe().mode)
         << " seed=" << lab.lastSummary().seedUsed);
    REQUIRE(lab.lastSummary().success);
    REQUIRE(lab.seedHistoryCount() >= 1u);

    lab.toggleCurrentSeedFavorite();
    bool sawFav = false;
    for (const auto& e : prefs.labSeedHistory)
        if (e.isFavorite) sawFav = true;
    REQUIRE(sawFav);

    lab.setSectionLock(LabSectionTarget::Osc, true);
    lab.setSectionLock(LabSectionTarget::Panel, true);
    const auto prevOsc = lab.lastSummary().sectionSeedsUsed.oscSeed;
    lab.triggerSectionReroll(LabSectionTarget::Fx);
    REQUIRE(lab.lastSummary().success);
    REQUIRE(lab.lastSummary().sectionSeedsUsed.oscSeed == prevOsc);

    lab.triggerBreedWithHistory();
    REQUIRE(lab.lastSummary().success);

    REQUIRE(lab.deleteSelectedUserPreset());
    proc.releaseResources();
}
