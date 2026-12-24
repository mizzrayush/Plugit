#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/editor/CanvasGeometry.h"
#include "plugit/editor/CanvasHudComponents.h"
#include "plugit/editor/InlineDatitNodeView.h"
#include "plugit/editor/InlineAudioPlayerNodeView.h"
#include "plugit/editor/InlineLinearPhaseEqView.h"
#include "plugit/editor/InlineMultisamplerNodeView.h"
#include "plugit/editor/InlineNeuralNodeView.h"
#include "plugit/editor/InlineOnnxNodeView.h"
#include "plugit/editor/InlineRecorderNodeView.h"
#include "plugit/editor/InlineStretchNodeView.h"
#include "plugit/editor/InlineAraNodeView.h"
#include "plugit/editor/MultisampleZoneEditorDialog.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <functional>
#include <memory>
#include <optional>
#include <unordered_map>
#include <unordered_set>

namespace plugit::editor {

class NodeCanvasComponent : public juce::Component,
                            public juce::DragAndDropTarget,
                            public juce::FileDragAndDropTarget {
public:
    explicit NodeCanvasComponent(runtime::PlugitAudioProcessor& processor);

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDoubleClick(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;

    // juce::DragAndDropTarget (Drag from Nodes Drawer + Drop-onto-Cable Auto-Splice)
    bool isInterestedInDragSource(const SourceDetails& dragSourceDetails) override;
    void itemDragEnter(const SourceDetails& dragSourceDetails) override;
    void itemDragMove(const SourceDetails& dragSourceDetails) override;
    void itemDragExit(const SourceDetails& dragSourceDetails) override;
    void itemDropped(const SourceDetails& dragSourceDetails) override;

    // juce::FileDragAndDropTarget (OS .wav & .scl file drop directly onto nodes or empty canvas)
    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void filesDropped(const juce::StringArray& files, int x, int y) override;
    void openAssetPickerForNode(uint64_t nodeId);
    void openZoneEditorForNode(uint64_t nodeId);

    void resetView();
    void fitAllNodes();
    void setZoomCentered(float newZoom);
    void centerViewOnWorld(float wx, float wy);
    void toggleBypassSelected();
    void copySelected();
    void selectAll();
    void pasteClipboard();
    void duplicateSelected();

    [[nodiscard]] static const nlohmann::json& getSharedClipboard() noexcept
    {
        return sharedClipboardStorage();
    }
    static void setSharedClipboard(nlohmann::json clip)
    {
        sharedClipboardStorage() = std::move(clip);
    }

    // Graph Productivity Tools
    void autoArrangeGraph();
    void alignSelection(model::PatchDocument::AlignMode mode);
    void wrapSelectionInFrame();
    void showContextMenuAt(juce::Point<float> worldPos, juce::Point<int> screenPos);
    void toggleHideUnconnectedSelected();
    void setSelectedViewMode(model::NodeViewMode mode);
    void cycleSelectedViewMode();
    void straightenSelectedCables();
    void selectNodes(const std::vector<uint64_t>& ids, bool panToPrimary = true);
    void navigateToSearchHit(const model::PatchSearchHit& hit);
    void deleteSelected(bool deleteFrameContents = false);
    void enterSelectedSubgraph();
    void promptRenameSelectedNode();

    // Preferences sync & visual options
    void setSnapNodesToCables(bool v) { snapNodesToCables_ = v; }
    void setPanWithAltDrag(bool v) { panWithAltDrag_ = v; }
    void setMouseWheelZooms(bool v) { mouseWheelZooms_ = v; }
    void setCablesOnTop(bool v) { cablesOnTop_ = v; repaint(); }
    void setHighlightSelectedCables(bool v) { highlightSelectedCables_ = v; repaint(); }
    void setFadedCableOpacity(float v) { fadedCableOpacity_ = std::clamp(v, 0.05f, 1.0f); repaint(); }
    void setCableTension(float v) { cableTension_ = std::clamp(v, 0.0f, 1.0f); repaint(); }
    void setCableRoutingMode(int mode) { cableRoutingMode_ = std::clamp(mode, 0, 2); repaint(); }
    [[nodiscard]] int cableRoutingMode() const noexcept { return cableRoutingMode_; }
    void saveCanvasBookmark(int slot, const std::string& label = {});
    bool jumpToCanvasBookmark(int slot);
    [[nodiscard]] std::vector<uint64_t> selectedNodeIdsVector() const;
    void setShowNodeCpu(bool v) { showNodeCpu_ = v; repaint(); }
    void setShowNodeLatency(bool v) { showNodeLatency_ = v; repaint(); }
    void setShowCableTooltips(bool v) { showCableTooltips_ = v; repaint(); }
    [[nodiscard]] bool showCableTooltips() const noexcept { return showCableTooltips_; }

    // Grid, snap & HUD controls
    void setGridLinesMode(bool lines) { gridLinesMode_ = lines; repaint(); }
    [[nodiscard]] bool gridLinesMode() const noexcept { return gridLinesMode_; }
    void setSnapEnabled(bool snap) { snapEnabled_ = snap; repaint(); }
    [[nodiscard]] bool snapEnabled() const noexcept { return snapEnabled_; }
    void setGridStep(float step) { gridStep_ = std::clamp(step, 8.0f, 64.0f); syncDockState(dockFrontPanel_, dockInspector_); repaint(); }
    [[nodiscard]] float gridStep() const noexcept { return gridStep_; }
    void setShowMinimap(bool show);
    [[nodiscard]] bool showMinimap() const noexcept { return showMinimap_; }
    void setShowGraphStats(bool show);
    [[nodiscard]] bool showGraphStats() const noexcept { return showGraphStats_; }
    void syncDockState(bool frontPanelVisible, bool inspectorVisible);

    // Subgraph breadcrumb navigation
    void exitToRoot();
    void stepUpSubgraph();
    void popSubgraphToDepth(size_t depth);
    void encapsulateSelectedIntoSubgraph();
    void encapsulateSelectedIntoModule();
    [[nodiscard]] bool isInSubgraph() const noexcept { return !subgraphStack_.empty(); }
    [[nodiscard]] uint64_t currentSubgraphNodeId() const noexcept { return subgraphStack_.empty() ? 0 : subgraphStack_.back(); }
    [[nodiscard]] juce::String breadcrumbString() const;
    [[nodiscard]] std::vector<juce::String> breadcrumbSegments() const;
    [[nodiscard]] model::PatchDocument& activeDocument() noexcept;
    [[nodiscard]] const model::PatchDocument& activeDocument() const noexcept;

    [[nodiscard]] size_t selectedCount() const noexcept { return selectedNodeIds_.size(); }
    [[nodiscard]] bool isNodeSelected(uint64_t nodeId) const noexcept { return selectedNodeIds_.contains(nodeId); }
    [[nodiscard]] uint64_t primarySelectedNodeId() const noexcept;
    [[nodiscard]] float zoom() const noexcept { return zoom_; }
    [[nodiscard]] juce::Point<float> panOffset() const noexcept { return panOffset_; }
    [[nodiscard]] float lastPaintMs() const noexcept { return lastPaintMs_; }
    [[nodiscard]] juce::Point<float> viewportCenterWorld() const noexcept;
    bool tickAnimations(float dtSec);
    void snapCameraImmediate();
    void syncInlineNodeComponents();
    [[nodiscard]] std::optional<juce::Point<float>> visualNodePosition(uint64_t nodeId) const;

    std::function<void(juce::Point<float> worldPos, juce::Point<int> screenPos)> onRequestPalette;
    std::function<void(uint64_t nodeId, uint32_t portIndex, bool fromOutput, core::SignalType signalType, juce::Point<float> worldPos, juce::Point<int> screenPos)> onCableDroppedEmpty;
    std::function<void()> onGraphChanged;
    std::function<void()> onSelectionChanged;
    std::function<void()> onSubgraphChanged;
    std::function<void()> onToggleFrontPanelRequested;
    std::function<void()> onToggleInspectorRequested;
    std::function<void()> onCanvasPrefsChanged;
    std::function<void(uint64_t nodeId)> onRequestSwapNode;
    std::function<void(uint64_t nodeId)> onRequestNodeHelp;
    std::function<void(uint64_t widgetId)> onShowWidgetInFrontPanel;
    std::function<void(uint64_t sceneNodeId)> onRequestPinScenePreview;
    std::function<void(uint64_t nodeId)> onAddNodeToFrontPanel;
    std::function<void(uint64_t nodeId)> onShowNodeInInspector;
    std::function<void(uint64_t nodeId)> onSaveNodePresetRequested;
    std::function<void(uint64_t nodeId)> onSetNodeDefaultPresetRequested;
    std::function<void(uint64_t nodeId)> onOpenVst3Editor;
    std::function<void(uint64_t nodeId)> onSelectVst3Plugin;
    std::function<void(uint64_t nodeId)> onOpenDatitIdeForNode;
    std::function<void(uint64_t nodeId)> onReloadVst3Worker;
    std::function<void(const juce::File& file)> onExternalPatchFileDropped;

private:
    enum class DragMode {
        None, PanCanvas, MarqueeSelect, MoveNodes, DrawCable, AdjustParam, AdjustInline,
        MoveFrame, ResizeFrame, ResizeNodeHeight, MoveCableJoint, MoveCableTie, CutCableTie
    };

    struct PortHit {
        uint64_t nodeId = 0;
        uint32_t localIndex = 0;
        bool isOutput = false;
        core::SignalType type = core::SignalType::Audio;
        juce::Point<float> worldCenter;
    };

    struct JointHit {
        uint64_t cableId = 0;
        uint64_t jointId = 0;
        bool isBranchRing = false;
        juce::Point<float> pos;
    };

    struct TieHit {
        uint64_t tieId = 0;
        juce::Point<float> pos;
    };

    [[nodiscard]] juce::Point<float> screenToWorld(juce::Point<float> s) const noexcept;
    [[nodiscard]] std::optional<PortHit> hitTestPort(juce::Point<float> worldPos) const;
    [[nodiscard]] uint64_t hitTestCable(juce::Point<float> worldPos) const;
    [[nodiscard]] std::optional<JointHit> hitTestCableJoint(juce::Point<float> worldPos) const;
    [[nodiscard]] std::optional<TieHit> hitTestCableTie(juce::Point<float> worldPos) const;
    [[nodiscard]] std::vector<juce::Point<float>> cablePolylinePoints(const model::PatchDocument& doc, const model::CableModel& cable) const;
    static juce::Path makeBezierCable(juce::Point<float> a, juce::Point<float> b, float tension = 0.0f);
    static juce::Path makeRoutedCable(const std::vector<juce::Point<float>>& pts, float tension = 0.0f, int routingMode = 0);
    void paintWirelessBusLinks(juce::Graphics& g, const model::PatchDocument& doc) const;
    void promptBatchSwapNodesOfType(const std::string& fromTypeId);
    void notifySelectionChanged();
    void paintGroupFrames(juce::Graphics& g, const model::PatchDocument& doc) const;
    void paintCablesAndTies(juce::Graphics& g, const model::PatchDocument& doc) const;
    void paintDragDropPreview(juce::Graphics& g) const;
    void paintLiveSignalProbe(juce::Graphics& g) const;
    void paintPinHoverCallout(juce::Graphics& g) const;
    void showCableContextMenu(uint64_t cableId, juce::Point<int> screenPos);
    void showFrameContextMenu(uint64_t frameId, juce::Point<int> screenPos);
    void openRenameFrameDialog(uint64_t frameId);
    [[nodiscard]] static int hitTestFrameResizeHandle(juce::Rectangle<float> fr, juce::Point<float> pt) noexcept;
    [[nodiscard]] static std::string converterTypeForSignals(core::SignalType src, core::SignalType dst) noexcept;
    [[nodiscard]] NodeLayoutInfo computeVisualNodeLayout(
        const model::NodeModel& node, const model::PatchDocument* ownerDoc = nullptr, bool forceShowHidden = false) const;

    runtime::PlugitAudioProcessor& processor_;
    juce::Point<float> panOffset_{24.0f, 24.0f};
    float zoom_ = 0.85f;
    juce::Point<float> targetPanOffset_{24.0f, 24.0f};
    float targetZoom_ = 0.85f;
    bool cameraAnimating_ = false;
    uint64_t hoveredNodeId_ = 0;
    std::unordered_map<uint64_t, juce::Point<float>> visualNodePositions_;
    std::unordered_map<uint64_t, float> nodeHoverAlpha_;
    bool gridLinesMode_ = false;
    bool snapEnabled_ = true;
    float gridStep_ = 24.0f;
    bool snapNodesToCables_ = true;
    bool panWithAltDrag_ = false;
    bool mouseWheelZooms_ = false;
    bool cablesOnTop_ = false;
    bool highlightSelectedCables_ = false;
    float fadedCableOpacity_ = 0.22f;
    float cableTension_ = 0.0f;
    int cableRoutingMode_ = 0; // 0 = Bezier, 1 = Straight, 2 = Orthogonal Bus
    bool showNodeCpu_ = false;
    bool showNodeLatency_ = false;
    bool showCableTooltips_ = true;
    bool showMinimap_ = true;
    bool showGraphStats_ = true;
    bool dockFrontPanel_ = true;
    bool dockInspector_ = true;
    float lastPaintMs_ = 0.8f;

    DragMode dragMode_ = DragMode::None;
    juce::Point<float> dragStartScreen_;
    juce::Point<float> dragStartWorld_;
    juce::Point<float> panStartOffset_;
    juce::Rectangle<float> marqueeWorld_;

    std::unordered_set<uint64_t> selectedNodeIds_;
    std::vector<uint64_t> subgraphStack_;
    std::unordered_map<uint64_t, juce::Point<float>> moveStartPositions_;
    bool nodesMoved_ = false;

    // Frame drag state (8-handle resize: 0=NW,1=N,2=NE,3=E,4=SE,5=S,6=SW,7=W)
    uint64_t activeFrameId_ = 0;
    int frameResizeHandle_ = 4;
    juce::Rectangle<float> frameStartRect_;
    std::unordered_map<uint64_t, juce::Point<float>> frameContainedNodeStarts_;

    // Drag-and-drop spawn / auto-splice ghost state
    bool dragDropActive_ = false;
    std::string dragDropTypeId_;
    juce::Point<float> dragDropWorld_;
    uint64_t dropSpliceCableId_ = 0;

    std::optional<PortHit> hoveredPort_;
    uint64_t hoveredCableId_ = 0;
    juce::Point<float> probeAnchorWorld_;
    PortHit cableStartPort_{};
    juce::Point<float> cableCurrentWorld_;
    bool ctrlMultiWire_ = false;
    bool straightSnapActive_ = false;
    float straightSnapY_ = 0.0f;
    uint64_t activeJointCableId_ = 0;
    uint64_t activeJointId_ = 0;
    uint64_t activeTieId_ = 0;
    juce::Point<float> tieDrawStartWorld_;
    juce::Point<float> tieDrawEndWorld_;
    float resizeNodeStartH_ = 120.0f;

    uint64_t activeNodeId_ = 0;
    uint32_t activeParamIndex_ = 0;
    std::string activeParamName_;
    float paramMin_ = 0.0f;
    float paramMax_ = 1.0f;
    float paramStep_ = 0.0f;
    float paramStartValue_ = 0.0f;
    juce::Rectangle<float> activeInlineRect_;
    int inlineHandleIndex_ = -1;

    static nlohmann::json& sharedClipboardStorage() noexcept
    {
        static nlohmann::json s_clipboard;
        return s_clipboard;
    }

    nlohmann::json clipboard_;
    std::unique_ptr<juce::FileChooser> assetChooser_;

    void openTextEditorForNode(uint64_t nodeId);

    std::unique_ptr<GraphStatsHudComponent> statsHud_;
    std::unique_ptr<CanvasMinimapComponent> minimap_;
    std::unique_ptr<CanvasBottomDockComponent> bottomDock_;
    std::unordered_map<uint64_t, std::unique_ptr<InlineDatitNodeView>> inlineDatitViews_;
    std::unordered_map<uint64_t, std::unique_ptr<InlineRecorderNodeView>> inlineRecorderViews_;
    std::unordered_map<uint64_t, std::unique_ptr<InlineAudioPlayerNodeView>> inlineAudioPlayerViews_;
    std::unordered_map<uint64_t, std::unique_ptr<InlineLinearPhaseEqView>> inlineEqViews_;
    std::unordered_map<uint64_t, std::unique_ptr<InlineStretchNodeView>> inlineStretchViews_;
    std::unordered_map<uint64_t, std::unique_ptr<InlineNeuralNodeView>> inlineNeuralViews_;
    std::unordered_map<uint64_t, std::unique_ptr<InlineOnnxNodeView>> inlineOnnxViews_;
    std::unordered_map<uint64_t, std::unique_ptr<InlineMultisamplerNodeView>> inlineMultisamplerViews_;
    std::unordered_map<uint64_t, std::unique_ptr<InlineAraNodeView>> inlineAraViews_;
    std::unique_ptr<MultisampleZoneEditorDialog> zoneEditorOverlay_;
};

} // namespace plugit::editor
