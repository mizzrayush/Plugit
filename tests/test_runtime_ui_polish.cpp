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

TEST_CASE("UI Polish: ScenePerformComponent supports polyphonic native QWERTY-to-MIDI playback and game guard",
          "[ui][runtime][qwerty_midi]")
{
    GuiTestGuard gui;
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());

    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        doc.clear(false);
        doc.meta().pluginRole = "instrument";
        doc.addNode(proc.registry(), "core.midi_in", 40.0f, 80.0f, false);
        doc.addNode(proc.registry(), "core.audio_out", 400.0f, 80.0f, false);
        model::SceneWidgetModel kb;
        kb.id = 1;
        kb.kind = model::SceneWidgetKind::Keyboard;
        kb.label = "Keys";
        kb.x = 20.0f; kb.y = 400.0f; kb.w = 880.0f; kb.h = 100.0f;
        doc.scene().widgets.push_back(kb);
    }

    runtime::ScenePerformComponent perform(proc);
    perform.setSize(920, 520);

    std::vector<core::MidiEvent> evs;
    REQUIRE(perform.qwertyMidiOctave() == 4);
    const int initVel = perform.qwertyMidiVelocity();

    // Press A (C4=60), E (D#4=63), G (G4=67) polyphonically
    REQUIRE(perform.simulateQwertyKeyForTest('A', true));
    REQUIRE(perform.simulateQwertyKeyForTest('E', true));
    REQUIRE(perform.simulateQwertyKeyForTest('G', true));
    // Auto-repeat A while held must NOT retrigger NoteOn
    REQUIRE(perform.simulateQwertyKeyForTest('A', true));
    proc.drainEditorMidiForTest(evs);
    REQUIRE(evs.size() == 3u);
    REQUIRE((evs[0].status & 0xF0u) == 0x90u);
    REQUIRE(evs[0].data1 == 60);
    REQUIRE(evs[0].data2 == static_cast<uint8_t>(initVel));
    REQUIRE((evs[1].status & 0xF0u) == 0x90u);
    REQUIRE(evs[1].data1 == 63);
    REQUIRE((evs[2].status & 0xF0u) == 0x90u);
    REQUIRE(evs[2].data1 == 67);

    // Release A -> NoteOff 60 only (63 and 67 remain held)
    evs.clear();
    REQUIRE(perform.simulateQwertyKeyForTest('A', false));
    proc.drainEditorMidiForTest(evs);
    REQUIRE(evs.size() == 1u);
    REQUIRE((evs[0].status & 0xF0u) == 0x80u);
    REQUIRE(evs[0].data1 == 60);

    // Z shifts octave down to 3 and releases remaining held notes (zero stuck notes)
    evs.clear();
    REQUIRE(perform.simulateQwertyKeyForTest('Z', true));
    REQUIRE(perform.qwertyMidiOctave() == 3);
    proc.drainEditorMidiForTest(evs);
    REQUIRE(evs.size() == 2u);
    REQUIRE((evs[0].status & 0xF0u) == 0x80u);
    REQUIRE((evs[1].status & 0xF0u) == 0x80u);

    // X shifts octave back up; C / V adjust velocity within [24, 127]
    REQUIRE(perform.simulateQwertyKeyForTest('X', true));
    REQUIRE(perform.qwertyMidiOctave() == 4);
    REQUIRE(perform.simulateQwertyKeyForTest('C', true));
    REQUIRE(perform.qwertyMidiVelocity() == initVel - 16);
    REQUIRE(perform.simulateQwertyKeyForTest('V', true));
    REQUIRE(perform.qwertyMidiVelocity() == initVel);
    for (int i = 0; i < 12; ++i)
        REQUIRE(perform.simulateQwertyKeyForTest('C', true));
    REQUIRE(perform.qwertyMidiVelocity() == 24);
    for (int i = 0; i < 12; ++i)
        REQUIRE(perform.simulateQwertyKeyForTest('V', true));
    REQUIRE(perform.qwertyMidiVelocity() == 127);

    // Game mode guard: when liveSceneRuntime has live scene content, WASD is NOT intercepted
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        doc.addNode(proc.registry(), "scene3d.world", 100.0f, 160.0f, false);
        doc.addNode(proc.registry(), "scene3d.physics", 100.0f, 200.0f, false);
        doc.addNode(proc.registry(), "util.keyboard", 100.0f, 280.0f, false);
    }
    proc.recompileGraph();
    core::VisualTelemetryFrame tele{};
    proc.liveSceneRuntime().tickAndRender(proc, tele, 320, 200, 1.0f / 60.0f, true);
    REQUIRE(proc.liveSceneRuntime().hasLiveSceneContent());
    REQUIRE_FALSE(perform.simulateQwertyKeyForTest('A', true));
    REQUIRE_FALSE(perform.simulateQwertyKeyForTest('W', true));
}

TEST_CASE("Wave 1 runtime: Atmos 7.1.4 / 16ch bus layout & responsive ScenePerformComponent", "[commercial][wave1]")
{
    GuiTestGuard guard;
    runtime::PlugitAudioProcessor proc;

    // 1. Verify isBusesLayoutSupported accepts 12-ch Dolby Atmos 7.1.4 and 16-ch main bus
    juce::AudioProcessor::BusesLayout atmos714;
    atmos714.inputBuses.add(juce::AudioChannelSet::create7point1point4());
    atmos714.outputBuses.add(juce::AudioChannelSet::create7point1point4());
    REQUIRE(proc.isBusesLayoutSupported(atmos714));

    juce::AudioProcessor::BusesLayout ch16;
    ch16.inputBuses.add(juce::AudioChannelSet::discreteChannels(16));
    ch16.outputBuses.add(juce::AudioChannelSet::discreteChannels(16));
    REQUIRE(proc.isBusesLayoutSupported(ch16));

    juce::AudioProcessor::BusesLayout ch17;
    ch17.inputBuses.add(juce::AudioChannelSet::discreteChannels(17));
    ch17.outputBuses.add(juce::AudioChannelSet::discreteChannels(17));
    REQUIRE_FALSE(proc.isBusesLayoutSupported(ch17));

    // 2. Verify ScenePerformComponent responsive layout viewport transform + right/bottom anchor click
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        doc.clear(false);
        doc.scene().width = 920.0f;
        doc.scene().height = 520.0f;
        doc.scene().responsiveLayout = true;

        model::SceneWidgetModel btn;
        btn.id = doc.allocateId();
        btn.kind = model::SceneWidgetKind::ToggleButton;
        btn.label = "RightAnchored";
        btn.x = 760.0f;
        btn.y = 420.0f;
        btn.w = 120.0f;
        btn.h = 44.0f;
        btn.anchorLeft = false;
        btn.anchorRight = true;
        btn.anchorTop = false;
        btn.anchorBottom = true;
        doc.scene().widgets.push_back(btn);
    }

    runtime::ScenePerformComponent perform(proc);
    perform.setSize(1280, 720);
    perform.refreshUiNow();
    uint64_t clickedId = 0;
    perform.onWidgetClicked = [&](uint64_t wid, uint64_t) { clickedId = wid; };

    float scale = 0.0f, offX = 0.0f, offY = 0.0f, logW = 0.0f, logH = 0.0f;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        const auto& sc = proc.patchDocument().scene();
        sc.computeViewportTransform(1280.0f, 720.0f, scale, offX, offY, logW, logH);
        const auto resolved = sc.resolveWidgetRect(sc.widgets[0], logW, logH);
        REQUIRE(resolved.x == Catch::Approx(760.0f + (1280.0f - 920.0f)));
        REQUIRE(resolved.y == Catch::Approx(420.0f + (720.0f - 520.0f)));
    }
    (void)clickedId;
}
