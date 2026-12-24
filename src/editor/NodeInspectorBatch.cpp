#include "plugit/editor/NodeInspectorComponent.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>

namespace plugit::editor {

namespace {

class BatchParamRowComponent final : public juce::Component {
public:
    BatchParamRowComponent(runtime::PlugitAudioProcessor& proc,
                           std::vector<uint64_t> nodeIds,
                           core::ParameterDescriptor desc,
                           float avgValue,
                           bool isBound,
                           std::function<void()> onChanged)
        : processor_(proc)
        , nodeIds_(std::move(nodeIds))
        , desc_(desc)
        , isBound_(isBound)
        , onChanged_(std::move(onChanged))
    {
        nameLbl_.setText(juce::String(desc_.displayName) + (isBound_ ? " [MOD]" : ""), juce::dontSendNotification);
        nameLbl_.setFont(11.0f);
        nameLbl_.setColour(juce::Label::textColourId,
                           isBound_ ? theme::live(ThemeToken::MainAccent) : theme::live(ThemeToken::SecondaryText));
        addAndMakeVisible(nameLbl_);

        slider_.setRange(desc_.minValue, std::max(desc_.minValue + 1.0e-4f, desc_.maxValue),
                         static_cast<double>(std::max(0.0f, desc_.step)));
        if (desc_.skew != 1.0f && desc_.minValue >= 0.0f && desc_.maxValue > desc_.minValue)
            slider_.setSkewFactor(std::clamp(desc_.skew, 0.1f, 4.0f));
        slider_.setValue(avgValue, juce::dontSendNotification);
        slider_.setSliderStyle(juce::Slider::LinearHorizontal);
        slider_.setTextBoxStyle(juce::Slider::TextBoxRight, false, 68, 20);
        slider_.setColour(juce::Slider::trackColourId, theme::live(ThemeToken::MainAccent).withAlpha(0.85f));
        slider_.onValueChange = [this]() {
            const float val = static_cast<float>(slider_.getValue());
            {
                std::lock_guard<std::mutex> lock(processor_.modelMutex());
                processor_.patchDocument().batchSetParameter(nodeIds_, desc_.id, val, false);
            }
            if (onChanged_) onChanged_();
        };
        slider_.onDragStart = [this]() {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            processor_.patchDocument().commitHistoryCheckpoint("Batch Edit " + std::string(desc_.displayName));
        };
        addAndMakeVisible(slider_);

        resetBtn_.setTooltip("Reset this parameter across all selected nodes");
        resetBtn_.onClick = [this]() {
            slider_.setValue(desc_.defaultValue, juce::dontSendNotification);
            {
                std::lock_guard<std::mutex> lock(processor_.modelMutex());
                processor_.patchDocument().batchSetParameter(nodeIds_, desc_.id, desc_.defaultValue, true);
            }
            if (onChanged_) onChanged_();
        };
        addAndMakeVisible(resetBtn_);
    }

    void resized() override
    {
        auto area = getLocalBounds();
        auto top = area.removeFromTop(15);
        resetBtn_.setBounds(top.removeFromRight(24));
        nameLbl_.setBounds(top);
        slider_.setBounds(area.reduced(0, 1));
    }

private:
    runtime::PlugitAudioProcessor& processor_;
    std::vector<uint64_t> nodeIds_;
    core::ParameterDescriptor desc_;
    bool isBound_ = false;
    std::function<void()> onChanged_;
    juce::Label nameLbl_;
    juce::Slider slider_;
    juce::TextButton resetBtn_{"0"};
};

} // namespace

void NodeInspectorComponent::inspectNodes(const std::vector<uint64_t>& nodeIds)
{
    if (nodeIds.empty()) {
        batchNodeIds_.clear();
        inspectNode(0);
        return;
    }
    if (nodeIds.size() == 1) {
        batchNodeIds_.clear();
        inspectNode(nodeIds.front());
        return;
    }
    if (pinned_ && inspectedNodeId_ != 0)
        return;
    batchNodeIds_ = nodeIds;
    inspectedNodeId_ = nodeIds.front();
    rebuildFields();
}

void NodeInspectorComponent::rebuildBatchFields()
{
    feedRows_.clear();
    subgraphRows_.clear();
    if (auto* vc = viewport_.getViewedComponent())
        vc->removeAllChildren();

    randomBtn_.setVisible(false);
    resetBtn_.setVisible(false);
    pinBtn_.setVisible(true);
    presetPrevBtn_.setVisible(false);
    nodePresetCombo_.setVisible(false);
    presetNextBtn_.setVisible(false);
    presetRandomBtn_.setVisible(false);
    presetFavBtn_.setVisible(false);
    presetMenuBtn_.setVisible(false);
    newPresetNameEdit_.setVisible(false);
    saveNodePresetBtn_.setVisible(false);
    hasModuleMorphBar_ = false;
    for (juce::Component* c : std::initializer_list<juce::Component*>{&mprstACombo_, &mprstBCombo_, &mprstMorphSlider_, &mprstValLbl_, &saveMprstBtn_})
        c->setVisible(false);
    if (vst3Section_) vst3Section_->setVisible(false);
    if (polyMatrix_) polyMatrix_->setVisible(false);

    patchNameEdit_.setVisible(false);
    patchAuthorEdit_.setVisible(false);
    pluginCodeEdit_.setVisible(false);
    isSynthToggle_.setVisible(false);

    bypassToggle_.setVisible(true);
    nameFieldLabel_.setVisible(false);
    nodeLabelEdit_.setVisible(false);
    sectionDawBtn_.setVisible(false);
    dawParamCombo_.setVisible(false);
    dawSlotCombo_.setVisible(false);
    dawExposedIdEdit_.setVisible(false);
    applyDawBtn_.setVisible(false);
    for (auto& sb : swatchButtons_) sb.setVisible(appearExpanded_);

    std::vector<core::ParameterDescriptor> commonDescs;
    std::unordered_map<std::string, float> avgVals;
    std::unordered_set<std::string> boundIds;
    bool allBypassed = true;
    size_t validCount = 0;

    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto& doc = processor_.patchDocument();
        bool first = true;
        for (uint64_t nid : batchNodeIds_) {
            const auto* nm = doc.findNodeRecursive(nid);
            if (!nm || !nm->processor) continue;
            ++validCount;
            if (!nm->bypassed) allBypassed = false;
            const auto descs = nm->processor->getParameters();
            if (first) {
                commonDescs.assign(descs.begin(), descs.end());
                first = false;
            } else {
                commonDescs.erase(
                    std::remove_if(commonDescs.begin(), commonDescs.end(),
                        [&](const core::ParameterDescriptor& d) {
                            return std::none_of(descs.begin(), descs.end(),
                                [&](const core::ParameterDescriptor& o) { return std::string_view(o.id) == std::string_view(d.id); });
                        }),
                    commonDescs.end());
            }
            for (const auto& d : descs) {
                const auto it = nm->params.find(d.id);
                avgVals[d.id] += (it != nm->params.end()) ? it->second : d.defaultValue;
                if (doc.findBindingForParam(nid, d.id) != nullptr)
                    boundIds.insert(d.id);
            }
        }
    }

    bypassToggle_.setToggleState(validCount > 0 && allBypassed, juce::dontSendNotification);
    headerTitle_.setText("Multi-Edit (" + juce::String(static_cast<int>(validCount)) + " nodes)", juce::dontSendNotification);
    headerType_.setText(juce::String(static_cast<int>(commonDescs.size())) + " common parameters", juce::dontSendNotification);
    infoSummaryLabel_.setText("Editing " + juce::String(static_cast<int>(validCount)) + " selected nodes atomically", juce::dontSendNotification);

    const auto q = filterBox_.getText().trim().toLowerCase();
    const float invN = validCount > 0 ? (1.0f / static_cast<float>(validCount)) : 1.0f;
    for (const auto& pd : commonDescs) {
        if (q.isNotEmpty()
            && !juce::String(pd.displayName).toLowerCase().contains(q)
            && !juce::String(pd.id).toLowerCase().contains(q))
            continue;
        auto row = std::make_unique<BatchParamRowComponent>(
            processor_, batchNodeIds_, pd, avgVals[pd.id] * invN,
            boundIds.contains(pd.id),
            [this]() { if (onMutated) onMutated(); });
        if (auto* vc = viewport_.getViewedComponent())
            vc->addAndMakeVisible(*row);
        subgraphRows_.push_back(std::move(row));
    }
    resized();
}

} // namespace plugit::editor
