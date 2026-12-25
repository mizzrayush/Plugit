#include "plugit/runtime/ScenePerformComponent.h"
#include "plugit/runtime/AraTimelinePainter.h"
#include <plugit_sdk/PlugitNodeUiSdk.h>
#include "plugit/nodes/SceneNodes.h"
#include "plugit/runtime/LiveSceneRuntime.h"
#include "plugit/runtime/MNodesWidgetPainters.h"
#include "plugit/runtime/ParameterFormatting.h"
#include "plugit/runtime/ScriptCanvasRenderer.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <random>

namespace plugit::runtime {

ScenePerformComponent::ScenePerformComponent(PlugitAudioProcessor& processor)
    : processor_(processor)
    , gpuRenderer_(processor)
{
    qwertyHeldNoteBySlot_.fill(-1);
    setWantsKeyboardFocus(true);
    setOpaque(false);
    startTimerHz(30);
}

ScenePerformComponent::~ScenePerformComponent()
{
    stopTimer();
    releaseAllQwertyMidiNotes();
    endActiveGestures();
    if (webViewHost_) {
        removeChildComponent(webViewHost_.get());
        webViewHost_.reset();
    }
    for (auto& kv : customNativeViews_) {
        if (kv.second.comp)
            removeChildComponent(kv.second.comp.get());
    }
    customNativeViews_.clear();
    rackBrowserOverlay_.reset();
    devicePresetOverlay_.reset();
    gpuRenderer_.detach();
}

void ScenePerformComponent::endActiveGestures()
{
    for (const auto& b : activeGestureBindings_)
        processor_.endWidgetParamGesture(b);
    activeGestureBindings_.clear();
}

void ScenePerformComponent::resized()
{
    overlayRepaintNeeded_ = true;
    const float scale = resolveEffectiveScaleFactor();
    gpuRenderer_.updateViewportSize(getWidth(), getHeight(), scale);
    if (webViewHost_)
        webViewHost_->setBounds(getLocalBounds());
    syncCustomNativeViews();
    if (devicePresetOverlay_ && devicePresetOverlay_->isVisible()) {
        devicePresetOverlay_->setBounds(getLocalBounds());
        devicePresetOverlay_->toFront(false);
    }
    if (rackBrowserOverlay_ && rackBrowserOverlay_->isVisible()) {
        rackBrowserOverlay_->setBounds(getLocalBounds());
        rackBrowserOverlay_->toFront(false);
    }
    refreshUiNow();
}

void ScenePerformComponent::syncWebViewHost(
    bool wantWebUi, const std::string& html, const std::string& css, const std::string& js, uint32_t bgArgb)
{
    const bool showWeb = wantWebUi && isShowing() && getPeer() != nullptr && !hasOverlayModal();
    if (!showWeb) {
        if (webViewHost_) {
            removeChildComponent(webViewHost_.get());
            webViewHost_.reset();
        }
        return;
    }
    if (gpuRenderer_.isContextActive())
        gpuRenderer_.detach();
    if (!webViewHost_) {
        webViewHost_ = std::make_unique<WebViewSceneHost>(processor_);
        addAndMakeVisible(*webViewHost_);
        webViewHost_->setBounds(getLocalBounds());
    }
    webViewHost_->syncContent(html, css, js, bgArgb);
    webViewHost_->pushTelemetry(latestTelemetry_, processor_.liveBeat(), processor_.liveBpm(), processor_.livePlaying());
}

void ScenePerformComponent::parentHierarchyChanged()
{
    if (!isShowing() || getPeer() == nullptr) {
        releaseAllQwertyMidiNotes();
        endActiveGestures();
        gpuRenderer_.detach();
        return;
    }
    visibilityChanged();
}

void ScenePerformComponent::visibilityChanged()
{
    if (!isShowing() || getPeer() == nullptr || hasOverlayModal()) {
        releaseAllQwertyMidiNotes();
        endActiveGestures();
        if (webViewHost_) {
            removeChildComponent(webViewHost_.get());
            webViewHost_.reset();
        }
        gpuRenderer_.detach();
        return;
    }
    bool wantGpu = false;
    bool hasGpuInsetWidget = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto& sc = processor_.patchDocument().scene();
        wantGpu = sc.gpuShaderEnabled;
        for (const auto& w : sc.widgets) {
            if (!sc.isWidgetEffectivelyVisible(w)) continue;
            if (w.kind == model::SceneWidgetKind::ShaderViewport
                || w.kind == model::SceneWidgetKind::Viewport3D
                || w.kind == model::SceneWidgetKind::ScriptCanvas)
            {
                hasGpuInsetWidget = true;
                break;
            }
        }
        wantGpu = (wantGpu || hasGpuInsetWidget) && !sc.useWebViewUi;
    }
    if (wantGpu) {
        overlayRepaintNeeded_ = true;
        const float scale = resolveEffectiveScaleFactor();
        gpuRenderer_.updateViewportSize(getWidth(), getHeight(), scale);
        gpuRenderer_.attachIfReady(*this);
        refreshUiNow();
    }
}

void ScenePerformComponent::timerCallback()
{
    if (getPeer() != nullptr) {
        bool anyHeld = false;
        for (int n : qwertyHeldNoteBySlot_) {
            if (n >= 0) {
                anyHeld = true;
                break;
            }
        }
        if (anyHeld) {
            if (!isShowing() || !hasKeyboardFocus(true))
                releaseAllQwertyMidiNotes();
            else
                (void)syncQwertyMidiKeyReleases();
        }
    }
    if (!reducedMotion_)
        animPhaseSec_ += timerDtSec_;
    processor_.readVisualTelemetry(latestTelemetry_);
    applyLiveAppearanceChangers();

    const auto frameT0 = std::chrono::steady_clock::now();
    auto& liveScene = processor_.liveSceneRuntime();
    if (isShowing() && getWidth() > 0 && getHeight() > 0) {
        liveScene.setPausedWhenHidden(false);
        liveScene.tickAndRender(
            processor_,
            latestTelemetry_,
            std::max(160, getWidth()),
            std::max(120, getHeight()),
            timerDtSec_,
            gpuRenderer_.isGl3DPbrActive());
    }
    int desiredHz = liveScene.wants60Fps() ? 60 : 30;

    bool wantGpu = false;
    bool wantWeb = false;
    std::string presetId, customGlsl, webHtml, webCss, webJs;
    uint32_t acc = 0xff38bdf8u, webBg = 0xff0d1117u;
    auto skin = model::SceneSkinPreset::ObsidianCyan;
    float orbX = 0.5f, orbY = 0.5f;
    std::array<float, 8> paramUniformVals{0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f};
    uint64_t overlayHash = 14695981039346656037ull;
    auto mixHash = [&](uint64_t v) noexcept {
        overlayHash ^= v;
        overlayHash *= 1099511628211ull;
    };
    bool hasLiveAnimatedWidget = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto& doc = processor_.patchDocument();
        const auto& sc = doc.scene();
        mixHash(static_cast<uint64_t>(sc.widgets.size()));
        mixHash(static_cast<uint64_t>(sc.panelTitle.size()));
        mixHash(static_cast<uint64_t>(sc.backgroundColor));
        mixHash(static_cast<uint64_t>(sc.accentColor));
        mixHash(static_cast<uint64_t>(sc.skin));
        wantWeb = sc.useWebViewUi;
        if (wantWeb) {
            webHtml = sc.webUiHtml;
            webCss = sc.webUiCss;
            webJs = sc.webUiJs;
            webBg = sc.backgroundColor;
        }
        wantGpu = sc.gpuShaderEnabled && !wantWeb;
        for (const auto& w : sc.widgets) {
            if (!sc.isWidgetEffectivelyVisible(w)) continue;
            mixHash(w.id);
            mixHash(static_cast<uint64_t>(w.kind));
            if (w.binding.targetNodeId != 0 && !w.binding.targetParamName.empty()) {
                const float nv = resolveBindingNormalized(processor_, doc, w.binding);
                mixHash(static_cast<uint64_t>(static_cast<int32_t>(std::lround(nv * 1000.0f))));
            }
            if (w.bindingY.targetNodeId != 0 && !w.bindingY.targetParamName.empty()) {
                const float nvy = resolveBindingNormalized(processor_, doc, w.bindingY);
                mixHash(static_cast<uint64_t>(static_cast<int32_t>(std::lround(nvy * 1000.0f))));
            }
            switch (w.kind) {
            case model::SceneWidgetKind::LevelMeter:
            case model::SceneWidgetKind::ScopeDisplay:
            case model::SceneWidgetKind::SpectrumAnalyzer:
            case model::SceneWidgetKind::AnalogVuDual:
            case model::SceneWidgetKind::TapeReelMeter:
            case model::SceneWidgetKind::LoopRing:
            case model::SceneWidgetKind::ScriptCanvas:
            case model::SceneWidgetKind::StepLaneGrid:
            case model::SceneWidgetKind::RadialStepSequencer:
            case model::SceneWidgetKind::EnvelopeView:
            case model::SceneWidgetKind::AraTimelineEditor:
            case model::SceneWidgetKind::DynamicEq:
                hasLiveAnimatedWidget = true;
                break;
            default:
                break;
            }
        }
        if (!wantWeb && !wantGpu) {
            for (const auto& w : sc.widgets) {
                if (!sc.isWidgetEffectivelyVisible(w)) continue;
                if (w.kind == model::SceneWidgetKind::ShaderViewport
                    || (w.kind == model::SceneWidgetKind::Viewport3D && liveScene.has3DContent()))
                {
                    wantGpu = true;
                    break;
                }
                if (w.kind == model::SceneWidgetKind::ScriptCanvas) {
                    const uint64_t sid = w.scopeNodeId;
                    const auto* snNode = (sid != 0) ? doc.findNodeRecursive(sid) : nullptr;
                    if (snNode && snNode->processor) {
                        if (auto* sn = dynamic_cast<nodes::SceneGraphNodeBase*>(snNode->processor.get())) {
                            if (auto* sw = sn->asScriptWorker(); sw != nullptr && !sw->isBusy()) {
                                const auto& eng = sw->engine();
                                for (uint32_t ci = 1; ci <= 8u; ++ci) {
                                    for (const auto& el : eng.canvas(ci).elements) {
                                        if (el.kind == core::scene::ScriptElemKind::View3D && !el.scene3dPrims.empty()) {
                                            wantGpu = true;
                                            break;
                                        }
                                    }
                                    if (wantGpu) break;
                                }
                            }
                        }
                    }
                    if (wantGpu) break;
                }
            }
        }
        presetId = sc.shaderPresetId;
        customGlsl = sc.customFragmentShader;
        acc = sc.accentColor;
        skin = sc.skin;
        for (const auto& w : sc.widgets) {
            if (w.kind == model::SceneWidgetKind::ShaderOrb || w.kind == model::SceneWidgetKind::XYPad) {
                orbX = resolveBindingNormalized(processor_, doc, w.binding);
                orbY = resolveBindingNormalized(processor_, doc, w.bindingY);
                break;
            }
        }
        for (const auto& ub : sc.shaderUniformBindings) {
            if (ub.uniformIndex < 8 && ub.targetNodeId != 0 && !ub.targetParamName.empty()) {
                model::ParameterBindingModel tmp{};
                tmp.targetNodeId = ub.targetNodeId;
                tmp.targetParamName = ub.targetParamName;
                tmp.minValue = ub.minValue;
                tmp.maxValue = ub.maxValue;
                tmp.skew = ub.skew;
                tmp.defaultValue = ub.minValue + 0.5f * (ub.maxValue - ub.minValue);
                paramUniformVals[ub.uniformIndex] = resolveBindingNormalized(processor_, doc, tmp);
            }
        }
    }
    const std::string nodeShaderCode = liveScene.getActiveShaderCode();
    if (!nodeShaderCode.empty()) {
        wantGpu = true;
        presetId = "custom";
        customGlsl = nodeShaderCode;
    }

    if (hasOverlayModal()) {
        syncWebViewHost(false, {}, {}, {}, 0xff0d1117u);
        if (gpuRenderer_.isContextActive())
            gpuRenderer_.detach();
        repaint();
        return;
    }

    syncWebViewHost(wantWeb, webHtml, webCss, webJs, webBg);
    syncCustomNativeViews();

    if (wantGpu && isShowing() && getPeer() != nullptr) {
        std::vector<GpuInsetDescriptor> insets;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            insets = collectGpuInsets(processor_.patchDocument(), processor_.patchDocument().scene());
        }
        gpuRenderer_.updateGpuInsets(std::move(insets));
        gpuRenderer_.attachIfReady(*this);
        const float scale = resolveEffectiveScaleFactor();
        gpuRenderer_.updateViewportSize(getWidth(), getHeight(), scale);
        gpuRenderer_.updateParamUniforms(paramUniformVals);
        gpuRenderer_.updateShaderConfig(presetId, customGlsl, acc, orbX, orbY, skin);

        mixHash(static_cast<uint64_t>(getWidth()));
        mixHash(static_cast<uint64_t>(getHeight()));
        mixHash(static_cast<uint64_t>(static_cast<int32_t>(std::lround(scale * 100.0f))));
        mixHash(hoveredWidgetId_);
        mixHash(activeWidgetId_);
        mixHash(focusedTabWidgetId_);
        mixHash(hoverPerformHeader_ ? 1ull : 0ull);
        mixHash(static_cast<uint64_t>(activeMidiNote_ + 128));
        uint64_t heldCount = 0;
        for (size_t ni = 0; ni < heldMidiNotes_.size(); ++ni) {
            if (heldMidiNotes_[ni]) {
                ++heldCount;
                mixHash(static_cast<uint64_t>(ni + 1));
            }
        }
        mixHash(heldCount);
        const bool isLivePlaying = processor_.livePlaying();
        const bool hasAudioActivity = (latestTelemetry_.peakL > 0.001f || latestTelemetry_.peakR > 0.001f);
        if (hasLiveAnimatedWidget) {
            const float rmsAvg = 0.5f * (latestTelemetry_.rmsL + latestTelemetry_.rmsR);
            const float pkMax = std::max(latestTelemetry_.peakL, latestTelemetry_.peakR);
            mixHash(static_cast<uint64_t>(static_cast<int32_t>(std::lround(rmsAvg * 200.0f))));
            mixHash(static_cast<uint64_t>(static_cast<int32_t>(std::lround(pkMax * 200.0f))));
            mixHash(static_cast<uint64_t>(static_cast<int64_t>(std::llround(processor_.liveBeat() * 16.0))));
            mixHash(isLivePlaying ? 1ull : 0ull);
        }

        const bool needOverlayUpload = overlayRepaintNeeded_
            || (overlayHash != lastOverlayStateHash_)
            || !gpuRenderer_.hasUploadedOverlay()
            || (hasLiveAnimatedWidget && (hasAudioActivity || isLivePlaying));
        if (needOverlayUpload) {
            paintOverlayAndUpload();
            overlayRepaintNeeded_ = false;
            lastOverlayStateHash_ = overlayHash;
            overlayIdleFrames_ = 0;
        } else {
            ++overlayIdleFrames_;
        }
        const bool triggerGl = needOverlayUpload
            || liveScene.has3DContent()
            || hasAudioActivity
            || isLivePlaying
            || ((overlayIdleFrames_ % 2) == 0);
        gpuRenderer_.updateTelemetry(latestTelemetry_, triggerGl);
    } else {
        if (gpuRenderer_.isContextActive())
            gpuRenderer_.detach();
        repaint();
    }

    const double frameElapsedMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - frameT0).count();
    if (frameElapsedMs > 45.0)
        desiredHz = std::min(desiredHz, 10);
    else if (frameElapsedMs > 20.0)
        desiredHz = std::min(desiredHz, 15);
    if (desiredHz != activeTimerHz_) {
        activeTimerHz_ = desiredHz;
        timerDtSec_ = 1.0f / static_cast<float>(desiredHz);
        startTimerHz(desiredHz);
    }
}

namespace {

[[nodiscard]] model::SceneWidgetModel resolveWidgetForViewport(
    const model::SceneModel& scene,
    const model::SceneWidgetModel& w,
    float compW,
    float compH) noexcept
{
    if (!scene.usesResponsiveLayout())
        return w;
    float sc = 1.0f, offX = 0.0f, offY = 0.0f, logW = scene.width, logH = scene.height;
    scene.computeViewportTransform(compW, compH, sc, offX, offY, logW, logH);
    const auto r = scene.resolveWidgetRect(w, logW, logH);
    model::SceneWidgetModel rw = w;
    rw.x = r.x; rw.y = r.y; rw.w = r.w; rw.h = r.h;
    return rw;
}

} // namespace

juce::Point<float> ScenePerformComponent::toSceneCoords(juce::Point<float> p) const noexcept
{
    const float barY = static_cast<float>(utilityBarHeight());
    float scale = 1.0f, offX = 0.0f, offY = 0.0f, logW = 920.0f, logH = 520.0f;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        processor_.patchDocument().scene().computeViewportTransform(
            static_cast<float>(std::max(1, getWidth())),
            static_cast<float>(std::max(1, getHeight() - static_cast<int>(barY))),
            scale, offX, offY, logW, logH);
    }
    return {(p.x - offX) / scale, (p.y - barY - offY) / scale};
}

juce::Point<float> ScenePerformComponent::sceneToComponentCoords(juce::Point<float> sp) const noexcept
{
    const float barY = static_cast<float>(utilityBarHeight());
    float scale = 1.0f, offX = 0.0f, offY = 0.0f, logW = 920.0f, logH = 520.0f;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        processor_.patchDocument().scene().computeViewportTransform(
            static_cast<float>(std::max(1, getWidth())),
            static_cast<float>(std::max(1, getHeight() - static_cast<int>(barY))),
            scale, offX, offY, logW, logH);
    }
    return {sp.x * scale + offX, sp.y * scale + offY + barY};
}

void ScenePerformComponent::loadCachedBgImage(const std::string& path, const std::string& base64Data)
{
    const std::string effectiveKey = !base64Data.empty()
        ? ("b64:" + std::to_string(base64Data.size()) + ":" + base64Data.substr(0, std::min<size_t>(24, base64Data.size())))
        : path;
    if (effectiveKey == cachedBgImagePath_)
        return;
    cachedBgImagePath_ = effectiveKey;
    cachedBgImage_ = {};
    if (!base64Data.empty()) {
        juce::MemoryOutputStream mos;
        if (juce::Base64::convertFromBase64(mos, juce::String(base64Data)) && mos.getDataSize() > 8) {
            cachedBgImage_ = juce::ImageFileFormat::loadFrom(mos.getData(), mos.getDataSize());
            if (cachedBgImage_.isValid())
                return;
        }
    }
    if (path.empty())
        return;
    const juce::File f(path);
    if (f.existsAsFile())
        cachedBgImage_ = juce::ImageFileFormat::loadFrom(f);
}

void ScenePerformComponent::paintOverlayLocked(
    juce::Graphics& g,
    const model::PatchDocument& doc,
    const model::SceneModel& scene,
    bool gpuBackdropActive)
{
    showPerformUtilityBarCached_.store(scene.showPerformUtilityBar, std::memory_order_relaxed);
    auto nodeTreeHasTransport = [](const auto& self, const model::PatchDocument& d) -> bool {
        for (const auto& n : d.nodes()) {
            if (n.typeId.rfind("seq.", 0) == 0
                || n.typeId == "comp.groove_circle"
                || n.typeId == "comp.chord_lattice"
                || n.typeId == "comp.chord_palette64"
                || n.typeId == "comp.adaptive_music"
                || n.typeId == "midi.euclidean_midi"
                || n.typeId == "midi.markov_melody"
                || n.typeId == "midi.turing_machine"
                || n.typeId == "midi.cellular_1d"
                || n.typeId == "midi.l_system_notes"
                || n.typeId == "midi.arp_pro"
                || n.typeId == "sampler.clip_track")
            {
                return true;
            }
            if (n.subgraph && self(self, *n.subgraph))
                return true;
        }
        return false;
    };
    patchHasTransportCached_ = nodeTreeHasTransport(nodeTreeHasTransport, doc);
    loadCachedBgImage(scene.backgroundImagePath, scene.backgroundImageDataBase64);
    if (gpuBackdropActive && processor_.liveSceneRuntime().hasLiveSceneContent()
        && processor_.liveSceneRuntime().has2DOverlay())
    {
        const auto& hudImg = processor_.liveSceneRuntime().get2DOverlayImage();
        if (hudImg.isValid()) {
            g.drawImage(hudImg, getLocalBounds().toFloat(),
                        juce::RectanglePlacement::stretchToFit, false);
        }
    }

    const float barY = static_cast<float>(utilityBarHeight());
    float scale = 1.0f, offX = 0.0f, offY = 0.0f, logW = scene.width, logH = scene.height;
    scene.computeViewportTransform(
        static_cast<float>(std::max(1, getWidth())),
        static_cast<float>(std::max(1, getHeight() - static_cast<int>(barY))),
        scale, offX, offY, logW, logH);
    offY += barY;

    const bool useResp = scene.usesResponsiveLayout();
    model::SceneModel respSceneCopy;
    if (useResp) {
        respSceneCopy = scene;
        respSceneCopy.width = logW;
        respSceneCopy.height = logH;
        for (auto& rw : respSceneCopy.widgets) {
            const auto rr = scene.resolveWidgetRect(rw, logW, logH);
            rw.x = rr.x; rw.y = rr.y; rw.w = rr.w; rw.h = rr.h;
        }
    }
    const model::SceneModel& effScene = useResp ? respSceneCopy : scene;

    g.saveState();
    g.addTransform(juce::AffineTransform::scale(scale).translated(offX, offY));

    if (cachedBgImage_.isValid()) {
        const juce::Rectangle<float> sheet(0.0f, 0.0f, effScene.width, effScene.height);
        g.saveState();
        g.reduceClipRegion(sheet.toNearestInt());
        if (effScene.backgroundImageMode == 3) {
            const int iw = std::max(1, cachedBgImage_.getWidth());
            const int ih = std::max(1, cachedBgImage_.getHeight());
            for (int ty = 0; ty < static_cast<int>(effScene.height); ty += ih)
                for (int tx = 0; tx < static_cast<int>(effScene.width); tx += iw)
                    g.drawImageAt(cachedBgImage_, tx, ty);
        } else {
            juce::RectanglePlacement rp = juce::RectanglePlacement::fillDestination;
            if (effScene.backgroundImageMode == 1) rp = juce::RectanglePlacement::centred;
            else if (effScene.backgroundImageMode == 2) rp = juce::RectanglePlacement::stretchToFit;
            g.drawImage(cachedBgImage_, sheet, rp);
        }
        g.restoreState();
    }

    const auto title = effScene.panelTitle.empty() ? juce::String(doc.name()) : juce::String(effScene.panelTitle);
    HardwareSkinRenderer::paintPanelHeaderAndChrome(g, effScene, title);

    const float ovScale = resolveEffectiveScaleFactor();
    ScenePaintContext ctx{
        processor_, doc, false, activeWidgetId_, activeMidiNote_,
        &latestTelemetry_, animPhaseSec_, activeKind_ == model::SceneWidgetKind::DiceButton,
        nullptr, focusedTabWidgetId_, focusedTabAxis_, &heldMidiNotes_,
        gpuBackdropActive ? &uiOverlayImage_ : nullptr,
        juce::AffineTransform::scale(scale).translated(offX, offY).followedBy(juce::AffineTransform::scale(ovScale)),
        gpuBackdropActive,
        &eqState_
    };
    for (const auto& w : effScene.widgets) {
        if (!effScene.isWidgetEffectivelyVisible(w))
            continue;
        ctx.rackOverlay = (w.kind == model::SceneWidgetKind::RackCanvas
                           && (activeWidgetId_ == 0 || activeWidgetId_ == w.id))
            ? &rackOverlay_ : nullptr;
        paintSceneWidget(g, w, ctx);
        if (focusedTabWidgetId_ != 0 && w.id == focusedTabWidgetId_) {
            const auto fwRect = juce::Rectangle<float>(w.x, w.y, w.w, w.h).expanded(2.0f);
            const auto ringCol = (focusedTabAxis_ == 1) ? juce::Colour(0xfff59e0bu) : juce::Colour(0xff22d3eeu);
            g.setColour(ringCol);
            g.drawRoundedRectangle(fwRect, 6.0f, 1.8f);
            if (w.kind == model::SceneWidgetKind::XYPad || w.kind == model::SceneWidgetKind::StateMorpher
                || w.kind == model::SceneWidgetKind::ShaderOrb || w.kind == model::SceneWidgetKind::RangeSlider)
            {
                g.setFont(8.5f);
                g.drawText(focusedTabAxis_ == 1 ? "Y" : "X", fwRect.withWidth(14.0f).withHeight(12.0f), juce::Justification::centred);
            }
        }
        if (w.binding.targetNodeId != 0 && !w.binding.targetParamName.empty()) {
            const int32_t slot = processor_.resolveSlotForBinding(w.binding);
            if (slot >= 0) {
                const bool isArmed = (processor_.midiLearnArmedSlot() == slot);
                const int cc = processor_.midiCcForSlot(slot);
                if (isArmed) {
                    const float pulse = 0.55f + 0.45f * std::sin(animPhaseSec_ * 6.0f);
                    const auto wr = juce::Rectangle<float>(w.x, w.y, w.w, w.h);
                    g.setColour(juce::Colour(0xfff59e0bu).withAlpha(pulse));
                    g.drawRoundedRectangle(wr.expanded(1.5f), 6.0f, 1.8f);
                    const juce::Rectangle<float> pill(wr.getRight() - 42.0f, wr.getY() + 2.0f, 40.0f, 14.0f);
                    g.setColour(juce::Colour(0xd978350fu));
                    g.fillRoundedRectangle(pill, 3.0f);
                    g.setColour(juce::Colour(0xfffde68au));
                    g.setFont(juce::FontOptions(8.5f, juce::Font::bold));
                    g.drawText("LEARN", pill, juce::Justification::centred);
                } else if (cc >= 0) {
                    const juce::Rectangle<float> pill(w.x + w.w - 34.0f, w.y + 2.0f, 32.0f, 13.0f);
                    g.setColour(juce::Colour(0xcc083344u));
                    g.fillRoundedRectangle(pill, 3.0f);
                    g.setColour(juce::Colour(0xff22d3eeu));
                    g.setFont(juce::FontOptions(8.0f, juce::Font::bold));
                    g.drawText("CC" + juce::String(cc), pill, juce::Justification::centred);
                }
            }
        }
    }

    paintPanelJackWires(g, effScene, jackDragSrcId_, jackDragCursorScene_, hoveredWidgetId_, jackDragHoverDstId_);

    g.restoreState();

    if (hoveredTooltip_.isNotEmpty()) {
        const auto tipRect = juce::Rectangle<float>(12.0f, static_cast<float>(getHeight()) - 30.0f,
                                                    std::min(360.0f, static_cast<float>(getWidth()) - 24.0f), 22.0f);
        g.setColour(juce::Colour(scene.tooltipBgColor));
        g.fillRoundedRectangle(tipRect, 5.0f);
        g.setColour(juce::Colour(0xff22d3ee));
        g.drawRoundedRectangle(tipRect, 5.0f, 1.0f);
        g.setColour(juce::Colour(scene.tooltipTextColor));
        g.setFont(11.0f);
        g.drawText(hoveredTooltip_, tipRect.reduced(8.0f, 0.0f), juce::Justification::centredLeft, true);
    }

    if (patchHasTransportCached_ && getWidth() >= 300) {
        const bool stPlay = processor_.standalonePlaying();
        const bool livePlay = processor_.livePlaying();
        const juce::Rectangle<float> playPill(static_cast<float>(getWidth()) - 122.0f, 8.0f, 110.0f, 26.0f);
        if (stPlay) {
            g.setColour(juce::Colour(0xeb065f46));
            g.fillRoundedRectangle(playPill, 6.0f);
            g.setColour(juce::Colour(0xff34d399));
            g.drawRoundedRectangle(playPill, 6.0f, 1.5f);
            g.setColour(juce::Colours::white);
            g.setFont(juce::FontOptions(11.0f, juce::Font::bold));
            g.drawText("■ PLAYING", playPill, juce::Justification::centred);
        } else if (livePlay) {
            g.setColour(juce::Colour(0xeb0e7490));
            g.fillRoundedRectangle(playPill, 6.0f);
            g.setColour(juce::Colour(0xff22d3ee));
            g.drawRoundedRectangle(playPill, 6.0f, 1.5f);
            g.setColour(juce::Colours::white);
            g.setFont(juce::FontOptions(11.0f, juce::Font::bold));
            g.drawText("♪ KEY RUN", playPill, juce::Justification::centred);
        } else {
            const float pulse = 0.65f + 0.35f * (0.5f + 0.5f * std::sin(animPhaseSec_ * 3.8f));
            const auto acc = juce::Colour(scene.accentColor != 0 ? scene.accentColor : 0xfff59e0bu);
            g.setColour(juce::Colour(0xe8141c28));
            g.fillRoundedRectangle(playPill, 6.0f);
            g.setColour(acc.withAlpha(pulse));
            g.drawRoundedRectangle(playPill, 6.0f, 1.5f);
            g.setColour(juce::Colours::white);
            g.setFont(juce::FontOptions(11.0f, juce::Font::bold));
            g.drawText("▶ PLAY SEQ", playPill, juce::Justification::centred);
        }
    }

    if (onRequestExitPerform && hoverPerformHeader_) {
        const float editX = patchHasTransportCached_
            ? (static_cast<float>(getWidth()) - 270.0f)
            : (static_cast<float>(getWidth()) - 154.0f);
        const juce::Rectangle<float> hdrPill(editX, 8.0f, 142.0f, 24.0f);
        g.setColour(juce::Colour(0xeb0e1822));
        g.fillRoundedRectangle(hdrPill, 6.0f);
        g.setColour(juce::Colour(0xff22d3ee));
        g.drawRoundedRectangle(hdrPill, 6.0f, 1.2f);
        g.setColour(juce::Colours::white);
        g.setFont(juce::FontOptions(11.0f, juce::Font::bold));
        g.drawText("Edit Panel (Ctrl+P)", hdrPill, juce::Justification::centred);
    }
    paintUtilityBar(g);
}

void ScenePerformComponent::paintOverlayAndUpload()
{
    const int w = getWidth();
    const int h = getHeight();
    if (w <= 0 || h <= 0)
        return;

    const float scale = resolveEffectiveScaleFactor();
    const int pxW = std::clamp(static_cast<int>(std::lround(static_cast<float>(w) * scale)), 1, 4096);
    const int pxH = std::clamp(static_cast<int>(std::lround(static_cast<float>(h) * scale)), 1, 4096);

    if (!uiOverlayImage_.isValid() || uiOverlayImage_.getWidth() != pxW || uiOverlayImage_.getHeight() != pxH)
        uiOverlayImage_ = juce::Image(juce::Image::ARGB, pxW, pxH, true, juce::SoftwareImageType());
    else
        uiOverlayImage_.clear(uiOverlayImage_.getBounds(), juce::Colours::transparentBlack);

    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        juce::Graphics og(uiOverlayImage_);
        og.addTransform(juce::AffineTransform::scale(scale));
        paintOverlayLocked(og, processor_.patchDocument(), processor_.patchDocument().scene(), true);
    }
    gpuRenderer_.uploadUiOverlay(uiOverlayImage_);
}

std::vector<GpuInsetDescriptor> ScenePerformComponent::collectGpuInsets(
    const model::PatchDocument& doc, const model::SceneModel& scene) const
{
    std::vector<GpuInsetDescriptor> out;
    const int compW = std::max(1, getWidth());
    const int compH = std::max(1, getHeight());
    float sc = 1.0f, offX = 0.0f, offY = 0.0f, logW = scene.width, logH = scene.height;
    scene.computeViewportTransform(static_cast<float>(compW), static_cast<float>(compH), sc, offX, offY, logW, logH);

    auto pushRect = [&](GpuInsetDescriptor& d, juce::Rectangle<float> sr, float radiusScene) {
        d.normX = (sr.getX() * sc + offX) / static_cast<float>(compW);
        d.normY = (sr.getY() * sc + offY) / static_cast<float>(compH);
        d.normW = (sr.getWidth() * sc) / static_cast<float>(compW);
        d.normH = (sr.getHeight() * sc) / static_cast<float>(compH);
        d.cornerRadiusPx = radiusScene * sc;
    };

    auto findFirstScript = [&]() -> const model::NodeModel* {
        for (const auto& n : doc.nodes()) {
            if (!n.processor) continue;
            if (auto* sn = dynamic_cast<nodes::SceneGraphNodeBase*>(n.processor.get())) {
                if (sn->asScriptWorker() != nullptr)
                    return &n;
            }
        }
        return nullptr;
    };

    const bool hasLive3D = processor_.liveSceneRuntime().has3DContent();
    for (const auto& rawW : scene.widgets) {
        if (!scene.isWidgetEffectivelyVisible(rawW))
            continue;
        const auto rr = scene.resolveWidgetRect(rawW, logW, logH);
        model::SceneWidgetModel w = rawW;
        w.x = rr.x; w.y = rr.y; w.w = rr.w; w.h = rr.h;
        if (w.kind == model::SceneWidgetKind::ShaderViewport) {
            GpuInsetDescriptor d;
            d.widgetId = w.id;
            d.kind = GpuInsetKind::Shader;
            d.presetId = w.shaderPresetId;
            d.customGlsl = w.customFragmentShader;
            d.accentArgb = (w.accentColor != 0u) ? w.accentColor : scene.accentColor;
            if (const auto it = insetMouseStates_.find(w.id); it != insetMouseStates_.end()) {
                d.mouseNormX = it->second.normX;
                d.mouseNormY = it->second.normY;
                d.mouseDown = it->second.down;
                d.mouseHover = it->second.hover;
            }
            pushRect(d, juce::Rectangle<float>(w.x, w.y, w.w, w.h), w.cornerRadius);
            out.push_back(std::move(d));
        } else if (w.kind == model::SceneWidgetKind::Viewport3D && hasLive3D) {
            GpuInsetDescriptor d;
            d.widgetId = w.id;
            d.kind = GpuInsetKind::Scene3D;
            d.accentArgb = (w.accentColor != 0u) ? w.accentColor : scene.accentColor;
            pushRect(d, juce::Rectangle<float>(w.x, w.y, w.w, w.h), w.cornerRadius);
            out.push_back(std::move(d));
        } else if (w.kind == model::SceneWidgetKind::ScriptCanvas) {
            const auto* nm = (w.scopeNodeId != 0) ? doc.findNodeRecursive(w.scopeNodeId) : findFirstScript();
            if (!nm || !nm->processor)
                continue;
            auto* sn = dynamic_cast<nodes::SceneGraphNodeBase*>(nm->processor.get());
            auto* sw = sn ? sn->asScriptWorker() : nullptr;
            if (sw == nullptr || sw->isBusy())
                continue;
            const auto& eng = sw->engine();
            for (uint32_t ci = 1; ci <= 8u; ++ci) {
                const auto& c = eng.canvas(ci);
                if (c.elements.empty())
                    continue;
                const float csx = w.w / std::max(16.0f, c.width);
                const float csy = w.h / std::max(16.0f, c.height);
                for (const auto& el : c.elements) {
                    if (el.kind != core::scene::ScriptElemKind::View3D || el.alpha <= 1.0e-3f)
                        continue;
                    const bool hasGeo = std::any_of(el.scene3dPrims.begin(), el.scene3dPrims.end(),
                        [](const auto& p) { return p.kind != "cam" && p.kind != "light"; });
                    if (!hasGeo)
                        continue;
                    const float esc = std::max(0.05f, el.scale);
                    juce::Rectangle<float> elRect(w.x + el.x * csx, w.y + el.y * csy, el.w * csx, el.h * csy);
                    if (std::abs(esc - 1.0f) >= 1.0e-4f) {
                        const float nw = elRect.getWidth() * esc;
                        const float nh = elRect.getHeight() * esc;
                        elRect = juce::Rectangle<float>(
                            elRect.getCentreX() - nw * 0.5f, elRect.getCentreY() - nh * 0.5f, nw, nh);
                    }
                    GpuInsetDescriptor d;
                    d.widgetId = w.id ^ (el.id * 0x9e3779b97f4a7c15ull);
                    d.kind = GpuInsetKind::ScriptView3D;
                    d.accentArgb = el.fillArgb;
                    pushRect(d, elRect, 6.0f);
                    const int pw = std::clamp(static_cast<int>(std::lround(elRect.getWidth() * sc)), 32, 1024);
                    const int ph = std::clamp(static_cast<int>(std::lround(elRect.getHeight() * sc)), 32, 1024);
                    d.script3DPacket = ScriptCanvasRenderer::buildView3DPacket(el, pw, ph);
                    out.push_back(std::move(d));
                }
            }
        }
    }
    return out;
}

void ScenePerformComponent::syncInsetHover(uint64_t hoveredShaderWid, juce::Point<float> scenePt, const model::SceneModel& scene)
{
    for (auto& kv : insetMouseStates_)
        kv.second.hover = (kv.first == hoveredShaderWid);
    if (hoveredShaderWid != 0) {
        if (const auto* rawW = scene.findWidget(hoveredShaderWid)) {
            const auto rw = resolveWidgetForViewport(scene, *rawW, static_cast<float>(std::max(1, getWidth())), static_cast<float>(std::max(1, getHeight())));
            auto& st = insetMouseStates_[hoveredShaderWid];
            st.normX = std::clamp((scenePt.x - rw.x) / std::max(1.0f, rw.w), 0.0f, 1.0f);
            st.normY = std::clamp((scenePt.y - rw.y) / std::max(1.0f, rw.h), 0.0f, 1.0f);
            st.hover = true;
        }
    }
}

void ScenePerformComponent::notifyPatchReloaded()
{
    endActiveGestures();
    activeWidgetId_ = 0;
    hoveredWidgetId_ = 0;
    focusedTabWidgetId_ = 0;
    jackDragSrcId_ = 0;
    jackDragMovingWireId_ = 0;
    jackDragHoverDstId_ = 0;
    draggingStateDotIdx_ = -1;
    activeMidiNote_ = -1;
    syncCustomNativeViews();
    releaseAllQwertyMidiNotes();
    heldMidiNotes_.fill(false);
    hoveredTooltip_.clear();
    cachedBgImagePath_.clear();
    cachedBgImage_ = {};
    overlayRepaintNeeded_ = true;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        showPerformUtilityBarCached_.store(processor_.patchDocument().scene().showPerformUtilityBar,
                                           std::memory_order_relaxed);
    }
    if (hasOverlayModal()) {
        if (rackBrowserOverlay_)
            rackBrowserOverlay_.reset();
        closeDevicePresetOverlay();
        return;
    }
    refreshUiNow();
}

void ScenePerformComponent::refreshUiNow()
{
    overlayRepaintNeeded_ = true;
    std::vector<GpuInsetDescriptor> insets;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        insets = collectGpuInsets(processor_.patchDocument(), processor_.patchDocument().scene());
    }
    gpuRenderer_.updateGpuInsets(std::move(insets));

    if (gpuRenderer_.isContextActive()) {
        std::array<float, 8> paramUniformVals{0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f};
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            const auto& doc = processor_.patchDocument();
            for (const auto& ub : doc.scene().shaderUniformBindings) {
                if (ub.uniformIndex < 8 && ub.targetNodeId != 0 && !ub.targetParamName.empty()) {
                    model::ParameterBindingModel tmp{};
                    tmp.targetNodeId = ub.targetNodeId;
                    tmp.targetParamName = ub.targetParamName;
                    tmp.minValue = ub.minValue;
                    tmp.maxValue = ub.maxValue;
                    tmp.skew = ub.skew;
                    tmp.defaultValue = ub.minValue + 0.5f * (ub.maxValue - ub.minValue);
                    paramUniformVals[ub.uniformIndex] = resolveBindingNormalized(processor_, doc, tmp);
                }
            }
        }
        gpuRenderer_.updateParamUniforms(paramUniformVals);
        paintOverlayAndUpload();
        gpuRenderer_.updateTelemetry(latestTelemetry_);
    } else {
        repaint();
    }
}

void ScenePerformComponent::paint(juce::Graphics& g)
{
    // When OpenGLContext owns presentation (setComponentPaintingEnabled(false)),
    // GPU thread renders both backdrop and UI overlay texture directly.
    if (gpuRenderer_.isContextActive())
        return;

    std::lock_guard<std::mutex> lock(processor_.modelMutex());
    const auto& doc = processor_.patchDocument();
    const auto& scene = doc.scene();

    SceneGpuRenderer::paintSoftwareShaderBackdrop(
        g, getLocalBounds().toFloat(), scene, latestTelemetry_, animPhaseSec_);

    if (processor_.liveSceneRuntime().hasLiveSceneContent()) {
        const auto& liveImg = processor_.liveSceneRuntime().getPrimarySceneImage();
        if (liveImg.isValid()) {
            g.drawImage(liveImg, getLocalBounds().toFloat(),
                        juce::RectanglePlacement::stretchToFit, false);
        }
    }

    paintOverlayLocked(g, doc, scene, false);
}

void ScenePerformComponent::mouseMove(const juce::MouseEvent& e)
{
    const bool nextHdr = (onRequestExitPerform != nullptr && e.position.y <= 36.0f);
    const auto sp = toSceneCoords(e.position);
    juce::String tip;
    if (utilityBarHeight() > 0 && e.position.y < static_cast<float>(utilityBarHeight())) {
        tip = "Perform Utility Bar: A/B compare, copy, Undo/Redo, Mod routing, live Scope";
        if (nextHdr != hoverPerformHeader_ || tip != hoveredTooltip_ || hoveredWidgetId_ != 0) {
            hoverPerformHeader_ = nextHdr;
            hoveredTooltip_ = tip;
            hoveredWidgetId_ = 0;
            refreshUiNow();
        }
        return;
    }

    if (patchHasTransportCached_ && getWidth() >= 300
        && juce::Rectangle<float>(static_cast<float>(getWidth()) - 122.0f, 8.0f, 110.0f, 26.0f).contains(e.position))
    {
        tip = "Play / Stop Sequencer (Click, press Space, or hold any Piano Key)";
    }
    uint64_t hovId = 0;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto& scene = processor_.patchDocument().scene();
        for (auto it = scene.widgets.rbegin(); it != scene.widgets.rend(); ++it) {
            if (!scene.isWidgetEffectivelyVisible(*it)) continue;
            if (it->kind == model::SceneWidgetKind::Shape
                || it->kind == model::SceneWidgetKind::PolygonShadow)
                continue;
            if (it->kind == model::SceneWidgetKind::Label && it->tooltip.empty())
                continue;
            const auto rw = resolveWidgetForViewport(scene, *it, static_cast<float>(std::max(1, getWidth())), static_cast<float>(std::max(1, getHeight())));
            if (juce::Rectangle<float>(rw.x, rw.y, rw.w, rw.h).contains(sp)) {
                tip = juce::String(it->tooltip);
                if (it->kind == model::SceneWidgetKind::RackCanvas) {
                    const auto rh = RackCanvasRuntime::hitTest(
                        juce::Rectangle<float>(rw.x, rw.y, rw.w, rw.h),
                        it->rackState, sp, it->rackState.showToolbar);
                    if (rh.kind == RackHitResult::Kind::ToolbarAddMod)
                        tip = "+ Module: Add a new Eurorack oscillator, filter, LFO, or effect module";
                    else if (rh.kind == RackHitResult::Kind::ToolbarFit)
                        tip = "Fit: Zoom & center rack rails inside the bay";
                    else if (rh.kind == RackHitResult::Kind::ToolbarUndo)
                        tip = "Undo last rack module, move, or cable change";
                    else if (rh.kind == RackHitResult::Kind::ToolbarRedo)
                        tip = "Redo undone rack change";
                    else if (rh.kind == RackHitResult::Kind::ModuleJack) {
                        const auto* rm = it->rackState.findModule(rh.moduleId);
                        tip = juce::String(rm ? rm->title : "Module") + " [" + juce::String(rh.jackId)
                            + (rh.jackIsOutput ? " Out] — Drag to an Input jack to patch" : " In] — Drag from Output to patch, Right-click to unplug");
                    } else if (rh.kind == RackHitResult::Kind::ModuleKnob) {
                        const auto* rm = it->rackState.findModule(rh.moduleId);
                        float pv = 0.0f;
                        if (rm && rm->params.contains(rh.paramKey)) pv = rm->params.at(rh.paramKey);
                        tip = juce::String(rm ? rm->title : "Module") + " • " + juce::String(rh.paramKey)
                            + " = " + juce::String(pv, 2) + " (Drag up/down to adjust)";
                    } else if (rh.kind == RackHitResult::Kind::ModuleBody) {
                        const auto* rm = it->rackState.findModule(rh.moduleId);
                        tip = juce::String(rm ? rm->title : "Module")
                            + " — Drag horizontally/between rows to move • Right-click to duplicate or delete";
                    } else {
                        tip = "Eurorack Bay: Drag background to pan • Mouse wheel to zoom • Click '+ Module' to add";
                    }
                } else if (it->kind == model::SceneWidgetKind::States && tip.isEmpty() && !scene.states.empty()) {
                    const float saveW = 42.0f, recW = 38.0f;
                    const float pillsW = std::max(40.0f, it->w - saveW - recW - 10.0f);
                    const int count = std::max(4, static_cast<int>(scene.states.size()));
                    const int idx = std::clamp(static_cast<int>(((sp.x - (it->x + 4.0f)) / pillsW) * static_cast<float>(count)), 0, count - 1);
                    if (static_cast<size_t>(idx) < scene.states.size())
                        tip = "S" + juce::String(idx + 1) + ": " + juce::String(scene.states[static_cast<size_t>(idx)].name) + " (Right-click for menu)";
                } else if (it->kind == model::SceneWidgetKind::MseEditor && tip.isEmpty()) {
                    tip = "Drag curve handles (A/B/S/R or P1/P2/P3/Hz) or click Init / Pluck / Pad / Gate";
                } else if (it->kind == model::SceneWidgetKind::SpectrumAnalyzer && tip.isEmpty()) {
                    tip = "Live Audio FFT Spectrum Display — Play notes or pass audio to visualize";
                } else if (it->kind == model::SceneWidgetKind::ScopeDisplay && tip.isEmpty()) {
                    tip = "Live Time-Domain Oscilloscope — Play notes or pass audio to visualize";
                }
                hovId = it->id;
                if (it->kind == model::SceneWidgetKind::ShaderViewport)
                    syncInsetHover(it->id, sp, scene);
                else
                    syncInsetHover(0, sp, scene);
                break;
            }
        }
        if (hovId == 0)
            syncInsetHover(0, sp, scene);
    }
    bool liveHoverDirty = false;
    if (hovId == 0 && processor_.liveSceneRuntime().hasLiveSceneContent()) {
        liveHoverDirty = processor_.liveSceneRuntime().handleMouseMove(
            processor_, e.position, getLocalBounds().toFloat());
    }
    if (nextHdr != hoverPerformHeader_ || tip != hoveredTooltip_ || hovId != hoveredWidgetId_ || liveHoverDirty) {
        hoverPerformHeader_ = nextHdr;
        hoveredTooltip_ = tip;
        hoveredWidgetId_ = hovId;
        refreshUiNow();
    }
}

void ScenePerformComponent::mouseExit(const juce::MouseEvent&)
{
    overlayRepaintNeeded_ = true;
    bool insetDirty = false;
    for (auto& kv : insetMouseStates_) {
        if (kv.second.hover) {
            kv.second.hover = false;
            insetDirty = true;
        }
    }
    if (hoverPerformHeader_ || hoveredTooltip_.isNotEmpty() || insetDirty) {
        hoverPerformHeader_ = false;
        hoveredTooltip_.clear();
        refreshUiNow();
    }
}

void ScenePerformComponent::triggerKeyboardAt(const model::SceneWidgetModel& w, juce::Point<float> scenePt)
{
    std::string effKb = w.widgetStyle;
    if (effKb.empty()) {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        effKb = processor_.patchDocument().scene().keyboardStyle;
    }
    const int note = pianoHitTestNote(juce::Rectangle<float>(w.x, w.y, w.w, w.h), scenePt, effKb);
    if (note != activeMidiNote_) {
        if (activeMidiNote_ >= 0 && activeMidiNote_ < 128) {
            heldMidiNotes_[static_cast<size_t>(activeMidiNote_)] = false;
            processor_.pushEditorMidi(0x80u, static_cast<uint8_t>(activeMidiNote_), 0);
        }
        activeMidiNote_ = note;
        if (activeMidiNote_ >= 0 && activeMidiNote_ < 128) {
            heldMidiNotes_[static_cast<size_t>(activeMidiNote_)] = true;
            processor_.pushEditorMidi(0x90u, static_cast<uint8_t>(activeMidiNote_), 112);
        }
        refreshUiNow();
    }
}

void ScenePerformComponent::mouseDown(const juce::MouseEvent& e)
{
    overlayRepaintNeeded_ = true;
    endActiveGestures();

    if (handleUtilityBarMouseDown(e.position))
        return;

    if (patchHasTransportCached_ && getWidth() >= 300
        && juce::Rectangle<float>(static_cast<float>(getWidth()) - 122.0f, 8.0f, 110.0f, 26.0f).contains(e.position))
    {
        processor_.setStandalonePlaying(!processor_.standalonePlaying());
        refreshUiNow();
        return;
    }

    const float editX = patchHasTransportCached_
        ? (static_cast<float>(getWidth()) - 270.0f)
        : (static_cast<float>(getWidth()) - 154.0f);
    if (onRequestExitPerform && hoverPerformHeader_
        && juce::Rectangle<float>(editX, 8.0f, 142.0f, 24.0f).contains(e.position))
    {
        onRequestExitPerform();
        return;
    }

    const auto sp = toSceneCoords(e.position);
    dragStartScene_ = sp;

    model::SceneWidgetModel hitWidget{};
    bool found = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto& doc = processor_.patchDocument();
        const auto& scene = doc.scene();
        const auto& widgets = scene.widgets;
        for (auto it = widgets.rbegin(); it != widgets.rend(); ++it) {
            if (!scene.isWidgetEffectivelyVisible(*it))
                continue;
            if (it->kind == model::SceneWidgetKind::Shape
                || it->kind == model::SceneWidgetKind::PolygonShadow
                || it->kind == model::SceneWidgetKind::Label)
                continue;
            const auto rw = resolveWidgetForViewport(scene, *it, static_cast<float>(std::max(1, getWidth())), static_cast<float>(std::max(1, getHeight())));
            if (juce::Rectangle<float>(rw.x, rw.y, rw.w, rw.h).contains(sp)) {
                hitWidget = rw;
                startNormX_ = resolveBindingNormalized(processor_, doc, it->binding);
                startNormY_ = resolveBindingNormalized(processor_, doc, it->bindingY);
                found = true;
                break;
            }
        }
    }

    if (!found) {
        if (processor_.liveSceneRuntime().hasLiveSceneContent()
            && processor_.liveSceneRuntime().handleMouseDown(
                processor_, e.position, getLocalBounds().toFloat(),
                e.mods.isRightButtonDown(), e.mods.isShiftDown()))
        {
            grabKeyboardFocus();
            repaint();
        }
        return;
    }

    activeWidgetId_ = hitWidget.id;
    activeKind_ = hitWidget.kind;
    midiDragStarted_ = false;
    grabKeyboardFocus();

    if (performModDragMode_ && !activePerformModSource_.empty()) {
        if (applyPerformModDrop(activePerformModSource_, hitWidget.id))
            return;
    }

    if (onWidgetClicked) {
        const uint64_t linkedNid = hitWidget.binding.targetNodeId != 0
            ? hitWidget.binding.targetNodeId
            : (hitWidget.scopeNodeId != 0 ? hitWidget.scopeNodeId : hitWidget.appearanceNodeId);
        onWidgetClicked(hitWidget.id, linkedNid);
    }

    if (hitWidget.kind == model::SceneWidgetKind::RackCanvas) {
        if (handleRackMouseDown(hitWidget, e, sp))
            return;
    }

    const bool isBoundKnobOrSlider =
        (hitWidget.kind == model::SceneWidgetKind::RotaryKnob
         || hitWidget.kind == model::SceneWidgetKind::VerticalSlider
         || hitWidget.kind == model::SceneWidgetKind::HorizontalSlider
         || hitWidget.kind == model::SceneWidgetKind::SliderThumbH
         || hitWidget.kind == model::SceneWidgetKind::SliderThumbV);

    if (e.mods.isRightButtonDown()
        && hitWidget.binding.targetNodeId != 0
        && !hitWidget.binding.targetParamName.empty()
        && hitWidget.kind != model::SceneWidgetKind::JackIn
        && hitWidget.kind != model::SceneWidgetKind::JackOut
        && hitWidget.kind != model::SceneWidgetKind::StateMorpher
        && hitWidget.kind != model::SceneWidgetKind::States)
    {
        showBoundWidgetContextMenu(hitWidget, localPointToGlobal(e.getPosition()));
        return;
    }

    // 7.153: Alt-click or Ctrl-click on bound knob/slider resets to default with Undo
    if (isBoundKnobOrSlider
        && (e.mods.isAltDown() || e.mods.isCtrlDown())
        && !e.mods.isRightButtonDown()
        && hitWidget.binding.targetNodeId != 0
        && !hitWidget.binding.targetParamName.empty())
    {
        const auto before = processor_.captureRuntimeSnapshot();
        processor_.applyWidgetParamChange(hitWidget.binding, hitWidget.binding.defaultValue);
        const auto after = processor_.captureRuntimeSnapshot();
        processor_.paramUndoStack().pushEdit("Reset Default", before, after);
        activeWidgetId_ = 0;
        refreshUiNow();
        return;
    }

    if (e.mods.isRightButtonDown()
        && (hitWidget.kind == model::SceneWidgetKind::JackIn || hitWidget.kind == model::SceneWidgetKind::JackOut)) {
        struct WireEntry { uint64_t wireId; juce::String label; };
        std::vector<WireEntry> attached;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            const auto& sc = processor_.patchDocument().scene();
            for (const auto& pw : sc.panelWires) {
                if (pw.srcWidgetId == hitWidget.id || pw.dstWidgetId == hitWidget.id) {
                    const auto* sW = sc.findWidget(pw.srcWidgetId);
                    const auto* dW = sc.findWidget(pw.dstWidgetId);
                    attached.push_back({pw.id,
                        juce::String(sW ? sW->label : "Out") + " -> " + juce::String(dW ? dW->label : "In")});
                }
            }
        }
        if (!attached.empty()) {
            juce::PopupMenu m;
            for (size_t i = 0; i < attached.size(); ++i)
                m.addItem(100 + static_cast<int>(i), "Disconnect: " + attached[i].label);
            m.addSeparator();
            m.addItem(1, "Disconnect All Cables");
            juce::Component::SafePointer<ScenePerformComponent> safeThis(this);
            const uint64_t targetId = hitWidget.id;
            const bool isOut = (hitWidget.kind == model::SceneWidgetKind::JackOut);
            m.showMenuAsync(juce::PopupMenu::Options(), [safeThis, attached, targetId, isOut](int r) {
                if (!safeThis || r == 0) return;
                bool changed = false;
                {
                    std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                    auto& doc = safeThis->processor_.patchDocument();
                    if (r == 1) {
                        changed = isOut ? doc.disconnectPanelJacksBySrc(targetId, true)
                                        : doc.disconnectPanelJacksByDst(targetId, true);
                    } else if (r >= 100 && static_cast<size_t>(r - 100) < attached.size()) {
                        changed = doc.disconnectPanelWire(attached[static_cast<size_t>(r - 100)].wireId, true);
                    }
                }
                if (changed) {
                    safeThis->processor_.recompileGraph();
                    safeThis->refreshUiNow();
                }
            });
        }
        return;
    }

    if (hitWidget.kind == model::SceneWidgetKind::JackOut) {
        jackDragSrcId_ = hitWidget.id;
        jackDragMovingWireId_ = 0;
        jackDragCursorScene_ = sp;
        refreshUiNow();
        return;
    }
    if (hitWidget.kind == model::SceneWidgetKind::JackIn) {
        // MNodes Patch Cables parity: dragging FROM a connected JackIn moves or unplugs its cable!
        uint64_t srcOfExisting = 0;
        uint64_t existingWireId = 0;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            const auto& wires = processor_.patchDocument().scene().panelWires;
            for (auto it = wires.rbegin(); it != wires.rend(); ++it) {
                if (it->dstWidgetId == hitWidget.id) {
                    srcOfExisting = it->srcWidgetId;
                    existingWireId = it->id;
                    break;
                }
            }
            if (e.mods.isShiftDown() && existingWireId != 0) {
                processor_.patchDocument().disconnectPanelJacksByDst(hitWidget.id, true);
                processor_.recompileGraph();
                refreshUiNow();
                return;
            }
        }
        if (srcOfExisting != 0) {
            jackDragSrcId_ = srcOfExisting;
            jackDragMovingWireId_ = existingWireId;
            jackDragCursorScene_ = sp;
            refreshUiNow();
            return;
        }
    }

    const bool isContinuousGesture =
        (hitWidget.kind == model::SceneWidgetKind::RotaryKnob
         || hitWidget.kind == model::SceneWidgetKind::VerticalSlider
         || hitWidget.kind == model::SceneWidgetKind::HorizontalSlider
         || hitWidget.kind == model::SceneWidgetKind::SliderThumbH
         || hitWidget.kind == model::SceneWidgetKind::SliderThumbV
         || hitWidget.kind == model::SceneWidgetKind::FilmStrip
         || hitWidget.kind == model::SceneWidgetKind::LoopRing
         || hitWidget.kind == model::SceneWidgetKind::StateMorpher
         || hitWidget.kind == model::SceneWidgetKind::RangeSlider
         || hitWidget.kind == model::SceneWidgetKind::XYPad
         || hitWidget.kind == model::SceneWidgetKind::ShaderOrb
         || hitWidget.kind == model::SceneWidgetKind::SampleView);
    activeRangeThumb_ = 0;
    if (isContinuousGesture) {
        processor_.paramUndoStack().beginGesture(
            hitWidget.label.empty() ? hitWidget.binding.targetParamName : hitWidget.label,
            processor_.captureRuntimeSnapshot());
        gestureUndoArmed_ = true;
        if (hitWidget.binding.targetNodeId != 0 && !hitWidget.binding.targetParamName.empty()) {
            processor_.beginWidgetParamGesture(hitWidget.binding);
            activeGestureBindings_.push_back(hitWidget.binding);
        }
        if ((hitWidget.kind == model::SceneWidgetKind::RangeSlider
             || hitWidget.kind == model::SceneWidgetKind::XYPad
             || hitWidget.kind == model::SceneWidgetKind::ShaderOrb
             || hitWidget.kind == model::SceneWidgetKind::SampleView)
            && hitWidget.bindingY.targetNodeId != 0 && !hitWidget.bindingY.targetParamName.empty())
        {
            processor_.beginWidgetParamGesture(hitWidget.bindingY);
            activeGestureBindings_.push_back(hitWidget.bindingY);
        }
    }

    if (hitWidget.kind == model::SceneWidgetKind::Keyboard) {
        triggerKeyboardAt(hitWidget, sp);
    } else if (hitWidget.kind == model::SceneWidgetKind::ToggleButton) {
        const float nextNorm = (startNormX_ >= 0.5f) ? 0.0f : 1.0f;
        processor_.applyWidgetParamChange(hitWidget.binding, normalizedToPlainWithSkew(nextNorm, hitWidget.binding));
    } else if (hitWidget.kind == model::SceneWidgetKind::MomentaryButton) {
        processor_.applyWidgetParamChange(hitWidget.binding, normalizedToPlainWithSkew(1.0f, hitWidget.binding));
    } else if (hitWidget.kind == model::SceneWidgetKind::RadioGroup) {
        juce::StringArray opts;
        opts.addTokens(hitWidget.tabLabels.empty() ? "Sine|Tri|Saw|Square" : juce::String(hitWidget.tabLabels), "|", "");
        const int n = std::max(1, opts.size());
        const float pillsW = std::max(4.0f, hitWidget.w - 8.0f);
        const int idx = std::clamp(static_cast<int>(((sp.x - (hitWidget.x + 4.0f)) / pillsW) * static_cast<float>(n)), 0, n - 1);
        const float norm = (n > 1) ? (static_cast<float>(idx) / static_cast<float>(n - 1)) : 0.0f;
        processor_.applyWidgetParamChange(hitWidget.binding, normalizedToPlainWithSkew(norm, hitWidget.binding));
    } else if (hitWidget.kind == model::SceneWidgetKind::RangeSlider) {
        const auto track = juce::Rectangle<float>(hitWidget.x, hitWidget.y, hitWidget.w, hitWidget.h).reduced(12.0f, 10.0f);
        const float nx = std::clamp((sp.x - track.getX()) / std::max(10.0f, track.getWidth()), 0.0f, 1.0f);
        activeRangeThumb_ = (std::abs(nx - startNormY_) < std::abs(nx - startNormX_)) ? 2 : 1;
        if (activeRangeThumb_ == 2) {
            const float qy = quantizeBindingNormalized(nx, hitWidget.bindingY);
            processor_.setWidgetParamValueDuringGesture(hitWidget.bindingY, normalizedToPlainWithSkew(qy, hitWidget.bindingY));
        } else {
            const float qx = quantizeBindingNormalized(nx, hitWidget.binding);
            processor_.setWidgetParamValueDuringGesture(hitWidget.binding, normalizedToPlainWithSkew(qx, hitWidget.binding));
        }
    } else if (hitWidget.kind == model::SceneWidgetKind::XYPad) {
        const auto pad = juce::Rectangle<float>(hitWidget.x, hitWidget.y, hitWidget.w, hitWidget.h).reduced(8.0f, 8.0f).withTrimmedBottom(18.0f);
        const float nx = quantizeBindingNormalized(std::clamp((sp.x - pad.getX()) / std::max(10.0f, pad.getWidth()), 0.0f, 1.0f), hitWidget.binding);
        const float ny = quantizeBindingNormalized(std::clamp(1.0f - (sp.y - pad.getY()) / std::max(10.0f, pad.getHeight()), 0.0f, 1.0f), hitWidget.bindingY);
        processor_.setWidgetParamValueDuringGesture(hitWidget.binding, normalizedToPlainWithSkew(nx, hitWidget.binding));
        processor_.setWidgetParamValueDuringGesture(hitWidget.bindingY, normalizedToPlainWithSkew(ny, hitWidget.bindingY));
    } else if (hitWidget.kind == model::SceneWidgetKind::FileDrop) {
        if (!e.mods.isRightButtonDown()) {
            const uint64_t nid = hitWidget.scopeNodeId != 0 ? hitWidget.scopeNodeId : hitWidget.binding.targetNodeId;
            bool isFolderTarget = false;
            bool isNeuralTarget = false;
            bool isOnnxTarget = false;
            bool isMultisampleTarget = false;
            {
                std::lock_guard<std::mutex> lock(processor_.modelMutex());
                if (const auto* nm = processor_.patchDocument().findNodeRecursive(nid)) {
                    isFolderTarget = (nm->typeId == "util.folder_list");
                    isNeuralTarget = (nm->typeId == "fx.neural_amp");
                    isOnnxTarget = (nm->typeId == "ml.onnx_runtime");
                    isMultisampleTarget = (nm->typeId == "gen.multisampler");
                }
            }
            const uint64_t wid = hitWidget.id;
            const juce::String title = isFolderTarget ? "Choose Folder"
                : (isMultisampleTarget ? "Choose Multisample Bank (.sfz / .plugsamplepack)"
                                       : (isOnnxTarget ? "Choose ONNX Model (.onnx)"
                                                       : (isNeuralTarget ? "Choose Neural Model (.nam / .aidax / .json)"
                                                                         : "Choose Audio / Scale / Image File")));
            const juce::String filters = isFolderTarget ? "*"
                : (isMultisampleTarget ? "*.sfz;*.plugsamplepack"
                                       : (isOnnxTarget ? "*.onnx"
                                                       : (isNeuralTarget ? "*.nam;*.aidax;*.json"
                                                                         : "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3;*.scl;*.png;*.jpg")));
            fileDropChooser_ = std::make_unique<juce::FileChooser>(
                title, juce::File::getSpecialLocation(juce::File::userDocumentsDirectory), filters);
            juce::Component::SafePointer<ScenePerformComponent> safeThis(this);
            const int flags = juce::FileBrowserComponent::openMode
                | (isFolderTarget ? juce::FileBrowserComponent::canSelectDirectories
                                  : juce::FileBrowserComponent::canSelectFiles);
            fileDropChooser_->launchAsync(flags, [safeThis, wid](const juce::FileChooser& fc) {
                if (!safeThis) return;
                const auto f = fc.getResult();
                if (f != juce::File{}) {
                    std::string err;
                    (void)safeThis->simulateRuntimeFileDrop(wid, f.getFullPathName().toStdString(), &err);
                    safeThis->refreshUiNow();
                }
            });
            return;
        }
    } else if (hitWidget.kind == model::SceneWidgetKind::ComboBox) {
        juce::StringArray opts;
        opts.addTokens(hitWidget.tabLabels.empty() ? "Option A|Option B|Option C" : juce::String(hitWidget.tabLabels), "|", "");
        const int n = std::max(1, opts.size());
        const float span = std::max(1.0e-6f, hitWidget.binding.maxValue - hitWidget.binding.minValue);
        const bool isDiscreteStep = (hitWidget.binding.step >= 0.99f && span > 0.5f);
        const int cur = isDiscreteStep
            ? std::clamp(static_cast<int>(std::lround(std::pow(std::clamp(startNormX_, 0.0f, 1.0f), 1.0f / std::max(0.05f, hitWidget.binding.skew)) * span)), 0, n - 1)
            : std::clamp(static_cast<int>(std::round(startNormX_ * static_cast<float>(n - 1))), 0, n - 1);
        auto applyComboIndex = [&](int idx) {
            const float plain = isDiscreteStep
                ? std::clamp(hitWidget.binding.minValue + static_cast<float>(idx), hitWidget.binding.minValue, hitWidget.binding.maxValue)
                : normalizedToPlainWithSkew((n > 1) ? (static_cast<float>(idx) / static_cast<float>(n - 1)) : 0.0f, hitWidget.binding);
            processor_.applyWidgetParamChange(hitWidget.binding, plain);
        };
        if (isShowing() && !e.mods.isRightButtonDown()) {
            juce::PopupMenu menu;
            for (int i = 0; i < n; ++i)
                menu.addItem(i + 1, opts[i].trim(), true, i == cur);
            juce::Component::SafePointer<ScenePerformComponent> safeThis(this);
            const auto binding = hitWidget.binding;
            const auto screenPt = localPointToGlobal(e.getPosition());
            const auto targetScreen = juce::Rectangle<int>(screenPt.x, screenPt.y, 120, 24);
            menu.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea(targetScreen),
                [safeThis, binding, n, isDiscreteStep](int picked) {
                    if (!safeThis || picked <= 0) return;
                    const int idx = std::clamp(picked - 1, 0, n - 1);
                    const float plain = isDiscreteStep
                        ? std::clamp(binding.minValue + static_cast<float>(idx), binding.minValue, binding.maxValue)
                        : normalizedToPlainWithSkew((n > 1) ? (static_cast<float>(idx) / static_cast<float>(n - 1)) : 0.0f, binding);
                    safeThis->processor_.applyWidgetParamChange(binding, plain);
                    safeThis->refreshUiNow();
                });
            return;
        }
        const int nxt = (cur + 1) % n;
        applyComboIndex(nxt);
    } else if (hitWidget.kind == model::SceneWidgetKind::States) {
        handleStatesWidgetClick(hitWidget, sp, e.mods.isRightButtonDown());
        return;
    } else if (hitWidget.kind == model::SceneWidgetKind::StateMorpher) {
        if (e.mods.isRightButtonDown()) {
            handleStateMorpherRightClick(hitWidget, sp);
            return;
        }
        handleStateMorpherInteraction(hitWidget, sp, false, e.mods.isAltDown());
        refreshUiNow();
        return;
    } else if (hitWidget.kind == model::SceneWidgetKind::TabRack) {
        juce::StringArray tabs;
        tabs.addTokens(juce::String(hitWidget.tabLabels.empty() ? "REVERB|DELAY|TONE" : hitWidget.tabLabels), "|", "");
        const int numTabs = std::max(1, tabs.size());
        const int picked = std::clamp(static_cast<int>(((sp.x - hitWidget.x) / std::max(1.0f, hitWidget.w)) * static_cast<float>(numTabs)), 0, numTabs - 1);
        const int grp = std::clamp(hitWidget.tabGroupIndex, 0, 3);
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        processor_.patchDocument().scene().activeTabByGroup[grp] = picked;
    } else if (hitWidget.kind == model::SceneWidgetKind::DiceButton) {
        randomizeSceneParameters();
    } else if (hitWidget.kind == model::SceneWidgetKind::PresetManager) {
        handlePresetManagerClick(hitWidget, sp.x);
    } else if (hitWidget.kind == model::SceneWidgetKind::TextInput) {
        openPerformTextInput(hitWidget.id);
    } else if (hitWidget.kind == model::SceneWidgetKind::AraTimelineEditor) {
        if (AraTimelinePainter::handleMouseDown(
                *this, processor_, hitWidget,
                juce::Rectangle<float>(hitWidget.x, hitWidget.y, hitWidget.w, hitWidget.h), e, sp))
        {
            refreshUiNow();
        }
    } else if (hitWidget.kind == model::SceneWidgetKind::DynamicEq) {
        if (DynamicEqWidget::handleMouseDown(
                processor_, *this,
                juce::Rectangle<float>(hitWidget.x, hitWidget.y, hitWidget.w, hitWidget.h),
                sp, e.mods.isPopupMenu(), hitWidget, eqState_))
        {
            activeWidgetId_ = hitWidget.id;
            activeKind_ = hitWidget.kind;
            refreshUiNow();
        }
    } else if (hitWidget.kind == model::SceneWidgetKind::ChordStrip) {
        juce::StringArray chords;
        chords.addTokens(juce::String(hitWidget.itemsList.empty() ? "Cmaj9|Am9|Fmaj9|Dm7|G6/9|Em7|C6|Fmaj9" : hitWidget.itemsList), "|", "");
        const int n = std::max(1, chords.size());
        const int idx = std::clamp(static_cast<int>(((sp.x - (hitWidget.x + 6.0f)) / std::max(8.0f, hitWidget.w - 12.0f)) * static_cast<float>(n)), 0, n - 1);
        const float norm = (n > 1) ? (static_cast<float>(idx) / static_cast<float>(n - 1)) : 0.0f;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            if (auto* rw = processor_.patchDocument().scene().findWidget(hitWidget.id))
                rw->binding.defaultValue = norm;
        }
        if (hitWidget.binding.targetNodeId != 0 && !hitWidget.binding.targetParamName.empty())
            processor_.applyWidgetParamChange(hitWidget.binding, normalizedToPlainWithSkew(norm, hitWidget.binding));

        auto parseChordNotes = [](const juce::String& label) -> std::vector<int> {
            const juce::String s = label.trim();
            if (s.isEmpty()) return {48, 52, 55, 59, 62};
            int semi = 0;
            switch (juce::CharacterFunctions::toUpperCase(s[0])) {
            case 'C': semi = 0; break; case 'D': semi = 2; break; case 'E': semi = 4; break;
            case 'F': semi = 5; break; case 'G': semi = 7; break; case 'A': semi = 9; break;
            case 'B': semi = 11; break; default: break;
            }
            int pos = 1;
            if (pos < s.length() && (s[pos] == '#' || s[pos] == 'b')) {
                semi += (s[pos] == '#') ? 1 : -1;
                ++pos;
            }
            const int base = 48 + (semi >= 8 ? semi - 12 : semi);
            const juce::String qual = s.substring(pos).toLowerCase();
            std::vector<int> ivs{0, 4, 7};
            if (qual.startsWith("maj9"))                    ivs = {0, 4, 7, 11, 14};
            else if (qual.startsWith("m9") || qual.startsWith("min9")) ivs = {0, 3, 7, 10, 14};
            else if (qual.startsWith("6/9") || qual.startsWith("69"))  ivs = {0, 4, 7, 9, 14};
            else if (qual.startsWith("maj7"))               ivs = {0, 4, 7, 11};
            else if (qual.startsWith("m7") || qual.startsWith("min7")) ivs = {0, 3, 7, 10};
            else if (qual.startsWith("9"))                  ivs = {0, 4, 7, 10, 14};
            else if (qual.startsWith("7"))                  ivs = {0, 4, 7, 10};
            else if (qual.startsWith("6"))                  ivs = {0, 4, 7, 9};
            else if (qual.startsWith("dim7"))               ivs = {0, 3, 6, 9};
            else if (qual.startsWith("dim"))                ivs = {0, 3, 6};
            else if (qual.startsWith("aug"))                ivs = {0, 4, 8};
            else if (qual.startsWith("sus2"))               ivs = {0, 2, 7};
            else if (qual.startsWith("sus4"))               ivs = {0, 5, 7};
            else if (qual.startsWith("m") && !qual.startsWith("maj")) ivs = {0, 3, 7};

            std::vector<int> out;
            out.reserve(ivs.size());
            for (int iv : ivs)
                out.push_back(std::clamp(base + iv, 36, 84));
            return out;
        };

        for (int note : heldChordNotes_) {
            if (note >= 0 && note < 128) heldMidiNotes_[static_cast<size_t>(note)] = false;
            processor_.pushEditorMidi(0x80u, static_cast<uint8_t>(note), 0);
        }
        heldChordNotes_.clear();
        if (activeMidiNote_ >= 0 && activeMidiNote_ < 128) {
            heldMidiNotes_[static_cast<size_t>(activeMidiNote_)] = false;
            processor_.pushEditorMidi(0x80u, static_cast<uint8_t>(activeMidiNote_), 0);
            activeMidiNote_ = -1;
        }
        heldChordNotes_ = parseChordNotes(chords[idx]);
        for (int note : heldChordNotes_) {
            heldMidiNotes_[static_cast<size_t>(note)] = true;
            processor_.pushEditorMidi(0x90u, static_cast<uint8_t>(note), 104);
        }
        refreshUiNow();
    } else if (hitWidget.kind == model::SceneWidgetKind::StepLaneGrid) {
        const int steps = std::clamp(hitWidget.gridDiv * 4, 8, 16);
        const int lanes = 2;
        const auto inner = juce::Rectangle<float>(hitWidget.x, hitWidget.y, hitWidget.w, hitWidget.h)
            .reduced(8.0f, 5.0f).withTrimmedTop(13.0f);
        if (inner.contains(sp)) {
            const int st = std::clamp(static_cast<int>(((sp.x - inner.getX()) / std::max(1.0f, inner.getWidth())) * static_cast<float>(steps)), 0, steps - 1);
            const int lane = std::clamp(static_cast<int>(((sp.y - inner.getY()) / std::max(1.0f, inner.getHeight())) * static_cast<float>(lanes)), 0, lanes - 1);
            const size_t idx = static_cast<size_t>(lane * steps + st);
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            if (auto* rw = processor_.patchDocument().scene().findWidget(hitWidget.id)) {
                if (rw->itemsList.size() < static_cast<size_t>(steps * lanes)
                    || rw->itemsList.find('|') != std::string::npos)
                {
                    rw->itemsList.assign(static_cast<size_t>(steps * lanes), '1');
                }
                rw->itemsList[idx] = (rw->itemsList[idx] == '1') ? '0' : '1';
                if (rw->binding.targetNodeId != 0) {
                    std::string pName = "step" + std::to_string(st % 8);
                    if (const auto* nm = processor_.patchDocument().findNodeRecursive(rw->binding.targetNodeId);
                        nm && nm->processor)
                    {
                        const auto pDescs = nm->processor->getParameters();
                        const std::string pFull = "step" + std::to_string(idx);
                        const std::string pStep = "step" + std::to_string(st);
                        bool matched = false;
                        for (const auto& pd : pDescs) {
                            if (pFull == pd.id) { pName = pFull; matched = true; break; }
                        }
                        if (!matched) {
                            for (const auto& pd : pDescs) {
                                if (pStep == pd.id) { pName = pStep; break; }
                            }
                        }
                    }
                    processor_.patchDocument().setNodeParam(
                        rw->binding.targetNodeId, pName, (rw->itemsList[idx] == '1') ? 1.0f : 0.0f, false);
                }
            }
        }
    } else if (hitWidget.kind == model::SceneWidgetKind::RadialStepSequencer) {
        int rIdx = 0, sIdx = 0;
        const juce::Rectangle<float> wr(hitWidget.x, hitWidget.y, hitWidget.w, hitWidget.h);
        if (MNodesWidgetPainters::hitTestRadialStepSequencer(wr, sp, hitWidget.ringCount, hitWidget.stepCount, rIdx, sIdx)) {
            const int rings = std::clamp(hitWidget.ringCount, 1, 10);
            const int steps = std::clamp(hitWidget.stepCount, 4, 32);
            const size_t total = static_cast<size_t>(rings * steps);
            const size_t bitIdx = static_cast<size_t>(rIdx * steps + sIdx);
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            if (auto* rw = processor_.patchDocument().scene().findWidget(hitWidget.id)) {
                if (rw->itemsList.size() < total || rw->itemsList.find('|') != std::string::npos) {
                    std::string initBits(total, '0');
                    for (int rr = 0; rr < rings; ++rr) {
                        for (int ss = 0; ss < steps; ++ss) {
                            if ((ss + rr * 3) % 4 == 0)
                                initBits[static_cast<size_t>(rr * steps + ss)] = '1';
                        }
                    }
                    rw->itemsList = std::move(initBits);
                }
                rw->itemsList[bitIdx] = (rw->itemsList[bitIdx] == '1') ? '0' : '1';
                if (rw->binding.targetNodeId != 0) {
                    std::string pName = "step" + std::to_string(sIdx % 8);
                    if (const auto* nm = processor_.patchDocument().findNodeRecursive(rw->binding.targetNodeId);
                        nm && nm->processor)
                    {
                        const auto pDescs = nm->processor->getParameters();
                        const std::string pFull = "ring" + std::to_string(rIdx) + "_step" + std::to_string(sIdx);
                        const std::string pFlat = "step" + std::to_string(bitIdx);
                        const std::string pStep = "step" + std::to_string(sIdx);
                        auto hasP = [&](const std::string& id) {
                            for (const auto& pd : pDescs) if (id == pd.id) return true;
                            return false;
                        };
                        if (hasP(pFull)) pName = pFull;
                        else if (hasP(pFlat)) pName = pFlat;
                        else if (hasP(pStep)) pName = pStep;
                    }
                    processor_.patchDocument().setNodeParam(
                        rw->binding.targetNodeId, pName, (rw->itemsList[bitIdx] == '1') ? 1.0f : 0.0f, false);
                }
            }
        }
    } else if (hitWidget.kind == model::SceneWidgetKind::Stepper) {
        const float topLabH = hitWidget.label.empty() ? 0.0f : 14.0f;
        const auto pill = juce::Rectangle<float>(hitWidget.x, hitWidget.y, hitWidget.w, hitWidget.h)
            .withTrimmedTop(topLabH).reduced(1.0f, 1.0f);
        const float arrowW = std::min(26.0f, pill.getWidth() * 0.24f);
        float dir = 0.0f;
        if (sp.x < pill.getX() + arrowW) dir = -1.0f;
        else if (sp.x > pill.getRight() - arrowW) dir = 1.0f;
        if (dir != 0.0f && hitWidget.binding.targetNodeId != 0 && !hitWidget.binding.targetParamName.empty()) {
            const float curPlain = normalizedToPlainWithSkew(startNormX_, hitWidget.binding);
            const float span = std::max(1.0e-5f, hitWidget.binding.maxValue - hitWidget.binding.minValue);
            const float deltaPlain = (hitWidget.binding.step > 0.0f) ? hitWidget.binding.step : (span / 16.0f);
            const float nextPlain = std::clamp(curPlain + dir * deltaPlain, hitWidget.binding.minValue, hitWidget.binding.maxValue);
            const auto before = processor_.captureRuntimeSnapshot();
            processor_.applyWidgetParamChange(hitWidget.binding, nextPlain);
            processor_.paramUndoStack().pushEdit(
                hitWidget.label.empty() ? hitWidget.binding.targetParamName : hitWidget.label,
                before, processor_.captureRuntimeSnapshot());
        } else if (hitWidget.binding.targetNodeId != 0 && !hitWidget.binding.targetParamName.empty()) {
            openNumericEntryPopover(hitWidget.id, {hitWidget.x + hitWidget.w * 0.5f, hitWidget.y + hitWidget.h * 0.5f});
        }
    } else if (hitWidget.kind == model::SceneWidgetKind::ShaderViewport) {
        auto& st = insetMouseStates_[hitWidget.id];
        st.normX = std::clamp((sp.x - hitWidget.x) / std::max(1.0f, hitWidget.w), 0.0f, 1.0f);
        st.normY = std::clamp((sp.y - hitWidget.y) / std::max(1.0f, hitWidget.h), 0.0f, 1.0f);
        st.down = true;
        st.hover = true;
        if (hitWidget.binding.targetNodeId != 0 && !hitWidget.binding.targetParamName.empty())
            processor_.setWidgetParamValueDuringGesture(hitWidget.binding, normalizedToPlainWithSkew(st.normX, hitWidget.binding));
        if (hitWidget.bindingY.targetNodeId != 0 && !hitWidget.bindingY.targetParamName.empty())
            processor_.setWidgetParamValueDuringGesture(hitWidget.bindingY, normalizedToPlainWithSkew(1.0f - st.normY, hitWidget.bindingY));
    } else if (hitWidget.kind == model::SceneWidgetKind::Viewport3D
               || hitWidget.kind == model::SceneWidgetKind::ScriptCanvas)
    {
        processor_.liveSceneRuntime().handleMouseDown(
            processor_, sp, juce::Rectangle<float>(hitWidget.x, hitWidget.y, hitWidget.w, hitWidget.h),
            e.mods.isRightButtonDown(), e.mods.isShiftDown());
    } else if (hitWidget.kind == model::SceneWidgetKind::ShaderOrb) {
        const float dia = std::max(36.0f, std::min(hitWidget.w - 4.0f, hitWidget.h - 24.0f));
        const float left = (hitWidget.x + hitWidget.w * 0.5f) - dia * 0.5f;
        const float top = hitWidget.y + 2.0f;
        const float nx = std::clamp(((sp.x - left) / dia - 0.15f) / 0.70f, 0.0f, 1.0f);
        const float ny = std::clamp((((top + dia) - sp.y) / dia - 0.15f) / 0.70f, 0.0f, 1.0f);
        processor_.setWidgetParamValueDuringGesture(hitWidget.binding, normalizedToPlainWithSkew(nx, hitWidget.binding));
        processor_.setWidgetParamValueDuringGesture(hitWidget.bindingY, normalizedToPlainWithSkew(ny, hitWidget.bindingY));
    } else if (hitWidget.kind == model::SceneWidgetKind::MseEditor) {
        const auto presetRow = juce::Rectangle<float>(hitWidget.x, hitWidget.y, hitWidget.w, hitWidget.h)
            .withTop(hitWidget.y + hitWidget.h - 22.0f).reduced(8.0f, 3.0f);
        const uint64_t nid = (hitWidget.binding.targetNodeId != 0) ? hitWidget.binding.targetNodeId : hitWidget.scopeNodeId;
        if (nid != 0) {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            auto& doc = processor_.patchDocument();
            const auto* nm = doc.findNodeRecursive(nid);
            const bool isMseCycle = (nm != nullptr && nm->typeId == "mod.mse");
            if (presetRow.contains(sp)) {
                const int pIdx = std::clamp(static_cast<int>(((sp.x - presetRow.getX()) / std::max(1.0f, presetRow.getWidth())) * 4.0f), 0, 3);
                doc.commitHistoryCheckpoint();
                if (isMseCycle) {
                    if (pIdx == 0) { doc.setNodeParam(nid, "rateHz", 1.5f); doc.setNodeParam(nid, "p1", 1.0f); doc.setNodeParam(nid, "p2", 0.4f); doc.setNodeParam(nid, "p3", 0.8f); }
                    else if (pIdx == 1) { doc.setNodeParam(nid, "rateHz", 4.5f); doc.setNodeParam(nid, "p1", 1.0f); doc.setNodeParam(nid, "p2", 0.2f); doc.setNodeParam(nid, "p3", 0.05f); }
                    else if (pIdx == 2) { doc.setNodeParam(nid, "rateHz", 0.45f); doc.setNodeParam(nid, "p1", 0.65f); doc.setNodeParam(nid, "p2", 0.88f); doc.setNodeParam(nid, "p3", 0.72f); }
                    else { doc.setNodeParam(nid, "rateHz", 3.0f); doc.setNodeParam(nid, "p1", 1.0f); doc.setNodeParam(nid, "p2", 1.0f); doc.setNodeParam(nid, "p3", 1.0f); }
                } else {
                    if (pIdx == 0) {
                        doc.setNodeParam(nid, "attack", 0.02f); doc.setNodeParam(nid, "decay", 0.18f);
                        doc.setNodeParam(nid, "breakLvl", 0.8f); doc.setNodeParam(nid, "sustain", 0.55f);
                        doc.setNodeParam(nid, "release", 0.35f);
                    } else if (pIdx == 1) {
                        doc.setNodeParam(nid, "attack", 0.002f); doc.setNodeParam(nid, "decay", 0.22f);
                        doc.setNodeParam(nid, "breakLvl", 0.35f); doc.setNodeParam(nid, "sustain", 0.0f);
                        doc.setNodeParam(nid, "release", 0.12f);
                    } else if (pIdx == 2) {
                        doc.setNodeParam(nid, "attack", 0.65f); doc.setNodeParam(nid, "decay", 0.90f);
                        doc.setNodeParam(nid, "breakLvl", 0.88f); doc.setNodeParam(nid, "sustain", 0.78f);
                        doc.setNodeParam(nid, "release", 1.40f);
                    } else {
                        doc.setNodeParam(nid, "attack", 0.004f); doc.setNodeParam(nid, "decay", 0.05f);
                        doc.setNodeParam(nid, "breakLvl", 1.0f); doc.setNodeParam(nid, "sustain", 1.0f);
                        doc.setNodeParam(nid, "release", 0.03f);
                    }
                }
            } else {
                const auto grid = juce::Rectangle<float>(hitWidget.x, hitWidget.y, hitWidget.w, hitWidget.h)
                    .withTrimmedTop(24.0f).withTrimmedBottom(24.0f).reduced(8.0f, 4.0f);
                const float x0 = grid.getX();
                const float y0 = grid.getBottom();
                const float gw = std::max(16.0f, grid.getWidth());
                const float gh = std::max(12.0f, grid.getHeight() - 4.0f);
                auto getP = [&](const char* k, float fb) {
                    if (!nm) return fb;
                    const auto it = nm->params.find(k);
                    return (it != nm->params.end()) ? it->second : fb;
                };
                std::array<juce::Point<float>, 4> pts{};
                if (isMseCycle) {
                    const float p1 = std::clamp(getP("p1", 1.0f), 0.0f, 1.0f);
                    const float p2 = std::clamp(getP("p2", 0.4f), 0.0f, 1.0f);
                    const float p3 = std::clamp(getP("p3", 0.8f), 0.0f, 1.0f);
                    const float rateHz = std::clamp(getP("rateHz", 1.5f), 0.1f, 20.0f);
                    const float rNorm = std::clamp(std::log2(rateHz / 0.1f) / std::log2(200.0f), 0.0f, 1.0f);
                    pts[0] = {x0 + 0.22f * gw, y0 - p1 * gh};
                    pts[1] = {x0 + 0.48f * gw, y0 - p2 * gh};
                    pts[2] = {x0 + 0.74f * gw, y0 - p3 * gh};
                    pts[3] = {x0 + (0.96f - rNorm * 0.14f) * gw, y0 - 0.5f * p3 * gh};
                } else {
                    const float a = std::clamp(getP("attack", 0.02f), 0.002f, 4.0f);
                    const float d = std::clamp(getP("decay", 0.18f), 0.005f, 4.0f);
                    const float s = std::clamp(getP("sustain", 0.55f), 0.0f, 1.0f);
                    const float brk = (nm && nm->params.contains("breakLvl")) ? std::clamp(getP("breakLvl", 0.8f), 0.0f, 1.0f) : (0.5f + 0.5f * s);
                    const float rel = std::clamp(getP("release", 0.35f), 0.005f, 6.0f);
                    const float aW = std::clamp(std::sqrt(a) * 0.14f, 0.06f, 0.28f) * gw;
                    const float dW = std::clamp(std::sqrt(d) * 0.18f, 0.08f, 0.32f) * gw;
                    const float rW = std::clamp(std::sqrt(rel) * 0.16f, 0.08f, 0.30f) * gw;
                    const float xA = x0 + aW;
                    const float xD = xA + dW;
                    pts[0] = {xA, grid.getY() + 3.0f};
                    pts[1] = {xA + dW * 0.45f, y0 - brk * gh};
                    pts[2] = {xD, y0 - s * gh};
                    pts[3] = {std::max(xD + 8.0f, grid.getRight() - rW), y0 - s * gh};
                }
                int bestIdx = 0;
                float bestDist = 1.0e9f;
                for (int hi = 0; hi < 4; ++hi) {
                    const float dist = pts[static_cast<size_t>(hi)].getDistanceFrom(sp);
                    if (dist < bestDist) {
                        bestDist = dist;
                        bestIdx = hi;
                    }
                }
                mseHandleIndex_ = bestIdx;
            }
        }
    }
    refreshUiNow();
}

void ScenePerformComponent::mouseDrag(const juce::MouseEvent& e)
{
    overlayRepaintNeeded_ = true;
    if (activeWidgetId_ == 0) {
        if (processor_.liveSceneRuntime().hasLiveSceneContent()
            && processor_.liveSceneRuntime().handleMouseDrag(
                processor_, e.position, getLocalBounds().toFloat(), e.mods.isShiftDown()))
        {
            refreshUiNow();
        }
        return;
    }

    const auto sp = toSceneCoords(e.position);
    if (jackDragSrcId_ != 0) {
        jackDragCursorScene_ = sp;
        jackDragHoverDstId_ = 0;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            const auto& scene = processor_.patchDocument().scene();
            for (auto it = scene.widgets.rbegin(); it != scene.widgets.rend(); ++it) {
                if (!scene.isWidgetEffectivelyVisible(*it) || it->id == jackDragSrcId_) continue;
                const bool droppable = (it->kind == model::SceneWidgetKind::JackIn
                    || it->kind == model::SceneWidgetKind::RotaryKnob
                    || it->kind == model::SceneWidgetKind::VerticalSlider
                    || it->kind == model::SceneWidgetKind::HorizontalSlider
                    || it->kind == model::SceneWidgetKind::XYPad
                    || it->kind == model::SceneWidgetKind::RangeSlider);
                const auto rw = resolveWidgetForViewport(scene, *it, static_cast<float>(std::max(1, getWidth())), static_cast<float>(std::max(1, getHeight())));
                if (droppable && juce::Rectangle<float>(rw.x, rw.y, rw.w, rw.h).contains(sp)) {
                    jackDragHoverDstId_ = it->id;
                    break;
                }
            }
        }
        refreshUiNow();
        return;
    }

    model::SceneWidgetModel w{};
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto& scRef = processor_.patchDocument().scene();
        if (const auto* found = scRef.findWidget(activeWidgetId_))
            w = resolveWidgetForViewport(scRef, *found, static_cast<float>(std::max(1, getWidth())), static_cast<float>(std::max(1, getHeight())));
        else
            return;
    }

    if (w.kind == model::SceneWidgetKind::RackCanvas) {
        if (handleRackMouseDrag(w, e, sp))
            return;
    }

    if (w.kind == model::SceneWidgetKind::Viewport3D || w.kind == model::SceneWidgetKind::ScriptCanvas) {
        if (processor_.liveSceneRuntime().handleMouseDrag(
                processor_, sp, juce::Rectangle<float>(w.x, w.y, w.w, w.h), e.mods.isShiftDown()))
        {
            refreshUiNow();
        }
        return;
    }

    if (w.kind == model::SceneWidgetKind::Keyboard) {
        triggerKeyboardAt(w, sp);
        return;
    }

    if (w.kind == model::SceneWidgetKind::MidiDragExporter) {
        if (!midiDragStarted_ && e.getDistanceFromDragStart() > 6) {
            midiDragStarted_ = true;
            startExternalMidiFileDrag(w);
        }
        return;
    }

    if (w.kind == model::SceneWidgetKind::SampleView) {
        const float nx = std::clamp((sp.x - w.x) / std::max(20.0f, w.w), 0.0f, 1.0f);
        if (e.mods.isShiftDown() && w.bindingY.targetNodeId != 0)
            processor_.setWidgetParamValueDuringGesture(w.bindingY, normalizedToPlainWithSkew(nx, w.bindingY));
        else if (w.binding.targetNodeId != 0)
            processor_.setWidgetParamValueDuringGesture(w.binding, normalizedToPlainWithSkew(nx, w.binding));
        refreshUiNow();
        return;
    }

    const float sens = e.mods.isShiftDown() ? 0.25f : 1.0f;
    if (w.kind == model::SceneWidgetKind::RotaryKnob && w.modulationDisplay && e.mods.isShiftDown()) {
        const float relScale = w.knobRelativeDepth ? std::max(0.15f, 1.0f - startNormX_) : 1.0f;
        const float nextMod = std::clamp(w.knobModAmount + ((dragStartScene_.y - sp.y) / 140.0f) * relScale, 0.0f, 1.0f);
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (auto* mw = processor_.patchDocument().scene().findWidget(w.id))
            mw->knobModAmount = nextMod;
    } else if (w.kind == model::SceneWidgetKind::RotaryKnob || w.kind == model::SceneWidgetKind::VerticalSlider
               || w.kind == model::SceneWidgetKind::SliderThumbV || w.kind == model::SceneWidgetKind::LoopRing
               || w.kind == model::SceneWidgetKind::FilmStrip) {
        const float delta = (dragStartScene_.y - sp.y) / 140.0f * sens;
        float norm = quantizeBindingNormalized(startNormX_ + delta, w.binding);
        if (w.kind == model::SceneWidgetKind::FilmStrip && w.binding.step <= 0.0f && w.filmstripFrames > 1) {
            const float fMax = static_cast<float>(w.filmstripFrames - 1);
            norm = std::round(std::clamp(norm, 0.0f, 1.0f) * fMax) / fMax;
        }
        processor_.setWidgetParamValueDuringGesture(w.binding, normalizedToPlainWithSkew(norm, w.binding));
    } else if (w.kind == model::SceneWidgetKind::HorizontalSlider || w.kind == model::SceneWidgetKind::SliderThumbH) {
        const float delta = (sp.x - dragStartScene_.x) / std::max(40.0f, w.w) * sens;
        const float norm = quantizeBindingNormalized(startNormX_ + delta, w.binding);
        processor_.setWidgetParamValueDuringGesture(w.binding, normalizedToPlainWithSkew(norm, w.binding));
    } else if (w.kind == model::SceneWidgetKind::StateMorpher) {
        handleStateMorpherInteraction(w, sp, true, e.mods.isAltDown());
    } else if (w.kind == model::SceneWidgetKind::AraTimelineEditor) {
        if (AraTimelinePainter::handleMouseDrag(
                processor_, w, juce::Rectangle<float>(w.x, w.y, w.w, w.h), e, sp, dragStartScene_, startNormX_))
        {
            refreshUiNow();
        }
    } else if (w.kind == model::SceneWidgetKind::DynamicEq) {
        if (DynamicEqWidget::handleMouseDrag(
                processor_, juce::Rectangle<float>(w.x, w.y, w.w, w.h), sp, w, eqState_))
        {
            refreshUiNow();
        }
    } else if (w.kind == model::SceneWidgetKind::RangeSlider) {
        const auto track = juce::Rectangle<float>(w.x, w.y, w.w, w.h).reduced(12.0f, 10.0f);
        const float nx = std::clamp((sp.x - track.getX()) / std::max(10.0f, track.getWidth()), 0.0f, 1.0f);
        const bool useHigh = (activeRangeThumb_ == 2)
            || (activeRangeThumb_ == 0 && std::abs(nx - startNormY_) < std::abs(nx - startNormX_));
        if (useHigh) {
            const float qy = quantizeBindingNormalized(nx, w.bindingY);
            processor_.setWidgetParamValueDuringGesture(w.bindingY, normalizedToPlainWithSkew(qy, w.bindingY));
        } else {
            const float qx = quantizeBindingNormalized(nx, w.binding);
            processor_.setWidgetParamValueDuringGesture(w.binding, normalizedToPlainWithSkew(qx, w.binding));
        }
    } else if (w.kind == model::SceneWidgetKind::XYPad) {
        const auto pad = juce::Rectangle<float>(w.x, w.y, w.w, w.h).reduced(8.0f, 8.0f).withTrimmedBottom(18.0f);
        const float nx = quantizeBindingNormalized(std::clamp((sp.x - pad.getX()) / std::max(10.0f, pad.getWidth()), 0.0f, 1.0f), w.binding);
        const float ny = quantizeBindingNormalized(std::clamp(1.0f - (sp.y - pad.getY()) / std::max(10.0f, pad.getHeight()), 0.0f, 1.0f), w.bindingY);
        processor_.setWidgetParamValueDuringGesture(w.binding, normalizedToPlainWithSkew(nx, w.binding));
        processor_.setWidgetParamValueDuringGesture(w.bindingY, normalizedToPlainWithSkew(ny, w.bindingY));
    } else if (w.kind == model::SceneWidgetKind::ShaderViewport) {
        auto& st = insetMouseStates_[w.id];
        st.normX = std::clamp((sp.x - w.x) / std::max(1.0f, w.w), 0.0f, 1.0f);
        st.normY = std::clamp((sp.y - w.y) / std::max(1.0f, w.h), 0.0f, 1.0f);
        st.down = true;
        st.hover = true;
        if (w.binding.targetNodeId != 0 && !w.binding.targetParamName.empty())
            processor_.setWidgetParamValueDuringGesture(w.binding, normalizedToPlainWithSkew(st.normX, w.binding));
        if (w.bindingY.targetNodeId != 0 && !w.bindingY.targetParamName.empty())
            processor_.setWidgetParamValueDuringGesture(w.bindingY, normalizedToPlainWithSkew(1.0f - st.normY, w.bindingY));
    } else if (w.kind == model::SceneWidgetKind::ShaderOrb) {
        const float dia = std::max(36.0f, std::min(w.w - 4.0f, w.h - 24.0f));
        const float left = (w.x + w.w * 0.5f) - dia * 0.5f;
        const float top = w.y + 2.0f;
        const float nx = quantizeBindingNormalized(std::clamp(((sp.x - left) / dia - 0.15f) / 0.70f, 0.0f, 1.0f), w.binding);
        const float ny = quantizeBindingNormalized(std::clamp((((top + dia) - sp.y) / dia - 0.15f) / 0.70f, 0.0f, 1.0f), w.bindingY);
        processor_.setWidgetParamValueDuringGesture(w.binding, normalizedToPlainWithSkew(nx, w.binding));
        processor_.setWidgetParamValueDuringGesture(w.bindingY, normalizedToPlainWithSkew(ny, w.bindingY));
    } else if (w.kind == model::SceneWidgetKind::MseEditor) {
        const uint64_t nid = (w.binding.targetNodeId != 0) ? w.binding.targetNodeId : w.scopeNodeId;
        if (nid != 0) {
            const auto grid = juce::Rectangle<float>(w.x, w.y, w.w, w.h).withTrimmedTop(24.0f).withTrimmedBottom(24.0f).reduced(8.0f, 4.0f);
            const float gw = std::max(16.0f, grid.getWidth());
            const float tx = std::clamp((sp.x - grid.getX()) / gw, 0.0f, 1.0f);
            const float ty = std::clamp((grid.getBottom() - sp.y) / std::max(12.0f, grid.getHeight() - 4.0f), 0.0f, 1.0f);
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            auto& doc = processor_.patchDocument();
            const auto* nm = doc.findNodeRecursive(nid);
            const bool isMseCycle = (nm != nullptr && nm->typeId == "mod.mse");
            if (isMseCycle) {
                if (mseHandleIndex_ == 0) doc.setNodeParam(nid, "p1", ty);
                else if (mseHandleIndex_ == 1) doc.setNodeParam(nid, "p2", ty);
                else if (mseHandleIndex_ == 2) doc.setNodeParam(nid, "p3", ty);
                else {
                    const float rNorm = std::clamp((0.96f - tx) / 0.14f, 0.0f, 1.0f);
                    const float rateHz = 0.1f * std::pow(200.0f, rNorm);
                    doc.setNodeParam(nid, "rateHz", std::clamp(rateHz, 0.1f, 20.0f));
                }
            } else {
                const float curA = (nm && nm->params.contains("attack")) ? std::clamp(nm->params.at("attack"), 0.002f, 4.0f) : 0.02f;
                const float curD = (nm && nm->params.contains("decay")) ? std::clamp(nm->params.at("decay"), 0.005f, 4.0f) : 0.18f;
                const float xA = grid.getX() + std::clamp(std::sqrt(curA) * 0.14f, 0.06f, 0.28f) * gw;
                if (mseHandleIndex_ == 0) {
                    const float u = std::clamp(tx / 0.28f, 0.0f, 1.0f);
                    doc.setNodeParam(nid, "attack", std::clamp(u * u * 4.0f, 0.002f, 4.0f));
                } else if (mseHandleIndex_ == 1) {
                    if (!doc.setNodeParam(nid, "breakLvl", ty, false)) {
                        doc.setNodeParam(nid, "sustain", ty, false);
                        const float bRel = std::clamp((sp.x - xA) / std::max(1.0f, 0.45f * 0.32f * gw), 0.0f, 1.0f);
                        doc.setNodeParam(nid, "decay", std::clamp(bRel * bRel * 3.09f, 0.005f, 4.0f), false);
                    }
                    (void)curD;
                } else if (mseHandleIndex_ == 2) {
                    const float dRel = std::clamp((sp.x - xA) / std::max(1.0f, 0.32f * gw), 0.0f, 1.0f);
                    doc.setNodeParam(nid, "decay", std::clamp(dRel * dRel * 3.09f, 0.005f, 4.0f));
                    doc.setNodeParam(nid, "sustain", ty);
                } else {
                    const float rRel = std::clamp((grid.getRight() - sp.x) / std::max(1.0f, 0.30f * gw), 0.0f, 1.0f);
                    doc.setNodeParam(nid, "release", std::clamp(rRel * rRel * 3.9f, 0.005f, 6.0f));
                }
            }
        }
    }
    refreshUiNow();
}

void ScenePerformComponent::mouseUp(const juce::MouseEvent& e)
{
    overlayRepaintNeeded_ = true;
    endActiveGestures();

    if (jackDragSrcId_ != 0) {
        const auto sp = toSceneCoords(e.position);
        bool graphDirty = false;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            auto& doc = processor_.patchDocument();
            uint64_t droppedDstId = 0;
            const auto& widgets = doc.scene().widgets;
            for (auto it = widgets.rbegin(); it != widgets.rend(); ++it) {
                if (!doc.scene().isWidgetEffectivelyVisible(*it) || it->id == jackDragSrcId_)
                    continue;
                const bool droppableTarget = (it->kind == model::SceneWidgetKind::JackIn
                                            || it->kind == model::SceneWidgetKind::RotaryKnob
                                            || it->kind == model::SceneWidgetKind::VerticalSlider
                                            || it->kind == model::SceneWidgetKind::HorizontalSlider
                                            || it->kind == model::SceneWidgetKind::XYPad
                                            || it->kind == model::SceneWidgetKind::RangeSlider);
                const auto rw = resolveWidgetForViewport(doc.scene(), *it, static_cast<float>(std::max(1, getWidth())), static_cast<float>(std::max(1, getHeight())));
                if (droppableTarget && juce::Rectangle<float>(rw.x, rw.y, rw.w, rw.h).contains(sp)) {
                    droppedDstId = it->id;
                    break;
                }
            }
            if (jackDragMovingWireId_ != 0) {
                doc.disconnectPanelWire(jackDragMovingWireId_, true);
                graphDirty = true;
            }
            if (droppedDstId != 0) {
                if (doc.connectPanelJacks(jackDragSrcId_, droppedDstId, jackDragMovingWireId_ == 0) != 0)
                    graphDirty = true;
            }
        }
        jackDragSrcId_ = 0;
        jackDragMovingWireId_ = 0;
        jackDragHoverDstId_ = 0;
        activeWidgetId_ = 0;
        if (graphDirty)
            processor_.recompileGraph();
        refreshUiNow();
        return;
    }

    if (activeKind_ == model::SceneWidgetKind::RackCanvas && activeWidgetId_ != 0) {
        model::SceneWidgetModel rw{};
        bool foundR = false;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            if (const auto* f = processor_.patchDocument().scene().findWidget(activeWidgetId_)) {
                rw = *f;
                foundR = true;
            }
        }
        if (foundR && handleRackMouseUp(rw, toSceneCoords(e.position))) {
            activeWidgetId_ = 0;
            return;
        }
    }

    if ((activeKind_ == model::SceneWidgetKind::Keyboard || activeKind_ == model::SceneWidgetKind::ChordStrip)
        && (activeMidiNote_ >= 0 || !heldChordNotes_.empty()))
    {
        if (activeMidiNote_ >= 0) {
            if (activeMidiNote_ < 128)
                heldMidiNotes_[static_cast<size_t>(activeMidiNote_)] = false;
            processor_.pushEditorMidi(0x80u, static_cast<uint8_t>(activeMidiNote_), 0);
            activeMidiNote_ = -1;
        }
        for (int note : heldChordNotes_) {
            if (note >= 0 && note < 128)
                heldMidiNotes_[static_cast<size_t>(note)] = false;
            processor_.pushEditorMidi(0x80u, static_cast<uint8_t>(note), 0);
        }
        heldChordNotes_.clear();
    } else if (activeKind_ == model::SceneWidgetKind::MomentaryButton && activeWidgetId_ != 0) {
        model::ParameterBindingModel b{};
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            if (const auto* found = processor_.patchDocument().scene().findWidget(activeWidgetId_))
                b = found->binding;
        }
        processor_.applyWidgetParamChange(b, normalizedToPlainWithSkew(0.0f, b));
    }
    if (activeKind_ == model::SceneWidgetKind::ShaderViewport && activeWidgetId_ != 0) {
        if (auto it = insetMouseStates_.find(activeWidgetId_); it != insetMouseStates_.end())
            it->second.down = false;
    }
    if (activeKind_ == model::SceneWidgetKind::DynamicEq) {
        eqState_.draggingBand = -1;
        eqState_.activeBarControl = -1;
    }
    if (activeKind_ == model::SceneWidgetKind::AraTimelineEditor) {
        model::SceneWidgetModel aw{};
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            if (const auto* found = processor_.patchDocument().scene().findWidget(activeWidgetId_))
                aw = *found;
        }
        if (AraTimelinePainter::handleMouseUp(processor_, aw))
            refreshUiNow();
    }
    if (gestureUndoArmed_) {
        gestureUndoArmed_ = false;
        processor_.paramUndoStack().commitGesture(processor_.captureRuntimeSnapshot());
    }
    activeWidgetId_ = 0;
    activeRangeThumb_ = 0;
    processor_.liveSceneRuntime().handleMouseUp(processor_, false);
    refreshUiNow();
}

void ScenePerformComponent::mouseDoubleClick(const juce::MouseEvent& e)
{
    const auto sp = toSceneCoords(e.position);
    model::SceneWidgetModel hitW{};
    bool found = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto& scRef = processor_.patchDocument().scene();
        for (auto it = scRef.widgets.rbegin();
             it != scRef.widgets.rend(); ++it) {
            const auto w = resolveWidgetForViewport(scRef, *it, static_cast<float>(std::max(1, getWidth())), static_cast<float>(std::max(1, getHeight())));
            if (!scRef.isWidgetEffectivelyVisible(w))
                continue;
            if (juce::Rectangle<float>(w.x, w.y, w.w, w.h).contains(sp)
                && (w.kind == model::SceneWidgetKind::RotaryKnob
                    || w.kind == model::SceneWidgetKind::AraTimelineEditor
                    || w.kind == model::SceneWidgetKind::DynamicEq
                    || w.kind == model::SceneWidgetKind::VerticalSlider
                    || w.kind == model::SceneWidgetKind::HorizontalSlider
                    || w.kind == model::SceneWidgetKind::SliderThumbV
                    || w.kind == model::SceneWidgetKind::SliderThumbH
                    || w.kind == model::SceneWidgetKind::FilmStrip
                    || w.kind == model::SceneWidgetKind::LoopRing
                    || w.kind == model::SceneWidgetKind::XYPad
                    || w.kind == model::SceneWidgetKind::ShaderOrb))
            {
                hitW = w;
                found = true;
                break;
            }
        }
    }
    if (found) {
        if (hitW.kind == model::SceneWidgetKind::AraTimelineEditor) {
            if (AraTimelinePainter::handleDoubleClick(processor_, juce::Rectangle<float>(hitW.x, hitW.y, hitW.w, hitW.h), sp))
                refreshUiNow();
            return;
        }
        if (hitW.kind == model::SceneWidgetKind::DynamicEq) {
            if (DynamicEqWidget::handleDoubleClick(
                    processor_, juce::Rectangle<float>(hitW.x, hitW.y, hitW.w, hitW.h), sp, hitW, eqState_))
            {
                refreshUiNow();
            }
            return;
        }
        if ((hitW.kind == model::SceneWidgetKind::XYPad || hitW.kind == model::SceneWidgetKind::ShaderOrb)) {
            const auto before = processor_.captureRuntimeSnapshot();
            if (hitW.binding.targetNodeId != 0 && !hitW.binding.targetParamName.empty())
                processor_.applyWidgetParamChange(hitW.binding, hitW.binding.defaultValue);
            if (hitW.bindingY.targetNodeId != 0 && !hitW.bindingY.targetParamName.empty())
                processor_.applyWidgetParamChange(hitW.bindingY, hitW.bindingY.defaultValue);
            processor_.paramUndoStack().pushEdit("Reset Pad Default", before, processor_.captureRuntimeSnapshot());
            refreshUiNow();
        } else if (hitW.binding.targetNodeId != 0 && !hitW.binding.targetParamName.empty()) {
            openNumericEntryPopover(hitW.id, {hitW.x + hitW.w * 0.5f, hitW.y + hitW.h * 0.5f});
        }
    } else if (processor_.liveSceneRuntime().hasLiveSceneContent()
               && processor_.liveSceneRuntime().handleMouseDoubleClick(
                   processor_, e.position, getLocalBounds().toFloat()))
    {
        refreshUiNow();
    }
}

void ScenePerformComponent::dismissNumericEntryPopover()
{
    if (numericEntryEditor_) {
        removeChildComponent(numericEntryEditor_.get());
        numericEntryEditor_.reset();
    }
    numericEntryWidgetId_ = 0;
}

bool ScenePerformComponent::applyDirectTextEntry(uint64_t widgetId, const std::string& text)
{
    model::ParameterBindingModel binding{};
    ParamFormatSpec fmt{};
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto& doc = processor_.patchDocument();
        const auto* w = doc.scene().findWidget(widgetId);
        if (!w || w->binding.targetNodeId == 0 || w->binding.targetParamName.empty())
            return false;
        binding = w->binding;
        fmt.minValue = binding.minValue;
        fmt.maxValue = (binding.maxValue > binding.minValue) ? binding.maxValue : (binding.minValue + 1.0f);
        fmt.defaultValue = binding.defaultValue;
        fmt.skew = binding.skew;
        fmt.unit = binding.unit.c_str();
        fmt.step = binding.step;
        fmt.choiceLabels = binding.choiceLabels.c_str();
        if (const auto* nm = doc.findNodeRecursive(binding.targetNodeId); nm && nm->processor) {
            for (const auto& pd : nm->processor->getParameters()) {
                if (binding.targetParamName == pd.id) {
                    if (fmt.unit[0] == '\0' && pd.unit != nullptr)
                        fmt.unit = pd.unit;
                    if (fmt.step <= 0.0f && pd.step > 0.0f)
                        fmt.step = pd.step;
                    if (fmt.choiceLabels[0] == '\0' && pd.choiceLabels != nullptr)
                        fmt.choiceLabels = pd.choiceLabels;
                    break;
                }
            }
        }
    }

    float plain = fmt.defaultValue;
    if (!parseParameterValue(fmt, text, plain))
        return false;

    const auto before = processor_.captureRuntimeSnapshot();
    processor_.applyWidgetParamChange(binding, plain);
    processor_.paramUndoStack().pushEdit("Direct Value Entry", before, processor_.captureRuntimeSnapshot());
    refreshUiNow();
    return true;
}

void ScenePerformComponent::openNumericEntryPopover(uint64_t widgetId, juce::Point<float> scenePt)
{
    dismissNumericEntryPopover();
    std::string initialText;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto& doc = processor_.patchDocument();
        const auto* w = doc.scene().findWidget(widgetId);
        if (!w || w->binding.targetNodeId == 0 || w->binding.targetParamName.empty())
            return;
        float curVal = w->binding.defaultValue;
        const char* unitPtr = w->binding.unit.c_str();
        float stepVal = w->binding.step;
        const char* choicesPtr = w->binding.choiceLabels.c_str();
        if (const auto* nm = doc.findNodeRecursive(w->binding.targetNodeId)) {
            if (const auto it = nm->params.find(w->binding.targetParamName); it != nm->params.end())
                curVal = it->second;
            if (nm->processor) {
                for (const auto& pd : nm->processor->getParameters()) {
                    if (w->binding.targetParamName == pd.id) {
                        if (unitPtr[0] == '\0' && pd.unit != nullptr) unitPtr = pd.unit;
                        if (stepVal <= 0.0f && pd.step > 0.0f) stepVal = pd.step;
                        if (choicesPtr[0] == '\0' && pd.choiceLabels != nullptr) choicesPtr = pd.choiceLabels;
                        break;
                    }
                }
            }
        }
        const ParamFormatSpec fmt{
            w->binding.minValue, w->binding.maxValue, w->binding.defaultValue,
            w->binding.skew, unitPtr, stepVal, choicesPtr
        };
        initialText = formatParameterValue(fmt, curVal);
    }

    numericEntryWidgetId_ = widgetId;
    numericEntryEditor_ = std::make_unique<juce::TextEditor>("NumericValueEntry");
    numericEntryEditor_->setTitle("Direct Parameter Value Entry");
    numericEntryEditor_->setDescription("Type numeric value with optional units and press Enter");
    numericEntryEditor_->setWantsKeyboardFocus(true);
    numericEntryEditor_->setText(initialText, false);
    numericEntryEditor_->selectAll();
    numericEntryEditor_->onReturnKey = [this]() {
        const uint64_t wid = numericEntryWidgetId_;
        const std::string txt = numericEntryEditor_ ? numericEntryEditor_->getText().toStdString() : std::string{};
        dismissNumericEntryPopover();
        if (wid != 0)
            (void)applyDirectTextEntry(wid, txt);
        grabKeyboardFocus();
    };
    numericEntryEditor_->onEscapeKey = [this]() {
        dismissNumericEntryPopover();
        grabKeyboardFocus();
    };
    numericEntryEditor_->onFocusLost = [this]() {
        dismissNumericEntryPopover();
    };

    const auto compPt = sceneToComponentCoords(scenePt);
    const int popW = 104;
    const int popH = 26;
    const int cx = std::clamp(static_cast<int>(std::round(compPt.x)), popW / 2 + 4, std::max(popW / 2 + 4, getWidth() - popW / 2 - 4));
    const int cy = std::clamp(static_cast<int>(std::round(compPt.y)), popH / 2 + 4, std::max(popH / 2 + 4, getHeight() - popH / 2 - 4));
    numericEntryEditor_->setBounds(cx - popW / 2, cy - popH / 2, popW, popH);
    addAndMakeVisible(*numericEntryEditor_);
    numericEntryEditor_->grabKeyboardFocus();
}

void ScenePerformComponent::showBoundWidgetContextMenu(const model::SceneWidgetModel& w, juce::Point<int> screenPt)
{
    const int32_t slot = processor_.resolveSlotForBinding(w.binding);
    const bool isArmed = (slot >= 0 && processor_.midiLearnArmedSlot() == slot);
    const bool hasMapping = (slot >= 0 && processor_.hasMidiCcMappingForSlot(slot));

    juce::PopupMenu menu;
    menu.addSectionHeader(w.label.empty() ? w.binding.targetParamName : w.label);
    menu.addItem(1, "Enter Value...");
    menu.addItem(2, "Reset to Default");
    if (slot >= 0) {
        menu.addSeparator();
        menu.addItem(3, isArmed ? "Cancel MIDI Learn" : "MIDI Learn");
        menu.addItem(4, "Clear MIDI CC", hasMapping);
    }

    juce::Component::SafePointer<ScenePerformComponent> safeThis(this);
    const auto wCopy = w;
    menu.showMenuAsync(
        juce::PopupMenu::Options().withTargetScreenArea({screenPt.x, screenPt.y, 1, 1}),
        [safeThis, wCopy, slot, isArmed](int choice) {
            if (!safeThis || choice <= 0)
                return;
            if (choice == 1) {
                safeThis->openNumericEntryPopover(wCopy.id, {wCopy.x + wCopy.w * 0.5f, wCopy.y + wCopy.h * 0.5f});
            } else if (choice == 2) {
                const auto before = safeThis->processor_.captureRuntimeSnapshot();
                safeThis->processor_.applyWidgetParamChange(wCopy.binding, wCopy.binding.defaultValue);
                safeThis->processor_.paramUndoStack().pushEdit("Reset Default", before, safeThis->processor_.captureRuntimeSnapshot());
                safeThis->refreshUiNow();
            } else if (choice == 3 && slot >= 0) {
                if (isArmed) safeThis->processor_.cancelMidiLearn();
                else safeThis->processor_.armMidiLearn(slot);
                safeThis->refreshUiNow();
            } else if (choice == 4 && slot >= 0) {
                safeThis->processor_.clearMidiLearnForSlot(slot);
                safeThis->refreshUiNow();
            }
        });
}

void ScenePerformComponent::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    overlayRepaintNeeded_ = true;
    const auto sp = toSceneCoords(e.position);
    model::SceneWidgetModel wheelWidget{};
    bool foundWheelParam = false;
    float curNorm = 0.0f;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        auto& scene = doc.scene();
        for (auto it = scene.widgets.rbegin(); it != scene.widgets.rend(); ++it) {
            if (!scene.isWidgetEffectivelyVisible(*it))
                continue;
            const auto rw = resolveWidgetForViewport(scene, *it, static_cast<float>(std::max(1, getWidth())), static_cast<float>(std::max(1, getHeight())));
            if (it->kind == model::SceneWidgetKind::AraTimelineEditor
                && juce::Rectangle<float>(rw.x, rw.y, rw.w, rw.h).contains(sp))
            {
                if (AraTimelinePainter::handleWheel(processor_, e, wheel))
                    refreshUiNow();
                return;
            }
            if (it->kind == model::SceneWidgetKind::DynamicEq
                && juce::Rectangle<float>(rw.x, rw.y, rw.w, rw.h).contains(sp))
            {
                if (DynamicEqWidget::handleMouseWheel(
                        processor_, juce::Rectangle<float>(rw.x, rw.y, rw.w, rw.h),
                        sp, wheel.deltaY, e.mods.isShiftDown(), rw, eqState_))
                {
                    refreshUiNow();
                }
                return;
            }
        }
        for (auto it = scene.widgets.rbegin(); it != scene.widgets.rend(); ++it) {
            if (!scene.isWidgetEffectivelyVisible(*it))
                continue;
            const auto rw = resolveWidgetForViewport(scene, *it, static_cast<float>(std::max(1, getWidth())), static_cast<float>(std::max(1, getHeight())));
            if (!juce::Rectangle<float>(rw.x, rw.y, rw.w, rw.h).contains(sp))
                continue;
            if (it->kind == model::SceneWidgetKind::RackCanvas) {
                const float dz = wheel.deltaY * 0.14f;
                it->rackState.zoom = std::clamp(it->rackState.zoom + dz, 0.35f, 2.5f);
                refreshUiNow();
                return;
            }
            if (it->kind == model::SceneWidgetKind::Viewport3D || it->kind == model::SceneWidgetKind::ScriptCanvas) {
                if (processor_.liveSceneRuntime().handleMouseWheel(
                        processor_, sp, juce::Rectangle<float>(rw.x, rw.y, rw.w, rw.h),
                        wheel.deltaY, e.mods.isShiftDown()))
                {
                    refreshUiNow();
                    return;
                }
            }
            if ((it->kind == model::SceneWidgetKind::RotaryKnob
                 || it->kind == model::SceneWidgetKind::VerticalSlider
                 || it->kind == model::SceneWidgetKind::HorizontalSlider
                 || it->kind == model::SceneWidgetKind::SliderThumbV
                 || it->kind == model::SceneWidgetKind::SliderThumbH
                 || it->kind == model::SceneWidgetKind::FilmStrip
                 || it->kind == model::SceneWidgetKind::Stepper
                 || it->kind == model::SceneWidgetKind::LoopRing)
                && it->binding.targetNodeId != 0 && !it->binding.targetParamName.empty())
            {
                wheelWidget = *it;
                curNorm = resolveBindingNormalized(processor_, doc, it->binding);
                foundWheelParam = true;
                break;
            }
        }
    }
    if (foundWheelParam && std::abs(wheel.deltaY) > 1.0e-5f) {
        const float dir = (wheel.deltaY > 0.0f) ? 1.0f : -1.0f;
        const float stepNorm = e.mods.isShiftDown() ? 0.008f : 0.04f;
        float nextNorm = curNorm + dir * stepNorm;
        if (wheelWidget.binding.step > 0.0f) {
            const float span = std::max(1.0e-6f, wheelWidget.binding.maxValue - wheelWidget.binding.minValue);
            const float curPlain = normalizedToPlainWithSkew(curNorm, wheelWidget.binding);
            const float targetPlain = std::clamp(curPlain + dir * wheelWidget.binding.step,
                                                 wheelWidget.binding.minValue, wheelWidget.binding.maxValue);
            const float ratio = std::clamp((targetPlain - wheelWidget.binding.minValue) / span, 0.0f, 1.0f);
            nextNorm = std::pow(ratio, std::max(0.05f, wheelWidget.binding.skew));
        } else {
            nextNorm = quantizeBindingNormalized(nextNorm, wheelWidget.binding);
        }
        const auto before = processor_.captureRuntimeSnapshot();
        processor_.applyWidgetParamChange(wheelWidget.binding, normalizedToPlainWithSkew(nextNorm, wheelWidget.binding));
        processor_.paramUndoStack().pushEdit(
            wheelWidget.label.empty() ? wheelWidget.binding.targetParamName : wheelWidget.label,
            before, processor_.captureRuntimeSnapshot());
        refreshUiNow();
        return;
    }
    if (processor_.liveSceneRuntime().hasLiveSceneContent()
        && processor_.liveSceneRuntime().handleMouseWheel(
            processor_, e.position, getLocalBounds().toFloat(), wheel.deltaY, e.mods.isShiftDown()))
    {
        refreshUiNow();
        return;
    }
    Component::mouseWheelMove(e, wheel);
}

void ScenePerformComponent::randomizeSceneParameters()
{
    std::vector<std::pair<model::ParameterBindingModel, float>> updates;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        doc.commitHistoryCheckpoint();
        static thread_local std::mt19937 rng{std::random_device{}()};
        std::uniform_real_distribution<float> dist(0.15f, 0.85f);
        for (const auto& w : doc.scene().widgets) {
            if (w.kind == model::SceneWidgetKind::RotaryKnob || w.kind == model::SceneWidgetKind::VerticalSlider
                || w.kind == model::SceneWidgetKind::HorizontalSlider || w.kind == model::SceneWidgetKind::XYPad
                || w.kind == model::SceneWidgetKind::ShaderOrb)
            {
                if (w.binding.targetNodeId != 0 && !w.binding.targetParamName.empty())
                    updates.emplace_back(w.binding, normalizedToPlainWithSkew(dist(rng), w.binding));
                if ((w.kind == model::SceneWidgetKind::XYPad || w.kind == model::SceneWidgetKind::ShaderOrb)
                    && w.bindingY.targetNodeId != 0 && !w.bindingY.targetParamName.empty())
                {
                    updates.emplace_back(w.bindingY, normalizedToPlainWithSkew(dist(rng), w.bindingY));
                }
            }
        }
    }
    for (const auto& [b, val] : updates)
        processor_.applyWidgetParamChange(b, val);
    refreshUiNow();
}

void ScenePerformComponent::applyLiveAppearanceChangers()
{
    std::lock_guard<std::mutex> lock(processor_.modelMutex());
    auto& doc = processor_.patchDocument();
    auto& sc = doc.scene();
    for (auto& w : sc.widgets) {
        if (w.appearanceNodeId == 0) continue;
        const auto* nm = doc.findNode(w.appearanceNodeId);
        if (!nm) continue;
        if (nm->typeId == "ui.appearance_changer") {
            auto getP = [&](const char* k, float def) {
                const auto it = nm->params.find(k);
                return it != nm->params.end() ? it->second : def;
            };
            const float px = getP("panelX", -1.0f);
            const float py = getP("panelY", -1.0f);
            const float pw = getP("panelW", -1.0f);
            const float ph = getP("panelH", -1.0f);
            if (px >= 0.0f) w.x = px;
            if (py >= 0.0f) w.y = py;
            if (pw >= 16.0f) w.w = pw;
            if (ph >= 16.0f) w.h = ph;
            if (nm->state.is_object()) {
                if (nm->state.contains("accent") && nm->state["accent"].is_number_unsigned())
                    w.accentColor = nm->state["accent"].get<uint32_t>();
                if (nm->state.contains("bg") && nm->state["bg"].is_number_unsigned())
                    w.bgColor = nm->state["bg"].get<uint32_t>();
                if (nm->state.contains("cornerRadius") && nm->state["cornerRadius"].is_number())
                    w.cornerRadius = nm->state["cornerRadius"].get<float>();
            }
        } else if (nm->typeId == "ui.colour") {
            const float h = nm->params.contains("hue") ? nm->params.at("hue") : 0.55f;
            const float s = nm->params.contains("sat") ? nm->params.at("sat") : 0.85f;
            const float v = nm->params.contains("val") ? nm->params.at("val") : 0.92f;
            w.accentColor = juce::Colour::fromHSV(std::clamp(h, 0.0f, 1.0f),
                                                  std::clamp(s, 0.0f, 1.0f),
                                                  std::clamp(v, 0.0f, 1.0f), 1.0f).getARGB();
        } else if (nm->typeId == "ui.box_shadow") {
            if (nm->params.contains("blur")) w.shadowBlur = std::clamp(nm->params.at("blur"), 0.0f, 40.0f);
        } else if (nm->typeId == "ui.shape") {
            if (nm->params.contains("radius")) w.cornerRadius = std::clamp(nm->params.at("radius"), 0.0f, 48.0f);
        } else if (nm->typeId == "ui.widget_text") {
            if (nm->state.is_object() && nm->state.contains("text") && nm->state["text"].is_string())
                w.label = nm->state["text"].get<std::string>();
        }
    }
}

void ScenePerformComponent::startExternalMidiFileDrag(const model::SceneWidgetModel& w)
{
    juce::MidiFile mf;
    mf.setTicksPerQuarterNote(480);
    juce::MidiMessageSequence seq;

    const auto captured = processor_.snapshotCapturedMidi();
    if (!captured.empty()) {
        const double sr = std::max(8000.0, processor_.currentSampleRateHz());
        const double ticksPerSample = (480.0 * 2.0) / sr; // 120 BPM equivalent
        const uint64_t basePos = captured.front().samplePos;
        for (const auto& ev : captured) {
            const double tTicks = static_cast<double>(ev.samplePos >= basePos ? (ev.samplePos - basePos) : 0) * ticksPerSample;
            const uint8_t kind = ev.status & 0xF0u;
            const int ch = std::clamp(static_cast<int>(ev.status & 0x0Fu) + 1, 1, 16);
            if (kind == 0x90u && ev.data2 > 0)
                seq.addEvent(juce::MidiMessage::noteOn(ch, ev.data1 & 0x7Fu, ev.data2), tTicks);
            else
                seq.addEvent(juce::MidiMessage::noteOff(ch, ev.data1 & 0x7Fu), tTicks);
        }
    } else {
        const int baseNote = 60;
        const int notes[4] = {baseNote, baseNote + 4, baseNote + 7, baseNote + 12};
        for (int i = 0; i < 4; ++i) {
            seq.addEvent(juce::MidiMessage::noteOn(1, notes[i], 0.82f), i * 480.0);
            seq.addEvent(juce::MidiMessage::noteOff(1, notes[i]), i * 480.0 + 360.0);
        }
    }
    seq.updateMatchedPairs();
    mf.addTrack(seq);

    const auto safeName = juce::File::createLegalFileName(w.label.empty() ? "PlugitPattern" : juce::String(w.label));
    const auto outFile = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getChildFile(safeName + ".mid");
    if (auto os = outFile.createOutputStream()) {
        os->setPosition(0);
        os->truncate();
        mf.writeTo(*os);
        os->flush();
    }
    if (outFile.existsAsFile()) {
        juce::DragAndDropContainer::performExternalDragDropOfFiles({outFile.getFullPathName()}, false, this);
    }
}

void ScenePerformComponent::openPerformTextInput(uint64_t widgetId)
{
    juce::String currentText;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (const auto* w = processor_.patchDocument().scene().findWidget(widgetId))
            currentText = w->label;
        else
            return;
    }
    auto* aw = new juce::AlertWindow("Text Input", "Enter widget text:", juce::AlertWindow::NoIcon);
    aw->addTextEditor("txt", currentText, "Text:");
    aw->addButton("Apply", 1, juce::KeyPress(juce::KeyPress::returnKey));
    aw->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    juce::Component::SafePointer<ScenePerformComponent> safeThis(this);
    aw->enterModalState(true, juce::ModalCallbackFunction::create([safeThis, aw, widgetId](int r) {
        std::unique_ptr<juce::AlertWindow> cleanup(aw);
        if (r != 1 || !safeThis) return;
        const auto txt = aw->getTextEditorContents("txt").toStdString();
        model::ParameterBindingModel b{};
        {
            std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
            if (auto* w = safeThis->processor_.patchDocument().scene().findWidget(widgetId)) {
                w->label = txt;
                b = w->binding;
            }
        }
        if (b.targetNodeId != 0)
            safeThis->processor_.applyWidgetParamChange(b, 1.0f);
        safeThis->refreshUiNow();
    }));
}

void ScenePerformComponent::closeRackBrowserOverlay()
{
    if (rackBrowserOverlay_) {
        rackBrowserOverlay_->setVisible(false);
        removeChildComponent(rackBrowserOverlay_.get());
        rackBrowserOverlay_.reset();
    }

    bool wantGpu = false;
    bool hasGpuInsetWidget = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto& sc = processor_.patchDocument().scene();
        wantGpu = sc.gpuShaderEnabled;
        for (const auto& w : sc.widgets) {
            if (!sc.isWidgetEffectivelyVisible(w)) continue;
            if (w.kind == model::SceneWidgetKind::ShaderViewport
                || w.kind == model::SceneWidgetKind::Viewport3D
                || w.kind == model::SceneWidgetKind::ScriptCanvas)
            {
                hasGpuInsetWidget = true;
                break;
            }
        }
        wantGpu = (wantGpu || hasGpuInsetWidget) && !sc.useWebViewUi;
    }
    if (!processor_.liveSceneRuntime().getActiveShaderCode().empty())
        wantGpu = true;
    if (wantGpu && isShowing() && getPeer() != nullptr && !hasOverlayModal()) {
        const float scale = resolveEffectiveScaleFactor();
        gpuRenderer_.updateViewportSize(getWidth(), getHeight(), scale);
        gpuRenderer_.attachIfReady(*this);
    }
    refreshUiNow();
}

void ScenePerformComponent::openRackBrowserModal(uint64_t widgetId)
{
    // Detach OpenGL surface before displaying child browser overlay so UI stays crisp and crash-free.
    gpuRenderer_.detach();

    model::RackCanvasState stateSnapshot;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (const auto* rw = processor_.patchDocument().scene().findWidget(widgetId))
            stateSnapshot = rw->rackState;
        else
            return;
    }

    if (rackBrowserOverlay_) {
        removeChildComponent(rackBrowserOverlay_.get());
        rackBrowserOverlay_.reset();
    }

    juce::Component::SafePointer<ScenePerformComponent> safeThis(this);
    rackBrowserOverlay_ = RackCanvasRuntime::createModuleBrowserComponent(
        stateSnapshot,
        [safeThis, widgetId](const std::string& typeId) {
            if (!safeThis) return;
            safeThis->closeRackBrowserOverlay();
            {
                std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                auto& doc = safeThis->processor_.patchDocument();
                if (auto* rw = doc.scene().findWidget(widgetId)) {
                    safeThis->rackUndo_.push(rw->rackState);
                    const auto* tmpl = RackCanvasRuntime::findTemplate(typeId);
                    const int addW = tmpl ? tmpl->widthHp : 10;
                    int spawnRow = 0;
                    int spawnCol = 0;
                    bool foundSlot = false;
                    for (int r = 0; r < rw->rackState.rows && !foundSlot; ++r) {
                        for (int c = 0; c + addW <= rw->rackState.hpPerRow; ++c) {
                            bool blocked = false;
                            for (const auto& existing : rw->rackState.modules) {
                                if (existing.row == r && c < existing.colHp + existing.widthHp && c + addW > existing.colHp) {
                                    blocked = true;
                                    break;
                                }
                            }
                            if (!blocked) {
                                spawnRow = r;
                                spawnCol = c;
                                foundSlot = true;
                                break;
                            }
                        }
                    }
                    if (!foundSlot) {
                        spawnRow = std::max(0, rw->rackState.rows - 1);
                        spawnCol = 0;
                    }
                    const uint64_t mid = RackCanvasRuntime::instantiateModule(typeId, spawnRow, spawnCol, rw->rackState);
                    safeThis->rackOverlay_.selectedModuleIds.clear();
                    safeThis->rackOverlay_.selectedModuleIds.insert(mid);
                    RackCanvasRuntime::syncRackToPatchGraph(rw->rackState, doc, safeThis->processor_.registry());
                }
            }
            safeThis->processor_.recompileGraph();
            safeThis->refreshUiNow();
            safeThis->grabKeyboardFocus();
        },
        [safeThis]() {
            if (!safeThis) return;
            safeThis->closeRackBrowserOverlay();
            safeThis->grabKeyboardFocus();
        });

    addAndMakeVisible(*rackBrowserOverlay_);
    if (getWidth() > 0 && getHeight() > 0)
        rackBrowserOverlay_->setBounds(getLocalBounds());
    else
        rackBrowserOverlay_->setBounds(0, 0, 720, 480);
    rackBrowserOverlay_->setVisible(true);
    rackBrowserOverlay_->toFront(true);
    rackBrowserOverlay_->grabKeyboardFocus();
    repaint();
}

namespace {

constexpr std::array<int, 18> kQwertyMidiKeys = {
    'A', 'W', 'S', 'E', 'D', 'F', 'T', 'G', 'Y', 'H', 'U', 'J', 'K', 'O', 'L', 'P', ';', '\''
};

[[nodiscard]] int normalizeQwertyKey(int keyCode, juce::juce_wchar textChar) noexcept
{
    if (keyCode >= 'a' && keyCode <= 'z')
        return keyCode - 'a' + 'A';
    if (keyCode >= 'A' && keyCode <= 'Z')
        return keyCode;
    if (keyCode == ';' || textChar == ';' || keyCode == 0xBA)
        return ';';
    if (keyCode == '\'' || textChar == '\'' || keyCode == 0xDE)
        return '\'';
    return keyCode;
}

[[nodiscard]] bool isQwertySlotKeyDown(int slotKey) noexcept
{
    if (juce::KeyPress::isKeyCurrentlyDown(slotKey))
        return true;
    if (slotKey == ';')
        return juce::KeyPress::isKeyCurrentlyDown(0xBA);
    if (slotKey == '\'')
        return juce::KeyPress::isKeyCurrentlyDown(0xDE);
    return false;
}

} // namespace

bool ScenePerformComponent::isQwertyMidiEnabledForCurrentPatch() const
{
    if (hasOverlayModal())
        return false;
    if (numericEntryEditor_ && numericEntryEditor_->isVisible())
        return false;
    if (webViewHost_ && webViewHost_->isVisible())
        return false;
    if (processor_.liveSceneRuntime().hasLiveSceneContent())
        return false;

    std::lock_guard<std::mutex> lock(processor_.modelMutex());
    const auto& doc = processor_.patchDocument();
    if (doc.meta().pluginRole == "instrument")
        return true;
    for (const auto& w : doc.scene().widgets) {
        if (w.kind == model::SceneWidgetKind::Keyboard
            || w.kind == model::SceneWidgetKind::ChordStrip)
            return true;
    }
    for (const auto& n : doc.nodes()) {
        if (n.typeId == "core.midi_in"
            || n.typeId == "mod.poly_module"
            || n.typeId == "core.poly_container")
            return true;
    }
    return false;
}

int ScenePerformComponent::qwertySlotIndexForKey(int keyCode, juce::juce_wchar textChar) const noexcept
{
    const int norm = normalizeQwertyKey(keyCode, textChar);
    for (size_t i = 0; i < kQwertyMidiKeys.size(); ++i) {
        if (kQwertyMidiKeys[i] == norm)
            return static_cast<int>(i);
    }
    return -1;
}

void ScenePerformComponent::releaseAllQwertyMidiNotes()
{
    bool releasedAny = false;
    for (size_t i = 0; i < qwertyHeldNoteBySlot_.size(); ++i) {
        const int note = qwertyHeldNoteBySlot_[i];
        if (note >= 0 && note < 128) {
            qwertyHeldNoteBySlot_[i] = -1;
            if (activeMidiNote_ != note)
                heldMidiNotes_[static_cast<size_t>(note)] = false;
            processor_.pushEditorMidi(0x80u, static_cast<uint8_t>(note), 0);
            releasedAny = true;
        }
    }
    if (releasedAny) {
        overlayRepaintNeeded_ = true;
        refreshUiNow();
    }
}

bool ScenePerformComponent::handleQwertyMidiKeyDown(int keyCode, juce::juce_wchar textChar)
{
    const int norm = normalizeQwertyKey(keyCode, textChar);
    if (norm == 'Z') {
        releaseAllQwertyMidiNotes();
        qwertyOctave_ = std::clamp(qwertyOctave_ - 1, 1, 7);
        refreshUiNow();
        return true;
    }
    if (norm == 'X') {
        releaseAllQwertyMidiNotes();
        qwertyOctave_ = std::clamp(qwertyOctave_ + 1, 1, 7);
        refreshUiNow();
        return true;
    }
    if (norm == 'C') {
        qwertyVelocity_ = std::clamp(qwertyVelocity_ - 16, 24, 127);
        refreshUiNow();
        return true;
    }
    if (norm == 'V') {
        qwertyVelocity_ = std::clamp(qwertyVelocity_ + 16, 24, 127);
        refreshUiNow();
        return true;
    }

    const int slot = qwertySlotIndexForKey(norm, textChar);
    if (slot < 0)
        return false;
    if (qwertyHeldNoteBySlot_[static_cast<size_t>(slot)] >= 0)
        return true; // Suppress OS key-repeat double NoteOn

    const int note = std::clamp((qwertyOctave_ + 1) * 12 + slot, 0, 127);
    qwertyHeldNoteBySlot_[static_cast<size_t>(slot)] = note;
    heldMidiNotes_[static_cast<size_t>(note)] = true;
    processor_.pushEditorMidi(0x90u, static_cast<uint8_t>(note), static_cast<uint8_t>(qwertyVelocity_));
    refreshUiNow();
    return true;
}

bool ScenePerformComponent::syncQwertyMidiKeyReleases()
{
    bool releasedAny = false;
    for (size_t i = 0; i < qwertyHeldNoteBySlot_.size(); ++i) {
        const int note = qwertyHeldNoteBySlot_[i];
        if (note >= 0 && note < 128 && !isQwertySlotKeyDown(kQwertyMidiKeys[i])) {
            qwertyHeldNoteBySlot_[i] = -1;
            if (activeMidiNote_ != note)
                heldMidiNotes_[static_cast<size_t>(note)] = false;
            processor_.pushEditorMidi(0x80u, static_cast<uint8_t>(note), 0);
            releasedAny = true;
        }
    }
    if (releasedAny) {
        overlayRepaintNeeded_ = true;
        refreshUiNow();
    }
    return releasedAny;
}

bool ScenePerformComponent::simulateQwertyKeyForTest(int keyCode, bool isDown)
{
    if (!isQwertyMidiEnabledForCurrentPatch())
        return false;
    if (isDown)
        return handleQwertyMidiKeyDown(keyCode, static_cast<juce::juce_wchar>(keyCode));
    const int slot = qwertySlotIndexForKey(keyCode, static_cast<juce::juce_wchar>(keyCode));
    if (slot < 0)
        return false;
    const int note = qwertyHeldNoteBySlot_[static_cast<size_t>(slot)];
    if (note >= 0 && note < 128) {
        qwertyHeldNoteBySlot_[static_cast<size_t>(slot)] = -1;
        if (activeMidiNote_ != note)
            heldMidiNotes_[static_cast<size_t>(note)] = false;
        processor_.pushEditorMidi(0x80u, static_cast<uint8_t>(note), 0);
        overlayRepaintNeeded_ = true;
        refreshUiNow();
        return true;
    }
    return false;
}

void ScenePerformComponent::focusLost(FocusChangeType)
{
    releaseAllQwertyMidiNotes();
}

bool ScenePerformComponent::keyPressed(const juce::KeyPress& key)
{
    overlayRepaintNeeded_ = true;
    if (rackBrowserOverlay_ && rackBrowserOverlay_->isVisible()) {
        if (key == juce::KeyPress::escapeKey) {
            closeRackBrowserOverlay();
            return true;
        }
        if (rackBrowserOverlay_->keyPressed(key))
            return true;
    }
    if (devicePresetOverlay_ && devicePresetOverlay_->isVisible()) {
        if (key == juce::KeyPress::escapeKey) {
            closeDevicePresetOverlay();
            return true;
        }
        if (devicePresetOverlay_->keyPressed(key))
            return true;
    }
    if (key.getModifiers().isCommandDown()) {
        const auto ch = key.getTextCharacter();
        const bool isZ = key.isKeyCode('Z') || key.isKeyCode('z') || ch == 'z' || ch == 'Z' || ch == 26;
        const bool isY = key.isKeyCode('Y') || key.isKeyCode('y') || ch == 'y' || ch == 'Y' || ch == 25;
        if (isZ) {
            if (key.getModifiers().isShiftDown() ? processor_.redoRuntimeParam() : processor_.undoRuntimeParam()) {
                refreshUiNow();
                return true;
            }
        } else if (isY) {
            if (processor_.redoRuntimeParam()) {
                refreshUiNow();
                return true;
            }
        }
    }
    if (handlePerformAccessibilityKeyPress(key))
        return true;
    if (key == juce::KeyPress::escapeKey) {
        releaseAllQwertyMidiNotes();
        processor_.liveSceneRuntime().handleMouseUp(processor_, true);
        processor_.liveSceneRuntime().handleKeyEvent(processor_, 27, true);
        return true;
    }
    if (processor_.liveSceneRuntime().hasLiveSceneContent()) {
        int code = key.getKeyCode();
        if (key == juce::KeyPress::leftKey) code = 37;
        else if (key == juce::KeyPress::upKey) code = 38;
        else if (key == juce::KeyPress::rightKey) code = 39;
        else if (key == juce::KeyPress::downKey) code = 40;
        else if (code >= 'a' && code <= 'z') code = code - 'a' + 'A';
        if (code >= 0 && code < 256 && processor_.liveSceneRuntime().handleKeyEvent(processor_, code, true))
            return true;
    }
    if (!key.getModifiers().isCommandDown() && !key.getModifiers().isCtrlDown() && !key.getModifiers().isAltDown()
        && isQwertyMidiEnabledForCurrentPatch())
    {
        if (handleQwertyMidiKeyDown(key.getKeyCode(), key.getTextCharacter()))
            return true;
    }
    if (key == juce::KeyPress::spaceKey) {
        processor_.setStandalonePlaying(!processor_.standalonePlaying());
        refreshUiNow();
        return true;
    }
    return false;
}

bool ScenePerformComponent::keyStateChanged(bool)
{
    overlayRepaintNeeded_ = true;
    const bool releasedQwerty = syncQwertyMidiKeyReleases();
    if (!processor_.liveSceneRuntime().hasLiveSceneContent())
        return releasedQwerty;
    const int watchedKeys[] = { 'W', 'A', 'S', 'D', 'Q', 'E', 'R', ' ',
                                juce::KeyPress::leftKey, juce::KeyPress::upKey,
                                juce::KeyPress::rightKey, juce::KeyPress::downKey };
    const int mappedCodes[] = { 'W', 'A', 'S', 'D', 'Q', 'E', 'R', 32, 37, 38, 39, 40 };
    for (size_t i = 0; i < std::size(watchedKeys); ++i) {
        const bool down = juce::KeyPress::isKeyCurrentlyDown(watchedKeys[i]);
        processor_.liveSceneRuntime().handleKeyEvent(processor_, mappedCodes[i], down);
    }
    return true;
}

void ScenePerformComponent::syncCustomNativeViews()
{
    struct PendingNativeSlot {
        uint64_t widgetId = 0;
        uint64_t nodeId = 0;
        std::string typeId;
        juce::Rectangle<int> bounds;
    };

    std::vector<PendingNativeSlot> desired;
    const float compW = static_cast<float>(std::max(1, getWidth()));
    const float compH = static_cast<float>(std::max(1, getHeight()));

    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto& doc = processor_.patchDocument();
        const auto& sc = doc.scene();
        float scale = 1.0f, offX = 0.0f, offY = 0.0f, logW = 920.0f, logH = 520.0f;
        sc.computeViewportTransform(compW, compH, scale, offX, offY, logW, logH);
        for (const auto& w : sc.widgets) {
            if (w.kind != model::SceneWidgetKind::CustomNativeView)
                continue;
            if (!sc.isWidgetEffectivelyVisible(w))
                continue;
            std::string typeId;
            if (w.scopeNodeId != 0) {
                if (const auto* nm = doc.findNodeRecursive(w.scopeNodeId))
                    typeId = nm->typeId;
            }
            if (typeId.empty())
                typeId = w.itemsList;
            if (typeId.empty())
                continue;

            const auto rw = sc.resolveWidgetRect(w, logW, logH);
            const float tlx = rw.x * scale + offX;
            const float tly = rw.y * scale + offY;
            const float brx = (rw.x + rw.w) * scale + offX;
            const float bry = (rw.y + rw.h) * scale + offY;
            const int rx = static_cast<int>(std::lround(tlx));
            const int ry = static_cast<int>(std::lround(tly));
            const int rwPx = std::max(1, static_cast<int>(std::lround(brx - tlx)));
            const int rhPx = std::max(1, static_cast<int>(std::lround(bry - tly)));
            desired.push_back(PendingNativeSlot{w.id, w.scopeNodeId, std::move(typeId), {rx, ry, rwPx, rhPx}});
        }
    }

    auto& uiReg = plugit::sdk::CustomNodeUiRegistry::instance();

    // Remove stale, unregistered, or rebound views
    for (auto it = customNativeViews_.begin(); it != customNativeViews_.end();) {
        const auto match = std::find_if(desired.begin(), desired.end(), [&](const PendingNativeSlot& d) {
            return d.widgetId == it->first && d.nodeId == it->second.nodeId && d.typeId == it->second.typeId;
        });
        if (match == desired.end() || !uiReg.hasFactory(it->second.typeId)) {
            if (it->second.comp)
                removeChildComponent(it->second.comp.get());
            it = customNativeViews_.erase(it);
        } else {
            ++it;
        }
    }

    // Create missing views & update bounds
    for (const auto& d : desired) {
        if (!uiReg.hasFactory(d.typeId))
            continue;
        auto it = customNativeViews_.find(d.widgetId);
        if (it == customNativeViews_.end()) {
            plugit::sdk::CustomUiContext ctx;
            ctx.nodeId = d.nodeId;
            ctx.typeId = d.typeId;
            ctx.getParam = [this, nid = d.nodeId](uint32_t paramIndex) -> float {
                std::lock_guard<std::mutex> lock(processor_.modelMutex());
                const auto* nm = processor_.patchDocument().findNodeRecursive(nid);
                if (!nm || !nm->processor)
                    return 0.0f;
                const auto ps = nm->processor->getParameters();
                if (paramIndex >= ps.size())
                    return 0.0f;
                const auto pit = nm->params.find(ps[paramIndex].id);
                return (pit != nm->params.end()) ? pit->second : ps[paramIndex].defaultValue;
            };
            ctx.setParam = [this, nid = d.nodeId](uint32_t paramIndex, float plainVal) {
                std::lock_guard<std::mutex> lock(processor_.modelMutex());
                auto* nm = processor_.patchDocument().findNodeRecursive(nid);
                if (!nm || !nm->processor)
                    return;
                const auto ps = nm->processor->getParameters();
                if (paramIndex >= ps.size())
                    return;
                const float clamped = std::clamp(plainVal, ps[paramIndex].minValue, ps[paramIndex].maxValue);
                nm->params[ps[paramIndex].id] = clamped;
                nm->processor->setParameter(paramIndex, clamped);
            };
            ctx.beginGesture = [](uint32_t) {};
            ctx.endGesture = [](uint32_t) {};
            ctx.readTelemetry = [this, nid = d.nodeId](core::NodeVisualTelemetry& out) -> bool {
                std::lock_guard<std::mutex> lock(processor_.modelMutex());
                const auto* nm = processor_.patchDocument().findNodeRecursive(nid);
                return (nm && nm->processor) ? nm->processor->readVisualTelemetry(out) : false;
            };

            auto comp = uiReg.create(d.typeId, ctx);
            if (!comp)
                continue;
            addAndMakeVisible(*comp);
            comp->setBounds(d.bounds);
            customNativeViews_.emplace(d.widgetId, MountedCustomNativeView{d.typeId, d.nodeId, std::move(comp)});
        } else if (it->second.comp) {
            it->second.comp->setBounds(d.bounds);
            if (!it->second.comp->isVisible())
                it->second.comp->setVisible(true);
        }
    }
}

} // namespace plugit::runtime
