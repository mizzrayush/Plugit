// Wave H3 Verification Suite: Opt-in JUCE 8 WebView2 UI Mode, Virtual ResourceProvider,
// window.__PLUGIT__ Native Bridge, Export ManifestCodegen, Starter Templates & Headless Safety.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "plugit/editor/SceneWebUiEditorPanel.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/export/ManifestCodegen.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/ScenePerformComponent.h"
#include "plugit/runtime/WebViewSceneHost.h"
#include <filesystem>
#include <string>

using namespace plugit::core;
using namespace plugit::editor;
using namespace plugit::exporter;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::runtime;

TEST_CASE("Wave H3: SceneModel JSON round-trip persists useWebViewUi, webUiHtml, webUiCss & webUiJs",
          "[phase7][webview]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    doc.loadDefaultSubtractiveSynth(reg);
    auto& sc = doc.scene();
    sc.useWebViewUi = true;
    sc.webUiHtml = "<div id=\"root\">SHATTER</div>";
    sc.webUiCss = "body { background: #0b0e10; }";
    sc.webUiJs = "window.__PLUGIT__.setParam(0, 0.5);";

    const auto j = doc.toJson();
    PatchDocument decoded;
    REQUIRE(decoded.fromJson(j, reg));
    const auto& dsc = decoded.scene();
    REQUIRE(dsc.useWebViewUi == true);
    REQUIRE(dsc.webUiHtml == sc.webUiHtml);
    REQUIRE(dsc.webUiCss == sc.webUiCss);
    REQUIRE(dsc.webUiJs == sc.webUiJs);
}

TEST_CASE("Wave H3: WebViewSceneHost virtual resource routing, MIME types, path traversal guard & JS bridge",
          "[phase7][webview]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 64);

    uint64_t gainId = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        gainId = doc.addNode(proc.registry(), "util.gain", 100.0f, 100.0f, false);
        REQUIRE(gainId != 0);
        doc.setNodeParam(gainId, "gain", 1.0f, false);

        auto& sc = doc.scene();
        sc.useWebViewUi = true;
        sc.webUiHtml = "<div id=\"synth\">Hello</div>";
        sc.webUiCss = ".knob { color: #38bdf8; }";
        sc.webUiJs = "console.log('ready');";

        SceneWidgetModel kw;
        kw.id = 9101;
        kw.kind = SceneWidgetKind::RotaryKnob;
        kw.label = "MasterGain";
        kw.binding.targetNodeId = gainId;
        kw.binding.targetParamName = "gain";
        kw.binding.exposedParamId = "master_gain";
        kw.binding.minValue = 0.0f;
        kw.binding.maxValue = 2.0f;
        kw.binding.defaultValue = 1.0f;
        sc.widgets.push_back(kw);
    }

#if defined(_WIN32)
    // WebView2 SDK is compiled in when Microsoft.Web.WebView2 NuGet package is present.
    INFO("WebView2 SDK compiled: " << WebViewSceneHost::isWebView2SdkCompiled());
#endif

    // 1. Virtual resource resolution
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        const auto& sc = proc.patchDocument().scene();
        const auto idxRes = WebViewSceneHost::resolveVirtualResource(sc, "/");
        REQUIRE(idxRes.has_value());
        REQUIRE(idxRes->mimeType == "text/html; charset=utf-8");
        REQUIRE(idxRes->body.find("styles.css") != std::string::npos);
        REQUIRE(idxRes->body.find("app.js") != std::string::npos);
        REQUIRE(idxRes->body.find("<div id=\"synth\">Hello</div>") != std::string::npos);

        const auto cssRes = WebViewSceneHost::resolveVirtualResource(sc, "/styles.css?v=2");
        REQUIRE(cssRes.has_value());
        REQUIRE(cssRes->mimeType == "text/css; charset=utf-8");
        REQUIRE(cssRes->body == ".knob { color: #38bdf8; }");

        const auto jsRes = WebViewSceneHost::resolveVirtualResource(sc, "/app.js");
        REQUIRE(jsRes.has_value());
        REQUIRE(jsRes->mimeType == "application/javascript; charset=utf-8");
        REQUIRE(jsRes->body == "console.log('ready');");

        REQUIRE_FALSE(WebViewSceneHost::resolveVirtualResource(sc, "/../secret.txt").has_value());
        REQUIRE_FALSE(WebViewSceneHost::resolveVirtualResource(sc, "/missing.png").has_value());
    }

    // 2. Native JS bridge: getParams / setParam / noteOn & noteOff
    const auto paramsJson = WebViewSceneHost::buildParamsSnapshotJson(proc);
    REQUIRE(paramsJson.is_array());
    bool sawMasterGain = false;
    for (const auto& entry : paramsJson) {
        if (entry.value("id", "") == "master_gain") {
            sawMasterGain = true;
            REQUIRE(entry.value("norm", -1.0f) == Catch::Approx(0.5f).margin(0.02f));
        }
    }
    REQUIRE(sawMasterGain);

    REQUIRE(WebViewSceneHost::handleBridgeSetParam(proc, "master_gain", 0.75f));
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        const auto* nm = proc.patchDocument().findNode(gainId);
        REQUIRE(nm != nullptr);
        REQUIRE(nm->params.at("gain") == Catch::Approx(1.5f).margin(0.02f));
    }

    WebViewSceneHost::handleBridgeMidiNote(proc, 64, 110, true);
    WebViewSceneHost::handleBridgeMidiNote(proc, 64, 0, false);

    // 3. Headless ScenePerformComponent never spawns WebView2 when not showing
    ScenePerformComponent perform(proc);
    perform.setBounds(0, 0, 920, 520);
    juce::Image headlessImg(juce::Image::ARGB, 920, 520, true);
    {
        juce::Graphics g(headlessImg);
        perform.paintEntireComponent(g, false);
    }
}

TEST_CASE("Wave H3: ManifestCodegen enables WebView2 only when SceneModel::useWebViewUi is true",
          "[phase7][webview]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    doc.loadDefaultSubtractiveSynth(reg);

    ExportRequest req;
    req.sdkRootDir = std::filesystem::path(PLUGIT_REPO_ROOT);
    req.formats = {ExportFormat::Standalone, ExportFormat::VST3, ExportFormat::CLAP};

    // Native UI only -> PLUGIT_ENABLE_WEBVIEW2 OFF, JUCE_WEB_BROWSER=0, no NEEDS_WEBVIEW2
    doc.scene().useWebViewUi = false;
    const auto nativeRep = ExportValidator::validate(doc, req);
    REQUIRE(nativeRep.valid);
    REQUIRE_FALSE(nativeRep.useWebViewUi);
    const auto nativeCmake = ManifestCodegen::renderCMakeLists(nativeRep, req, false);
    REQUIRE(nativeCmake.find("PLUGIT_ENABLE_WEBVIEW2 OFF") != std::string::npos);
    REQUIRE(nativeCmake.find("JUCE_WEB_BROWSER=0") != std::string::npos);
    REQUIRE(nativeCmake.find("NEEDS_WEBVIEW2") == std::string::npos);

    // Opt-in WebView2 UI -> PLUGIT_ENABLE_WEBVIEW2 ON + NEEDS_WEBVIEW2 TRUE
    doc.scene().useWebViewUi = true;
    const auto webRep = ExportValidator::validate(doc, req);
    REQUIRE(webRep.valid);
    REQUIRE(webRep.useWebViewUi);
    const auto webCmake = ManifestCodegen::renderCMakeLists(webRep, req, false);
    REQUIRE(webCmake.find("PLUGIT_ENABLE_WEBVIEW2 ON") != std::string::npos);
    REQUIRE(webCmake.find("NEEDS_WEBVIEW2           TRUE") != std::string::npos);
}

TEST_CASE("Wave H3: SceneWebUiEditorPanel starter templates (SHATTER, SHOAL, ESTELS) wire cleanly to window.__PLUGIT__",
          "[phase7][webview]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());

    const auto& templates = SceneWebUiEditorPanel::starterTemplates();
    REQUIRE(templates.size() >= 3u);
    for (const char* id : {"shatter_radial", "shoal_orbital", "estels_starfield"}) {
        const auto* tpl = SceneWebUiEditorPanel::findTemplate(id);
        REQUIRE(tpl != nullptr);
        REQUIRE_FALSE(tpl->html.empty());
        REQUIRE_FALSE(tpl->css.empty());
        REQUIRE_FALSE(tpl->js.empty());
        REQUIRE(tpl->js.find("window.__PLUGIT__") != std::string::npos);
    }

    SceneWebUiEditorPanel editor(proc);
    editor.setSize(320, 600);
    REQUIRE(editor.applyTemplateById("shatter_radial"));
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        const auto& sc = proc.patchDocument().scene();
        REQUIRE(sc.useWebViewUi == true);
        REQUIRE(sc.webUiHtml.find("SHATTER") != std::string::npos);
    }
}
