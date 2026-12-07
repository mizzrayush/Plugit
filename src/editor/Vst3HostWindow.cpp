#include "plugit/editor/Vst3HostWindow.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/editor/WindowScaleUtils.h"
#include "plugit/nodes/Vst3HostNode.h"
#include <algorithm>

namespace plugit::editor {

Vst3HostContentComponent::Vst3HostContentComponent(runtime::PlugitAudioProcessor& processor, uint64_t nodeId)
    : processor_(processor), nodeId_(nodeId)
{
    titleLabel_.setFont(juce::FontOptions(13.0f, juce::Font::bold));
    titleLabel_.setColour(juce::Label::textColourId, theme::live(ThemeToken::InterfaceText));
    addAndMakeVisible(titleLabel_);

    statusBadge_.setFont(juce::FontOptions(11.0f, juce::Font::bold));
    statusBadge_.setJustificationType(juce::Justification::centred);
    addAndMakeVisible(statusBadge_);

    telemetryLabel_.setFont(juce::FontOptions(11.0f));
    telemetryLabel_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    addAndMakeVisible(telemetryLabel_);

    programCombo_.setTextWhenNothingSelected("Program...");
    programCombo_.onChange = [this]() {
        const int sel = programCombo_.getSelectedId();
        if (sel <= 0) return;
        const int progIdx = sel - 1;
        auto* sup = processor_.vst3Supervisor();
        if (!sup) return;
        nodes::Vst3HostNode* vh = nullptr;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            if (auto* n = processor_.patchDocument().findNodeRecursive(nodeId_)) {
                vh = dynamic_cast<nodes::Vst3HostNode*>(n->processor.get());
            }
        }
        if (vh && sup->setProgram(nodeId_, progIdx, vh)) {
            if (onMutated) onMutated();
        }
    };
    addAndMakeVisible(programCombo_);

    reloadBtn_.onClick = [this]() {
        auto* sup = processor_.vst3Supervisor();
        if (!sup) return;
        nodes::Vst3HostNode* vh = nullptr;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            if (auto* n = processor_.patchDocument().findNodeRecursive(nodeId_)) {
                vh = dynamic_cast<nodes::Vst3HostNode*>(n->processor.get());
            }
        }
        if (vh) {
            (void)sup->reloadNode(nodeId_, vh, processor_.currentSampleRateHz(), 64);
            attachHostedEditor();
            refreshTelemetryAndPrograms();
        }
    };
    addAndMakeVisible(reloadBtn_);

    reopenBtn_.onClick = [this]() { attachHostedEditor(); };
    addAndMakeVisible(reopenBtn_);

    addAndMakeVisible(nativeHostContainer_);
    setSize(820, 560);
    refreshTelemetryAndPrograms();
    startTimerHz(10);
}

Vst3HostContentComponent::~Vst3HostContentComponent()
{
    stopTimer();
    detachHostedEditor();
}

void Vst3HostContentComponent::attachHostedEditor()
{
    auto* sup = processor_.vst3Supervisor();
    if (!sup) return;

    uint64_t hwndVal = 0;
    if (auto* peer = nativeHostContainer_.getPeer()) {
        hwndVal = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(peer->getNativeHandle()));
    } else if (auto* topPeer = getPeer()) {
        hwndVal = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(topPeer->getNativeHandle()));
    }

    if (sup->openNativeEditor(nodeId_, hwndVal)) {
        editorAttachRequested_ = true;
        const auto info = sup->getSessionInfo(nodeId_);
        if (info.editorWidth >= 200 && info.editorHeight >= 140) {
            const int targetW = std::clamp(static_cast<int>(info.editorWidth), 480, 1600);
            const int targetH = std::clamp(static_cast<int>(info.editorHeight) + 46, 300, 1100);
            if (getWidth() < targetW || getHeight() < targetH) {
                setSize(targetW, targetH);
            }
        }
        if (nativeHostContainer_.getWidth() > 0 && nativeHostContainer_.getHeight() > 0) {
            (void)sup->resizeNativeEditor(nodeId_,
                                          static_cast<uint32_t>(nativeHostContainer_.getWidth()),
                                          static_cast<uint32_t>(nativeHostContainer_.getHeight()));
        }
    }
}

void Vst3HostContentComponent::detachHostedEditor()
{
    if (editorAttachRequested_) {
        if (auto* sup = processor_.vst3Supervisor()) {
            (void)sup->closeNativeEditor(nodeId_);
        }
        editorAttachRequested_ = false;
    }
}

void Vst3HostContentComponent::refreshTelemetryAndPrograms()
{
    auto* sup = processor_.vst3Supervisor();
    std::string dispName = "Sandboxed VST3";
    int curProg = 0;
    std::vector<core::host::HostedProgramInfo> programs;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (const auto* n = processor_.patchDocument().findNodeRecursive(nodeId_)) {
            if (const auto* vh = dynamic_cast<const nodes::Vst3HostNode*>(n->processor.get())) {
                dispName = vh->pluginDisplayName();
                curProg = vh->currentProgramIndex();
                programs = vh->pluginMetadata().programs;
            }
        }
    }
    titleLabel_.setText(dispName, juce::dontSendNotification);

    if (programCombo_.getNumItems() != static_cast<int>(programs.size())) {
        programCombo_.clear(juce::dontSendNotification);
        for (size_t i = 0; i < programs.size(); ++i) {
            programCombo_.addItem(programs[i].name.empty() ? ("Program " + juce::String(i + 1))
                                                           : juce::String(programs[i].name),
                                  static_cast<int>(i + 1));
        }
        if (!programs.empty()) {
            programCombo_.setSelectedId(std::clamp(curProg + 1, 1, static_cast<int>(programs.size())),
                                        juce::dontSendNotification);
        }
    }

    if (!sup) {
        statusBadge_.setText("NO SANDBOX", juce::dontSendNotification);
        return;
    }

    const auto info = sup->getSessionInfo(nodeId_);
    juce::String badgeText = "UNLOADED";
    juce::Colour badgeCol(0xff64748bu);
    switch (info.status) {
    case runtime::HostedSessionStatus::Online:
        badgeText = "SANDBOX PID " + juce::String(info.workerPid);
        badgeCol = juce::Colour(0xff10b981u);
        break;
    case runtime::HostedSessionStatus::HangDetected:
        badgeText = "HANG ISOLATED";
        badgeCol = juce::Colour(0xfff59e0bu);
        break;
    case runtime::HostedSessionStatus::Crashed:
        badgeText = "CRASH ISOLATED";
        badgeCol = juce::Colour(0xffef4444u);
        break;
    case runtime::HostedSessionStatus::Recovering:
        badgeText = "RECOVERING...";
        badgeCol = juce::Colour(0xff38bdf8u);
        break;
    case runtime::HostedSessionStatus::Booting:
        badgeText = "BOOTING";
        badgeCol = juce::Colour(0xff38bdf8u);
        break;
    case runtime::HostedSessionStatus::Error:
        badgeText = "ERROR";
        badgeCol = juce::Colour(0xffef4444u);
        break;
    case runtime::HostedSessionStatus::Unloaded:
        break;
    }
    statusBadge_.setText(badgeText, juce::dontSendNotification);
    statusBadge_.setColour(juce::Label::textColourId, badgeCol);

    telemetryLabel_.setText(
        "IPC " + juce::String(info.lastRoundTripUs) + " us | CPU "
            + juce::String(info.cpuPercent, 1) + "% | PDC "
            + juce::String(info.latencySamples) + " smp",
        juce::dontSendNotification);
}

void Vst3HostContentComponent::timerCallback()
{
    refreshTelemetryAndPrograms();
}

void Vst3HostContentComponent::paint(juce::Graphics& g)
{
    g.fillAll(theme::live(ThemeToken::Background));
    auto bar = getLocalBounds().removeFromTop(40);
    g.setColour(theme::live(ThemeToken::Chrome));
    g.fillRect(bar);
    g.setColour(theme::live(ThemeToken::Borders));
    g.drawHorizontalLine(40, 0.0f, static_cast<float>(getWidth()));

    if (!editorAttachRequested_) {
        g.setColour(theme::live(ThemeToken::SecondaryText));
        g.setFont(12.5f);
        g.drawText("Native VST3 child editor viewport (PlugitHostWorker Sandbox)",
                   nativeHostContainer_.getBounds(), juce::Justification::centred, true);
    }
}

void Vst3HostContentComponent::resized()
{
    auto area = getLocalBounds();
    auto bar = area.removeFromTop(40).reduced(8, 6);
    titleLabel_.setBounds(bar.removeFromLeft(160));
    bar.removeFromLeft(6);
    statusBadge_.setBounds(bar.removeFromLeft(130));
    bar.removeFromLeft(6);
    telemetryLabel_.setBounds(bar.removeFromLeft(185));

    reopenBtn_.setBounds(bar.removeFromRight(92));
    bar.removeFromRight(6);
    reloadBtn_.setBounds(bar.removeFromRight(98));
    bar.removeFromRight(6);
    programCombo_.setBounds(bar.removeFromRight(std::min(150, std::max(80, bar.getWidth()))));

    nativeHostContainer_.setBounds(area);
    if (editorAttachRequested_ && area.getWidth() > 0 && area.getHeight() > 0) {
        if (auto* sup = processor_.vst3Supervisor()) {
            (void)sup->resizeNativeEditor(nodeId_,
                                          static_cast<uint32_t>(area.getWidth()),
                                          static_cast<uint32_t>(area.getHeight()));
        }
    }
}

void Vst3HostContentComponent::parentHierarchyChanged()
{
    if (isShowing() && getPeer() != nullptr && !editorAttachRequested_) {
        attachHostedEditor();
    }
}

Vst3HostWindow::Vst3HostWindow(runtime::PlugitAudioProcessor& processor,
                               uint64_t nodeId,
                               const juce::String& title)
    : DocumentWindow(title.isNotEmpty() ? title : "VST3 Sandbox Host",
                     theme::live(ThemeToken::Background),
                     DocumentWindow::closeButton | DocumentWindow::minimiseButton | DocumentWindow::maximiseButton)
    , nodeId_(nodeId)
{
    setUsingNativeTitleBar(true);
    setResizable(true, false);
    auto* comp = new Vst3HostContentComponent(processor, nodeId);
    content_ = comp;
    setContentOwned(comp, true);
    centreWithSize(820, 560);
    setVisible(true);
}

Vst3HostWindow::~Vst3HostWindow()
{
    clearContentComponent();
    content_ = nullptr;
}

void Vst3HostWindow::closeButtonPressed()
{
    if (content_) content_->detachHostedEditor();
    setVisible(false);
    if (onClosed) onClosed(nodeId_);
}

void Vst3HostWindow::resized()
{
    juce::DocumentWindow::resized();
    applyScaledDocumentWindowContent(*this, uiScale_);
}

void Vst3HostWindow::applyScale(float scale)
{
    uiScale_ = std::clamp(scale, 0.90f, 2.0f);
    applyScaledDocumentWindowContent(*this, uiScale_);
}

} // namespace plugit::editor
