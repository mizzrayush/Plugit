#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "AllocGuard.h"
#include "plugit/core/VisualTelemetry.h"
#include "plugit/core/scene/SceneScriptEngine.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SceneNodes.h"
#include "plugit/runtime/GameRuntimeSession.h"
#include "plugit/runtime/LiveSceneRuntime.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/ScriptCanvasRenderer.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

using namespace plugit::core;
using namespace plugit::core::scene;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::runtime;

namespace {

uint64_t checksumImage(const juce::Image& img)
{
    if (!img.isValid()) return 0;
    uint64_t acc = 0x9e3779b97f4a7c15ull;
    const int w = img.getWidth();
    const int h = img.getHeight();
    for (int y = 0; y < h; y += 3) {
        for (int x = 0; x < w; x += 3) {
            const uint32_t argb = img.getPixelAt(x, y).getARGB();
            acc ^= static_cast<uint64_t>(argb) + 0x517cc1b727220a95ull + (acc << 6) + (acc >> 2);
        }
    }
    return acc;
}

bool hasNonUniformPixels(const juce::Image& img)
{
    if (!img.isValid() || img.getWidth() < 4 || img.getHeight() < 4) return false;
    const uint32_t first = img.getPixelAt(0, 0).getARGB();
    for (int y = 0; y < img.getHeight(); y += 4) {
        for (int x = 0; x < img.getWidth(); x += 4) {
            if (img.getPixelAt(x, y).getARGB() != first)
                return true;
        }
    }
    return false;
}

} // namespace

TEST_CASE("QuickJS SceneScriptWorker executes ES2023 closures, sandbox, watchdog and event callbacks",
          "[phase5d][wave6][quickjs]")
{
    SceneScriptWorker worker(1500);

    const std::string script = R"JS(
        const makeScale = (factor) => (v) => v * factor;
        const doubler = makeScale(2);
        const sandboxOk = (typeof os === "undefined")
            && (typeof std === "undefined")
            && (typeof require === "undefined");
        out(3, sandboxOk ? 1.0 : 0.0);

        const c = canvas(1);
        c.size(640, 360);
        const btn = c.rect({ x: 10, y: 20, w: "calc(50%w - 10)", h: 40, id: "btn", fill: "#22d3ee" });
        c.star(200, 120, 36, 5, 0.5, "star0");
        const tm = c.tilemap(20, 10, 4, 4, 24);
        tm.setTile(1, 1, 1, 1);
        tm.setTile(2, 1, 1, 1);
        c.view3d(380, 30, 220, 180, "v3d");

        btn.on("click", (evt) => {
            state.clicks = (state.clicks || 0) + 1;
            out(2, doubler(state.clicks) + (evt.x > 0 ? 0.5 : 0.0));
        });
        btn.on("animDone", () => {
            out(4, 9.0);
        });
        c.animate(btn, "x", 10, 110, 0.1, "easeOutCubic");

        state.counter = 7;
        save.game().slot(2).best = 999;
        out(1, 0.85);
    )JS";

    worker.submitScript(script, 0.25, 1500);
    REQUIRE(worker.waitUntilIdle(2500));
    INFO("QuickJS error: " << worker.lastError());
    REQUIRE(worker.lastError().empty());
    REQUIRE_FALSE(worker.timedOut());

    CHECK(worker.readOutput(1) == Catch::Approx(0.85f).margin(0.001f));
    CHECK(worker.readOutput(3) == Catch::Approx(1.0f).margin(0.001f));

    auto& eng = worker.engine();
    CHECK(eng.persistentState().at("counter") == Catch::Approx(7.0));
    CHECK(eng.loadGameSlot(2, "best", 0.0) == Catch::Approx(999.0));

    const auto& c1 = eng.canvas(1);
    REQUIRE(c1.width == Catch::Approx(640.0f));
    REQUIRE(c1.height == Catch::Approx(360.0f));
    REQUIRE(c1.elements.size() >= 4u);

    uint64_t btnId = 0;
    for (const auto& el : c1.elements) {
        if (el.tag == "btn") {
            btnId = el.id;
            CHECK(el.w == Catch::Approx(310.0f).margin(0.5f));
            CHECK(el.h == Catch::Approx(40.0f));
        }
    }
    REQUIRE(btnId != 0);

    // Fire pointer click callback across JS context
    REQUIRE(eng.dispatchPointerEvent(1, btnId, "click", 25.0f, 35.0f, 0.0f));
    CHECK(eng.readOutput(2) == Catch::Approx(2.5f).margin(0.01f));

    // Step animation to completion -> animDone callback sets out(4) = 9.0
    eng.stepAnimations(0.06f, 0.2f, 0.5f, 0.5f);
    eng.stepAnimations(0.06f, 0.2f, 0.5f, 0.5f);
    CHECK(eng.readOutput(4) == Catch::Approx(9.0f).margin(0.01f));

    // Watchdog termination verification (50ms cap on infinite loop)
    const auto t0 = std::chrono::steady_clock::now();
    worker.submitScript("while (true) {}", 0.0, 50);
    REQUIRE(worker.waitUntilIdle(1500));
    const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();
    CHECK(worker.timedOut());
    CHECK(elapsedMs < 1000);
}

TEST_CASE("ScriptCanvasRenderer paints all primitives and hitTestElement returns topmost hit ID",
          "[phase5d][wave6][script_renderer]")
{
    SceneScriptEngine eng;
    std::atomic<bool> abort{false};
    bool timedOut = false;
    std::string err;
    const std::string js = R"JS(
        const c = canvas(1);
        c.size(320, 200);
        c.rect({ x: 10, y: 15, w: 120, h: 60, id: "bgBox", fill: "#1e293b" });
        const g = c.group("grp");
        g.x = 20; g.y = 20; g.w = 200; g.h = 120;
        c.star(160, 100, 42, 6, 0.45, "star");
        c.text(24, 150, "LIVE JS", 18, "lbl");
        const tm = c.tilemap(220, 40, 4, 3, 18);
        tm.setTile(1, 1, 1, 2);
        c.circle(260, 140, 28, "topCircle");
    )JS";
    REQUIRE(eng.executeScript(js, 0.0, 1000, abort));
    INFO("Script error: " << eng.lastError());
    REQUIRE(eng.lastError().empty());
    (void)timedOut;
    (void)err;

    juce::Image img(juce::Image::ARGB, 320, 200, true);
    VisualTelemetryFrame tele{};
    tele.rmsL = 0.4f;
    tele.rmsR = 0.4f;
    {
        juce::Graphics g(img);
        ScriptCanvasRenderer::paintCanvas(g, {0.0f, 0.0f, 320.0f, 200.0f}, eng.canvas(1), &tele, true);
    }
    CHECK(hasNonUniformPixels(img));

    const uint64_t hitTop = ScriptCanvasRenderer::hitTestElement(
        eng.canvas(1), {260.0f, 140.0f}, {0.0f, 0.0f, 320.0f, 200.0f});
    REQUIRE(hitTop != 0);
    const auto* el = eng.canvas(1).findById(hitTop);
    REQUIRE(el != nullptr);
    CHECK(el->tag == "topCircle");
}

TEST_CASE("GameRuntimeSession drives playable 2D platformer, 3D block world, Game Menu, and 0 audio-thread allocs",
          "[phase5d][wave6][game_session]")
{
    // 1. Game Menu Keyboard Navigation across Action / Range / Choice
    {
        std::vector<LiveScene2DRenderer::GameMenuItem> items = {
            {"Start", LiveScene2DRenderer::GameMenuItem::Kind::Action, 0.0f, 1.0f, 0.0f, {}},
            {"Difficulty", LiveScene2DRenderer::GameMenuItem::Kind::Range, 1.0f, 10.0f, 3.0f, {}},
            {"Camera", LiveScene2DRenderer::GameMenuItem::Kind::Choice, 0.0f, 2.0f, 0.0f, {"1P", "3P", "Free"}},
        };
        int sel = 0;
        bool activated = false;
        REQUIRE(GameRuntimeSession::handleGameMenuKey(juce::KeyPress::downKey, items, sel, activated));
        CHECK(sel == 1);
        CHECK_FALSE(activated);
        REQUIRE(GameRuntimeSession::handleGameMenuKey(juce::KeyPress::rightKey, items, sel, activated));
        CHECK(items[1].currentVal > 3.0f);
        REQUIRE(GameRuntimeSession::handleGameMenuKey(juce::KeyPress::downKey, items, sel, activated));
        CHECK(sel == 2);
        REQUIRE(GameRuntimeSession::handleGameMenuKey(juce::KeyPress::returnKey, items, sel, activated));
        CHECK(activated);
        CHECK(items[2].currentVal == Catch::Approx(1.0f));
    }

    // 2. Playable 2D World + Character + Sprite + Audio Gain + ScopedNoAllocs
    {
        PlugitAudioProcessor proc;
        registerAllBuiltinNodes(proc.registry());
        uint64_t wId = 0, cId = 0, sId = 0, rootId = 0, scriptId = 0;
        {
            std::lock_guard<std::mutex> lock(proc.modelMutex());
            auto& doc = proc.patchDocument();
            doc.clear(false);
            wId = doc.addNode(proc.registry(), "scene2d.world", 100.0f, 100.0f, false);
            cId = doc.addNode(proc.registry(), "scene2d.character", 260.0f, 100.0f, false);
            sId = doc.addNode(proc.registry(), "scene2d.sprite", 100.0f, 240.0f, false);
            scriptId = doc.addNode(proc.registry(), "scene.script", 260.0f, 240.0f, false);
            rootId = doc.addNode(proc.registry(), "scene.root", 440.0f, 140.0f, false);
            REQUIRE(doc.addCable(SignalType::SceneObject, sId, 0, wId, 0, false) != 0);
            REQUIRE(doc.addCable(SignalType::SceneObject, cId, 0, wId, 0, false) != 0);
            REQUIRE(doc.addCable(SignalType::SceneObject, wId, 0, rootId, 4, false) != 0);
            REQUIRE(doc.addCable(SignalType::SceneObject, scriptId, 0, rootId, 4, false) != 0);
            if (auto* sn = doc.findNode(scriptId)) {
                if (auto* sb = dynamic_cast<SceneGraphNodeBase*>(sn->processor.get())) {
                    sb->setProgramSource("canvas(1); c.size(320, 200); c.text(8, 22, \"HUD\", 12, \"hud\"); out(1, 0.5);");
                    if (auto* w = sb->asScriptWorker())
                        REQUIRE(w->waitUntilIdle(2000));
                }
            }
        }
        proc.prepareToPlay(48000.0, 256);

        VisualTelemetryFrame tele{};
        tele.rmsL = 0.2f;
        tele.rmsR = 0.2f;

        proc.liveSceneRuntime().tickAndRender(proc, tele, 320, 200, 1.0f / 60.0f);
        REQUIRE(proc.liveSceneRuntime().gameSession().state2D().active);
        const float startX = proc.liveSceneRuntime().gameSession().state2D().player.pos.x;

        // Hold Right ('D') + Jump (' ') via LiveSceneRuntime key routing
        proc.liveSceneRuntime().handleKeyEvent(proc, 'D', true);
        proc.liveSceneRuntime().handleKeyEvent(proc, ' ', true);
        for (int f = 0; f < 10; ++f)
            proc.liveSceneRuntime().tickAndRender(proc, tele, 320, 200, 1.0f / 60.0f);
        proc.liveSceneRuntime().handleKeyEvent(proc, 'D', false);
        proc.liveSceneRuntime().handleKeyEvent(proc, ' ', false);

        const auto& st2 = proc.liveSceneRuntime().gameSession().state2D();
        CHECK(st2.player.pos.x > startX + 0.3f);
        CHECK(st2.coins.size() >= 4u);
        CHECK(hasNonUniformPixels(proc.liveSceneRuntime().getPrimarySceneImage()));

        juce::AudioBuffer<float> audioBuf(2, 256);
        audioBuf.clear();
        juce::MidiBuffer midi;
        {
            plugit::testing::ScopedNoAllocs guard;
            proc.processBlock(audioBuf, midi);
            CHECK(guard.count() == 0);
        }
    }

    // 3. Playable 3D Block World + Character + Enemy
    {
        PlugitAudioProcessor proc;
        registerAllBuiltinNodes(proc.registry());
        uint64_t w3 = 0, ch3 = 0, en3 = 0, view3 = 0;
        {
            std::lock_guard<std::mutex> lock(proc.modelMutex());
            auto& doc = proc.patchDocument();
            doc.clear(false);
            w3 = doc.addNode(proc.registry(), "scene3d.world", 100.0f, 100.0f, false);
            ch3 = doc.addNode(proc.registry(), "scene3d.character", 260.0f, 100.0f, false);
            en3 = doc.addNode(proc.registry(), "scene3d.enemy", 260.0f, 220.0f, false);
            view3 = doc.addNode(proc.registry(), "scene3d.view", 420.0f, 140.0f, false);
            REQUIRE(doc.addCable(SignalType::SceneObject, ch3, 0, view3, 0, false) != 0);
            REQUIRE(doc.addCable(SignalType::SceneObject, en3, 0, view3, 0, false) != 0);
            REQUIRE(doc.addCable(SignalType::SceneObject, w3, 0, view3, 0, false) != 0);
        }
        proc.prepareToPlay(48000.0, 256);

        VisualTelemetryFrame tele{};
        proc.liveSceneRuntime().tickAndRender(proc, tele, 240, 160, 1.0f / 60.0f);
        REQUIRE(proc.liveSceneRuntime().gameSession().state3D().active);
        const float initX = proc.liveSceneRuntime().gameSession().state3D().player.pos.x;

        proc.liveSceneRuntime().handleKeyEvent(proc, 'D', true);
        for (int f = 0; f < 10; ++f)
            proc.liveSceneRuntime().tickAndRender(proc, tele, 240, 160, 1.0f / 60.0f);
        proc.liveSceneRuntime().handleKeyEvent(proc, 'D', false);

        const auto& st3 = proc.liveSceneRuntime().gameSession().state3D();
        CHECK(st3.player.pos.x > initX + 0.2f);
        CHECK(!st3.coins.empty());
        CHECK(proc.liveSceneRuntime().lastPacket().objects.size() >= 3u);
        CHECK(checksumImage(proc.liveSceneRuntime().getPrimarySceneImage()) != 0);
        CHECK(hasNonUniformPixels(proc.liveSceneRuntime().getPrimarySceneImage()));
    }
}
