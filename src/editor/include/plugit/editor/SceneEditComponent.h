#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/editor/LayersPaletteComponent.h"
#include "plugit/editor/RackCanvasInspectorSection.h"
#include "plugit/editor/SceneLookStudioPanel.h"
#include "plugit/editor/SceneTransformGizmo.h"
#include "plugit/editor/SceneWebUiEditorPanel.h"
#include <filesystem>
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/WidgetRenderer.h"

namespace plugit::runtime {
class ScenePerformComponent;
}
#include <functional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace plugit::editor {

class SceneEditComponent : public juce::Component,
                           private juce::Timer {
public:
    explicit SceneEditComponent(runtime::PlugitAudioProcessor& processor);
    ~SceneEditComponent() override;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    bool keyPressed(const juce::KeyPress& key) override;

    void refreshInspector(bool syncLookStudio = true);
    void highlightWidgetPulse(uint64_t widgetId);
    void setUserLooksDirectory(std::filesystem::path dir);
    void setLookStudioActive(bool active);
    [[nodiscard]] bool isLookStudioActive() const noexcept { return lookStudioMode_; }
    [[nodiscard]] SceneLookStudioPanel* lookStudioPanel() noexcept { return lookStudioPanel_.get(); }
    void setWebUiActive(bool active);
    [[nodiscard]] bool isWebUiActive() const noexcept { return webUiMode_; }
    [[nodiscard]] SceneWebUiEditorPanel* webUiPanel() noexcept { return webUiPanel_.get(); }
    void setPanelZoom(float z);
    void resetPanelViewToFit();
    void alignSelected(model::PatchDocument::AlignMode mode);
    void deleteSelectedWidgets();
    bool saveSelectionAsUiPrefab(const std::filesystem::path& filePath) const;
    size_t insertUiPrefab(const std::filesystem::path& filePath, float offsetX = 24.0f, float offsetY = 24.0f);
    size_t applyBatchWidgetStyle(uint32_t accentArgb, uint32_t bgArgb, uint32_t gradEndArgb, const std::string& audioTarget);
    [[nodiscard]] size_t selectedWidgetCount() const noexcept { return selectedWidgetIds_.size(); }
    [[nodiscard]] float panelZoom() const noexcept { return panelZoom_; }

    std::function<void()> onSceneChanged;
    std::function<void()> onRequestDetachPanel;
    std::function<void(uint64_t nodeId)> onShowNodeInGraph;
    std::function<void(std::vector<uint64_t> widgetIds)> onSelectionChanged;

private:
    struct ParamChoice {
        uint64_t nodeId = 0;
        std::string paramName;
        std::string displayLabel;
        float minVal = 0.0f;
        float maxVal = 1.0f;
        float defVal = 0.5f;
        float skew = 1.0f;
        std::string unit;
    };

    void timerCallback() override;
    void spawnWidget(model::SceneWidgetKind kind);
    void notifySelectionChanged() const;
    void populateParamChoices();
    void applyInspectorChanges();
    void showWidgetContextMenu(uint64_t widgetId);
    void pickBackgroundImage();
    void loadCachedBgImage(const std::string& path, const std::string& base64Data = {});
    void copySelectedWidgets();
    void pasteWidgets();
    void duplicateSelectedWidgets();
    void pickWidgetImage();
    void promptCustomResolution();
    void applySpriteFromPixelEditor(const core::scene::Sprite2DDesc& desc);
    [[nodiscard]] juce::Point<float> screenToScene(juce::Point<float> p) const noexcept;
    [[nodiscard]] juce::Rectangle<int> canvasBounds() const noexcept;
    [[nodiscard]] int rightPaneWidth() const noexcept { return lookStudioMode_ ? 388 : 240; }
    [[nodiscard]] int toolbarHeight() const noexcept { return toolbarCollapsed_ ? 38 : 78; }

    class CanvasSurface : public juce::Component {
    public:
        explicit CanvasSurface(SceneEditComponent& owner) : owner_(owner) { setInterceptsMouseClicks(false, false); }
        void paint(juce::Graphics& g) override { owner_.paintSceneCanvas(g); }
    private:
        SceneEditComponent& owner_;
    };

    void paintSceneCanvas(juce::Graphics& g);

    runtime::PlugitAudioProcessor& processor_;
    CanvasSurface canvasArea_;

    // Top widget spawner bar
    juce::TextButton addKnobBtn_{"+ Knob"};
    juce::TextButton addSliderBtn_{"+ Slider"};
    juce::TextButton addXyBtn_{"+ XY"};
    juce::TextButton addToggleBtn_{"+ Toggle"};
    juce::TextButton addScopeBtn_{"+ Scope"};
    juce::TextButton addKbBtn_{"+ Keys"};
    juce::TextButton addMseBtn_{"+ MSE"};
    juce::TextButton addOrbBtn_{"+ Orb"};
    juce::TextButton addSpecBtn_{"+ Spec"};
    juce::TextButton addTabBtn_{"+ Tabs"};
    juce::TextButton addDiceBtn_{"+ Dice"};
    juce::TextButton addMoreBtn_{"+ Widget..."};
    juce::TextButton deleteWidgetBtn_{"Del"};
    juce::ToggleButton snapToggle_{"Snap"};
    juce::ComboBox resolutionCombo_;
    juce::TextButton panelLockBtn_{"Lock"};
    juce::ToggleButton gridInFrontToggle_{"GridFront"};
    juce::ToggleButton smartGuidesToggle_{"Guides"};
    juce::Slider cableAlphaSlider_;
    juce::TextButton alignBtn_{"Align..."};
    juce::TextButton stateCaptureBtn_{"+State"};
    juce::TextButton lookMenuBtn_{".pluglook"};
    juce::TextButton layersBtn_{"Layers"};
    juce::TextButton detachBtn_{"Detach"};
    juce::TextButton toolbarCollapseBtn_{"^"};
    juce::TextButton layoutModeBtn_{"Layout"};
    juce::TextButton lookStudioModeBtn_{"Look & Shader"};
    juce::TextButton webUiModeBtn_{"WebView2"};
    juce::TextButton zoomFitBtn_{"Fit"};
    juce::TextButton zoom100Btn_{"100%"};
    juce::TextButton row1OverflowBtn_{"..."};
    juce::TextButton row2OverflowBtn_{"..."};
    juce::TextButton addControlsMenuBtn_{"+ Controls v"};
    juce::TextButton addDisplaysMenuBtn_{"+ Displays v"};
    juce::TextButton addLayoutMenuBtn_{"+ Layout v"};
    juce::TextButton gridMenuBtn_{"Grid & Snap v"};
    juce::TextButton canvasMenuBtn_{"Canvas v"};
    juce::TextButton lookBgMenuBtn_{"Look & BG v"};
    juce::Label cableAlphaLbl_{"", "Opacity"};
    juce::TextButton bgImageBtn_{"BG Img"};
    juce::ComboBox bgModeCombo_;
    juce::ComboBox skinCombo_;
    juce::ComboBox shaderCombo_;
    juce::TextButton editGlslBtn_{"GLSL"};
    juce::ToggleButton gpuToggle_{"GPU"};

    // Right inspector controls (hosted in scrollable inspectorViewport_)
    juce::Viewport inspectorViewport_;
    juce::Component inspectorContent_;
    juce::Label inspectorHeader_;
    juce::TextEditor labelEdit_;
    juce::TextEditor tooltipEdit_;
    juce::TextEditor posXEdit_;
    juce::TextEditor posYEdit_;
    juce::TextEditor posWEdit_;
    juce::TextEditor posHEdit_;
    juce::TextEditor exposedIdEdit_;
    juce::ComboBox targetParamCombo_;
    juce::ComboBox dawSlotCombo_;
    juce::ComboBox appearanceCombo_;
    juce::ComboBox tabGroupCombo_;
    juce::ComboBox tabPageCombo_;
    juce::TextEditor tabLabelsEdit_;
    juce::ToggleButton modRingToggle_{"Knob Mod Ring"};
    juce::ToggleButton relDepthToggle_{"Relative Mod Depth"};
    juce::ToggleButton responsiveLayoutToggle_{"Responsive Resize"};
    juce::ToggleButton anchorLeftToggle_{"L"};
    juce::ToggleButton anchorRightToggle_{"R"};
    juce::ToggleButton anchorTopToggle_{"T"};
    juce::ToggleButton anchorBottomToggle_{"B"};
    juce::TextEditor stereoGroupEdit_;
    juce::TextEditor prefixEdit_;
    juce::TextEditor suffixEdit_;
    juce::TextEditor filmstripFramesEdit_;
    juce::ComboBox shapeTypeCombo_;
    juce::ComboBox widgetStyleCombo_;
    juce::TextEditor itemsListEdit_;
    juce::TextEditor shaderPresetEdit_;
    juce::TextEditor stepCountEdit_;
    juce::TextEditor ringCountEdit_;
    juce::TextEditor stepperFormatEdit_;
    juce::ComboBox pickParamCombo_;
    juce::TextButton pickImageBtn_{"Pick Image..."};
    std::vector<uint64_t> appearanceNodeIds_;
    core::VisualTelemetryFrame sceneTelemetry_{};
    float editPhaseSec_ = 0.0f;
    juce::TextButton accentButtons_[5];
    juce::TextButton bgButtons_[5];
    juce::ComboBox bgGradientEndCombo_;
    juce::ComboBox audioReactiveCombo_;
    RackCanvasInspectorSection rackInspector_;
    uint32_t paletteColors_[5] = {0xff38bdf8u, 0xffa78bfau, 0xff34d399u, 0xfff59e0bu, 0xfff472b6u};
    uint32_t bgPaletteColors_[5] = {0xff0b1016u, 0xff1c222eu, 0xff11161fu, 0xff0d1526u, 0xff171310u};

    std::unique_ptr<LayersPaletteComponent> layersPalette_;
    bool showLayers_ = false;
    bool lookStudioMode_ = false;
    bool webUiMode_ = false;
    std::unique_ptr<SceneLookStudioPanel> lookStudioPanel_;
    std::unique_ptr<SceneWebUiEditorPanel> webUiPanel_;
    std::unique_ptr<juce::FileChooser> lookChooser_;

    std::vector<ParamChoice> paramChoices_;
    uint64_t selectedWidgetId_ = 0;
    std::unordered_set<uint64_t> selectedWidgetIds_;
    std::vector<float> pinkGuidesX_;
    std::vector<float> pinkGuidesY_;
    std::unordered_map<uint64_t, juce::Point<float>> multiDragStarts_;
    std::vector<model::SceneWidgetModel> widgetClipboard_;
    bool resizingWidget_ = false;
    bool movingWidget_ = false;
    bool panningPanel_ = false;
    bool marqueePanel_ = false;
    bool toolbarCollapsed_ = false;
    bool widgetMovedCheckpoint_ = false;
    float panelZoom_ = 0.0f; // 0.0 = Auto Fit; 0.15..5.0 = explicit zoom
    juce::Point<float> panelPanOffset_{0.0f, 0.0f};
    juce::Point<float> panStartOffset_{0.0f, 0.0f};
    juce::Point<float> panStartScreen_{0.0f, 0.0f};
    juce::Rectangle<float> panelMarqueeScene_;
    juce::Point<float> dragStartScene_;
    juce::Rectangle<float> widgetStartRect_;
    bool updatingInspector_ = false;

    // Copy/Paste Size & Appearance clipboard + pulse highlight + cached bg image
    bool hasCopiedSize_ = false;
    float copiedW_ = 96.0f, copiedH_ = 96.0f;
    bool hasCopiedAppear_ = false;
    bool copiedAppearWithText_ = false;
    uint32_t copiedAccent_ = 0xff38bdf8u, copiedBg_ = 0xff1c222eu, copiedTxt_ = 0xfff0f6fcu;
    float copiedFontSize_ = 13.0f, copiedRadius_ = 8.0f, copiedShadow_ = 0.0f;
    std::string copiedLabel_;
    uint64_t pulseWidgetId_ = 0;
    int pulseFramesRemaining_ = 0;
    std::string cachedBgPath_;
    juce::Image cachedBgImage_;
    SceneTransformGizmo gizmo_;
    SceneTransformGizmo::Axis gizmoActiveAxis_ = SceneTransformGizmo::Axis::None;
    std::unique_ptr<runtime::ScenePerformComponent> lockedPerformView_;
};

} // namespace plugit::editor
