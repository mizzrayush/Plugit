#include "plugit/runtime/WebViewSceneHost.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/WidgetRenderer.h"
#include <juce_gui_extra/juce_gui_extra.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace plugit::runtime {

namespace {

[[nodiscard]] std::string wrapHtmlDocument(const std::string& rawHtml)
{
    if (rawHtml.empty()) {
        return "<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
               "<link rel=\"stylesheet\" href=\"styles.css\"></head>"
               "<body><div id=\"app\"><h1>Plugit WebView2 UI</h1>"
               "<p>Select a template or author custom HTML/CSS/JS.</p></div>"
               "<script src=\"app.js\"></script></body></html>";
    }
    if (rawHtml.find("<html") != std::string::npos || rawHtml.find("<!DOCTYPE") != std::string::npos) {
        std::string doc = rawHtml;
        if (doc.find("styles.css") == std::string::npos) {
            const auto headEnd = doc.find("</head>");
            if (headEnd != std::string::npos)
                doc.insert(headEnd, "<link rel=\"stylesheet\" href=\"styles.css\">");
        }
        if (doc.find("app.js") == std::string::npos) {
            const auto bodyEnd = doc.find("</body>");
            if (bodyEnd != std::string::npos)
                doc.insert(bodyEnd, "<script src=\"app.js\"></script>");
        }
        return doc;
    }
    return "<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
           "<link rel=\"stylesheet\" href=\"styles.css\"></head><body>\n"
           + rawHtml + "\n<script src=\"app.js\"></script></body></html>";
}

[[nodiscard]] std::string plugitJsBridgeBootstrap()
{
    return R"JS(
(function() {
    if (window.__PLUGIT__) return;
    let nextReqId = 1;
    const pending = new Map();
    const teleListeners = [];
    const paramListeners = [];

    if (window.__JUCE__ && window.__JUCE__.backend) {
        window.__JUCE__.backend.addEventListener("__juce__complete", function(ev) {
            const fn = pending.get(ev.promiseId);
            if (fn) {
                pending.delete(ev.promiseId);
                fn(ev.result);
            }
        });
        window.__JUCE__.backend.addEventListener("plugit_telemetry", function(payload) {
            let data = payload;
            if (typeof payload === "string") { try { data = JSON.parse(payload); } catch (_) {} }
            for (const cb of teleListeners) { try { cb(data); } catch (_) {} }
        });
        window.__JUCE__.backend.addEventListener("plugit_paramChanged", function(payload) {
            let data = payload;
            if (typeof payload === "string") { try { data = JSON.parse(payload); } catch (_) {} }
            for (const cb of paramListeners) { try { cb(data); } catch (_) {} }
        });
    }

    function invokeNative(name, params) {
        return new Promise((resolve) => {
            if (!(window.__JUCE__ && window.__JUCE__.backend)) {
                resolve(null);
                return;
            }
            const id = nextReqId++;
            pending.set(id, resolve);
            window.__JUCE__.backend.emitEvent("__juce__invoke", {
                name: name,
                params: params || [],
                resultId: id
            });
        });
    }

    window.__PLUGIT__ = {
        getParams: async function() {
            const r = await invokeNative("plugit_getParams", []);
            if (typeof r === "string") { try { return JSON.parse(r); } catch (_) { return []; } }
            return Array.isArray(r) ? r : [];
        },
        setParam: function(idOrIdx, normVal) {
            return invokeNative("plugit_setParam", [String(idOrIdx), Number(normVal)]);
        },
        noteOn: function(midiNote, velocity) {
            return invokeNative("plugit_noteOn", [Number(midiNote), velocity === undefined ? 100 : Number(velocity)]);
        },
        noteOff: function(midiNote) {
            return invokeNative("plugit_noteOff", [Number(midiNote)]);
        },
        getPresets: async function() {
            const r = await invokeNative("plugit_getPresets", []);
            if (typeof r === "string") { try { return JSON.parse(r); } catch (_) { return []; } }
            return Array.isArray(r) ? r : [];
        },
        recallPreset: function(idx) {
            return invokeNative("plugit_recallPreset", [Number(idx)]);
        },
        onTelemetry: function(cb) { if (typeof cb === "function") teleListeners.push(cb); },
        onParamChanged: function(cb) { if (typeof cb === "function") paramListeners.push(cb); }
    };
})();
)JS";
}

} // namespace

struct WebViewSceneHost::Impl {
    explicit Impl(PlugitAudioProcessor& p) : processor(p) {}
    PlugitAudioProcessor& processor;
    std::string cachedHtml;
    std::string cachedCss;
    std::string cachedJs;
    uint32_t cachedBg = 0xff0d1117u;
#if JUCE_WEB_BROWSER && JUCE_USE_WIN_WEBVIEW2
    std::unique_ptr<juce::WebBrowserComponent> browser;
    bool loadedOnce = false;
#endif
};

WebViewSceneHost::WebViewSceneHost(PlugitAudioProcessor& processor)
    : impl_(std::make_unique<Impl>(processor))
{
#if JUCE_WEB_BROWSER && JUCE_USE_WIN_WEBVIEW2
    const auto userDataDir = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getChildFile("PlugitWebView2UserData");
    userDataDir.createDirectory();

    auto* procPtr = &processor;
    auto options = juce::WebBrowserComponent::Options{}
        .withBackend(juce::WebBrowserComponent::Options::Backend::webview2)
        .withNativeIntegrationEnabled()
        .withKeepPageLoadedWhenBrowserIsHidden()
        .withWinWebView2Options(
            juce::WebBrowserComponent::Options::WinWebView2{}
                .withUserDataFolder(userDataDir)
                .withStatusBarDisabled()
                .withBuiltInErrorPageDisabled()
                .withBackgroundColour(juce::Colour(0xff0b1016u)))
        .withUserScript(plugitJsBridgeBootstrap())
        .withResourceProvider([procPtr](const juce::String& urlPath)
            -> std::optional<juce::WebBrowserComponent::Resource>
        {
            std::optional<VirtualResource> resolved;
            {
                std::lock_guard<std::mutex> lock(procPtr->modelMutex());
                resolved = resolveVirtualResource(procPtr->patchDocument().scene(), urlPath.toStdString());
            }
            if (!resolved.has_value())
                return std::nullopt;
            juce::WebBrowserComponent::Resource out;
            out.mimeType = juce::String(resolved->mimeType);
            out.data.resize(resolved->body.size());
            if (!resolved->body.empty()) {
                const auto* ptr = reinterpret_cast<const std::byte*>(resolved->body.data());
                std::copy(ptr, ptr + resolved->body.size(), out.data.begin());
            }
            return out;
        })
        .withNativeFunction("plugit_getParams", [procPtr](const juce::Array<juce::var>&,
                                                           juce::WebBrowserComponent::NativeFunctionCompletion done) {
            done(juce::String(buildParamsSnapshotJson(*procPtr).dump()));
        })
        .withNativeFunction("plugit_setParam", [procPtr](const juce::Array<juce::var>& args,
                                                           juce::WebBrowserComponent::NativeFunctionCompletion done) {
            const std::string key = args.size() > 0 ? args[0].toString().toStdString() : std::string{};
            const float norm = args.size() > 1 ? static_cast<float>(static_cast<double>(args[1])) : 0.0f;
            done(handleBridgeSetParam(*procPtr, key, norm));
        })
        .withNativeFunction("plugit_noteOn", [procPtr](const juce::Array<juce::var>& args,
                                                         juce::WebBrowserComponent::NativeFunctionCompletion done) {
            const int note = args.size() > 0 ? static_cast<int>(args[0]) : 60;
            const int vel = args.size() > 1 ? static_cast<int>(args[1]) : 100;
            handleBridgeMidiNote(*procPtr, note, vel, true);
            done(true);
        })
        .withNativeFunction("plugit_noteOff", [procPtr](const juce::Array<juce::var>& args,
                                                          juce::WebBrowserComponent::NativeFunctionCompletion done) {
            const int note = args.size() > 0 ? static_cast<int>(args[0]) : 60;
            handleBridgeMidiNote(*procPtr, note, 0, false);
            done(true);
        })
        .withNativeFunction("plugit_getPresets", [procPtr](const juce::Array<juce::var>&,
                                                             juce::WebBrowserComponent::NativeFunctionCompletion done) {
            done(juce::String(buildPresetsSnapshotJson(*procPtr).dump()));
        })
        .withNativeFunction("plugit_recallPreset", [procPtr](const juce::Array<juce::var>& args,
                                                               juce::WebBrowserComponent::NativeFunctionCompletion done) {
            const int idx = args.size() > 0 ? static_cast<int>(args[0]) : 0;
            done(handleBridgeRecallPreset(*procPtr, idx));
        });

    impl_->browser = std::make_unique<juce::WebBrowserComponent>(options);
    addAndMakeVisible(*impl_->browser);
#endif
}

WebViewSceneHost::~WebViewSceneHost() = default;

bool WebViewSceneHost::isWebView2SdkCompiled() noexcept
{
#if defined(PLUGIT_HAS_WEBVIEW2) && PLUGIT_HAS_WEBVIEW2 && JUCE_WEB_BROWSER && JUCE_USE_WIN_WEBVIEW2
    return true;
#else
    return false;
#endif
}

std::optional<WebViewSceneHost::VirtualResource> WebViewSceneHost::resolveVirtualResource(
    const model::SceneModel& scene,
    std::string_view requestPath)
{
    if (requestPath.find("..") != std::string_view::npos)
        return std::nullopt;
    const auto qPos = requestPath.find('?');
    if (qPos != std::string_view::npos)
        requestPath = requestPath.substr(0, qPos);

    if (requestPath == "/" || requestPath == "/index.html" || requestPath == "index.html")
        return VirtualResource{wrapHtmlDocument(scene.webUiHtml), "text/html; charset=utf-8"};
    if (requestPath == "/styles.css" || requestPath == "styles.css")
        return VirtualResource{scene.webUiCss, "text/css; charset=utf-8"};
    if (requestPath == "/app.js" || requestPath == "app.js")
        return VirtualResource{scene.webUiJs, "application/javascript; charset=utf-8"};
    return std::nullopt;
}

nlohmann::json WebViewSceneHost::buildParamsSnapshotJson(PlugitAudioProcessor& proc)
{
    nlohmann::json arr = nlohmann::json::array();
    std::lock_guard<std::mutex> lock(proc.modelMutex());
    const auto& doc = proc.patchDocument();
    const auto& widgets = doc.scene().widgets;
    for (size_t i = 0; i < widgets.size(); ++i) {
        const auto& w = widgets[i];
        if (w.binding.targetNodeId == 0 || w.binding.targetParamName.empty())
            continue;
        const float norm = resolveBindingNormalized(proc, doc, w.binding);
        const float plain = normalizedToPlainWithSkew(norm, w.binding);
        arr.push_back({
            {"index", static_cast<int>(i)},
            {"id", w.binding.exposedParamId.empty() ? w.binding.targetParamName : w.binding.exposedParamId},
            {"param", w.binding.targetParamName},
            {"label", w.label},
            {"norm", norm},
            {"plain", plain},
            {"min", w.binding.minValue},
            {"max", w.binding.maxValue},
            {"unit", w.binding.unit}
        });
    }
    return arr;
}

bool WebViewSceneHost::handleBridgeSetParam(
    PlugitAudioProcessor& proc,
    const std::string& paramIdOrIndex,
    float normalizedValue)
{
    if (paramIdOrIndex.empty())
        return false;
    const float clamped = std::clamp(normalizedValue, 0.0f, 1.0f);
    model::ParameterBindingModel targetBinding{};
    bool found = false;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        const auto& widgets = proc.patchDocument().scene().widgets;
        for (const auto& w : widgets) {
            if (w.binding.targetNodeId == 0 || w.binding.targetParamName.empty())
                continue;
            if (w.binding.exposedParamId == paramIdOrIndex
                || w.binding.targetParamName == paramIdOrIndex
                || w.label == paramIdOrIndex)
            {
                targetBinding = w.binding;
                found = true;
                break;
            }
        }
        if (!found) {
            bool allDigits = true;
            for (unsigned char c : paramIdOrIndex) {
                if (c < '0' || c > '9') { allDigits = false; break; }
            }
            if (allDigits && !paramIdOrIndex.empty()) {
                try {
                    const size_t idx = static_cast<size_t>(std::stoul(paramIdOrIndex));
                    if (idx < widgets.size() && widgets[idx].binding.targetNodeId != 0
                        && !widgets[idx].binding.targetParamName.empty())
                    {
                        targetBinding = widgets[idx].binding;
                        found = true;
                    }
                } catch (...) {}
            }
        }
    }
    if (!found)
        return false;
    const float plain = normalizedToPlainWithSkew(clamped, targetBinding);
    proc.applyWidgetParamChange(targetBinding, plain);
    return true;
}

void WebViewSceneHost::handleBridgeMidiNote(
    PlugitAudioProcessor& proc,
    int midiNote,
    int velocity,
    bool noteOn)
{
    const uint8_t note = static_cast<uint8_t>(std::clamp(midiNote, 0, 127));
    const uint8_t vel = static_cast<uint8_t>(std::clamp(velocity, 0, 127));
    proc.pushEditorMidi(noteOn && vel > 0 ? uint8_t{0x90u} : uint8_t{0x80u}, note, vel);
}

nlohmann::json WebViewSceneHost::buildPresetsSnapshotJson(PlugitAudioProcessor& proc)
{
    nlohmann::json arr = nlohmann::json::array();
    const auto list = proc.listUnifiedPresets();
    for (size_t i = 0; i < list.size(); ++i) {
        arr.push_back({
            {"index", static_cast<int>(i)},
            {"name", list[i].name},
            {"category", list[i].category},
            {"factory", list[i].isFactory}
        });
    }
    return arr;
}

bool WebViewSceneHost::handleBridgeRecallPreset(PlugitAudioProcessor& proc, int index)
{
    const auto list = proc.listUnifiedPresets();
    if (index < 0 || static_cast<size_t>(index) >= list.size())
        return false;
    return proc.applyUnifiedPreset(list[static_cast<size_t>(index)]);
}

void WebViewSceneHost::syncContent(const std::string& html, const std::string& css, const std::string& js, uint32_t bgArgb)
{
    if (impl_->cachedHtml == html && impl_->cachedCss == css
        && impl_->cachedJs == js && impl_->cachedBg == bgArgb
#if JUCE_WEB_BROWSER && JUCE_USE_WIN_WEBVIEW2
        && impl_->loadedOnce
#endif
    ) {
        return;
    }
    impl_->cachedHtml = html;
    impl_->cachedCss = css;
    impl_->cachedJs = js;
    impl_->cachedBg = bgArgb;
    reload();
}

void WebViewSceneHost::reload()
{
#if JUCE_WEB_BROWSER && JUCE_USE_WIN_WEBVIEW2
    if (impl_->browser) {
        impl_->browser->goToURL(juce::WebBrowserComponent::getResourceProviderRoot());
        impl_->loadedOnce = true;
    }
#endif
}

void WebViewSceneHost::pushTelemetry(const core::VisualTelemetryFrame& tele, double beat, double bpm, bool playing)
{
#if JUCE_WEB_BROWSER && JUCE_USE_WIN_WEBVIEW2
    if (!impl_->browser || !impl_->loadedOnce || !isVisible())
        return;
    nlohmann::json spec = nlohmann::json::array();
    for (size_t i = 0; i < 32; ++i)
        spec.push_back(0.5f * (tele.spectrumBins[i * 2] + tele.spectrumBins[i * 2 + 1]));
    nlohmann::json j = {
        {"rmsL", tele.rmsL}, {"rmsR", tele.rmsR},
        {"peakL", tele.peakL}, {"peakR", tele.peakR},
        {"beat", beat}, {"bpm", bpm}, {"playing", playing},
        {"spectrum", spec}
    };
    impl_->browser->emitEventIfBrowserIsVisible("plugit_telemetry", juce::String(j.dump()));
#else
    (void)tele; (void)beat; (void)bpm; (void)playing;
#endif
}

void WebViewSceneHost::notifyParamChanged(const std::string& id, float normalizedValue)
{
#if JUCE_WEB_BROWSER && JUCE_USE_WIN_WEBVIEW2
    if (!impl_->browser || !impl_->loadedOnce || !isVisible())
        return;
    nlohmann::json j = {{"id", id}, {"norm", normalizedValue}};
    impl_->browser->emitEventIfBrowserIsVisible("plugit_paramChanged", juce::String(j.dump()));
#else
    (void)id; (void)normalizedValue;
#endif
}

void WebViewSceneHost::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(impl_->cachedBg));
    if (!isWebView2SdkCompiled()) {
        g.setColour(juce::Colour(0xffe6edf3u));
        g.setFont(14.0f);
        g.drawText("WebView2 SDK unavailable at configure time — fallback canvas active.",
                   getLocalBounds().reduced(16), juce::Justification::centred);
    }
}

void WebViewSceneHost::resized()
{
#if JUCE_WEB_BROWSER && JUCE_USE_WIN_WEBVIEW2
    if (impl_->browser)
        impl_->browser->setBounds(getLocalBounds());
#endif
}

} // namespace plugit::runtime
