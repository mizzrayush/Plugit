#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/runtime/DevicePresetBrowserOverlay.h"
#include "plugit/runtime/DynamicEqWidget.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/RackCanvasRuntime.h"
#include "plugit/runtime/SceneGpuRenderer.h"
#include "plugit/runtime/WebViewSceneHost.h"
#include "plugit/runtime/WidgetRenderer.h"

namespace plugit::runtime {

// Renders the Scene Studio Perform front panel identically in PlugitStudio and Exported plugins,
// backed by real-time OpenGL GLSL Shaders + deterministic software parity and Wait-Free Telemetry.
class ScenePerformComponent : public juce::Component,
                              public juce::FileDragAndDropTarget,
                              public juce::DragAndDropTarget,
                              private juce::Timer {
public:
    explicit ScenePerformComponent(PlugitAudioProcessor& processor);
    ~ScenePerformComponent() override;

    void setReducedMotion(bool rm) noexcept { reducedMotion_ = rm; }
    [[nodiscard]] bool isReducedMotion() const noexcept { return reducedMotion_; }
    void setUtilityBarEnabled(bool enabled);
    [[nodiscard]] int utilityBarHeight() const noexcept;
    bool applyPerformModDrop(const std::string& sourceName, uint64_t targetWidgetId);
    [[nodiscard]] uint64_t focusedWidgetId() const noexcept { return focusedTabWidgetId_; }
    [[nodiscard]] int focusedAxis() const noexcept { return focusedTabAxis_; }
    void setStateMorpherPreferences(std::filesystem::path libraryRoot)
    {
        libraryRoot_ = std::move(libraryRoot);
        if (devicePresetOverlay_)
            devicePresetOverlay_->setLibraryRoot(libraryRoot_);
    }
    [[nodiscard]] DevicePresetBrowserOverlay* devicePresetOverlay() noexcept { return devicePresetOverlay_.get(); }
    [[nodiscard]] bool hasOverlayModal() const noexcept
    {
        return (devicePresetOverlay_ && devicePresetOverlay_->isVisible())
            || (rackBrowserOverlay_ && rackBrowserOverlay_->isVisible());
    }
    void closeDevicePresetOverlay();
    void openRackBrowserModal(uint64_t widgetId);
    void closeRackBrowserOverlay();
    void openBrowsePresetsModal() { openDevicePresetBrowserModal(model::SceneWidgetModel{}); }
    bool applyDirectTextEntry(uint64_t widgetId, const std::string& text);
    void openNumericEntryPopover(uint64_t widgetId, juce::Point<float> scenePt);
    void dismissNumericEntryPopover();
    void refreshUiNow();
    void notifyPatchReloaded();
    void syncCustomNativeViews();
    [[nodiscard]] size_t mountedCustomNativeViewCount() const noexcept { return customNativeViews_.size(); }
    [[nodiscard]] const SceneGpuRenderer& gpuRendererForTest() const noexcept { return gpuRenderer_; }
    [[nodiscard]] int qwertyMidiOctave() const noexcept { return qwertyOctave_; }
    [[nodiscard]] int qwertyMidiVelocity() const noexcept { return qwertyVelocity_; }
    bool simulateQwertyKeyForTest(int keyCode, bool isDown);
    void releaseAllQwertyMidiNotes();

    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void visibilityChanged() override;
    void parentHierarchyChanged() override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseDoubleClick(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    bool keyPressed(const juce::KeyPress& key) override;
    bool keyStateChanged(bool isKeyDown) override;
    void focusLost(FocusChangeType cause) override;

    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void filesDropped(const juce::StringArray& files, int x, int y) override;
    bool simulateRuntimeFileDrop(uint64_t widgetId, const std::string& filePath, std::string* errOut = nullptr);

    bool isInterestedInDragSource(const SourceDetails& dragSourceDetails) override;
    void itemDragEnter(const SourceDetails& dragSourceDetails) override;
    void itemDragMove(const SourceDetails& dragSourceDetails) override;
    void itemDragExit(const SourceDetails& dragSourceDetails) override;
    void itemDropped(const SourceDetails& dragSourceDetails) override;

    std::function<void()> onRequestExitPerform;
    std::function<void()> onRequestPopoutAnalyzer;
    std::function<void(uint64_t widgetId, uint64_t boundNodeId)> onWidgetClicked;

private:
    struct InsetMouseState {
        float normX = 0.5f;
        float normY = 0.5f;
        bool down = false;
        bool hover = false;
    };

    [[nodiscard]] std::vector<GpuInsetDescriptor> collectGpuInsets(
        const model::PatchDocument& doc, const model::SceneModel& scene) const;
    void syncInsetHover(uint64_t hoveredShaderWid, juce::Point<float> scenePt, const model::SceneModel& scene);

    void timerCallback() override;
    void paintOverlayLocked(juce::Graphics& g, const model::PatchDocument& doc, const model::SceneModel& scene, bool gpuBackdropActive);
    void paintOverlayAndUpload();
    void syncWebViewHost(bool wantWebUi, const std::string& html, const std::string& css, const std::string& js, uint32_t bgArgb);
    void endActiveGestures();
    void loadCachedBgImage(const std::string& path, const std::string& base64Data = {});
    void applyLiveAppearanceChangers();
    void startExternalMidiFileDrag(const model::SceneWidgetModel& w);
    void openPerformTextInput(uint64_t widgetId);
    void handlePresetManagerClick(const model::SceneWidgetModel& w, float sceneX);
    void handleStatesWidgetClick(const model::SceneWidgetModel& w, juce::Point<float> sp, bool rightClick);
    void handleStateMorpherInteraction(const model::SceneWidgetModel& w, juce::Point<float> sp, bool isDrag, bool altHeld);
    void handleStateMorpherRightClick(const model::SceneWidgetModel& w, juce::Point<float> sp);
    void openDevicePresetBrowserModal(const model::SceneWidgetModel& w);
    void openSaveDevicePresetDialog(const model::SceneWidgetModel& w);
    void showBoundWidgetContextMenu(const model::SceneWidgetModel& w, juce::Point<int> screenPt);
    bool handlePerformAccessibilityKeyPress(const juce::KeyPress& key);
    [[nodiscard]] float resolveEffectiveScaleFactor() const noexcept;
    bool handleRackMouseDown(const model::SceneWidgetModel& w, const juce::MouseEvent& e, juce::Point<float> sp);
    bool handleRackMouseDrag(const model::SceneWidgetModel& w, const juce::MouseEvent& e, juce::Point<float> sp);
    bool handleRackMouseUp(const model::SceneWidgetModel& w, juce::Point<float> sp);
    [[nodiscard]] juce::Point<float> toSceneCoords(juce::Point<float> p) const noexcept;
    [[nodiscard]] juce::Point<float> sceneToComponentCoords(juce::Point<float> sp) const noexcept;
    [[nodiscard]] bool isQwertyMidiEnabledForCurrentPatch() const;
    [[nodiscard]] int qwertySlotIndexForKey(int keyCode, juce::juce_wchar textChar) const noexcept;
    bool handleQwertyMidiKeyDown(int keyCode, juce::juce_wchar textChar);
    bool syncQwertyMidiKeyReleases();
    void triggerKeyboardAt(const model::SceneWidgetModel& w, juce::Point<float> scenePt);
    void randomizeSceneParameters();
    void paintUtilityBar(juce::Graphics& g) const;
    bool handleUtilityBarMouseDown(juce::Point<float> pos);

    PlugitAudioProcessor& processor_;
    SceneGpuRenderer gpuRenderer_;
    juce::Image uiOverlayImage_;
    std::vector<model::ParameterBindingModel> activeGestureBindings_;
    core::VisualTelemetryFrame latestTelemetry_{};
    float animPhaseSec_ = 0.0f;
    float timerDtSec_ = 1.0f / 30.0f;
    int activeTimerHz_ = 30;
    uint64_t activeWidgetId_ = 0;
    model::SceneWidgetKind activeKind_ = model::SceneWidgetKind::RotaryKnob;
    juce::Point<float> dragStartScene_;
    float startNormX_ = 0.0f;
    float startNormY_ = 0.0f;
    int activeMidiNote_ = -1;
    static constexpr size_t kQwertyMidiSlotCount = 18;
    int qwertyOctave_ = 4;
    int qwertyVelocity_ = 104;
    std::array<int, kQwertyMidiSlotCount> qwertyHeldNoteBySlot_{};
    std::array<bool, 128> heldMidiNotes_{};
    std::vector<int> heldChordNotes_;
    int mseHandleIndex_ = -1;
    uint64_t jackDragSrcId_ = 0;
    uint64_t jackDragMovingWireId_ = 0;
    uint64_t jackDragHoverDstId_ = 0;
    uint64_t hoveredWidgetId_ = 0;
    juce::Point<float> jackDragCursorScene_;
    bool hoverPerformHeader_ = false;
    bool patchHasTransportCached_ = false;
    bool midiDragStarted_ = false;
    uint64_t focusedTabWidgetId_ = 0;
    int focusedTabAxis_ = 0; // 0 = Primary / X, 1 = Secondary / Y (2D controls)
    int draggingStateDotIdx_ = -1;
    bool reducedMotion_ = false;
    bool studioUtilityBarEnabled_ = false;
    std::atomic<bool> showPerformUtilityBarCached_{false};
    bool performModDragMode_ = false;
    std::string activePerformModSource_;
    bool rackDragHoverActive_ = false;
    juce::Point<float> rackDragHoverPt_;
    std::filesystem::path libraryRoot_;
    juce::String hoveredTooltip_;
    std::string cachedBgImagePath_;
    juce::Image cachedBgImage_;

    // Interactive RackCanvas state
    RackInteractionOverlay rackOverlay_;
    model::RackCanvasUndoStack rackUndo_;
    uint64_t rackDraggingModId_ = 0;
    int rackDragStartColHp_ = 0;
    int rackDragStartRow_ = 0;
    bool rackDraggingPan_ = false;
    float rackPanStartX_ = 0.0f, rackPanStartY_ = 0.0f;
    uint64_t rackKnobModId_ = 0;
    std::string rackKnobParamKey_;
    float rackKnobStartVal_ = 0.0f;
    std::unique_ptr<DevicePresetBrowserOverlay> devicePresetOverlay_;
    std::unique_ptr<juce::Component> rackBrowserOverlay_;
    std::unique_ptr<WebViewSceneHost> webViewHost_;
    std::unique_ptr<juce::FileChooser> fileDropChooser_;
    std::unique_ptr<juce::TextEditor> numericEntryEditor_;
    uint64_t numericEntryWidgetId_ = 0;
    int activeRangeThumb_ = 0; // 0 = none, 1 = low (binding), 2 = high (bindingY)
    bool gestureUndoArmed_ = false;
    bool overlayRepaintNeeded_ = true;
    uint64_t lastOverlayStateHash_ = 0;
    int overlayIdleFrames_ = 0;
    std::unordered_map<uint64_t, InsetMouseState> insetMouseStates_;
    DynamicEqInteractionState eqState_{};
    struct MountedCustomNativeView {
        std::string typeId;
        uint64_t nodeId = 0;
        std::unique_ptr<juce::Component> comp;
    };
    std::unordered_map<uint64_t, MountedCustomNativeView> customNativeViews_;
};

} // namespace plugit::runtime
