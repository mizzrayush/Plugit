#include "plugit/editor/Vst3InspectorSection.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/nodes/Vst3HostNode.h"
#include "plugit/runtime/Vst3PluginScanner.h"
#include <algorithm>

namespace plugit::editor {

class Vst3InspectorSection::MatrixParamRow final : public juce::Component {
public:
    MatrixParamRow(uint32_t paramIdx,
                   const core::host::HostedParamDescriptor& desc,
                   float currentVal,
                   bool pinnedIn,
                   bool pinnedRoOut,
                   bool padlocked,
                   std::function<void(uint32_t, float)> onSliderChanged,
                   std::function<void(uint32_t)> onTogglePin,
                   std::function<void(uint32_t)> onToggleRoPin,
                   std::function<void(uint32_t)> onToggleLock,
                   std::function<void()> onBindUi)
        : paramIdx_(paramIdx)
        , isReadOnly_(desc.isReadOnly)
    {
        nameLbl_.setText(desc.name + (desc.isReadOnly ? " [RO]" : ""), juce::dontSendNotification);
        nameLbl_.setFont(juce::FontOptions(11.0f));
        nameLbl_.setColour(juce::Label::textColourId,
                           desc.isReadOnly ? theme::live(ThemeToken::MainAccent)
                                           : theme::live(ThemeToken::InterfaceText));
        addAndMakeVisible(nameLbl_);

        slider_.setRange(0.0, 1.0, 0.001);
        slider_.setValue(currentVal, juce::dontSendNotification);
        slider_.setSliderStyle(juce::Slider::LinearHorizontal);
        slider_.setTextBoxStyle(juce::Slider::NoTextBox, true, 0, 0);
        slider_.setEnabled(!desc.isReadOnly);
        slider_.onValueChange = [this, cb = std::move(onSliderChanged)]() {
            if (cb) cb(paramIdx_, static_cast<float>(slider_.getValue()));
        };
        addAndMakeVisible(slider_);

        auto styleToggleBtn = [](juce::TextButton& b, bool active, juce::Colour activeCol) {
            b.setToggleState(active, juce::dontSendNotification);
            b.setColour(juce::TextButton::buttonColourId, active ? activeCol : theme::live(ThemeToken::NodeBody));
            b.setColour(juce::TextButton::textColourOffId, active ? juce::Colours::white : theme::live(ThemeToken::SecondaryText));
        };

        if (desc.isReadOnly) {
            pinBtn_.setButtonText(pinnedRoOut ? "RO+" : "RO");
            pinBtn_.setTooltip("Expose read-only output CV pin on node");
            styleToggleBtn(pinBtn_, pinnedRoOut, juce::Colour(0xff0284c7u));
            pinBtn_.onClick = [this, cb = std::move(onToggleRoPin)]() {
                if (cb) cb(paramIdx_);
            };
        } else {
            pinBtn_.setButtonText(pinnedIn ? "Pin*" : "Pin");
            pinBtn_.setTooltip("Add/Remove CV parameter input pin on node");
            styleToggleBtn(pinBtn_, pinnedIn, juce::Colour(0xff0891b2u));
            pinBtn_.onClick = [this, cb = std::move(onTogglePin)]() {
                if (cb) cb(paramIdx_);
            };
        }
        addAndMakeVisible(pinBtn_);

        lockBtn_.setButtonText(padlocked ? "Lck" : "Unl");
        lockBtn_.setTooltip("Padlock: preserve value across preset/program switches");
        styleToggleBtn(lockBtn_, padlocked, juce::Colour(0xffd97706u));
        lockBtn_.onClick = [this, cb = std::move(onToggleLock)]() {
            if (cb) cb(paramIdx_);
        };
        addAndMakeVisible(lockBtn_);

        uiBtn_.setTooltip("Bind parameter to Front Panel widget");
        uiBtn_.onClick = std::move(onBindUi);
        addAndMakeVisible(uiBtn_);
    }

    void updateReadbackValue(float v)
    {
        if (isReadOnly_ && !slider_.isMouseButtonDown()) {
            slider_.setValue(std::clamp(v, 0.0f, 1.0f), juce::dontSendNotification);
        }
    }

    void resized() override
    {
        auto b = getLocalBounds().reduced(2, 1);
        uiBtn_.setBounds(b.removeFromRight(30));
        b.removeFromRight(2);
        lockBtn_.setBounds(b.removeFromRight(32));
        b.removeFromRight(2);
        pinBtn_.setBounds(b.removeFromRight(34));
        b.removeFromRight(4);
        nameLbl_.setBounds(b.removeFromLeft(std::max(64, b.getWidth() / 2)));
        slider_.setBounds(b);
    }

    uint32_t paramIdx_ = 0;
    bool isReadOnly_ = false;

private:
    juce::Label nameLbl_;
    juce::Slider slider_;
    juce::TextButton pinBtn_{"Pin"};
    juce::TextButton lockBtn_{"Unl"};
    juce::TextButton uiBtn_{"+UI"};
};

Vst3InspectorSection::Vst3InspectorSection(runtime::PlugitAudioProcessor& processor)
    : processor_(processor)
{
    headerLbl_.setFont(juce::FontOptions(11.5f, juce::Font::bold));
    headerLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
    addAndMakeVisible(headerLbl_);

    statusLbl_.setFont(juce::FontOptions(11.0f, juce::Font::bold));
    addAndMakeVisible(statusLbl_);

    metricsLbl_.setFont(juce::FontOptions(10.5f));
    metricsLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    addAndMakeVisible(metricsLbl_);

    openGuiBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff0e7490u));
    openGuiBtn_.onClick = [this]() {
        if (onRequestOpenGui && nodeId_ != 0) onRequestOpenGui(nodeId_);
    };
    addAndMakeVisible(openGuiBtn_);

    reloadBtn_.onClick = [this]() {
        auto* sup = processor_.vst3Supervisor();
        if (!sup || nodeId_ == 0) return;
        nodes::Vst3HostNode* vh = nullptr;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            if (auto* n = processor_.patchDocument().findNodeRecursive(nodeId_)) {
                vh = dynamic_cast<nodes::Vst3HostNode*>(n->processor.get());
            }
        }
        if (vh) {
            (void)sup->reloadNode(nodeId_, vh, processor_.currentSampleRateHz(), 64);
            rebuild();
            if (onMutated) onMutated();
        }
    };
    addAndMakeVisible(reloadBtn_);

    swapBtn_.onClick = [this]() { openSwapMenu(); };
    addAndMakeVisible(swapBtn_);

    auto styleLbl = [this](juce::Label& l) {
        l.setFont(juce::FontOptions(10.5f));
        l.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
        addAndMakeVisible(l);
    };
    styleLbl(progLbl_);
    styleLbl(tailLbl_);
    styleLbl(unusedLbl_);
    styleLbl(isolationLbl_);

    programCombo_.onChange = [this]() {
        const int sel = programCombo_.getSelectedId();
        if (sel <= 0 || nodeId_ == 0) return;
        auto* sup = processor_.vst3Supervisor();
        nodes::Vst3HostNode* vh = nullptr;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            if (auto* n = processor_.patchDocument().findNodeRecursive(nodeId_)) {
                vh = dynamic_cast<nodes::Vst3HostNode*>(n->processor.get());
            }
        }
        if (sup && vh && sup->setProgram(nodeId_, sel - 1, vh)) {
            rebuild();
            if (onMutated) onMutated();
        }
    };
    addAndMakeVisible(programCombo_);

    tailCombo_.addItem("Cut", 1);
    tailCombo_.addItem("Ring Out", 2);
    tailCombo_.onChange = [this]() {
        const auto mode = (tailCombo_.getSelectedId() == 1)
                              ? core::host::BypassTailMode::Cut
                              : core::host::BypassTailMode::RingOut;
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (auto* n = processor_.patchDocument().findNodeRecursive(nodeId_)) {
            if (auto* vh = dynamic_cast<nodes::Vst3HostNode*>(n->processor.get())) {
                vh->setBypassTailMode(mode);
            }
        }
    };
    addAndMakeVisible(tailCombo_);

    unusedOutCombo_.addItem("Silence", 1);
    unusedOutCombo_.addItem("Pass", 2);
    unusedOutCombo_.onChange = [this]() {
        const auto mode = (unusedOutCombo_.getSelectedId() == 2)
                              ? core::host::UnusedOutputMode::Pass
                              : core::host::UnusedOutputMode::Silence;
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (auto* n = processor_.patchDocument().findNodeRecursive(nodeId_)) {
            if (auto* vh = dynamic_cast<nodes::Vst3HostNode*>(n->processor.get())) {
                vh->setUnusedOutputMode(mode);
            }
        }
    };
    addAndMakeVisible(unusedOutCombo_);

    isolationCombo_.addItem("Isolated Process", 1);
    isolationCombo_.addItem("Shared Worker Pool", 2);
    isolationCombo_.onChange = [this]() {
        const auto mode = (isolationCombo_.getSelectedId() == 2)
                              ? core::host::WorkerIsolationMode::SharedWorkerPool
                              : core::host::WorkerIsolationMode::IsolatedPerPlugin;
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (auto* n = processor_.patchDocument().findNodeRecursive(nodeId_)) {
            if (auto* vh = dynamic_cast<nodes::Vst3HostNode*>(n->processor.get())) {
                vh->setWorkerIsolationMode(mode);
            }
        }
    };
    addAndMakeVisible(isolationCombo_);

    paramFilterEdit_.setTextToShowWhenEmpty("Filter hosted VST3 parameters...",
                                            theme::live(ThemeToken::SecondaryText).withAlpha(0.7f));
    paramFilterEdit_.onTextChange = [this]() { rebuild(); };
    addAndMakeVisible(paramFilterEdit_);

    matrixContent_ = std::make_unique<juce::Component>();
    matrixViewport_.setViewedComponent(matrixContent_.get(), false);
    matrixViewport_.setScrollBarsShown(true, false);
    addAndMakeVisible(matrixViewport_);

    startTimerHz(8);
}

Vst3InspectorSection::~Vst3InspectorSection()
{
    stopTimer();
}

void Vst3InspectorSection::setNodeId(uint64_t nodeId)
{
    if (nodeId_ == nodeId) return;
    nodeId_ = nodeId;
    rebuild();
}

void Vst3InspectorSection::rebuild()
{
    paramRows_.clear();
    matrixContent_->removeAllChildren();
    programCombo_.clear(juce::dontSendNotification);

    if (nodeId_ == 0) {
        desiredHeight_ = 0;
        return;
    }

    core::host::ScannedVst3Plugin meta;
    int curProg = 0;
    core::host::BypassTailMode tailMode = core::host::BypassTailMode::RingOut;
    core::host::UnusedOutputMode unusedMode = core::host::UnusedOutputMode::Silence;
    core::host::WorkerIsolationMode isoMode = core::host::WorkerIsolationMode::IsolatedPerPlugin;
    std::vector<uint32_t> pairedIn;
    std::vector<uint32_t> pairedRo;
    uint64_t lockMask = 0;
    std::vector<float> paramVals;

    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto* n = processor_.patchDocument().findNodeRecursive(nodeId_);
        const auto* vh = (n && n->processor) ? dynamic_cast<const nodes::Vst3HostNode*>(n->processor.get()) : nullptr;
        if (!vh) {
            desiredHeight_ = 0;
            return;
        }
        meta = vh->pluginMetadata();
        curProg = vh->currentProgramIndex();
        tailMode = vh->bypassTailMode();
        unusedMode = vh->unusedOutputMode();
        isoMode = vh->workerIsolationMode();
        pairedIn = vh->pairedInputParamIndices();
        pairedRo = vh->pairedReadOnlyParamIndices();
        lockMask = vh->padlockMask();
        for (const auto& hp : meta.parameters) {
            paramVals.push_back(vh->readParamValueSnapshot(hp.index));
        }
        headerLbl_.setText("VST3: " + vh->pluginDisplayName(), juce::dontSendNotification);
    }

    tailCombo_.setSelectedId(tailMode == core::host::BypassTailMode::Cut ? 1 : 2, juce::dontSendNotification);
    unusedOutCombo_.setSelectedId(unusedMode == core::host::UnusedOutputMode::Pass ? 2 : 1, juce::dontSendNotification);
    isolationCombo_.setSelectedId(isoMode == core::host::WorkerIsolationMode::SharedWorkerPool ? 2 : 1,
                                  juce::dontSendNotification);

    for (size_t i = 0; i < meta.programs.size(); ++i) {
        programCombo_.addItem(meta.programs[i].name.empty() ? ("Program " + juce::String(i + 1))
                                                            : juce::String(meta.programs[i].name),
                              static_cast<int>(i + 1));
    }
    if (!meta.programs.empty()) {
        programCombo_.setSelectedId(std::clamp(curProg + 1, 1, static_cast<int>(meta.programs.size())),
                                    juce::dontSendNotification);
    }

    const auto filterQ = paramFilterEdit_.getText().trim().toLowerCase();
    for (size_t i = 0; i < meta.parameters.size(); ++i) {
        const auto& hp = meta.parameters[i];
        if (filterQ.isNotEmpty() && !juce::String(hp.name).toLowerCase().contains(filterQ)) {
            continue;
        }
        const bool isPinnedIn = std::find(pairedIn.begin(), pairedIn.end(), hp.index) != pairedIn.end();
        const bool isPinnedRo = std::find(pairedRo.begin(), pairedRo.end(), hp.index) != pairedRo.end();
        const bool locked = (hp.index < 64u) && ((lockMask & (1ull << hp.index)) != 0ull);
        const float val = (i < paramVals.size()) ? paramVals[i] : hp.defaultNormalized;

        auto row = std::make_unique<MatrixParamRow>(
            hp.index, hp, val, isPinnedIn, isPinnedRo, locked,
            [this](uint32_t pIdx, float v) {
                std::lock_guard<std::mutex> lock(processor_.modelMutex());
                if (auto* n = processor_.patchDocument().findNodeRecursive(nodeId_)) {
                    if (auto* vh = dynamic_cast<nodes::Vst3HostNode*>(n->processor.get())) {
                        vh->setParameter(pIdx + 1u, v);
                    }
                }
            },
            [this](uint32_t pIdx) { toggleInputPin(pIdx); },
            [this](uint32_t pIdx) { toggleReadOnlyPin(pIdx); },
            [this](uint32_t pIdx) { togglePadlock(pIdx); },
            [this, pIdx = hp.index, pname = hp.name, val]() {
                if (onBindParamToUi) onBindParamToUi(pIdx, pname, val);
            });
        matrixContent_->addAndMakeVisible(*row);
        paramRows_.push_back(std::move(row));
    }

    const int matrixH = std::clamp(static_cast<int>(paramRows_.size()) * 26 + 8, 56, 220);
    desiredHeight_ = 228 + matrixH;
    updateLiveTelemetryLabels();
    resized();
}

void Vst3InspectorSection::toggleInputPin(uint32_t pluginParamIdx)
{
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (auto* n = processor_.patchDocument().findNodeRecursive(nodeId_)) {
            if (auto* vh = dynamic_cast<nodes::Vst3HostNode*>(n->processor.get())) {
                auto pins = vh->pairedInputParamIndices();
                auto it = std::find(pins.begin(), pins.end(), pluginParamIdx);
                if (it != pins.end()) pins.erase(it);
                else pins.push_back(pluginParamIdx);
                vh->setPairedInputParamIndices(pins);
            }
        }
    }
    processor_.recompileGraph();
    rebuild();
    if (onMutated) onMutated();
}

void Vst3InspectorSection::toggleReadOnlyPin(uint32_t pluginParamIdx)
{
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (auto* n = processor_.patchDocument().findNodeRecursive(nodeId_)) {
            if (auto* vh = dynamic_cast<nodes::Vst3HostNode*>(n->processor.get())) {
                auto pins = vh->pairedReadOnlyParamIndices();
                auto it = std::find(pins.begin(), pins.end(), pluginParamIdx);
                if (it != pins.end()) pins.erase(it);
                else pins.push_back(pluginParamIdx);
                vh->setPairedReadOnlyParamIndices(pins);
            }
        }
    }
    processor_.recompileGraph();
    rebuild();
    if (onMutated) onMutated();
}

void Vst3InspectorSection::togglePadlock(uint32_t pluginParamIdx)
{
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (auto* n = processor_.patchDocument().findNodeRecursive(nodeId_)) {
            if (auto* vh = dynamic_cast<nodes::Vst3HostNode*>(n->processor.get())) {
                const bool next = !vh->isParamPadlocked(pluginParamIdx);
                vh->setParamPadlocked(pluginParamIdx, next);
                const std::string key = "vst3_p" + std::to_string(pluginParamIdx);
                auto it = std::find(n->lockedParams.begin(), n->lockedParams.end(), key);
                if (next && it == n->lockedParams.end()) n->lockedParams.push_back(key);
                else if (!next && it != n->lockedParams.end()) n->lockedParams.erase(it);
            }
        }
    }
    rebuild();
    if (onMutated) onMutated();
}

void Vst3InspectorSection::openSwapMenu()
{
    juce::PopupMenu menu;
    std::vector<core::host::ScannedVst3Plugin> plugins;
    if (auto* scanner = processor_.vst3Scanner()) {
        plugins = scanner->catalogSnapshot().plugins;
    }
    for (size_t i = 0; i < plugins.size(); ++i) {
        menu.addItem(static_cast<int>(i + 1), plugins[i].name + " (" + plugins[i].manufacturer + ")");
    }
    if (!plugins.empty()) menu.addSeparator();
    menu.addItem(10000, "Browse .vst3 File...");

    juce::Component::SafePointer<Vst3InspectorSection> safeThis(this);
    menu.showMenuAsync(juce::PopupMenu::Options(), [safeThis, plugins](int res) {
        if (!safeThis || res <= 0) return;
        if (res == 10000) {
            safeThis->fileChooser_ = std::make_unique<juce::FileChooser>(
                "Select VST3 Plugin Bundle", juce::File("C:\\Program Files\\Common Files\\VST3"), "*.vst3");
            safeThis->fileChooser_->launchAsync(
                juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                    | juce::FileBrowserComponent::canSelectDirectories,
                [safeThis](const juce::FileChooser& fc) {
                    if (!safeThis) return;
                    const auto f = fc.getResult();
                    if (!f.exists()) return;
                    auto* sup = safeThis->processor_.vst3Supervisor();
                    nodes::Vst3HostNode* vh = nullptr;
                    {
                        std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                        if (auto* n = safeThis->processor_.patchDocument().findNodeRecursive(safeThis->nodeId_)) {
                            vh = dynamic_cast<nodes::Vst3HostNode*>(n->processor.get());
                        }
                    }
                    if (sup && vh) {
                        (void)sup->attachAndLoadNode(
                            safeThis->nodeId_, vh, f.getFullPathName().toStdString(),
                            safeThis->processor_.currentSampleRateHz(), 64);
                        safeThis->processor_.recompileGraph();
                        safeThis->rebuild();
                        if (safeThis->onMutated) safeThis->onMutated();
                    }
                });
            return;
        }
        const size_t idx = static_cast<size_t>(res - 1);
        if (idx < plugins.size()) {
            auto* sup = safeThis->processor_.vst3Supervisor();
            nodes::Vst3HostNode* vh = nullptr;
            {
                std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                if (auto* n = safeThis->processor_.patchDocument().findNodeRecursive(safeThis->nodeId_)) {
                    vh = dynamic_cast<nodes::Vst3HostNode*>(n->processor.get());
                }
            }
            if (sup && vh) {
                (void)sup->attachAndLoadNode(
                    safeThis->nodeId_, vh, plugins[idx].filePath,
                    safeThis->processor_.currentSampleRateHz(), 64);
                safeThis->processor_.recompileGraph();
                safeThis->rebuild();
                if (safeThis->onMutated) safeThis->onMutated();
            }
        }
    });
}

void Vst3InspectorSection::updateLiveTelemetryLabels()
{
    auto* sup = processor_.vst3Supervisor();
    if (!sup || nodeId_ == 0) return;

    const auto info = sup->getSessionInfo(nodeId_);
    juce::String st = "Unloaded";
    juce::Colour stCol = theme::live(ThemeToken::SecondaryText);
    switch (info.status) {
    case runtime::HostedSessionStatus::Online:
        st = "Online (PID " + juce::String(info.workerPid) + ")";
        stCol = juce::Colour(0xff10b981u);
        break;
    case runtime::HostedSessionStatus::HangDetected:
        st = "Hang Isolated";
        stCol = juce::Colour(0xfff59e0bu);
        break;
    case runtime::HostedSessionStatus::Crashed:
        st = "Crash Isolated";
        stCol = juce::Colour(0xffef4444u);
        break;
    case runtime::HostedSessionStatus::Recovering:
        st = "Recovering...";
        stCol = juce::Colour(0xff38bdf8u);
        break;
    case runtime::HostedSessionStatus::Booting:
        st = "Booting Worker";
        stCol = juce::Colour(0xff38bdf8u);
        break;
    case runtime::HostedSessionStatus::Error:
        st = "Error: " + juce::String(info.lastError).substring(0, 32);
        stCol = juce::Colour(0xffef4444u);
        break;
    case runtime::HostedSessionStatus::Unloaded:
        break;
    }
    statusLbl_.setText(st, juce::dontSendNotification);
    statusLbl_.setColour(juce::Label::textColourId, stCol);
    metricsLbl_.setText(
        "IPC " + juce::String(info.lastRoundTripUs) + " us | CPU "
            + juce::String(info.cpuPercent, 1) + "% | PDC "
            + juce::String(info.latencySamples) + " smp",
        juce::dontSendNotification);

    std::lock_guard<std::mutex> lock(processor_.modelMutex());
    if (const auto* n = processor_.patchDocument().findNodeRecursive(nodeId_)) {
        if (const auto* vh = dynamic_cast<const nodes::Vst3HostNode*>(n->processor.get())) {
            for (auto& r : paramRows_) {
                if (r->isReadOnly_) r->updateReadbackValue(vh->readParamValueSnapshot(r->paramIdx_));
            }
        }
    }
}

void Vst3InspectorSection::timerCallback()
{
    if (isVisible() && nodeId_ != 0) updateLiveTelemetryLabels();
}

void Vst3InspectorSection::paint(juce::Graphics& g)
{
    g.setColour(theme::live(ThemeToken::Background).withAlpha(0.65f));
    g.fillRoundedRectangle(getLocalBounds().toFloat(), 6.0f);
    g.setColour(theme::live(ThemeToken::Borders));
    g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(0.5f), 6.0f, 1.0f);
}

void Vst3InspectorSection::resized()
{
    auto b = getLocalBounds().reduced(6);
    headerLbl_.setBounds(b.removeFromTop(18));
    statusLbl_.setBounds(b.removeFromTop(16));
    metricsLbl_.setBounds(b.removeFromTop(16));
    b.removeFromTop(4);

    auto actions = b.removeFromTop(24);
    const int bw = (actions.getWidth() - 8) / 3;
    openGuiBtn_.setBounds(actions.removeFromLeft(bw)); actions.removeFromLeft(4);
    reloadBtn_.setBounds(actions.removeFromLeft(bw)); actions.removeFromLeft(4);
    swapBtn_.setBounds(actions);
    b.removeFromTop(6);

    auto placeComboRow = [&b](juce::Label& l, juce::ComboBox& c) {
        auto r = b.removeFromTop(22);
        l.setBounds(r.removeFromLeft(84));
        c.setBounds(r);
        b.removeFromTop(4);
    };
    placeComboRow(progLbl_, programCombo_);
    placeComboRow(tailLbl_, tailCombo_);
    placeComboRow(unusedLbl_, unusedOutCombo_);
    placeComboRow(isolationLbl_, isolationCombo_);

    paramFilterEdit_.setBounds(b.removeFromTop(22));
    b.removeFromTop(4);
    matrixViewport_.setBounds(b);

    const int contentW = std::max(80, b.getWidth() - 14);
    int y = 2;
    for (auto& row : paramRows_) {
        row->setBounds(2, y, contentW, 24);
        y += 26;
    }
    matrixContent_->setSize(contentW, std::max(40, y));
}

} // namespace plugit::editor
