#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <juce_events/juce_events.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/editor/DatitIdeCompletion.h"
#include "plugit/editor/NodeCanvasComponent.h"
#include "plugit/editor/NodeInspectorComponent.h"
#include "plugit/editor/StudioEditor.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <cmath>
#include <vector>

using namespace plugit;

namespace {

struct GuiTestGuard {
    std::unique_ptr<juce::ScopedJuceInitialiser_GUI> init;
    GuiTestGuard()
    {
        if (juce::MessageManager::getInstanceWithoutCreating() == nullptr)
            init = std::make_unique<juce::ScopedJuceInitialiser_GUI>();
    }
};

template <typename T>
void collectVisibleChildren(juce::Component& root, std::vector<T*>& out)
{
    for (auto* ch : root.getChildren()) {
        if (!ch) continue;
        if (auto* t = dynamic_cast<T*>(ch); t != nullptr && ch->isVisible())
            out.push_back(t);
        collectVisibleChildren<T>(*ch, out);
    }
}

} // namespace

TEST_CASE("UI Polish: DatitCompletionCatalog finds DSP intrinsics, keywords, and hover signatures",
          "[ui][datit][completion]")
{
    const auto matches = editor::DatitCompletionCatalog::queryPrefix("sv", 8);
    REQUIRE_FALSE(matches.empty());
    bool foundSvf = false;
    for (const auto& m : matches) {
        if (m.name == "svf") {
            foundSvf = true;
            REQUIRE(m.kindTag == "DSP");
            REQUIRE(m.isFunction);
            REQUIRE(m.signature.find("svf(") != std::string::npos);
            REQUIRE_FALSE(m.summary.empty());
        }
    }
    REQUIRE(foundSvf);

    const auto dly = editor::DatitCompletionCatalog::findExact("delay_read_cubic");
    REQUIRE(dly.has_value());
    REQUIRE(dly->signature.find("buffer") != std::string::npos);
    REQUIRE(dly->signature.find("float") != std::string::npos);

    const auto kw = editor::DatitCompletionCatalog::findExact("spectral");
    REQUIRE(kw.has_value());
    REQUIRE(kw->kindTag == "KW");
}

TEST_CASE("UI Polish: NodeCanvasComponent smooth 60fps animations converge node drag and camera zoom",
          "[ui][canvas][animation]")
{
    GuiTestGuard gui;
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());

    uint64_t nId = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        doc.clear(false);
        nId = doc.addNode(proc.registry(), "osc.basic", 100.0f, 100.0f, false);
    }

    editor::NodeCanvasComponent canvas(proc);
    canvas.setSize(1000, 600);
    // Initialize visual position cache at (100, 100)
    canvas.tickAnimations(1.0f / 60.0f);
    const auto initVis = canvas.visualNodePosition(nId);
    REQUIRE(initVis.has_value());
    REQUIRE(initVis->x == Catch::Approx(100.0f));

    // Move logical node abruptly (simulating grid-snapped drag jump)
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        proc.patchDocument().moveNode(nId, 240.0f, 196.0f, false);
    }

    // One frame ticks part-way toward target (smooth ease, not instant jump)
    REQUIRE(canvas.tickAnimations(1.0f / 60.0f));
    const auto midVis = canvas.visualNodePosition(nId);
    REQUIRE(midVis.has_value());
    REQUIRE(midVis->x > 105.0f);
    REQUIRE(midVis->x < 238.0f);

    // 45 frames (~0.75s) converges cleanly onto target
    for (int f = 0; f < 45; ++f)
        canvas.tickAnimations(1.0f / 60.0f);
    const auto endVis = canvas.visualNodePosition(nId);
    REQUIRE(endVis.has_value());
    REQUIRE(endVis->x == Catch::Approx(240.0f).margin(0.5f));
    REQUIRE(endVis->y == Catch::Approx(196.0f).margin(0.5f));

    // Camera zoom animation via fitAllNodes converges cleanly without NaN
    const float z0 = canvas.zoom();
    canvas.fitAllNodes();
    for (int f = 0; f < 60; ++f)
        canvas.tickAnimations(1.0f / 60.0f);
    REQUIRE(std::isfinite(canvas.zoom()));
    REQUIRE(canvas.zoom() != Catch::Approx(z0).margin(1.0e-5f));
}

TEST_CASE("UI Polish: NodeInspectorComponent uses LinearHorizontal sliders (no LinearBar overlap) and StudioEditor hides OpenGL under Welcome modal",
          "[ui][inspector][modal]")
{
    GuiTestGuard gui;
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());

    uint64_t polyId = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        doc.clear(false);
        polyId = doc.addNode(proc.registry(), "core.poly_container", 120.0f, 120.0f, false);
    }

    editor::NodeInspectorComponent inspector(proc);
    inspector.setSize(320, 640);
    inspector.inspectNode(polyId);

    std::vector<juce::Slider*> sliders;
    collectVisibleChildren<juce::Slider>(inspector, sliders);
    REQUIRE_FALSE(sliders.empty());
    bool foundVoicesSlider = false;
    for (auto* s : sliders) {
        REQUIRE(s->getSliderStyle() == juce::Slider::LinearHorizontal);
        REQUIRE(s->getTextBoxPosition() == juce::Slider::TextBoxRight);
        if (s->getMaximum() == Catch::Approx(static_cast<double>(core::kMaxPolyVoices)).margin(0.01)) {
            foundVoicesSlider = true;
            REQUIRE(s->getNumDecimalPlacesToDisplay() == 0);
        }
    }
    REQUIRE(foundVoicesSlider);

    // StudioEditor hides OpenGL ScenePerformComponent whenever Welcome overlay blocks the canvas
    editor::StudioEditor studio(proc);
    studio.setSize(1280, 760);
    studio.showWelcomeModal();
    REQUIRE(studio.hasBlockingModalOverlay());
    REQUIRE_FALSE(studio.isScenePerformVisible());

    studio.closeWelcomeModal();
    REQUIRE_FALSE(studio.hasBlockingModalOverlay());
    REQUIRE(studio.isScenePerformVisible());
}
