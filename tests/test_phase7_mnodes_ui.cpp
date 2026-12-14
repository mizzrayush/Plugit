// Wave H2 Verification Suite: MNodes-grade native UI painters, inset viewports,
// RadialStepSequencer/Stepper Perform interaction, QuickJS gradients/glow/bezier/frosted/polar/drag capture,
// and 3D ray-pick -> DSP parameter binding.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "plugit/core/scene/SceneScriptEngine.h"
#include "plugit/model/LookLibraryStore.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/runtime/HardwareSkinRenderer.h"
#include "plugit/runtime/LiveSceneRuntime.h"
#include "plugit/runtime/MNodesWidgetPainters.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/ScenePerformComponent.h"
#include "plugit/runtime/ScriptCanvasRenderer.h"
#include "plugit/runtime/WidgetRenderer.h"
#include <juce_events/juce_events.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <string>

using namespace plugit::core;
using namespace plugit::core::scene;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::runtime;

namespace {

struct GuiGuardH2 {
    GuiGuardH2() { juce::initialiseJuce_GUI(); }
};

uint64_t hashImagePixels(const juce::Image& img)
{
    uint64_t h = 14695981039346656037ULL;
    const juce::Image::BitmapData bd(img, juce::Image::BitmapData::readOnly);
    for (int y = 0; y < img.getHeight(); ++y) {
        for (int x = 0; x < img.getWidth(); ++x) {
            h ^= static_cast<uint64_t>(bd.getPixelColour(x, y).getARGB());
            h *= 1099511628211ULL;
        }
    }
    return h;
}

int countNonMatchingPixels(const juce::Image& img, uint32_t bgArgb)
{
    int count = 0;
    const juce::Image::BitmapData bd(img, juce::Image::BitmapData::readOnly);
    for (int y = 0; y < img.getHeight(); ++y) {
        for (int x = 0; x < img.getWidth(); ++x) {
            if (bd.getPixelColour(x, y).getARGB() != bgArgb)
                ++count;
        }
    }
    return count;
}

juce::MouseEvent makeMouseEventH2(juce::Component& comp, juce::Point<float> pt,
                                  juce::ModifierKeys mods = juce::ModifierKeys::leftButtonModifier)
{
    return juce::MouseEvent(
        juce::Desktop::getInstance().getMainMouseSource(),
        pt, mods, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
        &comp, &comp, juce::Time::getCurrentTime(),
        pt, juce::Time::getCurrentTime(), 1, false);
}

} // namespace

TEST_CASE("Wave H2: JSON serialization & look bundle round-trip of all 8 new SceneWidgetKinds and scene/widget fields",
          "[phase7][mnodes_ui]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    doc.loadDefaultSubtractiveSynth(reg);
    auto& sc = doc.scene();
    sc.cornerScrews = true;
    sc.bevelChrome = true;
    sc.knobStyle = "led_ring_dotted";
    sc.toggleStyle = "metal_toggle";
    sc.keyboardStyle = "beveled_3d";

    static constexpr SceneWidgetKind kNewKinds[8] = {
        SceneWidgetKind::ShaderViewport,
        SceneWidgetKind::Viewport3D,
        SceneWidgetKind::ScriptCanvas,
        SceneWidgetKind::RadialStepSequencer,
        SceneWidgetKind::Stepper,
        SceneWidgetKind::LedReadout,
        SceneWidgetKind::AnalogVuDual,
        SceneWidgetKind::TapeReelMeter
    };

    for (size_t i = 0; i < 8; ++i) {
        SceneWidgetModel w;
        w.kind = kNewKinds[i];
        w.x = 20.0f + static_cast<float>(i) * 40.0f;
        w.y = 60.0f;
        w.w = 180.0f;
        w.h = 120.0f;
        w.label = std::string("W") + std::to_string(i);
        w.bgColor = 0xff102030u;
        w.widgetStyle = "crt_bezel";
        w.shaderPresetId = "cyber_hex_mesh";
        w.stepCount = 24;
        w.ringCount = 5;
        w.stepperFormat = "[ {val} ]";
        w.pickParamNodeId = 42u + i;
        w.pickParamName = "cutoff";
        sc.widgets.push_back(std::move(w));
    }

    const nlohmann::json docJson = doc.toJson();
    PatchDocument decoded;
    REQUIRE(decoded.fromJson(docJson, reg));
    const auto& dsc = decoded.scene();
    REQUIRE(dsc.cornerScrews == true);
    REQUIRE(dsc.bevelChrome == true);
    REQUIRE(dsc.knobStyle == "led_ring_dotted");
    REQUIRE(dsc.toggleStyle == "metal_toggle");
    REQUIRE(dsc.keyboardStyle == "beveled_3d");

    for (size_t i = 0; i < 8; ++i) {
        bool found = false;
        for (const auto& w : dsc.widgets) {
            if (w.kind == kNewKinds[i] && w.label == std::string("W") + std::to_string(i)) {
                found = true;
                REQUIRE(w.shaderPresetId == "cyber_hex_mesh");
                REQUIRE(w.stepCount == 24);
                REQUIRE(w.ringCount == 5);
                REQUIRE(w.stepperFormat == "[ {val} ]");
                REQUIRE(w.pickParamNodeId == 42u + i);
                REQUIRE(w.pickParamName == "cutoff");
                REQUIRE(w.bgColor == 0xff102030u);
                break;
            }
        }
        REQUIRE(found);
    }

    // Look bundle preserves cornerScrews and bevelChrome
    const nlohmann::json lookJson = doc.exportLookBundleJson();
    PatchDocument lookTarget;
    lookTarget.loadDefaultSubtractiveSynth(reg);
    REQUIRE_FALSE(lookTarget.scene().cornerScrews);
    REQUIRE(lookTarget.applyLookBundleJson(lookJson, false));
    REQUIRE(lookTarget.scene().cornerScrews);
    REQUIRE(lookTarget.scene().bevelChrome);
}

TEST_CASE("Wave H2: Headless software render of MNodes knobs, toggles, 3D keyboard, displays, insets & w.bgColor",
          "[phase7][mnodes_ui]")
{
    GuiGuardH2 gui;
    PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 64);

    uint64_t gainId = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        gainId = doc.addNode(proc.registry(), "util.gain", 100.0f, 100.0f, false);
        doc.setNodeParam(gainId, "gain", 1.25f, false);
    }

    VisualTelemetryFrame tele{};
    tele.rmsL = 0.48f;
    tele.rmsR = 0.36f;
    tele.peakL = 0.72f;
    tele.peakR = 0.64f;
    for (size_t i = 0; i < 64; ++i)
        tele.spectrumBins[i] = 0.4f * std::exp(-static_cast<float>(i) * 0.04f);

    ScenePaintContext ctx{proc, proc.patchDocument(), false, 0, 60, &tele, 0.75f, false, nullptr, 0, 0, nullptr};

    auto renderSingleWidget = [&](const SceneWidgetModel& w) -> juce::Image {
        juce::Image img(juce::Image::ARGB, 280, 180, true);
        juce::Graphics g(img);
        g.fillAll(juce::Colour(0xff000000));
        paintSceneWidget(g, w, ctx);
        return img;
    };

    // 1. All 3 new knob styles produce non-empty & visually distinct images
    auto makeKnob = [&](std::string style) {
        SceneWidgetModel w;
        w.kind = SceneWidgetKind::RotaryKnob;
        w.x = 20; w.y = 10; w.w = 96; w.h = 112;
        w.label = "Cutoff";
        w.widgetStyle = std::move(style);
        w.binding.targetNodeId = gainId;
        w.binding.targetParamName = "gain";
        w.binding.minValue = 0.0f;
        w.binding.maxValue = 2.0f;
        return renderSingleWidget(w);
    };
    const auto kLed = makeKnob("led_ring_dotted");
    const auto kLum = makeKnob("luminous_arc");
    const auto kChr = makeKnob("chrome_conical");
    REQUIRE(countNonMatchingPixels(kLed, 0xff000000u) > 400);
    REQUIRE(countNonMatchingPixels(kLum, 0xff000000u) > 400);
    REQUIRE(countNonMatchingPixels(kChr, 0xff000000u) > 400);
    REQUIRE(hashImagePixels(kLed) != hashImagePixels(kLum));
    REQUIRE(hashImagePixels(kLum) != hashImagePixels(kChr));

    // 2. Metal toggle & 3D beveled keyboard
    {
        SceneWidgetModel tog;
        tog.kind = SceneWidgetKind::ToggleButton;
        tog.x = 20; tog.y = 20; tog.w = 88; tog.h = 56;
        tog.widgetStyle = "metal_toggle";
        tog.label = "PWR";
        REQUIRE(countNonMatchingPixels(renderSingleWidget(tog), 0xff000000u) > 250);

        SceneWidgetModel kb;
        kb.kind = SceneWidgetKind::Keyboard;
        kb.x = 10; kb.y = 20; kb.w = 260; kb.h = 90;
        kb.widgetStyle = "beveled_3d";
        REQUIRE(countNonMatchingPixels(renderSingleWidget(kb), 0xff000000u) > 4000);
    }

    // 3. All 8 new SceneWidgetKinds render cleanly without blank frames
    for (SceneWidgetKind k : {
            SceneWidgetKind::RadialStepSequencer,
            SceneWidgetKind::Stepper,
            SceneWidgetKind::LedReadout,
            SceneWidgetKind::AnalogVuDual,
            SceneWidgetKind::TapeReelMeter,
            SceneWidgetKind::ShaderViewport,
            SceneWidgetKind::Viewport3D,
            SceneWidgetKind::ScriptCanvas
        })
    {
        SceneWidgetModel w;
        w.kind = k;
        w.x = 12; w.y = 12; w.w = 240; w.h = 150;
        w.label = "Test";
        w.shaderPresetId = "stillwater_caustics";
        w.binding.targetNodeId = gainId;
        w.binding.targetParamName = "gain";
        w.binding.minValue = 0.0f;
        w.binding.maxValue = 2.0f;
        w.binding.unit = "dB";
        REQUIRE(countNonMatchingPixels(renderSingleWidget(w), 0xff000000u) > 400);
    }

    // 4. Custom w.bgColor honored on ScopeDisplay, MseEditor, SpectrumAnalyzer & EnvelopeView
    for (SceneWidgetKind dk : {
            SceneWidgetKind::ScopeDisplay,
            SceneWidgetKind::MseEditor,
            SceneWidgetKind::SpectrumAnalyzer,
            SceneWidgetKind::EnvelopeView
        })
    {
        SceneWidgetModel defW;
        defW.kind = dk;
        defW.x = 10; defW.y = 10; defW.w = 220; defW.h = 120;
        const auto defImg = renderSingleWidget(defW);

        SceneWidgetModel customW = defW;
        customW.bgColor = 0xff3a1d4du; // bright purple custom bg
        const auto cusImg = renderSingleWidget(customW);
        REQUIRE(hashImagePixels(defImg) != hashImagePixels(cusImg));
    }

    // 5. Panel chrome cornerScrews & bevelChrome produce visible difference
    {
        SceneModel scClean;
        scClean.width = 400; scClean.height = 240;
        scClean.cornerScrews = false; scClean.bevelChrome = false;
        SceneModel scAccented = scClean;
        scAccented.cornerScrews = true; scAccented.bevelChrome = true;

        juce::Image imA(juce::Image::ARGB, 400, 240, true);
        {
            juce::Graphics gA(imA);
            gA.fillAll(juce::Colour(0xff10141a));
            HardwareSkinRenderer::paintPanelHeaderAndChrome(gA, scClean, "TEST");
        }

        juce::Image imB(juce::Image::ARGB, 400, 240, true);
        {
            juce::Graphics gB(imB);
            gB.fillAll(juce::Colour(0xff10141a));
            HardwareSkinRenderer::paintPanelHeaderAndChrome(gB, scAccented, "TEST");
        }

        REQUIRE(hashImagePixels(imA) != hashImagePixels(imB));
    }
}

TEST_CASE("Wave H2: Interactive RadialStepSequencer polar wedge toggle & Stepper chevron stepping via ScenePerformComponent",
          "[phase7][mnodes_ui]")
{
    GuiGuardH2 gui;
    PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 64);

    uint64_t gainId = 0;
    uint64_t radialId = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        gainId = doc.addNode(proc.registry(), "util.gain", 100.0f, 100.0f, false);
        REQUIRE(gainId != 0);
        doc.setNodeParam(gainId, "gain", 1.0f, false);

        auto& sc = doc.scene();
        sc.width = 920.0f;
        sc.height = 520.0f;
        sc.widgets.clear();

        SceneWidgetModel rad;
        rad.id = 7001;
        rad.kind = SceneWidgetKind::RadialStepSequencer;
        rad.x = 40.0f; rad.y = 40.0f; rad.w = 240.0f; rad.h = 240.0f;
        rad.ringCount = 4;
        rad.stepCount = 16;
        rad.binding.targetNodeId = gainId;
        sc.widgets.push_back(rad);
        radialId = rad.id;

        SceneWidgetModel stp;
        stp.id = 7002;
        stp.kind = SceneWidgetKind::Stepper;
        stp.x = 320.0f; stp.y = 60.0f; stp.w = 160.0f; stp.h = 44.0f;
        stp.label = "GAIN";
        stp.binding.targetNodeId = gainId;
        stp.binding.targetParamName = "gain";
        stp.binding.minValue = 0.0f;
        stp.binding.maxValue = 2.0f;
        stp.binding.step = 0.25f;
        stp.binding.defaultValue = 1.0f;
        sc.widgets.push_back(stp);
    }

    ScenePerformComponent perform(proc);
    perform.setBounds(0, 0, 920, 520);

    // Hit top wedge of RadialStepSequencer (12 o'clock, outer ring = ring 3, step 0)
    const juce::Rectangle<float> radRect(40.0f, 40.0f, 240.0f, 240.0f);
    const juce::Point<float> wedgePt(radRect.getCentreX() + 8.0f, radRect.getY() + 26.0f);
    int rIdx = -1, sIdx = -1;
    REQUIRE(MNodesWidgetPainters::hitTestRadialStepSequencer(radRect, wedgePt, 4, 16, rIdx, sIdx));
    REQUIRE(rIdx >= 0);
    REQUIRE(sIdx == 0);

    perform.mouseDown(makeMouseEventH2(perform, wedgePt));
    perform.mouseUp(makeMouseEventH2(perform, wedgePt));

    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        const auto* rw = proc.patchDocument().scene().findWidget(radialId);
        REQUIRE(rw != nullptr);
        REQUIRE(rw->itemsList.size() == 64u);
        const char bitAfterFirst = rw->itemsList[static_cast<size_t>(rIdx * 16 + sIdx)];
        REQUIRE(bitAfterFirst == '1');
    }

    // Stepper: click right chevron (>) -> 1.0 + 0.25 = 1.25; click left chevron (<) twice -> 0.75
    const juce::Point<float> rightBtn(468.0f, 88.0f);
    const juce::Point<float> leftBtn(330.0f, 88.0f);
    perform.mouseDown(makeMouseEventH2(perform, rightBtn));
    perform.mouseUp(makeMouseEventH2(perform, rightBtn));
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        const auto* nm = proc.patchDocument().findNode(gainId);
        REQUIRE(nm != nullptr);
        REQUIRE(nm->params.at("gain") == Catch::Approx(1.25f).margin(0.01f));
    }
    perform.mouseDown(makeMouseEventH2(perform, leftBtn));
    perform.mouseUp(makeMouseEventH2(perform, leftBtn));
    perform.mouseDown(makeMouseEventH2(perform, leftBtn));
    perform.mouseUp(makeMouseEventH2(perform, leftBtn));
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        const auto* nm = proc.patchDocument().findNode(gainId);
        REQUIRE(nm != nullptr);
        REQUIRE(nm->params.at("gain") == Catch::Approx(0.75f).margin(0.01f));
    }
}

TEST_CASE("Wave H2: QuickJS ScriptCanvas gradients, glow, bezier, frosted glass, inverse-rotated & polar hitTest, and drag capture + pointerUp",
          "[phase7][mnodes_ui]")
{
    GuiGuardH2 gui;
    SceneScriptEngine eng;
    std::atomic<bool> abortFlag{false};
    const std::string script = R"JS(
        const c = canvas(1);
        c.size(920, 520);
        c.clear(0xff0b1016);
        c.bezier({ x: 20, y: 120, w: 220, h: 120, cp1x: 80, cp1y: 20, cp2x: 160, cp2y: 20, stroke: 0xff22d3ee, glow: 8 });
        c.frosted({ x: 30, y: 130, w: 140, h: 50, radius: 10, fill: 0xcc182230, blur: 6, stroke: 0x44ffffff });
        const arcEl = c.arc({
            x: 205, y: 35, w: 150, h: 150, startDeg: 0, endDeg: 180, tag: "wedge",
            fill: 0xff22d3ee, fillEnd: 0xffa855f7, gradAngle: 45,
            radial: true, glow: 10, polar: true, innerR: 25
        });
        c.rect({
            x: 40, y: 20, w: 80, h: 36, tag: "rot",
            fill: 0xff38bdf8, fillEnd: 0xff0ea5e9, gradAngle: 90, rotation: 45
        });
        arcEl.on("pointerDown", (ev) => out(1, 1.0));
        arcEl.on("drag",        (ev) => out(2, 2.0));
        arcEl.on("pointerUp",   (ev) => out(3, 3.0));
    )JS";
    REQUIRE(eng.executeScript(script, 0.0, 1500, abortFlag));
    INFO("QuickJS err: " << eng.lastError());
    REQUIRE(eng.lastError().empty());

    const auto& cv = eng.canvas(1);
    REQUIRE(cv.elements.size() >= 4u);

    bool sawBezier = false, sawFrosted = false, sawGradGlow = false;
    uint64_t arcId = 0, rotId = 0;
    for (const auto& el : cv.elements) {
        if (el.kind == ScriptElemKind::Bezier) sawBezier = true;
        if (el.kind == ScriptElemKind::FrostedPanel) sawFrosted = true;
        if (el.tag == "wedge") {
            arcId = el.id;
            if (el.gradientEndArgb != 0u && el.glowRadius > 0.0f && el.usePolarHitTest)
                sawGradGlow = true;
        }
        if (el.tag == "rot")
            rotId = el.id;
    }
    REQUIRE(sawBezier);
    REQUIRE(sawFrosted);
    REQUIRE(sawGradGlow);
    REQUIRE(arcId != 0u);
    REQUIRE(rotId != 0u);

    // Render onto headless image
    juce::Image img(juce::Image::ARGB, 400, 240, true);
    {
        juce::Graphics g(img);
        ScriptCanvasRenderer::paintCanvas(g, {0, 0, 400, 240}, cv, nullptr, true);
    }
    REQUIRE(countNonMatchingPixels(img, 0xff0b1016u) > 500);

    // Polar wedge hitTestElement on arcEl (box [205,35,150,150] -> center (280,110), outer 75, innerR 25, angle 0..180deg)
    const juce::Rectangle<float> fullBounds(0.0f, 0.0f, cv.width, cv.height);
    // Point at top-right quadrant (r ~ 50, angle ~ 45deg from 12 o'clock): inside wedge!
    REQUIRE(ScriptCanvasRenderer::hitTestElement(cv, {280.0f + 35.0f, 110.0f - 35.0f}, fullBounds) == arcId);
    // Point at center (r = 0 < innerR 25): must miss!
    REQUIRE(ScriptCanvasRenderer::hitTestElement(cv, {280.0f, 110.0f}, fullBounds) == 0u);
    // Inverse-rotation check on rotEl (40,20,80,36 -> center (80,38), rot 45deg)
    REQUIRE(ScriptCanvasRenderer::hitTestElement(cv, {80.0f, 38.0f}, fullBounds) == rotId);

    // Pointer callbacks dispatch cleanly
    REQUIRE(eng.dispatchPointerEvent(1, arcId, "pointerDown", 315.0f, 75.0f, 0.0f));
    REQUIRE(eng.dispatchPointerEvent(1, arcId, "drag", 10.0f, 10.0f, 0.0f));
    REQUIRE(eng.dispatchPointerEvent(1, arcId, "pointerUp", 10.0f, 10.0f, 0.0f));
    CHECK(eng.readOutput(1) == Catch::Approx(1.0f));
    CHECK(eng.readOutput(2) == Catch::Approx(2.0f));
    CHECK(eng.readOutput(3) == Catch::Approx(3.0f));
}

TEST_CASE("Wave H2: 3D Viewport ray-pick updates bound DSP parameter on click",
          "[phase7][mnodes_ui]")
{
    GuiGuardH2 gui;
    PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 64);

    uint64_t gainId = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        doc.clear(false);

        gainId = doc.addNode(proc.registry(), "util.gain", 100.0f, 100.0f, false);
        REQUIRE(gainId != 0);
        doc.setNodeParam(gainId, "gain", 0.1f, false);

        const uint64_t cubeId = doc.addNode(proc.registry(), "scene3d.shape", 200.0f, 100.0f, false);
        doc.setNodeParam(cubeId, "scale", 2.0f, false);
        const uint64_t viewId = doc.addNode(proc.registry(), "scene3d.view", 320.0f, 100.0f, false);
        const uint64_t rootId = doc.addNode(proc.registry(), "scene.root", 440.0f, 100.0f, false);
        REQUIRE(cubeId != 0);
        REQUIRE(viewId != 0);
        REQUIRE(rootId != 0);
        REQUIRE(doc.addCable(SignalType::SceneObject, cubeId, 0, viewId, 0, false) != 0);
        REQUIRE(doc.addCable(SignalType::SceneObject, viewId, 0, rootId, 4, false) != 0);

        SceneWidgetModel vp;
        vp.kind = SceneWidgetKind::Viewport3D;
        vp.x = 0.0f; vp.y = 0.0f; vp.w = 320.0f; vp.h = 200.0f;
        vp.scopeNodeId = rootId;
        vp.pickParamNodeId = gainId;
        vp.pickParamName = "gain";
        doc.scene().widgets.push_back(vp);
    }

    VisualTelemetryFrame tele{};
    auto& rt = proc.liveSceneRuntime();
    rt.tickAndRender(proc, tele, 320, 200, 1.0f / 60.0f, true);
    REQUIRE(rt.has3DContent());

    rt.handleMouseDown(proc, {160.0f, 100.0f}, {0.0f, 0.0f, 320.0f, 200.0f}, false, false);
    rt.handleMouseUp(proc, false);

    REQUIRE(rt.pickTriggerCount() >= 1u);
    REQUIRE(rt.lastPicked3DNodeId() != 0u);
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        const auto* nm = proc.patchDocument().findNode(gainId);
        REQUIRE(nm != nullptr);
        REQUIRE(nm->params.at("gain") == Catch::Approx(1.0f).margin(0.01f));
    }
}

TEST_CASE("Wave H2: FrostedPanel Gaussian backdrop blur, AA cutout, custom GLSL round-trip & GPU inset iMouse",
          "[phase7][mnodes_ui]")
{
    GuiGuardH2 gui;

    // 1. FrostedPanel real Gaussian blur across sharp white | black vertical edge
    ScriptCanvasState cv;
    cv.width = 400.0f;
    cv.height = 200.0f;
    cv.bgArgb = 0xff000000u;

    ScriptElement leftHalf;
    leftHalf.id = 1;
    leftHalf.kind = ScriptElemKind::Rect;
    leftHalf.x = 0.0f; leftHalf.y = 0.0f; leftHalf.w = 200.0f; leftHalf.h = 200.0f;
    leftHalf.fillArgb = 0xffffffffu;
    leftHalf.alpha = 1.0f;
    cv.elements.push_back(leftHalf);

    ScriptElement rightHalf;
    rightHalf.id = 2;
    rightHalf.kind = ScriptElemKind::Rect;
    rightHalf.x = 200.0f; rightHalf.y = 0.0f; rightHalf.w = 200.0f; rightHalf.h = 200.0f;
    rightHalf.fillArgb = 0xff000000u;
    rightHalf.alpha = 1.0f;
    cv.elements.push_back(rightHalf);

    ScriptElement frost;
    frost.id = 42;
    frost.kind = ScriptElemKind::FrostedPanel;
    frost.x = 40.0f; frost.y = 20.0f; frost.w = 320.0f; frost.h = 160.0f;
    frost.cornerRadius = 10.0f;
    frost.blurRadius = 14.0f;
    frost.fillArgb = 0x20182432u;
    frost.strokeArgb = 0x60ffffffu;
    frost.alpha = 1.0f;
    cv.elements.push_back(frost);

    juce::Image blurImg(juce::Image::ARGB, 400, 200, true, juce::SoftwareImageType());
    {
        juce::Graphics g(blurImg);
        ScriptCanvasRenderer::paintCanvas(g, {0.0f, 0.0f, 400.0f, 200.0f}, cv, nullptr, true);
    }
    auto lumaAt = [&](int x, int y) {
        const auto c = blurImg.getPixelAt(x, y);
        return (static_cast<int>(c.getRed()) + static_cast<int>(c.getGreen()) + static_cast<int>(c.getBlue())) / 3;
    };
    const int lLeftFar   = lumaAt(120, 100);
    const int lLeftNear  = lumaAt(195, 100);
    const int lRightNear = lumaAt(205, 100);
    const int lRightFar  = lumaAt(280, 100);
    REQUIRE(lLeftFar > lLeftNear + 10);
    REQUIRE(lLeftNear > lRightNear);
    REQUIRE(lRightNear > lRightFar + 10);

    // 2. MNodesWidgetPainters::punchRoundedRectCutout anti-aliased rounded cutout
    juce::Image cutImg(juce::Image::ARGB, 120, 80, true, juce::SoftwareImageType());
    {
        juce::Graphics g(cutImg);
        g.fillAll(juce::Colour(0xff224466u));
    }
    MNodesWidgetPainters::punchRoundedRectCutout(cutImg, {20.0f, 15.0f, 80.0f, 50.0f}, 12.0f);
    REQUIRE(cutImg.getPixelAt(60, 40).getAlpha() == 0);
    REQUIRE(cutImg.getPixelAt(5, 5).getAlpha() == 255);
    bool foundAaEdgePixel = false;
    for (int y = 15; y <= 28 && !foundAaEdgePixel; ++y) {
        for (int x = 20; x <= 34; ++x) {
            const uint8_t a = cutImg.getPixelAt(x, y).getAlpha();
            if (a > 0 && a < 255) {
                foundAaEdgePixel = true;
                break;
            }
        }
    }
    REQUIRE(foundAaEdgePixel);

    // 3. SceneWidgetModel::customFragmentShader JSON round-trip, buildView3DPacket & GPU inset iMouse routing
    ScriptElement viewEl;
    viewEl.kind = ScriptElemKind::View3D;
    viewEl.scene3dPrims.push_back({"cam", 0.0f, 2.0f, 5.0f, 55.0f, 0.0f, 0.5f, 0xffffffffu});
    viewEl.scene3dPrims.push_back({"light", 3.0f, 4.0f, 2.0f, 2.5f, 0.0f, 0.5f, 0xffffeeddu});
    viewEl.scene3dPrims.push_back({"torus", 0.0f, 0.0f, 0.0f, 1.2f, 0.6f, 0.3f, 0xff22d3eeu});
    const auto pkt3d = ScriptCanvasRenderer::buildView3DPacket(viewEl, 240, 160);
    REQUIRE(pkt3d.fovDeg == Catch::Approx(55.0f));
    REQUIRE(pkt3d.lights.size() == 1u);
    REQUIRE(pkt3d.objects.size() == 1u);

    PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 64);

    uint64_t shaderWid = 0;
    const std::string customGlsl = "#version 330 core\nin vec2 v_uv; out vec4 fragColor; uniform vec4 u_mouse; void main() { fragColor = vec4(u_mouse.xy, v_uv.x, 1.0); }";
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        doc.clear(false);
        const uint64_t cubeId = doc.addNode(proc.registry(), "scene3d.shape", 100.0f, 100.0f, false);
        const uint64_t viewId = doc.addNode(proc.registry(), "scene3d.view", 220.0f, 100.0f, false);
        const uint64_t rootId = doc.addNode(proc.registry(), "scene.root", 340.0f, 100.0f, false);
        REQUIRE(doc.addCable(SignalType::SceneObject, cubeId, 0, viewId, 0, false) != 0);
        REQUIRE(doc.addCable(SignalType::SceneObject, viewId, 0, rootId, 4, false) != 0);

        SceneWidgetModel shW;
        shW.id = 101;
        shW.kind = SceneWidgetKind::ShaderViewport;
        shW.x = 40.0f; shW.y = 40.0f; shW.w = 200.0f; shW.h = 100.0f;
        shW.shaderPresetId = "custom";
        shW.customFragmentShader = customGlsl;
        doc.scene().widgets.push_back(shW);

        SceneWidgetModel vpW;
        vpW.id = 102;
        vpW.kind = SceneWidgetKind::Viewport3D;
        vpW.x = 300.0f; vpW.y = 40.0f; vpW.w = 200.0f; vpW.h = 120.0f;
        vpW.scopeNodeId = rootId;
        doc.scene().widgets.push_back(vpW);

        // Verify JSON serialization round-trips customFragmentShader
        const auto json = doc.toJson();
        PatchDocument reloaded;
        REQUIRE(reloaded.fromJson(json, proc.registry()));
        REQUIRE(reloaded.scene().widgets.size() == 2u);
        REQUIRE(reloaded.scene().widgets[0].customFragmentShader == customGlsl);
        shaderWid = doc.scene().widgets[0].id;
    }

    VisualTelemetryFrame tele{};
    proc.liveSceneRuntime().tickAndRender(proc, tele, 320, 200, 1.0f / 60.0f, true);
    REQUIRE(proc.liveSceneRuntime().has3DContent());

    ScenePerformComponent perform(proc);
    perform.setSize(920, 520);
    perform.refreshUiNow();

    auto insets = perform.gpuRendererForTest().gpuInsetsForTest();
    REQUIRE(insets.size() == 2u);
    REQUIRE(insets[0].kind == GpuInsetKind::Shader);
    REQUIRE(insets[0].customGlsl == customGlsl);
    REQUIRE(insets[1].kind == GpuInsetKind::Scene3D);

    // Per-widget iMouse hover + press + drag updates exact normalized coordinates inside ShaderViewport
    perform.mouseDown(makeMouseEventH2(perform, {90.0f, 65.0f}));   // (90-40)/200=0.25, (65-40)/100=0.25
    insets = perform.gpuRendererForTest().gpuInsetsForTest();
    REQUIRE(insets[0].widgetId == shaderWid);
    REQUIRE(insets[0].mouseDown);
    REQUIRE(insets[0].mouseHover);
    REQUIRE(insets[0].mouseNormX == Catch::Approx(0.25f).margin(0.01f));
    REQUIRE(insets[0].mouseNormY == Catch::Approx(0.25f).margin(0.01f));

    perform.mouseDrag(makeMouseEventH2(perform, {190.0f, 115.0f})); // (190-40)/200=0.75, (115-40)/100=0.75
    insets = perform.gpuRendererForTest().gpuInsetsForTest();
    REQUIRE(insets[0].mouseDown);
    REQUIRE(insets[0].mouseNormX == Catch::Approx(0.75f).margin(0.01f));
    REQUIRE(insets[0].mouseNormY == Catch::Approx(0.75f).margin(0.01f));

    perform.mouseUp(makeMouseEventH2(perform, {190.0f, 115.0f}, juce::ModifierKeys{}));
    insets = perform.gpuRendererForTest().gpuInsetsForTest();
    REQUIRE_FALSE(insets[0].mouseDown);
}
