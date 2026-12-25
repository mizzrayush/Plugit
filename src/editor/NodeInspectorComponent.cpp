#include "plugit/editor/NodeInspectorComponent.h"
#include "plugit/core/dsp/PitchParser.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/model/FactoryModuleLibrary6B.h"
#include "plugit/nodes/DatitVmNode.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <random>

namespace plugit::editor {

class PitchAwareSlider final : public juce::Slider {
public:
    explicit PitchAwareSlider(bool middleC4 = false) : middleC4_(middleC4) {}
    void setMiddleC4(bool c4) noexcept { middleC4_ = c4; }
    double getValueFromText(const juce::String& text) override
    {
        if (const auto hz = core::dsp::parseFrequencyOrNoteHz(text.toStdString(), middleC4_)) {
            if (*hz >= getMinimum() && *hz <= getMaximum())
                return *hz;
        }
        return juce::Slider::getValueFromText(text);
    }
private:
    bool middleC4_ = false;
};

class NodeInspectorComponent::ParamRowComponent final : public juce::Component {
public:
    ParamRowComponent(
        runtime::PlugitAudioProcessor& proc,
        uint64_t nodeId,
        core::ParameterDescriptor desc,
        float value,
        bool locked,
        bool middleC4,
        std::function<void()> onChanged,
        std::function<void(const core::ParameterDescriptor&, float)> onBind)
        : processor_(proc)
        , nodeId_(nodeId)
        , desc_(desc)
        , value_(value)
        , locked_(locked)
        , onChanged_(std::move(onChanged))
        , onBind_(std::move(onBind))
        , slider_(middleC4)
    {
        slider_.setRange(desc_.minValue, std::max(desc_.minValue + 1.0e-4f, desc_.maxValue),
                         static_cast<double>(std::max(0.0f, desc_.step)));
        if (desc_.skew != 1.0f && desc_.minValue >= 0.0f && desc_.maxValue > desc_.minValue)
            slider_.setSkewFactor(std::clamp(desc_.skew, 0.1f, 4.0f));
        slider_.setValue(value_, juce::dontSendNotification);
        slider_.setSliderStyle(juce::Slider::LinearHorizontal);
        slider_.setTextBoxStyle(juce::Slider::TextBoxRight, false, 68, 20);
        const int decimals = (desc_.step >= 0.99f)
            ? 0
            : (std::abs(desc_.maxValue - desc_.minValue) >= 100.0f ? 1 : 2);
        slider_.setNumDecimalPlacesToDisplay(decimals);
        if (!std::string(desc_.unit).empty())
            slider_.setTextValueSuffix(" " + juce::String(desc_.unit));
        slider_.setColour(juce::Slider::trackColourId, locked_ ? theme::live(ThemeToken::WireAudio).withAlpha(0.75f) : theme::live(ThemeToken::MainAccent).withAlpha(0.85f));
        slider_.setColour(juce::Slider::thumbColourId, theme::live(ThemeToken::InterfaceText));
        slider_.setColour(juce::Slider::backgroundColourId, theme::live(ThemeToken::Background));
        slider_.setColour(juce::Slider::textBoxTextColourId, theme::live(ThemeToken::InterfaceText));
        slider_.setColour(juce::Slider::textBoxBackgroundColourId, theme::live(ThemeToken::Background));
        slider_.setColour(juce::Slider::textBoxOutlineColourId, theme::live(ThemeToken::Borders));
        slider_.onValueChange = [this]() {
            const float next = static_cast<float>(slider_.getValue());
            value_ = next;
            {
                std::lock_guard<std::mutex> lock(processor_.modelMutex());
                processor_.patchDocument().setNodeParam(nodeId_, desc_.id, next, false);
            }
            repaint();
            if (onChanged_) onChanged_();
        };

        const juce::String choicesStr(desc_.choiceLabels ? desc_.choiceLabels : "");
        if (choicesStr.isNotEmpty()) {
            controlKind_ = ControlKind::Choice;
            juce::StringArray tokens;
            tokens.addTokens(choicesStr, "|", "");
            for (int ci = 0; ci < tokens.size(); ++ci)
                choiceCombo_.addItem(tokens[ci].trim(), ci + 1);
            choiceCombo_.setSelectedId(std::clamp(static_cast<int>(std::round(value_)) + 1, 1, std::max(1, tokens.size())),
                                       juce::dontSendNotification);
            choiceCombo_.onChange = [this]() {
                const float next = static_cast<float>(std::max(0, choiceCombo_.getSelectedId() - 1));
                value_ = next;
                {
                    std::lock_guard<std::mutex> lock(processor_.modelMutex());
                    processor_.patchDocument().setNodeParam(nodeId_, desc_.id, next, false);
                }
                repaint();
                if (onChanged_) onChanged_();
            };
            addAndMakeVisible(choiceCombo_);
            addChildComponent(slider_);
        } else if (desc_.step >= 0.99f && std::abs(desc_.minValue) < 1.0e-4f && std::abs(desc_.maxValue - 1.0f) < 1.0e-4f) {
            controlKind_ = ControlKind::Toggle;
            const bool isOn = (value_ >= 0.5f);
            boolToggle_.setToggleState(isOn, juce::dontSendNotification);
            boolToggle_.setButtonText(isOn ? "On" : "Off");
            boolToggle_.setColour(juce::ToggleButton::textColourId, theme::live(ThemeToken::InterfaceText));
            boolToggle_.onClick = [this]() {
                const bool on = boolToggle_.getToggleState();
                boolToggle_.setButtonText(on ? "On" : "Off");
                value_ = on ? 1.0f : 0.0f;
                {
                    std::lock_guard<std::mutex> lock(processor_.modelMutex());
                    processor_.patchDocument().setNodeParam(nodeId_, desc_.id, value_, false);
                }
                repaint();
                if (onChanged_) onChanged_();
            };
            addAndMakeVisible(boolToggle_);
            addChildComponent(slider_);
        } else {
            addAndMakeVisible(slider_);
        }

        lockBtn_.setClickingTogglesState(true);
        lockBtn_.setToggleState(locked_, juce::dontSendNotification);
        lockBtn_.setTooltip("Row Lock (protects from Reset & Randomize)");
        auto refreshLockLook = [this]() {
            lockBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(locked_ ? 0xff78350fu : theme::kBgCard));
            lockBtn_.setColour(juce::TextButton::textColourOffId, juce::Colour(locked_ ? 0xfffbbf24u : theme::kTextMuted));
            slider_.setColour(juce::Slider::trackColourId,
                              locked_ ? theme::live(ThemeToken::WireAudio).withAlpha(0.75f)
                                      : theme::live(ThemeToken::MainAccent).withAlpha(0.85f));
        };
        refreshLockLook();
        lockBtn_.onClick = [this, refreshLockLook]() {
            locked_ = lockBtn_.getToggleState();
            {
                std::lock_guard<std::mutex> lock(processor_.modelMutex());
                processor_.patchDocument().toggleParamLock(nodeId_, desc_.id, true);
            }
            refreshLockLook();
            if (onChanged_) onChanged_();
        };
        addAndMakeVisible(lockBtn_);

        rowResetBtn_.setTooltip("Reset parameter to default");
        rowResetBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(theme::kBgCard));
        rowResetBtn_.setColour(juce::TextButton::textColourOffId, juce::Colour(theme::kTextSecondary));
        rowResetBtn_.onClick = [this]() {
            if (locked_) return;
            value_ = desc_.defaultValue;
            syncControlValue(value_);
            {
                std::lock_guard<std::mutex> lock(processor_.modelMutex());
                processor_.patchDocument().setNodeParam(nodeId_, desc_.id, value_, true);
            }
            if (onChanged_) onChanged_();
        };
        addAndMakeVisible(rowResetBtn_);

        rowRandBtn_.setTooltip("Randomize this parameter (respects Row Lock)");
        rowRandBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(theme::kBgCard));
        rowRandBtn_.setColour(juce::TextButton::textColourOffId, juce::Colour(theme::kAccentCyan));
        rowRandBtn_.onClick = [this]() {
            if (locked_) return;
            static thread_local std::mt19937 rng{std::random_device{}()};
            std::uniform_real_distribution<float> dist(0.05f, 0.95f);
            const float norm = dist(rng);
            float next = desc_.minValue + (desc_.maxValue - desc_.minValue) * norm;
            if (desc_.step > 0.0f) {
                next = desc_.minValue + std::round((next - desc_.minValue) / desc_.step) * desc_.step;
                next = std::clamp(next, desc_.minValue, desc_.maxValue);
            }
            value_ = next;
            syncControlValue(value_);
            {
                std::lock_guard<std::mutex> lock(processor_.modelMutex());
                processor_.patchDocument().setNodeParam(nodeId_, desc_.id, value_, true);
            }
            if (onChanged_) onChanged_();
        };
        addAndMakeVisible(rowRandBtn_);

        bindBtn_.setTooltip("Create Front Panel Knob (Right-click to remap min/max/skew)");
        bindBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(theme::kBgCard));
        bindBtn_.setColour(juce::TextButton::textColourOffId, juce::Colour(theme::kAccentCyan));
        bindBtn_.onClick = [this]() {
            if (onBind_) onBind_(desc_, value_);
        };
        addAndMakeVisible(bindBtn_);

        nameLbl_.setText(desc_.displayName, juce::dontSendNotification);
        nameLbl_.setFont(11.0f);
        nameLbl_.setColour(juce::Label::textColourId, juce::Colour(theme::kTextSecondary));
        const bool isBound = processor_.patchDocument().findBindingForParam(nodeId_, desc_.id) != nullptr;
        if (isBound) {
            nameLbl_.setText(juce::String(desc_.displayName) + " [MAP]", juce::dontSendNotification);
            nameLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
        }
        addAndMakeVisible(nameLbl_);
    }

    void paint(juce::Graphics& g) override
    {
        const bool isModified = std::abs(value_ - desc_.defaultValue) > 1.0e-4f;
        const float dotX = 3.0f;
        const float dotY = 7.5f;
        if (isModified) {
            g.setColour(locked_ ? juce::Colour(0xfffbbf24u) : juce::Colour(theme::kAccentCyan));
            g.fillEllipse(dotX - 3.0f, dotY - 3.0f, 6.0f, 6.0f);
        } else {
            g.setColour(juce::Colour(theme::kTextMuted).withAlpha(0.35f));
            g.drawEllipse(dotX - 2.5f, dotY - 2.5f, 5.0f, 5.0f, 0.9f);
        }
    }

    void resized() override
    {
        auto area = getLocalBounds();
        auto top = area.removeFromTop(15);
        top.removeFromLeft(10); // Modified parameter dot indicator gutter
        lockBtn_.setBounds(top.removeFromRight(22));
        top.removeFromRight(2);
        rowRandBtn_.setBounds(top.removeFromRight(22));
        top.removeFromRight(2);
        rowResetBtn_.setBounds(top.removeFromRight(20));
        nameLbl_.setBounds(top);
        bindBtn_.setBounds(area.removeFromRight(36).reduced(2, 1));
        if (controlKind_ == ControlKind::Choice)
            choiceCombo_.setBounds(area.reduced(0, 1));
        else if (controlKind_ == ControlKind::Toggle)
            boolToggle_.setBounds(area.reduced(0, 1));
        else
            slider_.setBounds(area.reduced(0, 1));
    }

private:
    enum class ControlKind { Slider, Choice, Toggle };

    void syncControlValue(float v)
    {
        if (controlKind_ == ControlKind::Choice) {
            choiceCombo_.setSelectedId(
                std::clamp(static_cast<int>(std::round(v)) + 1, 1, std::max(1, choiceCombo_.getNumItems())),
                juce::dontSendNotification);
        } else if (controlKind_ == ControlKind::Toggle) {
            const bool on = (v >= 0.5f);
            boolToggle_.setToggleState(on, juce::dontSendNotification);
            boolToggle_.setButtonText(on ? "On" : "Off");
        } else {
            slider_.setValue(v, juce::dontSendNotification);
        }
    }

    runtime::PlugitAudioProcessor& processor_;
    uint64_t nodeId_;
    core::ParameterDescriptor desc_;
    float value_;
    bool locked_ = false;
    ControlKind controlKind_ = ControlKind::Slider;
    std::function<void()> onChanged_;
    std::function<void(const core::ParameterDescriptor&, float)> onBind_;
    juce::Label nameLbl_;
    PitchAwareSlider slider_;
    juce::ComboBox choiceCombo_;
    juce::ToggleButton boolToggle_;
    juce::TextButton lockBtn_{"L"};
    juce::TextButton rowRandBtn_{"R"};
    juce::TextButton rowResetBtn_{"0"};
    juce::TextButton bindBtn_{"+UI"};
};

class NodeInspectorComponent::ParamsContent final : public juce::Component {
public:
    void layoutRows(const std::vector<std::unique_ptr<ParamRowComponent>>& rows,
                    const std::vector<std::unique_ptr<juce::Component>>& feeds,
                    const std::vector<std::unique_ptr<juce::Component>>& subRows,
                    int width)
    {
        int y = 2;
        for (const auto& r : rows) {
            r->setBounds(2, y, std::max(80, width - 4), 40);
            y += 44;
        }
        for (const auto& fr : feeds) {
            fr->setBounds(2, y, std::max(80, width - 4), 44);
            y += 48;
        }
        for (const auto& sr : subRows) {
            const int sh = (rows.empty() && feeds.empty()) ? 40 : 28;
            sr->setBounds(2, y, std::max(80, width - 4), sh);
            y += sh + 4;
        }
        setSize(width, std::max(36, y + 4));
    }
};

NodeInspectorComponent::NodeInspectorComponent(runtime::PlugitAudioProcessor& processor, StudioPreferences* prefs)
    : processor_(processor)
    , prefs_(prefs)
{
    headerTitle_.setFont(juce::FontOptions(14.0f, juce::Font::bold));
    headerTitle_.setColour(juce::Label::textColourId, juce::Colours::white);
    headerTitle_.setEditable(false, true, false);
    headerTitle_.onTextChange = [this]() {
        if (inspectedNodeId_ == 0) return;
        const auto next = headerTitle_.getText().trim().toStdString();
        if (next.empty()) return;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            if (auto* nm = processor_.patchDocument().findNodeRecursive(inspectedNodeId_))
                nm->label = next;
        }
        nodeLabelEdit_.setText(next, juce::dontSendNotification);
        if (onMutated) onMutated();
    };
    addAndMakeVisible(headerTitle_);

    headerType_.setFont(11.0f);
    headerType_.setColour(juce::Label::textColourId, juce::Colour(theme::kAccentCyan));
    addAndMakeVisible(headerType_);

    vst3Section_ = std::make_unique<Vst3InspectorSection>(processor_);
    vst3Section_->onRequestOpenGui = [this](uint64_t nid) {
        if (onOpenVst3Editor) onOpenVst3Editor(nid);
    };
    vst3Section_->onMutated = [this]() {
        if (onMutated) onMutated();
    };
    vst3Section_->onBindParamToUi = [this](uint32_t pIdx, const std::string& pName, float curVal) {
        static std::string idScratch;
        static std::string nameScratch;
        idScratch = "vst3_p" + std::to_string(pIdx);
        nameScratch = pName;
        core::ParameterDescriptor d{};
        d.id = idScratch.c_str();
        d.displayName = nameScratch.c_str();
        d.minValue = 0.0f;
        d.maxValue = 1.0f;
        d.defaultValue = curVal;
        d.skew = 1.0f;
        bindParamToScenePanel(d, curVal);
    };
    addChildComponent(*vst3Section_);

    polyMatrix_ = std::make_unique<NodeInspectorPolyMatrix>(processor_);
    addChildComponent(*polyMatrix_);

    randomBtn_.setTooltip("Randomize unlocked node parameters");
    randomBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(theme::kBgCard));
    randomBtn_.setColour(juce::TextButton::textColourOffId, juce::Colour(theme::kAccentCyan));
    randomBtn_.onClick = [this]() {
        if (inspectedNodeId_ == 0) return;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            processor_.patchDocument().randomizeNodeParams(inspectedNodeId_, 0, true);
        }
        rebuildFields();
        if (onMutated) onMutated();
    };
    addAndMakeVisible(randomBtn_);

    resetBtn_.setTooltip("Reset unlocked node parameters to default");
    resetBtn_.onClick = [this]() {
        if (inspectedNodeId_ == 0) return;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            processor_.patchDocument().resetNodeParams(inspectedNodeId_, true, true);
        }
        rebuildFields();
        if (onMutated) onMutated();
    };
    addAndMakeVisible(resetBtn_);

    pinBtn_.setClickingTogglesState(true);
    pinBtn_.setTooltip("Pin Inspector to keep this node visible across selections");
    pinBtn_.onClick = [this]() { pinned_ = pinBtn_.getToggleState(); };
    addAndMakeVisible(pinBtn_);

    closeBtn_.onClick = [this]() { if (onCloseRequested) onCloseRequested(); };
    addAndMakeVisible(closeBtn_);

    filterBox_.setTextToShowWhenEmpty("Filter fields...", juce::Colour(theme::kTextMuted));
    filterBox_.onTextChange = [this]() { rebuildFields(); };
    addAndMakeVisible(filterBox_);

    searchLockBtn_.setClickingTogglesState(true);
    searchLockBtn_.setToggleState(searchLocked_, juce::dontSendNotification);
    searchLockBtn_.setTooltip("Lock search query when switching nodes (starts locked)");
    auto refreshSearchLock = [this]() {
        searchLockBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(searchLocked_ ? 0xff0e7490u : theme::kBgCard));
        searchLockBtn_.setColour(juce::TextButton::textColourOffId, juce::Colour(searchLocked_ ? 0xffffffffu : theme::kTextMuted));
    };
    refreshSearchLock();
    searchLockBtn_.onClick = [this, refreshSearchLock]() {
        searchLocked_ = searchLockBtn_.getToggleState();
        refreshSearchLock();
    };
    addAndMakeVisible(searchLockBtn_);

    // Node Presets row (< Prev | Combo | Next > | Rnd | Fav | ...)
    auto applyPresetIndex = [this](int deltaOrExact, bool exact) {
        if (!prefs_ || inspectedNodeId_ == 0) return;
        const int total = nodePresetCombo_.getNumItems();
        if (total <= 0) return;
        int curIdx = std::max(0, nodePresetCombo_.getSelectedItemIndex());
        int targetIdx = exact ? deltaOrExact : ((curIdx + deltaOrExact + total) % total);
        nodePresetCombo_.setSelectedItemIndex(targetIdx, juce::sendNotificationSync);
    };

    presetPrevBtn_.setTooltip("Previous Node Preset");
    presetPrevBtn_.onClick = [applyPresetIndex]() { applyPresetIndex(-1, false); };
    addAndMakeVisible(presetPrevBtn_);

    presetNextBtn_.setTooltip("Next Node Preset");
    presetNextBtn_.onClick = [applyPresetIndex]() { applyPresetIndex(+1, false); };
    addAndMakeVisible(presetNextBtn_);

    presetRandomBtn_.setTooltip("Pick a random saved preset for this node");
    presetRandomBtn_.onClick = [this, applyPresetIndex]() {
        const int n = nodePresetCombo_.getNumItems();
        if (n <= 0) return;
        static thread_local std::mt19937 rng{std::random_device{}()};
        applyPresetIndex(static_cast<int>(rng() % static_cast<uint32_t>(n)), true);
    };
    addAndMakeVisible(presetRandomBtn_);

    presetFavBtn_.setTooltip("Toggle Favorite on active preset");
    presetFavBtn_.onClick = [this]() {
        if (!prefs_ || inspectedNodeId_ == 0 || nodePresetCombo_.getSelectedId() <= 0) return;
        std::string typeId;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            if (const auto* nm = processor_.patchDocument().findNodeRecursive(inspectedNodeId_))
                typeId = nm->typeId;
        }
        auto pname = nodePresetCombo_.getText().trimStart();
        if (pname.startsWith("* ")) pname = pname.substring(2);
        if (!typeId.empty()) {
            prefs_->toggleNodePresetFavorite(typeId, pname.toStdString());
            refreshNodePresetsCombo(typeId);
        }
    };
    addAndMakeVisible(presetFavBtn_);

    presetMenuBtn_.setTooltip("Preset actions (Overwrite / Set Default / Delete)");
    presetMenuBtn_.onClick = [this]() {
        if (!prefs_ || inspectedNodeId_ == 0) return;
        std::string typeId;
        std::unordered_map<std::string, float> params;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            if (const auto* nm = processor_.patchDocument().findNodeRecursive(inspectedNodeId_)) {
                typeId = nm->typeId;
                if (nm->processor) {
                    for (const auto& pd : nm->processor->getParameters()) {
                        const auto it = nm->params.find(pd.id);
                        params[pd.id] = (it != nm->params.end()) ? it->second : pd.defaultValue;
                    }
                }
            }
        }
        if (typeId.empty()) return;
        auto cur = nodePresetCombo_.getText().trimStart();
        if (cur.startsWith("* ")) cur = cur.substring(2);
        const bool hasSel = cur.isNotEmpty() && nodePresetCombo_.getSelectedId() > 0;
        juce::PopupMenu m;
        m.addItem(1, "Overwrite '" + cur + "'", hasSel);
        m.addItem(2, "Set '" + cur + "' as Default on Spawn", hasSel);
        m.addItem(4, "Rename '" + cur + "'...", hasSel);
        m.addItem(3, "Delete '" + cur + "'", hasSel);
        m.addSeparator();
        m.addItem(6, "Save Node as Reusable Template...");
        m.addItem(5, "Reveal .plugpreset Folder in Explorer");
        juce::Component::SafePointer<NodeInspectorComponent> safeThis(this);
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&presetMenuBtn_), [safeThis, typeId, params, cur](int r) {
            if (!safeThis || !safeThis->prefs_) return;
            if (r == 6 && safeThis->onSaveNodeTemplateRequested && safeThis->inspectedNodeId_ != 0) {
                safeThis->onSaveNodeTemplateRequested(safeThis->inspectedNodeId_);
                return;
            }
            if (r == 1) safeThis->prefs_->saveNodePreset(typeId, cur.toStdString(), params, false);
            else if (r == 2) safeThis->prefs_->setNodePresetAsDefault(typeId, cur.toStdString());
            else if (r == 3) safeThis->prefs_->deleteNodePreset(typeId, cur.toStdString());
            else if (r == 4) {
                auto* aw = new juce::AlertWindow("Rename Node Preset", "New name for '" + cur + "':", juce::AlertWindow::NoIcon);
                aw->addTextEditor("name", cur, "Name:");
                aw->addButton("OK", 1, juce::KeyPress(juce::KeyPress::returnKey));
                aw->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
                aw->enterModalState(true, juce::ModalCallbackFunction::create([safeThis, aw, typeId, cur](int res) {
                    std::unique_ptr<juce::AlertWindow> cleanup(aw);
                    if (res == 1 && safeThis && safeThis->prefs_) {
                        safeThis->prefs_->renameNodePreset(typeId, cur.toStdString(), aw->getTextEditorContents("name").trim().toStdString());
                        safeThis->refreshNodePresetsCombo(typeId);
                    }
                }));
                return;
            } else if (r == 5) {
                auto dir = safeThis->prefs_->resolvedNodePresetsDir();
                dir.createDirectory();
                dir.revealToUser();
            }
            safeThis->refreshNodePresetsCombo(typeId);
        });
    };
    addAndMakeVisible(presetMenuBtn_);

    nodePresetCombo_.setTextWhenNothingSelected("Node Presets...");
    nodePresetCombo_.onChange = [this]() {
        if (!prefs_ || inspectedNodeId_ == 0 || nodePresetCombo_.getSelectedId() <= 0) return;
        auto chosenRaw = nodePresetCombo_.getText().trimStart();
        if (chosenRaw.startsWith("* ")) chosenRaw = chosenRaw.substring(2);
        const auto chosenName = chosenRaw.toStdString();
        bool applied = false;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            if (auto* nm = processor_.patchDocument().findNodeRecursive(inspectedNodeId_)) {
                for (const auto& preset : prefs_->presetsForNode(nm->typeId)) {
                    if (preset.name == chosenName) {
                        processor_.patchDocument().commitHistoryCheckpoint("Load Node Preset");
                        for (const auto& [pk, pv] : preset.params)
                            processor_.patchDocument().setNodeParam(inspectedNodeId_, pk, pv, false);
                        applied = true;
                        break;
                    }
                }
            }
        }
        if (applied) {
            rebuildFields();
            if (onMutated) onMutated();
        }
    };
    addAndMakeVisible(nodePresetCombo_);

    newPresetNameEdit_.setTextToShowWhenEmpty("Preset name...", juce::Colour(theme::kTextMuted));
    addAndMakeVisible(newPresetNameEdit_);
    saveNodePresetBtn_.onClick = [this]() { saveCurrentAsNodePreset(); };
    addAndMakeVisible(saveNodePresetBtn_);

    mprstACombo_.onChange = [this]() { applyInspectorMorph(static_cast<float>(mprstMorphSlider_.getValue())); };
    mprstBCombo_.onChange = [this]() { applyInspectorMorph(static_cast<float>(mprstMorphSlider_.getValue())); };
    mprstMorphSlider_.setRange(0.0, 1.0, 0.01);
    mprstMorphSlider_.setValue(0.5, juce::dontSendNotification);
    mprstMorphSlider_.setSliderStyle(juce::Slider::LinearHorizontal);
    mprstMorphSlider_.setTextBoxStyle(juce::Slider::TextBoxRight, false, 38, 20);
    mprstMorphSlider_.setNumDecimalPlacesToDisplay(2);
    mprstMorphSlider_.setTooltip("Morph between .plugmprst Preset A and B (respects parameter locks)");
    mprstMorphSlider_.onValueChange = [this]() {
        const float t = static_cast<float>(mprstMorphSlider_.getValue());
        mprstValLbl_.setText(juce::String(static_cast<int>(std::round(t * 100.0f))) + "%", juce::dontSendNotification);
        applyInspectorMorph(t);
    };
    mprstValLbl_.setFont(10.0f);
    mprstValLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
    saveMprstBtn_.setTooltip("Save current node/module snapshot as .plugmprst");
    saveMprstBtn_.onClick = [this]() {
        if (inspectedNodeId_ == 0 || !prefs_) return;
        std::string pname = newPresetNameEdit_.getText().trim().toStdString();
        bool ok = false;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            if (const auto* nm = processor_.patchDocument().findNodeRecursive(inspectedNodeId_)) {
                if (pname.empty())
                    pname = nm->label + " Morph";
                const auto libRoot = std::filesystem::path(prefs_->resolvedNodePresetsDir().getFullPathName().toStdString());
                const auto p = model::ModulePackager::resolveModulePresetPath(libRoot, false, nm->label, pname);
                ok = model::ModulePackager::saveModulePresetExtended(*nm, pname, "Plugit User", p);
            }
        }
        if (ok) {
            newPresetNameEdit_.setText("", juce::dontSendNotification);
            rebuildFields();
        }
    };
    for (juce::Component* c : std::initializer_list<juce::Component*>{&mprstACombo_, &mprstBCombo_, &mprstMorphSlider_, &mprstValLbl_, &saveMprstBtn_})
        addChildComponent(*c);

    auto styleSection = [this](juce::TextButton& b, bool& flag) {
        b.setColour(juce::TextButton::buttonColourId, juce::Colour(theme::kBgCard));
        b.setColour(juce::TextButton::textColourOffId, juce::Colour(theme::kTextPrimary));
        b.onClick = [this, &b, &flag]() {
            flag = !flag;
            const auto tail = b.getButtonText().substring(2);
            b.setButtonText((flag ? "v " : "> ") + tail);
            resized();
        };
        addAndMakeVisible(b);
    };
    styleSection(sectionMainBtn_, mainExpanded_);
    styleSection(sectionDawBtn_, dawExpanded_);
    styleSection(sectionAppearBtn_, appearExpanded_);

    bypassToggle_.onClick = [this]() {
        if (inspectedNodeId_ == 0) return;
        const bool nextByp = bypassToggle_.getToggleState();
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            auto& doc = processor_.patchDocument();
            if (batchNodeIds_.size() > 1) {
                doc.commitHistoryCheckpoint(nextByp ? "Batch Bypass Nodes" : "Batch Unbypass Nodes");
                for (uint64_t nid : batchNodeIds_)
                    doc.setNodeBypassed(nid, nextByp, false);
            } else {
                doc.setNodeBypassed(inspectedNodeId_, nextByp, true);
            }
        }
        processor_.recompileGraph();
        if (onMutated) onMutated();
    };
    addAndMakeVisible(bypassToggle_);

    nameFieldLabel_.setFont(11.0f);
    nameFieldLabel_.setColour(juce::Label::textColourId, juce::Colour(theme::kTextSecondary));
    addAndMakeVisible(nameFieldLabel_);

    nodeLabelEdit_.onReturnKey = [this]() {
        if (inspectedNodeId_ == 0) return;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            if (auto* nm = processor_.patchDocument().findNodeRecursive(inspectedNodeId_))
                nm->label = nodeLabelEdit_.getText().toStdString();
        }
        if (onMutated) onMutated();
    };
    nodeLabelEdit_.onFocusLost = nodeLabelEdit_.onReturnKey;
    addAndMakeVisible(nodeLabelEdit_);

    // Section 2: DAW Mapping
    dawParamCombo_.onChange = [this]() { refreshDawBindingEditor(); };
    addAndMakeVisible(dawParamCombo_);

    dawSlotCombo_.addItem("Unmapped (No DAW Slot)", 1);
    for (int s = 0; s < 128; ++s)
        dawSlotCombo_.addItem("Slot " + juce::String(s + 1).paddedLeft('0', 3), s + 2);
    dawSlotCombo_.setSelectedId(1, juce::dontSendNotification);
    addAndMakeVisible(dawSlotCombo_);

    dawExposedIdEdit_.setTextToShowWhenEmpty("Exposed Export Param ID...", juce::Colour(theme::kTextMuted));
    addAndMakeVisible(dawExposedIdEdit_);

    applyDawBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff0e7490));
    applyDawBtn_.onClick = [this]() { applyDawBinding(); };
    addAndMakeVisible(applyDawBtn_);

    // Section 3: Appearance swatches
    for (size_t i = 0; i < swatchButtons_.size(); ++i) {
        auto& sb = swatchButtons_[i];
        const uint32_t col = kSwatchColors[i];
        sb.setButtonText(col == 0 ? "Auto" : "");
        sb.setColour(juce::TextButton::buttonColourId, col == 0 ? juce::Colour(theme::kBgElevated) : juce::Colour(col));
        sb.onClick = [this, col]() {
            if (inspectedNodeId_ == 0) return;
            {
                std::lock_guard<std::mutex> lock(processor_.modelMutex());
                auto& doc = processor_.patchDocument();
                if (batchNodeIds_.size() > 1) {
                    doc.commitHistoryCheckpoint("Batch Set Node Color");
                    for (uint64_t nid : batchNodeIds_) {
                        if (auto* nm = doc.findNodeRecursive(nid))
                            nm->customAccentColor = col;
                    }
                } else if (auto* nm = doc.findNodeRecursive(inspectedNodeId_)) {
                    nm->customAccentColor = col;
                }
            }
            if (onMutated) onMutated();
        };
        addAndMakeVisible(sb);
    }

    // Patch properties fallback editors
    auto setupPatchEdit = [this](juce::TextEditor& ed, const juce::String& hint) {
        ed.setTextToShowWhenEmpty(hint, juce::Colour(theme::kTextMuted));
        ed.onReturnKey = [this]() {
            {
                std::lock_guard<std::mutex> lock(processor_.modelMutex());
                auto& doc = processor_.patchDocument();
                doc.setName(patchNameEdit_.getText().toStdString());
                doc.meta().author = patchAuthorEdit_.getText().toStdString();
                doc.exportConfig().pluginCode = pluginCodeEdit_.getText().substring(0, 4).toStdString();
            }
            if (onMutated) onMutated();
        };
        ed.onFocusLost = ed.onReturnKey;
        addChildComponent(ed);
    };
    setupPatchEdit(patchNameEdit_, "Patch Name");
    setupPatchEdit(patchAuthorEdit_, "Author / Company");
    setupPatchEdit(pluginCodeEdit_, "Code (4ch)");

    isSynthToggle_.onClick = [this]() {
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            processor_.patchDocument().exportConfig().isSynth = isSynthToggle_.getToggleState();
        }
        if (onMutated) onMutated();
    };
    addChildComponent(isSynthToggle_);

    infoSummaryLabel_.setFont(11.0f);
    infoSummaryLabel_.setColour(juce::Label::textColourId, juce::Colour(theme::kTextSecondary));
    infoSummaryLabel_.setJustificationType(juce::Justification::topLeft);
    addAndMakeVisible(infoSummaryLabel_);

    paramsContent_ = std::make_unique<ParamsContent>();
    viewport_.setViewedComponent(paramsContent_.get(), false);
    viewport_.setScrollBarsShown(true, false);
    addAndMakeVisible(viewport_);

    rebuildFields();
}

NodeInspectorComponent::~NodeInspectorComponent() = default;

void NodeInspectorComponent::inspectNode(uint64_t nodeId)
{
    if (pinned_ && inspectedNodeId_ != 0 && nodeId != 0 && inspectedNodeId_ != nodeId)
        return;
    batchNodeIds_.clear();
    if (inspectedNodeId_ == nodeId && nodeId != 0)
        return;
    inspectedNodeId_ = nodeId;
    if (!searchLocked_)
        filterBox_.setText("", juce::dontSendNotification);
    rebuildFields();
}

void NodeInspectorComponent::refreshDawBindingEditor()
{
    const int pIdx = dawParamCombo_.getSelectedId() - 1;
    if (inspectedNodeId_ == 0 || pIdx < 0) return;

    std::lock_guard<std::mutex> lock(processor_.modelMutex());
    const auto* nm = processor_.patchDocument().findNodeRecursive(inspectedNodeId_);
    if (!nm || !nm->processor) return;
    const auto descs = nm->processor->getParameters();
    if (pIdx >= static_cast<int>(descs.size())) return;
    const auto& pd = descs[static_cast<size_t>(pIdx)];

    if (const auto* b = processor_.patchDocument().findBindingForParam(inspectedNodeId_, pd.id)) {
        dawSlotCombo_.setSelectedId(b->dawSlotIndex >= 0 ? (b->dawSlotIndex + 2) : 1, juce::dontSendNotification);
        dawExposedIdEdit_.setText(b->exposedParamId.empty() ? pd.id : b->exposedParamId, juce::dontSendNotification);
    } else {
        dawSlotCombo_.setSelectedId(1, juce::dontSendNotification);
        dawExposedIdEdit_.setText(pd.id, juce::dontSendNotification);
    }
}

void NodeInspectorComponent::applyDawBinding()
{
    const int pIdx = dawParamCombo_.getSelectedId() - 1;
    if (inspectedNodeId_ == 0 || pIdx < 0) return;

    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        const auto* nm = doc.findNodeRecursive(inspectedNodeId_);
        if (!nm || !nm->processor) return;
        const auto descs = nm->processor->getParameters();
        if (pIdx >= static_cast<int>(descs.size())) return;
        const auto& pd = descs[static_cast<size_t>(pIdx)];

        const int slot = (dawSlotCombo_.getSelectedId() >= 2) ? (dawSlotCombo_.getSelectedId() - 2) : -1;
        auto expId = dawExposedIdEdit_.getText().trim().toStdString();
        if (expId.empty()) expId = pd.id;

        if (auto* existing = doc.findMutableBindingForParam(inspectedNodeId_, pd.id)) {
            doc.commitHistoryCheckpoint();
            existing->dawSlotIndex = slot;
            existing->exposedParamId = expId;
        } else {
            model::ParameterBindingModel b;
            b.targetNodeId = inspectedNodeId_;
            b.targetParamName = pd.id;
            b.exposedParamId = expId;
            b.label = pd.displayName;
            b.dawSlotIndex = slot;
            b.minValue = pd.minValue;
            b.maxValue = pd.maxValue;
            b.defaultValue = pd.defaultValue;
            b.skew = pd.skew;
            b.unit = pd.unit;
            b.step = pd.step;
            doc.addOrUpdateBinding(std::move(b), true);
        }
    }
    processor_.recompileGraph();
    if (onMutated) onMutated();
}

void NodeInspectorComponent::bindParamToScenePanel(const core::ParameterDescriptor& desc, float currentValue)
{
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        const size_t existingCount = doc.scene().widgets.size();
        const float col = static_cast<float>(existingCount % 6);
        const float row = static_cast<float>(existingCount / 6);

        model::SceneWidgetModel w;
        w.kind = model::SceneWidgetKind::RotaryKnob;
        w.label = desc.displayName;
        w.x = 32.0f + col * 108.0f;
        w.y = 72.0f + row * 124.0f;
        w.w = 92.0f;
        w.h = 108.0f;
        w.accentColor = theme::kAccentCyan;
        w.binding.targetNodeId = inspectedNodeId_;
        w.binding.targetParamName = desc.id;
        w.binding.exposedParamId = desc.id;
        w.binding.label = desc.displayName;
        w.binding.minValue = desc.minValue;
        w.binding.maxValue = desc.maxValue;
        w.binding.defaultValue = currentValue;
        w.binding.skew = desc.skew;
        w.binding.unit = desc.unit;
        w.binding.step = desc.step;
        doc.addSceneWidget(std::move(w), true);
    }
    processor_.recompileGraph();
    if (onMutated) onMutated();
}

void NodeInspectorComponent::rebuildFields()
{
    paramRows_.clear();
    feedRows_.clear();
    subgraphRows_.clear();
    paramsContent_->removeAllChildren();

    if (batchNodeIds_.size() > 1) {
        rebuildBatchFields();
        return;
    }

    bool hasDescs = false;
    uint64_t deferredMediaNodeId = 0;
    uint64_t deferredVst3NodeId = 0;
    bool hasVst3Node = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto* nm = (inspectedNodeId_ != 0) ? processor_.patchDocument().findNodeRecursive(inspectedNodeId_) : nullptr;
        const bool hasNode = (nm != nullptr && nm->processor != nullptr);

        randomBtn_.setVisible(hasNode);
        resetBtn_.setVisible(hasNode);
        pinBtn_.setVisible(hasNode);
        presetPrevBtn_.setVisible(hasNode);
        nodePresetCombo_.setVisible(hasNode);
        presetNextBtn_.setVisible(hasNode);
        presetRandomBtn_.setVisible(hasNode);
        presetFavBtn_.setVisible(hasNode);
        presetMenuBtn_.setVisible(hasNode);
        newPresetNameEdit_.setVisible(hasNode);
        saveNodePresetBtn_.setVisible(hasNode);
        bypassToggle_.setVisible(hasNode);
        nameFieldLabel_.setVisible(hasNode);
        nodeLabelEdit_.setVisible(hasNode);
        sectionDawBtn_.setVisible(hasNode);

        const bool showDaw = hasNode && dawExpanded_;
        dawParamCombo_.setVisible(showDaw);
        dawSlotCombo_.setVisible(showDaw);
        dawExposedIdEdit_.setVisible(showDaw);
        applyDawBtn_.setVisible(showDaw);
        for (auto& sb : swatchButtons_) sb.setVisible(hasNode && appearExpanded_);

        patchNameEdit_.setVisible(!hasNode);
        patchAuthorEdit_.setVisible(!hasNode);
        pluginCodeEdit_.setVisible(!hasNode);
        isSynthToggle_.setVisible(!hasNode);

        if (!hasNode) {
            hasModuleMorphBar_ = false;
            for (juce::Component* c : std::initializer_list<juce::Component*>{&mprstACombo_, &mprstBCombo_, &mprstMorphSlider_, &mprstValLbl_, &saveMprstBtn_})
                c->setVisible(false);
            if (vst3Section_) {
                vst3Section_->setNodeId(0);
                vst3Section_->setVisible(false);
            }
            inspectedNodeId_ = 0;
            const auto& doc = processor_.patchDocument();
            headerTitle_.setText("Patch Properties", juce::dontSendNotification);
            headerType_.setText("Click node or canvas frame", juce::dontSendNotification);
            patchNameEdit_.setText(doc.name(), juce::dontSendNotification);
            patchAuthorEdit_.setText(doc.meta().author, juce::dontSendNotification);
            pluginCodeEdit_.setText(doc.exportConfig().pluginCode, juce::dontSendNotification);
            isSynthToggle_.setToggleState(doc.exportConfig().isSynth, juce::dontSendNotification);
            infoSummaryLabel_.setText(
                "Nodes: " + juce::String(doc.nodes().size())
                + "   Cables: " + juce::String(doc.cables().size())
                + "\nFrames: " + juce::String(doc.frames().size())
                + "   Panel Widgets: " + juce::String(doc.scene().widgets.size()),
                juce::dontSendNotification);
            resized();
            return;
        }

        headerTitle_.setText(nm->label, juce::dontSendNotification);
        headerType_.setText(nm->typeId, juce::dontSendNotification);
        bypassToggle_.setToggleState(nm->bypassed, juce::dontSendNotification);
        nodeLabelEdit_.setText(nm->label, juce::dontSendNotification);
        refreshNodePresetsCombo(nm->typeId);
        refreshModuleMorphBar(*nm);

        dawParamCombo_.clear(juce::dontSendNotification);
        const auto descs = nm->processor->getParameters();
        hasDescs = !descs.empty();
        for (size_t i = 0; i < descs.size(); ++i)
            dawParamCombo_.addItem(descs[i].displayName, static_cast<int>(i) + 1);
        if (hasDescs)
            dawParamCombo_.setSelectedId(1, juce::dontSendNotification);

        const bool useC4 = (prefs_ != nullptr) && prefs_->middleC4Convention;
        const bool isPolyType = (nm->typeId == "mod.poly_module" || nm->typeId == "core.poly_container");
        float currentVoices = 16.0f;
        if (const auto vit = nm->params.find("voices"); vit != nm->params.end())
            currentVoices = vit->second;

        const auto q = filterBox_.getText().trim().toLowerCase();
        for (const auto& pd : descs) {
            if (isPolyType && std::string_view(pd.id) == "monoPriority" && currentVoices > 1.5f)
                continue; // Roadmap 6.34: Hide Note Priority when Voices > 1
            if (q.isNotEmpty()
                && !juce::String(pd.displayName).toLowerCase().contains(q)
                && !juce::String(pd.id).toLowerCase().contains(q))
            {
                continue;
            }
            float val = pd.defaultValue;
            if (const auto it = nm->params.find(pd.id); it != nm->params.end())
                val = it->second;

            const uint64_t targetNodeId = nm->id;
            const std::string paramIdStr(pd.id);
            auto row = std::make_unique<ParamRowComponent>(
                processor_, nm->id, pd, val, nm->isParamLocked(pd.id), useC4,
                [this, targetNodeId, paramIdStr, isPolyType]() {
                    if (paramIdStr == "showPanel") {
                        float sp = 0.0f;
                        {
                            std::lock_guard<std::mutex> lock(processor_.modelMutex());
                            if (const auto* n = processor_.patchDocument().findNodeRecursive(targetNodeId)) {
                                if (const auto it = n->params.find("showPanel"); it != n->params.end())
                                    sp = it->second;
                            }
                        }
                        if (sp >= 0.5f && onShowPanelPopoutRequested)
                            onShowPanelPopoutRequested(targetNodeId);
                    }
                    if (isPolyType && paramIdStr == "voices") {
                        juce::Component::SafePointer<NodeInspectorComponent> safeInsp(this);
                        juce::MessageManager::callAsync([safeInsp]() {
                            if (safeInsp) safeInsp->rebuildFields();
                        });
                    }
                    if (onMutated) onMutated();
                },
                [this](const core::ParameterDescriptor& d, float v) { bindParamToScenePanel(d, v); });
            paramsContent_->addAndMakeVisible(*row);
            paramRows_.push_back(std::move(row));
        }

        if (const auto* vmNode = dynamic_cast<const nodes::DatitVmNode*>(nm->processor.get())) {
            const size_t nFeeds = vmNode->feedCount();
            for (size_t fi = 0; fi < nFeeds; ++fi)
                appendFeedRowForNode(nm->id, static_cast<uint32_t>(fi), vmNode->feedName(fi));
        }

        if (nm->typeId == "util.audio_player"
            || nm->typeId == "util.folder_list"
            || nm->typeId == "util.file_info"
            || nm->typeId == "fx.convolver"
            || nm->typeId == "fx.ir_loader"
            || nm->typeId == "gen.sampler"
            || nm->typeId == "osc.wavetable_user"
            || nm->typeId == "fx.neural_amp"
            || nm->typeId == "ml.onnx_runtime"
            || nm->typeId == "gen.multisampler")
            deferredMediaNodeId = nm->id;

        if ((nm->typeId == "core.macro_group" || nm->typeId == "mod.module") && nm->subgraph != nullptr)
            appendSubgraphPortSection(*nm);

        if (polyMatrix_) {
            const bool isPolyOrPar = (nm->typeId == "core.poly_container"
                                      || nm->typeId == "mod.poly_module"
                                      || nm->typeId == "mod.parallel_module");
            polyMatrix_->setVisible(isPolyOrPar);
            polyMatrix_->setTargetNodeId(isPolyOrPar ? nm->id : 0);
        }

        if (vst3Section_) {
            hasVst3Node = (nm->typeId == "host.vst3");
            deferredVst3NodeId = hasVst3Node ? nm->id : 0;
        }

        int inCount = 0, outCount = 0;
        for (const auto& port : nm->processor->getPorts()) {
            if (port.isOutput) ++outCount;
            else ++inCount;
        }
        infoSummaryLabel_.setText(
            "ID #" + juce::String(nm->id) + "  |  Ports: " + juce::String(inCount) + " in / " + juce::String(outCount) + " out"
            + (nm->subgraph ? "  |  [Double-Click Subgraph]" : ""),
            juce::dontSendNotification);
    }

    // Call child builders OUTSIDE modelMutex_ (they lock modelMutex_ internally)
    if (deferredMediaNodeId != 0)
        appendAudioPlayerFileRow(deferredMediaNodeId);
    if (vst3Section_) {
        vst3Section_->setVisible(hasVst3Node);
        if (hasVst3Node) {
            vst3Section_->setNodeId(deferredVst3NodeId);
            vst3Section_->rebuild();
        } else {
            vst3Section_->setNodeId(0);
        }
    }

    resized();
    if (hasDescs)
        refreshDawBindingEditor();
}

void NodeInspectorComponent::paint(juce::Graphics& g)
{
    g.fillAll(theme::live(ThemeToken::Surfaces));
    g.setColour(theme::live(ThemeToken::Borders));
    g.drawLine(0.5f, 0.0f, 0.5f, static_cast<float>(getHeight()), 1.0f);
}

void NodeInspectorComponent::resized()
{
    auto area = getLocalBounds().reduced(10, 8);
    auto top = area.removeFromTop(24);
    closeBtn_.setBounds(top.removeFromRight(22));
    top.removeFromRight(3);
    pinBtn_.setBounds(top.removeFromRight(32));
    top.removeFromRight(3);
    resetBtn_.setBounds(top.removeFromRight(42));
    top.removeFromRight(3);
    randomBtn_.setBounds(top.removeFromRight(38));
    headerTitle_.setBounds(top);

    headerType_.setBounds(area.removeFromTop(18));
    area.removeFromTop(4);
    auto searchRow = area.removeFromTop(24);
    searchLockBtn_.setBounds(searchRow.removeFromRight(38));
    searchRow.removeFromRight(4);
    filterBox_.setBounds(searchRow);
    area.removeFromTop(6);

    if (inspectedNodeId_ == 0) {
        sectionMainBtn_.setBounds(area.removeFromTop(24));
        area.removeFromTop(6);
        patchNameEdit_.setBounds(area.removeFromTop(26));
        area.removeFromTop(6);
        patchAuthorEdit_.setBounds(area.removeFromTop(26));
        area.removeFromTop(6);
        pluginCodeEdit_.setBounds(area.removeFromTop(26));
        area.removeFromTop(6);
        isSynthToggle_.setBounds(area.removeFromTop(24));
        area.removeFromTop(10);
        sectionAppearBtn_.setBounds(area.removeFromTop(24));
        area.removeFromTop(6);
        infoSummaryLabel_.setBounds(area);
        return;
    }

    auto presetRow = area.removeFromTop(24);
    presetMenuBtn_.setBounds(presetRow.removeFromRight(24));
    presetRow.removeFromRight(2);
    presetFavBtn_.setBounds(presetRow.removeFromRight(30));
    presetRow.removeFromRight(2);
    presetRandomBtn_.setBounds(presetRow.removeFromRight(32));
    presetRow.removeFromRight(2);
    presetNextBtn_.setBounds(presetRow.removeFromRight(22));
    presetRow.removeFromRight(2);
    presetPrevBtn_.setBounds(presetRow.removeFromLeft(22));
    presetRow.removeFromLeft(2);
    nodePresetCombo_.setBounds(presetRow);
    area.removeFromTop(4);
    auto presetSaveRow = area.removeFromTop(24);
    saveNodePresetBtn_.setBounds(presetSaveRow.removeFromRight(54));
    presetSaveRow.removeFromRight(4);
    newPresetNameEdit_.setBounds(presetSaveRow);
    area.removeFromTop(4);

    if (hasModuleMorphBar_) {
        auto mprstRow = area.removeFromTop(22);
        saveMprstBtn_.setBounds(mprstRow.removeFromRight(54));
        mprstRow.removeFromRight(3);
        mprstValLbl_.setBounds(mprstRow.removeFromRight(30));
        mprstRow.removeFromRight(2);
        const int comboW = std::clamp(mprstRow.getWidth() / 4, 42, 74);
        mprstACombo_.setBounds(mprstRow.removeFromLeft(comboW));
        mprstRow.removeFromLeft(2);
        mprstBCombo_.setBounds(mprstRow.removeFromRight(comboW));
        mprstRow.removeFromRight(2);
        mprstMorphSlider_.setBounds(mprstRow);
        area.removeFromTop(4);
    }
    area.removeFromTop(2);

    auto nodeHeaderRow = area.removeFromTop(24);
    nameFieldLabel_.setBounds(nodeHeaderRow.removeFromLeft(38));
    nodeLabelEdit_.setBounds(nodeHeaderRow);
    area.removeFromTop(4);
    bypassToggle_.setBounds(area.removeFromTop(22));
    area.removeFromTop(6);

    // Bottom sections first so Main Parameters viewport cleanly fills middle space
    sectionAppearBtn_.setVisible(true);
    if (appearExpanded_) {
        infoSummaryLabel_.setBounds(area.removeFromBottom(20));
        area.removeFromBottom(4);
        auto swRow = area.removeFromBottom(22);
        const int swW = (swRow.getWidth() - 14) / 8;
        for (size_t i = 0; i < swatchButtons_.size(); ++i) {
            swatchButtons_[i].setVisible(true);
            swatchButtons_[i].setBounds(swRow.removeFromLeft(swW));
            swRow.removeFromLeft(2);
        }
        area.removeFromBottom(4);
    } else {
        infoSummaryLabel_.setBounds({});
        for (auto& sb : swatchButtons_) sb.setVisible(false);
    }
    sectionAppearBtn_.setBounds(area.removeFromBottom(22));
    area.removeFromBottom(4);

    if (dawExpanded_) {
        applyDawBtn_.setBounds(area.removeFromBottom(24));
        area.removeFromBottom(4);
        dawExposedIdEdit_.setBounds(area.removeFromBottom(24));
        area.removeFromBottom(4);
        dawSlotCombo_.setBounds(area.removeFromBottom(24));
        area.removeFromBottom(4);
        dawParamCombo_.setBounds(area.removeFromBottom(24));
        area.removeFromBottom(4);
        dawParamCombo_.setVisible(true); dawSlotCombo_.setVisible(true);
        dawExposedIdEdit_.setVisible(true); applyDawBtn_.setVisible(true);
    } else {
        dawParamCombo_.setVisible(false); dawSlotCombo_.setVisible(false);
        dawExposedIdEdit_.setVisible(false); applyDawBtn_.setVisible(false);
    }
    sectionDawBtn_.setBounds(area.removeFromBottom(22));
    area.removeFromBottom(6);

    if (vst3Section_ && vst3Section_->isVisible() && area.getHeight() > 140) {
        const int vH = std::min(std::max(140, area.getHeight() - 60), vst3Section_->desiredHeight());
        vst3Section_->setBounds(area.removeFromTop(vH));
        area.removeFromTop(6);
    }
    if (polyMatrix_ && polyMatrix_->isVisible() && area.getHeight() > 160) {
        const int pH = std::min(176, area.getHeight() - 70);
        polyMatrix_->setBounds(area.removeFromTop(pH));
        area.removeFromTop(6);
    }

    sectionMainBtn_.setBounds(area.removeFromTop(22));
    area.removeFromTop(4);
    viewport_.setVisible(mainExpanded_);
    if (mainExpanded_) {
        viewport_.setBounds(area);
        paramsContent_->layoutRows(paramRows_, feedRows_, subgraphRows_, std::max(80, area.getWidth() - 12));
    } else {
        viewport_.setBounds({});
    }
}

std::unique_ptr<juce::AccessibilityHandler> NodeInspectorComponent::createAccessibilityHandler()
{
    class NodeInspectorA11y final : public juce::AccessibilityHandler {
    public:
        explicit NodeInspectorA11y(NodeInspectorComponent& insp)
            : juce::AccessibilityHandler(insp, juce::AccessibilityRole::group), insp_(insp) {}
        juce::String getTitle() const override { return "Node & Module Inspector"; }
        juce::String getDescription() const override
        {
            return insp_.inspectedNodeId() == 0
                ? "Inspecting Patch Properties"
                : ("Inspecting Node #" + juce::String(insp_.inspectedNodeId()));
        }
    private:
        NodeInspectorComponent& insp_;
    };
    return std::make_unique<NodeInspectorA11y>(*this);
}

} // namespace plugit::editor
