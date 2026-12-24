#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/editor/StudioPreferences.h"
#include "plugit/editor/NodeInspectorPolyMatrix.h"
#include "plugit/editor/Vst3InspectorSection.h"
#include "plugit/model/ModulePackager.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <array>
#include <functional>
#include <vector>

namespace plugit::editor {

class NodeInspectorComponent final : public juce::Component {
public:
    NodeInspectorComponent(runtime::PlugitAudioProcessor& processor, StudioPreferences* prefs = nullptr);
    ~NodeInspectorComponent() override;

    void paint(juce::Graphics& g) override;
    void resized() override;
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

    void inspectNode(uint64_t nodeId);
    void inspectNodes(const std::vector<uint64_t>& nodeIds);
    [[nodiscard]] uint64_t inspectedNodeId() const noexcept { return inspectedNodeId_; }
    [[nodiscard]] size_t batchSelectedCount() const noexcept { return batchNodeIds_.size(); }

    std::function<void()> onMutated;
    std::function<void()> onCloseRequested;
    std::function<void(uint64_t nodeId)> onOpenVst3Editor;
    std::function<void(uint64_t nodeId)> onShowPanelPopoutRequested;
    std::function<void(uint64_t nodeId)> onSaveNodeTemplateRequested;

private:
    class ParamRowComponent;
    class ParamsContent;

    void rebuildFields();
    void rebuildBatchFields();
    void appendFeedRowForNode(uint64_t nodeId, uint32_t feedIndex, const std::string& feedName);
    void appendAudioPlayerFileRow(uint64_t nodeId);
    void appendSubgraphPortSection(const model::NodeModel& groupNode);
    void refreshNodePresetsCombo(const std::string& typeId);
    void refreshModuleMorphBar(const model::NodeModel& nm);
    void applyInspectorMorph(float morphT);
    void refreshDawBindingEditor();
    void bindParamToScenePanel(const core::ParameterDescriptor& desc, float currentValue);
    void saveCurrentAsNodePreset();
    void applyDawBinding();

    runtime::PlugitAudioProcessor& processor_;
    StudioPreferences* prefs_ = nullptr;
    uint64_t inspectedNodeId_ = 0;
    std::vector<uint64_t> batchNodeIds_;

    juce::Label headerTitle_;
    juce::Label headerType_;
    juce::TextButton randomBtn_{"Rand"};
    juce::TextButton resetBtn_{"Reset"};
    juce::TextButton pinBtn_{"Pin"};
    juce::TextButton closeBtn_{"x"};
    juce::TextEditor filterBox_;
    juce::TextButton searchLockBtn_{"Lock"};

    // Section 0: Node Presets + Basic Info
    juce::TextButton presetPrevBtn_{"<"};
    juce::ComboBox nodePresetCombo_;
    juce::TextButton presetNextBtn_{">"};
    juce::TextButton presetRandomBtn_{"Rnd"};
    juce::TextButton presetFavBtn_{"Fav"};
    juce::TextButton presetMenuBtn_{"..."};
    juce::TextEditor newPresetNameEdit_;
    juce::TextButton saveNodePresetBtn_{"+Save"};
    juce::ComboBox mprstACombo_;
    juce::ComboBox mprstBCombo_;
    juce::Slider mprstMorphSlider_;
    juce::Label mprstValLbl_{"", "50%"};
    juce::TextButton saveMprstBtn_{"+.mprst"};
    std::vector<model::ModulePresetArchive> mprstList_;
    bool hasModuleMorphBar_ = false;
    juce::ToggleButton bypassToggle_{"Bypass Node"};
    juce::Label nameFieldLabel_{"", "Label"};
    juce::TextEditor nodeLabelEdit_;

    // Accordion Section Headers
    juce::TextButton sectionMainBtn_{"v Main Parameters"};
    juce::TextButton sectionDawBtn_{"v DAW Automation & Binding"};
    juce::TextButton sectionAppearBtn_{"v Appearance & Info"};

    // Section 2: Inline DAW & Export Mapper
    juce::ComboBox dawParamCombo_;
    juce::ComboBox dawSlotCombo_;
    juce::TextEditor dawExposedIdEdit_;
    juce::TextButton applyDawBtn_{"Apply DAW Map"};

    // Section 3: Appearance color swatches
    static constexpr std::array<uint32_t, 8> kSwatchColors = {
        0u, 0xff22d3eeu, 0xff38bdf8u, 0xff10b981u, 0xfff59e0bu, 0xffa78bfau, 0xfff472b6u, 0xffef4444u
    };
    std::array<juce::TextButton, 8> swatchButtons_;
    juce::Label infoSummaryLabel_;

    // Patch-level fields when no node is selected
    juce::TextEditor patchNameEdit_;
    juce::TextEditor patchAuthorEdit_;
    juce::TextEditor pluginCodeEdit_;
    juce::ToggleButton isSynthToggle_{"Instrument (MIDI -> Audio)"};

    juce::Viewport viewport_;
    std::unique_ptr<ParamsContent> paramsContent_;
    std::unique_ptr<Vst3InspectorSection> vst3Section_;
    std::unique_ptr<NodeInspectorPolyMatrix> polyMatrix_;
    std::vector<std::unique_ptr<ParamRowComponent>> paramRows_;
    std::vector<std::unique_ptr<juce::Component>> feedRows_;
    std::vector<std::unique_ptr<juce::Component>> subgraphRows_;
    std::unique_ptr<juce::FileChooser> subgraphChooser_;

    bool pinned_ = false;
    bool searchLocked_ = true;
    bool mainExpanded_ = true;
    bool dawExpanded_ = true;
    bool appearExpanded_ = true;
};

} // namespace plugit::editor
