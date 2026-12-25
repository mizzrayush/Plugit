#include <catch2/catch_test_macros.hpp>
#include "plugit/editor/NodeInspectorComponent.h"
#include "plugit/editor/SceneEditComponent.h"
#include "plugit/runtime/LicenseOverlayComponent.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/PlugitExportedProcessor.h"
#include "plugit/runtime/ScenePerformComponent.h"
#include "plugit/runtime/WidgetRenderer.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>
#include <filesystem>
#include <mutex>

using namespace plugit;

TEST_CASE("v1.0.0 Hardening: ScenePerformComponent mouseMove does not trigger header actions", "[v100][runtime]")
{
    runtime::PlugitAudioProcessor proc;
    proc.prepareToPlay(48000.0, 256);
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        proc.patchDocument().clear(false);
        auto& sc = proc.patchDocument().scene();
        sc.width = 920.0f;
        sc.height = 520.0f;
        sc.showPerformUtilityBar = true;
    }

    runtime::ScenePerformComponent perf(proc);
    perf.setSize(920, 560);
    perf.notifyPatchReloaded();
    REQUIRE(perf.utilityBarHeight() >= 0);

    const auto& src = juce::Desktop::getInstance().getMainMouseSource();
    const auto now = juce::Time::getCurrentTime();
    for (int x = 10; x < 900; x += 25) {
        juce::MouseEvent ev(src, juce::Point<float>(static_cast<float>(x), 14.0f),
                            juce::ModifierKeys(), 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                            &perf, &perf, now, juce::Point<float>(static_cast<float>(x), 14.0f),
                            now, 0, false);
        REQUIRE_NOTHROW(perf.mouseMove(ev));
    }
}

TEST_CASE("v1.0.0 Hardening: WidgetRenderer tolerates non-string JSON fields on FileDrop", "[v100][runtime]")
{
    runtime::PlugitAudioProcessor proc;
    uint64_t nid = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        proc.patchDocument().clear(false);
        nid = proc.patchDocument().addNode(proc.registry(), "io.audio_player", 0.0f, 0.0f, false);
        if (auto* nm = proc.patchDocument().findNodeRecursive(nid)) {
            nm->state = nlohmann::json::parse(R"json({ "source": 99, "assetPath": true, "filePath": [] })json");
        }
    }
    model::SceneWidgetModel w;
    w.kind = model::SceneWidgetKind::FileDrop;
    w.binding.targetNodeId = nid;
    w.x = 0.0f;
    w.y = 0.0f;
    w.w = 160.0f;
    w.h = 80.0f;

    juce::Image img(juce::Image::ARGB, 160, 80, true);
    juce::Graphics g(img);
    runtime::ScenePaintContext ctx{proc, proc.patchDocument()};
    REQUIRE_NOTHROW(runtime::paintSceneWidget(g, w, ctx));
}

TEST_CASE("v1.0.0 Hardening: NodeInspector handles audio player & VST3 nodes without modelMutex deadlock", "[v100][editor]")
{
    runtime::PlugitAudioProcessor proc;
    uint64_t playerId = 0;
    uint64_t vstId = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        proc.patchDocument().clear(false);
        playerId = proc.patchDocument().addNode(proc.registry(), "io.audio_player", 0.0f, 0.0f, false);
        vstId = proc.patchDocument().addNode(proc.registry(), "host.vst3", 200.0f, 0.0f, false);
    }

    editor::NodeInspectorComponent inspector(proc);
    inspector.setSize(320, 640);
    if (playerId != 0)
        REQUIRE_NOTHROW(inspector.inspectNode(playerId));
    if (vstId != 0)
        REQUIRE_NOTHROW(inspector.inspectNode(vstId));
    REQUIRE_NOTHROW(inspector.inspectNode(0));
}

TEST_CASE("v1.0.0 Hardening: SceneEditComponent refreshes inspector without modelMutex deadlock", "[v100][editor]")
{
    runtime::PlugitAudioProcessor proc;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        proc.patchDocument().clear(false);
        model::SceneWidgetModel w;
        w.kind = model::SceneWidgetKind::RotaryKnob;
        w.label = "Cutoff";
        w.x = 40.0f;
        w.y = 40.0f;
        w.w = 80.0f;
        w.h = 80.0f;
        (void)proc.patchDocument().addSceneWidget(w, false);
    }

    editor::SceneEditComponent sceneEdit(proc);
    sceneEdit.setSize(960, 600);
    REQUIRE_NOTHROW(sceneEdit.refreshInspector());
}

namespace {
bool g_periodicTestAuthorized = true;
int g_periodicTestCalls = 0;

bool testPeriodicLicenseHook(const char*, const char*, const char*, const char*) noexcept
{
    ++g_periodicTestCalls;
    return g_periodicTestAuthorized;
}
} // namespace

TEST_CASE("v1.0.0 Hardening: async licensing HTTPS and periodic hook timer", "[v100][licensing]")
{
    const auto tmpState = std::filesystem::temp_directory_path() / "plugit_v100_async_lic.json";
    std::error_code ec;
    std::filesystem::remove(tmpState, ec);

    runtime::RuntimeConfig cfg;
    cfg.pluginName = "AsyncSynth";
    cfg.companyName = "PlugitTest";
    cfg.enableNetworking = true;
    cfg.licensingUi.enabled = true;
    cfg.licensingUi.activationEndpointUrl = "https://api.example.com/license";
    runtime::PlugitAudioProcessor proc(cfg);
    runtime::LicenseOverlayComponent ov(proc);
    ov.setStateFilePathOverrideForTests(tmpState);

    int calls = 0;
    ov.setHttpPostFnForTests([&](const std::string&, const std::string& body, std::string& resp, std::string&) {
        ++calls;
        if (body.find("\"deactivate\"") != std::string::npos) {
            resp = R"({"ok":true})";
            return true;
        }
        resp = R"({"authorized":true,"message":"OK"})";
        return true;
    });

    ov.attemptActivateAsync("VALID-KEY-1234", "a@b.com");
    REQUIRE_FALSE(ov.isNetworkRequestBusy());
    REQUIRE(ov.isAuthorized());
    ov.deactivateLicenseAsync();
    REQUIRE_FALSE(ov.isNetworkRequestBusy());
    REQUIRE_FALSE(ov.isAuthorized());
    REQUIRE(calls == 2);
    std::filesystem::remove(tmpState, ec);

    g_periodicTestCalls = 0;
    g_periodicTestAuthorized = true;
    runtime::ExportedPluginSpec spec;
    spec.pluginName = "PeriodicLicTest";
    spec.companyName = "PlugitTest";
    spec.onLicensePeriodicCheckFn = &testPeriodicLicenseHook;
    runtime::PlugitExportedProcessor expProc(spec);
    REQUIRE(expProc.isLicenseAuthorized());

    g_periodicTestAuthorized = false;
    expProc.runPeriodicLicenseCheck();
    REQUIRE(g_periodicTestCalls == 1);
    REQUIRE_FALSE(expProc.isLicenseAuthorized());

    g_periodicTestAuthorized = true;
    expProc.runPeriodicLicenseCheck();
    REQUIRE(g_periodicTestCalls == 2);
    REQUIRE(expProc.isLicenseAuthorized());
}
