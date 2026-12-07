#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/core/datit/DatitCompilerFrontend.h"
#include "plugit/model/DatitAstSync.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/NodeRegistry.h"
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace plugit::editor {

class DatitVisualGraphView final : public juce::Component {
public:
    explicit DatitVisualGraphView(const nodes::NodeRegistry& registry);

    void rebuildFromSource(std::string_view datitSource);
    void highlightLineFromEditor(int line1Based);
    void fitView();

    void paint(juce::Graphics& g) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;

    std::function<void(int line1Based)> onFocusSourceLine;
    std::function<void(const std::string& newSource)> onSourceRewritten;

private:
    struct PreviewMeta {
        uint32_t srcLine = 1;
        std::string codeSnippet;
        bool isCodeBox = false;
        bool isMultiReturn = false;
        std::vector<std::string> extraOutputs;
        bool isDataRateSource = false;
    };
    struct TopDeclSummary {
        std::string kindBadge;
        std::string name;
        std::string label;
        uint32_t paramA = 0; // frameSize or capacity
        uint32_t paramB = 0; // overlap
        uint32_t line = 1;
    };
    struct ParamDeclInfo {
        uint64_t previewNodeId = 0;
        std::string name;
        double minVal = 0.0;
        double maxVal = 1.0;
        double defaultVal = 0.5;
        double step = 0.0;
        uint32_t line = 1;
    };
    struct FeedbackWire {
        uint64_t nodeId = 0;
        std::string histName;
    };
    struct HoveredPortInfo {
        uint64_t nodeId = 0;
        juce::Point<float> worldPos;
        core::SignalType sigType = core::SignalType::Audio;
        std::string label;
    };

    void buildAstFallbackGraph(const core::datit::ProgramNode& prog);
    void openTopChipMenu(const TopDeclSummary& decl, juce::Point<int> screenPos);
    void openCanvasInsertMenu(juce::Point<int> screenPos);
    void openParamContextMenu(const ParamDeclInfo& param, juce::Point<int> screenPos);

    const nodes::NodeRegistry& registry_;
    model::PatchDocument previewDoc_;
    std::string lastSource_;
    std::unordered_map<uint64_t, PreviewMeta> nodeMeta_;
    std::vector<TopDeclSummary> topDecls_;
    std::vector<ParamDeclInfo> paramDecls_;
    std::vector<FeedbackWire> feedbackWires_;
    std::unordered_map<uint64_t, bool> expandedCodeBoxes_;
    juce::Point<float> pan_{24.0f, 32.0f};
    float zoom_ = 0.85f;
    juce::Point<float> dragStart_;
    juce::Point<float> panStart_;
    std::string draggingParamName_;
    double dragParamStartVal_ = 0.0;
    std::string lastEmittedParamText_;
    uint64_t selectedId_ = 0;
    uint64_t cursorMatchedId_ = 0;
    std::optional<HoveredPortInfo> hoveredPort_;
    bool usingAstFallback_ = false;
    juce::String statusBadge_{"AST Synced"};
};

} // namespace plugit::editor
