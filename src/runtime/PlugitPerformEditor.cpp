#include "plugit/runtime/PlugitPerformEditor.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/UserPresetStore.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <fstream>
#include <sstream>

namespace plugit::runtime {
namespace {

std::filesystem::path g_testUiStateOverride;

void setA11y(juce::Component& c, const juce::String& title, const juce::String& desc)
{
    c.setTitle(title);
    c.setDescription(desc);
    c.setWantsKeyboardFocus(true);
}

} // namespace

void PlugitPerformEditor::setUiStatePathOverrideForTests(std::filesystem::path p)
{
    g_testUiStateOverride = std::move(p);
}

std::filesystem::path PlugitPerformEditor::defaultUiStateFilePath(const PlugitAudioProcessor& proc)
{
    if (!g_testUiStateOverride.empty())
        return g_testUiStateOverride;
    const auto& cfg = proc.runtimeConfig();
    const auto presetDir = UserPresetStore::defaultPresetDirectory(
        cfg.companyName.isNotEmpty() ? cfg.companyName.toStdString() : std::string("Plugit"),
        cfg.pluginName.isNotEmpty() ? cfg.pluginName.toStdString() : std::string("PlugitPlugin"));
    return presetDir.parent_path() / "ui_state.json";
}

PlugitPerformEditor::PlugitPerformEditor(PlugitAudioProcessor& processor)
    : AudioProcessorEditor(&processor)
    , processor_(processor)
    , performView_(processor)
    , uiStatePath_(defaultUiStateFilePath(processor))
{
    auto styleBtn = [this](juce::TextButton& b, const juce::String& title, const juce::String& desc) {
        b.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff1e293bu));
        b.setColour(juce::TextButton::textColourOffId, juce::Colour(0xffe2e8f0u));
        setA11y(b, title, desc);
        addAndMakeVisible(b);
    };

    styleBtn(prevPresetBtn_, "Previous Preset", "Load previous Factory or User preset");
    styleBtn(presetNameBtn_, "Preset Browser", "Open Factory and User preset browser");
    styleBtn(nextPresetBtn_, "Next Preset", "Load next Factory or User preset");
    styleBtn(abToggleBtn_, "A/B Compare", "Toggle between Compare Slot A and Slot B");
    styleBtn(abCopyBtn_, "Copy Compare Slot", "Copy current A/B state into the other slot");
    styleBtn(undoBtn_, "Undo Parameter", "Undo last Perform parameter change");
    styleBtn(redoBtn_, "Redo Parameter", "Redo last undone Perform parameter change");

    prevPresetBtn_.onClick = [this]() {
        (void)processor_.stepUnifiedPreset(-1);
        performView_.refreshUiNow();
        syncToolbarLabels();
    };
    nextPresetBtn_.onClick = [this]() {
        (void)processor_.stepUnifiedPreset(+1);
        performView_.refreshUiNow();
        syncToolbarLabels();
    };
    presetNameBtn_.onClick = [this]() { performView_.openBrowsePresetsModal(); };

    abToggleBtn_.onClick = [this]() {
        processor_.toggleABCompare();
        performView_.refreshUiNow();
        syncToolbarLabels();
    };
    abCopyBtn_.onClick = [this]() {
        processor_.copyActiveCompareToOther();
        syncToolbarLabels();
    };
    undoBtn_.onClick = [this]() {
        (void)processor_.undoRuntimeParam();
        performView_.refreshUiNow();
        syncToolbarLabels();
    };
    redoBtn_.onClick = [this]() {
        (void)processor_.redoRuntimeParam();
        performView_.refreshUiNow();
        syncToolbarLabels();
    };

    hqBox_.addItem("HQ 1x", 1);
    hqBox_.addItem("HQ 2x", 2);
    hqBox_.addItem("HQ 4x", 4);
    hqBox_.addItem("HQ 8x", 8);
    hqBox_.setSelectedId(PlugitAudioProcessor::clampOversampleFactor(processor_.realtimeOversampling()),
                       juce::dontSendNotification);
    setA11y(hqBox_, "HQ Oversampling", "Select global graph oversampling factor (1x to 8x)");
    hqBox_.onChange = [this]() {
        const int f = hqBox_.getSelectedId();
        if (f >= 1)
            processor_.setRealtimeOversampling(f);
    };
    const bool showHq = processor_.runtimeConfig().exposeHqOversamplingHeader
                     || processor_.runtimeConfig().useStudio128Slots;
    addChildComponent(hqBox_);
    if (showHq)
        hqBox_.setVisible(true);

    scaleBox_.addItem("75%", 75);
    scaleBox_.addItem("100%", 100);
    scaleBox_.addItem("125%", 125);
    scaleBox_.addItem("150%", 150);
    scaleBox_.addItem("200%", 200);
    scaleBox_.setSelectedId(100, juce::dontSendNotification);
    setA11y(scaleBox_, "UI Scale", "Select plugin editor scale factor");
    scaleBox_.onChange = [this]() {
        const int id = scaleBox_.getSelectedId();
        if (id >= 75)
            (void)setUiScalePercent(id);
    };
    addAndMakeVisible(scaleBox_);

    addAndMakeVisible(performView_);
    if (processor_.runtimeConfig().licensingUi.enabled) {
        licenseOverlay_ = std::make_unique<LicenseOverlayComponent>(processor_);
        licenseOverlay_->onDismiss = [this]() { showLicenseOverlay(false); };
        licenseOverlay_->onStateChanged = [this]() {
            if (licenseOverlay_)
                licenseBadgeBtn_.setButtonText(licenseOverlay_->badgeText());
        };
        licenseBadgeBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff334155u));
        licenseBadgeBtn_.setColour(juce::TextButton::textColourOffId, juce::Colour(0xfffde68au));
        licenseBadgeBtn_.setButtonText(licenseOverlay_->badgeText());
        licenseBadgeBtn_.onClick = [this]() { showLicenseOverlay(true); };
        setA11y(licenseBadgeBtn_, "License Status", "Open license activation or trial dialog");
        addAndMakeVisible(licenseBadgeBtn_);
        addChildComponent(*licenseOverlay_);
        if (!licenseOverlay_->isAuthorized() && !licenseOverlay_->isTrialActive())
            licenseOverlay_->setVisible(true);
    }
    setResizable(true, true);
    setResizeLimits(640, 380, 3840, 2160);
    setSize(940, 548);
    (void)loadUiState();
    uiStateLoaded_ = true;
    syncToolbarLabels();
    startTimerHz(10);
}

PlugitPerformEditor::~PlugitPerformEditor()
{
    stopTimer();
    saveUiState();
}

void PlugitPerformEditor::setUiStateFilePath(std::filesystem::path p)
{
    uiStatePath_ = std::move(p);
}

void PlugitPerformEditor::selectHqOversamplingForTest(int factor)
{
    const int c = PlugitAudioProcessor::clampOversampleFactor(factor);
    hqBox_.setSelectedId(c, juce::sendNotificationSync);
}

bool PlugitPerformEditor::setUiScalePercent(int pct)
{
    static constexpr int kAllowed[] = {75, 100, 125, 150, 200};
    int chosen = 100;
    int bestDiff = 10000;
    for (int v : kAllowed) {
        const int d = std::abs(v - pct);
        if (d < bestDiff) {
            bestDiff = d;
            chosen = v;
        }
    }
    uiScalePct_ = chosen;
    scaleBox_.setSelectedId(chosen, juce::dontSendNotification);
    setScaleFactor(static_cast<float>(chosen) / 100.0f);
    if (uiStateLoaded_)
        saveUiState();
    return true;
}

void PlugitPerformEditor::saveUiState() const
{
    if (uiStatePath_.empty())
        return;
    std::error_code ec;
    std::filesystem::create_directories(uiStatePath_.parent_path(), ec);
    if (ec)
        return;

    const nlohmann::json j = {
        {"scalePct", uiScalePct_},
        {"width", std::clamp(getWidth(), 640, 3840)},
        {"height", std::clamp(getHeight(), 380, 2160)},
    };
    std::ofstream ofs(uiStatePath_, std::ios::binary | std::ios::trunc);
    if (ofs)
        ofs << j.dump(2);
}

bool PlugitPerformEditor::loadUiState()
{
    if (uiStatePath_.empty())
        return false;
    std::ifstream ifs(uiStatePath_, std::ios::binary);
    if (!ifs)
        return false;
    try {
        std::ostringstream ss;
        ss << ifs.rdbuf();
        const auto j = nlohmann::json::parse(ss.str());
        if (!j.is_object())
            return false;
        const int pct = j.value("scalePct", 100);
        const int w = std::clamp(j.value("width", 940), 640, 3840);
        const int h = std::clamp(j.value("height", 548), 380, 2160);
        const bool wasLoaded = uiStateLoaded_;
        uiStateLoaded_ = false;
        setUiScalePercent(pct);
        setSize(w, h);
        uiStateLoaded_ = wasLoaded;
        return true;
    } catch (...) {
        return false;
    }
}

void PlugitPerformEditor::showLicenseOverlay(bool visible)
{
    if (!licenseOverlay_)
        return;
    licenseOverlay_->refreshState();
    licenseOverlay_->setVisible(visible);
    if (visible) {
        licenseOverlay_->setBounds(getLocalBounds());
        licenseOverlay_->toFront(true);
    }
}

void PlugitPerformEditor::timerCallback()
{
    syncToolbarLabels();
    if (uiStateDirty_) {
        uiStateDirty_ = false;
        saveUiState();
    }
}

void PlugitPerformEditor::syncToolbarLabels()
{
    std::string pName = processor_.activeFactoryPresetName();
    if (pName.empty()) {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        pName = processor_.patchDocument().scene().activeDevicePresetName;
    }
    if (pName.empty())
        pName = "Presets";
    if (processor_.midiLearnArmedSlot() >= 0)
        pName += " [MIDI LEARN]";
    presetNameBtn_.setButtonText(juce::String(pName));

    const int slot = processor_.activeCompareSlot();
    abToggleBtn_.setButtonText(slot == 0 ? "A" : "B");
    abCopyBtn_.setButtonText(slot == 0 ? "A->B" : "B->A");
    undoBtn_.setEnabled(processor_.paramUndoStack().canUndo());
    redoBtn_.setEnabled(processor_.paramUndoStack().canRedo());
    const int osCur = PlugitAudioProcessor::clampOversampleFactor(processor_.realtimeOversampling());
    if (hqBox_.getSelectedId() != osCur)
        hqBox_.setSelectedId(osCur, juce::dontSendNotification);
}

void PlugitPerformEditor::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xff12151c));
    auto bar = getLocalBounds().removeFromTop(kToolbarHeightPx).toFloat();
    g.setColour(juce::Colour(0xff0b101b));
    g.fillRect(bar);
    g.setColour(juce::Colour(0xff1e293bu));
    g.drawHorizontalLine(kToolbarHeightPx - 1, 0.0f, bar.getRight());
}

void PlugitPerformEditor::resized()
{
    auto area = getLocalBounds();
    auto bar = area.removeFromTop(kToolbarHeightPx).reduced(6, 3);
    prevPresetBtn_.setBounds(bar.removeFromLeft(24));
    bar.removeFromLeft(2);
    presetNameBtn_.setBounds(bar.removeFromLeft(std::min(190, std::max(80, bar.getWidth() - 280))));
    bar.removeFromLeft(2);
    nextPresetBtn_.setBounds(bar.removeFromLeft(24));
    bar.removeFromLeft(10);

    abToggleBtn_.setBounds(bar.removeFromLeft(28));
    bar.removeFromLeft(2);
    abCopyBtn_.setBounds(bar.removeFromLeft(44));
    bar.removeFromLeft(8);

    undoBtn_.setBounds(bar.removeFromLeft(44));
    bar.removeFromLeft(2);
    redoBtn_.setBounds(bar.removeFromLeft(44));

    scaleBox_.setBounds(bar.removeFromRight(76));
    if (hqBox_.isVisible()) {
        bar.removeFromRight(6);
        hqBox_.setBounds(bar.removeFromRight(76));
    }
    if (licenseBadgeBtn_.isVisible()) {
        bar.removeFromRight(6);
        licenseBadgeBtn_.setBounds(bar.removeFromRight(82));
    }
    performView_.setBounds(area);
    if (licenseOverlay_)
        licenseOverlay_->setBounds(getLocalBounds());

    if (uiStateLoaded_)
        uiStateDirty_ = true;
}

void PlugitPerformEditor::visibilityChanged()
{
    if (isShowing() && getPeer() != nullptr)
        performView_.grabKeyboardFocus();
}

bool PlugitPerformEditor::keyPressed(const juce::KeyPress& key)
{
    if (dynamic_cast<juce::TextEditor*>(juce::Component::getCurrentlyFocusedComponent()) != nullptr)
        return false;
    return performView_.keyPressed(key);
}

bool PlugitPerformEditor::keyStateChanged(bool isKeyDown)
{
    if (dynamic_cast<juce::TextEditor*>(juce::Component::getCurrentlyFocusedComponent()) != nullptr)
        return false;
    return performView_.keyStateChanged(isKeyDown);
}

} // namespace plugit::runtime
