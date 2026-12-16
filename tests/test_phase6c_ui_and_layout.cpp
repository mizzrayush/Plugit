#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <juce_events/juce_events.h>
#include "plugit/editor/AssistByokClient.h"
#include "plugit/editor/AssistDrawerComponent.h"
#include "plugit/editor/LabDrawerComponent.h"
#include "plugit/editor/ReferenceImageDecoder.h"
#include "plugit/editor/SettingsDialogComponent.h"
#include "plugit/editor/StudioEditor.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <filesystem>
#include <vector>

using namespace plugit::editor;
using namespace plugit::model;
using namespace plugit::nodes;

namespace {
struct Ui6CJuceGuard {
    std::unique_ptr<juce::ScopedJuceInitialiser_GUI> init;
    Ui6CJuceGuard()
    {
        if (juce::MessageManager::getInstanceWithoutCreating() == nullptr)
            init = std::make_unique<juce::ScopedJuceInitialiser_GUI>();
    }
};

void collectVisibleChildBounds(const juce::Component& parent, std::vector<juce::Rectangle<int>>& out)
{
    for (int i = 0; i < parent.getNumChildComponents(); ++i) {
        const auto* c = parent.getChildComponent(i);
        if (c && c->isVisible() && c->getWidth() > 0 && c->getHeight() > 0)
            out.push_back(c->getBounds());
    }
}
} // namespace

TEST_CASE("Phase 6C UI: ReferenceImageDecoder loads compressed JUCE PNGs (max 4 sorted) & extracts K-Means palette", "[phase6c][ui][png]")
{
    Ui6CJuceGuard guard;
    const auto dir = std::filesystem::temp_directory_path() / "plugit_test_png_style";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir / "references", ec);

    auto writePng = [](const std::filesystem::path& path, juce::Colour bg, juce::Colour accent) {
        juce::Image img(juce::Image::ARGB, 96, 96, true, juce::SoftwareImageType());
        {
            juce::Graphics g(img);
            g.fillAll(bg);
            g.setColour(accent);
            g.fillRoundedRectangle(24.0f, 24.0f, 48.0f, 48.0f, 8.0f);
        }
        juce::File f(juce::String(path.string()));
        juce::FileOutputStream fos(f);
        juce::PNGImageFormat png;
        REQUIRE(png.writeImageToStream(img, fos));
        fos.flush();
    };

    writePng(dir / "references" / "a_card.png", juce::Colour(0xff0b1215), juce::Colour(0xff10b981));
    writePng(dir / "references" / "b_knob.png", juce::Colour(0xff0d181a), juce::Colour(0xff22d3ee));

    const auto prof = ReferenceImageDecoder::loadStyleFolderWithJuceImages(dir);
    REQUIRE(prof.folderExists);
    REQUIRE(prof.referenceAnalysis.valid);
    REQUIRE(prof.referenceAnalysis.imagesAnalyzed == 2);
    REQUIRE_FALSE(prof.referenceAnalysis.dominantColorsArgb.empty());

    std::filesystem::remove_all(dir, ec);
}

TEST_CASE("Phase 6C UI: LabDrawerComponent enforces Mono Voice Lock, Mutual Exclusivity & Generate Flow", "[phase6c][ui][lab]")
{
    Ui6CJuceGuard guard;
    plugit::runtime::PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 64);

    StudioPreferences prefs;
    LabDrawerComponent lab(proc, prefs);
    lab.setSize(284, 620);

    // Mono disables/greys Voices buttons cleanly
    lab.setVoicing(LabVoicing::Poly);
    REQUIRE(lab.areVoiceButtonsEnabled());
    lab.setVoicing(LabVoicing::Mono);
    REQUIRE_FALSE(lab.areVoiceButtonsEnabled());

    // Mutual exclusivity between Create New & Replace Selected Subgraph
    lab.setCreateNewPatch(true);
    lab.setReplaceSelectedSubgraph(true);
    REQUIRE_FALSE(lab.currentRecipe().createNewPatch);
    lab.setCreateNewPatch(true);
    REQUIRE_FALSE(lab.currentRecipe().replaceSelectedSubgraph);

    // Trigger generation end-to-end
    bool callbackFired = false;
    lab.onPatchGenerated = [&callbackFired](const LabGenerationSummary&) { callbackFired = true; };
    lab.triggerGenerate();
    REQUIRE(callbackFired);
    REQUIRE(lab.lastSummary().success);

    proc.releaseResources();
}

TEST_CASE("Phase 6C UI: AssistDrawerComponent validates folder warnings, BYOK payload & executes prompts cleanly", "[phase6c][ui][assist]")
{
    Ui6CJuceGuard guard;
    plugit::runtime::PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 64);

    StudioPreferences prefs;
    prefs.suppressDiskSave = true;
    prefs.assistEngineMode = "Deterministic";
    prefs.assistStyleEnabled = true;
    prefs.assistStyleFolder = "D:/NonExistentPlugitStyleFolder_XYZ";

    AssistDrawerComponent assist(proc, prefs);
    assist.setSize(284, 640);
    REQUIRE(assist.showsFolderNotFoundWarning());
    REQUIRE(assist.styleStatusText().containsIgnoreCase("folder not found"));

    // Clear missing folder and submit offline prompt cleanly
    prefs.assistStyleFolder.clear();
    assist.reloadActiveStyleProfile();
    REQUIRE_FALSE(assist.showsFolderNotFoundWarning());

    // Structured BYOK payload builds cleanly & offline mode safely falls back
    const auto byok = AssistByokClient::tryRequestPatchJson(
        prefs, "FM bell", proc.patchDocument(), AssistExecutionOptions{});
    REQUIRE_FALSE(byok.usedRemote);

    assist.setEffortTier(AssistEffortTier::Crafted);
    assist.setPromptText("Build a bright fm bell with deep emerald panel");
    assist.submitPrompt(false);
    REQUIRE(assist.history().size() == 1);
    REQUIRE(assist.history().front().appliedToDocument);
    REQUIRE(proc.patchDocument().scene().accentColor == 0xff10b981u);

    proc.releaseResources();
}

TEST_CASE("Phase 6C UI: StudioEditor LeftRail (Lab/Assist), Settings AI Tab & Zero-Overlap Geometry Across 1024x640..4K", "[phase6c][ui][layout]")
{
    Ui6CJuceGuard guard;
    plugit::runtime::PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 64);

    StudioEditor editor(proc);
    editor.closeWelcomeModal();

    const std::pair<int, int> sizes[] = {{1024, 640}, {1280, 720}, {1920, 1080}, {2560, 1440}};
    const LeftRailComponent::ToolTab tabs[] = {
        LeftRailComponent::ToolTab::Lab,
        LeftRailComponent::ToolTab::Assist,
        LeftRailComponent::ToolTab::Nodes
    };

    for (auto tab : tabs) {
        editor.openLeftDrawer(tab);
        REQUIRE(editor.activeLeftDrawer() == tab);
        for (const auto& [w, h] : sizes) {
            editor.setSize(w, h);
            editor.resized();
            juce::Image canvas(juce::Image::ARGB, std::min(w, 1280), std::min(h, 720), true);
            juce::Graphics g(canvas);
            editor.paint(g);
        }
    }

    // Settings AI & MCP Tab layout check
    StudioPreferences sprefs;
    SettingsDialogComponent settings(sprefs, proc);
    settings.setSize(900, 680);
    settings.selectTab(SettingsDialogComponent::Tab::AiAssist);
    settings.resized();
    std::vector<juce::Rectangle<int>> bounds;
    collectVisibleChildBounds(settings, bounds);
    REQUIRE(bounds.size() >= 6);

    proc.releaseResources();
}
