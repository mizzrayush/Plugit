#include "plugit/editor/AssistDrawerComponent.h"
#include "plugit/editor/StudioAccessibility.h"
#include "plugit/model/PatchValidator.h"
#include <algorithm>

namespace plugit::editor {

class AssistDrawerComponent::HistoryListPanel final : public juce::Component {
public:
    explicit HistoryListPanel(AssistDrawerComponent& o) : owner_(o) {}

    void paint(juce::Graphics& g) override
    {
        g.fillAll(theme::live(ThemeToken::Chrome));
        if (owner_.history_.empty()) {
            const auto box = getLocalBounds().reduced(8, 12).withHeight(132).toFloat();
            g.setColour(theme::live(ThemeToken::Surfaces));
            g.fillRoundedRectangle(box, 8.0f);
            g.setColour(theme::live(ThemeToken::Borders));
            g.drawRoundedRectangle(box, 8.0f, 1.0f);
            g.setColour(theme::live(ThemeToken::InterfaceText));
            g.setFont(juce::FontOptions(12.0f, juce::Font::bold));
            g.drawText("Offline-First Patch & UI Assistant", box.reduced(10.0f).withHeight(20.0f), juce::Justification::centredLeft);
            g.setColour(theme::live(ThemeToken::SecondaryText));
            g.setFont(11.0f);
            g.drawFittedText(
                "Try:\n- \"Build a warm tape lo-fi keys synth with deep emerald hardware panel\"\n"
                "- \"Create a dub echo stereo FX chain\"\n"
                "- \"Restyle this open project\"",
                box.reduced(10.0f).withTrimmedTop(24.0f).toNearestInt(),
                juce::Justification::topLeft, 5);
            return;
        }

        int y = 6;
        const int w = getWidth() - 12;
        for (size_t i = 0; i < owner_.history_.size(); ++i) {
            const auto& turn = owner_.history_[i];
            const bool isInvalid = !turn.appliedToDocument && !turn.validation.valid
                && turn.summaryMarkdown.rfind("Invalid response", 0) == 0;
            const int cardH = turn.appliedToDocument ? 94 : (isInvalid ? 104 : 84);
            const auto cardR = juce::Rectangle<float>(6.0f, static_cast<float>(y), static_cast<float>(w), static_cast<float>(cardH));
            g.setColour(theme::live(ThemeToken::Surfaces));
            g.fillRoundedRectangle(cardR, 7.0f);
            g.setColour(isInvalid ? juce::Colour(0xfff87171u).withAlpha(0.75f)
                        : (turn.appliedToDocument ? theme::live(ThemeToken::MainAccent).withAlpha(0.55f)
                                                  : theme::live(ThemeToken::Borders)));
            g.drawRoundedRectangle(cardR, 7.0f, 1.0f);

            g.setColour(theme::live(ThemeToken::InterfaceText));
            g.setFont(juce::FontOptions(11.5f, juce::Font::bold));
            g.drawText("> " + juce::String(turn.userPrompt), cardR.reduced(8.0f, 5.0f).withHeight(18.0f), juce::Justification::centredLeft, true);

            const juce::String tierStr = (turn.effort == model::AssistEffortTier::Quick) ? "Quick"
                                      : ((turn.effort == model::AssistEffortTier::Crafted) ? "Crafted" : "Standard");
            const juce::String badgeTxt = isInvalid
                ? (tierStr + "  |  [INVALID RESPONSE]")
                : (tierStr + "  |  +" + juce::String(turn.diff.nodesAdded)
                   + " nodes  +" + juce::String(turn.diff.cablesAdded) + " wires  |  RMS "
                   + juce::String(turn.validation.sanity.rmsLevel, 3)
                   + (turn.appliedToDocument ? "" : " [DIFF PREVIEW]"));
            g.setColour(isInvalid ? juce::Colour(0xfff87171u) : theme::live(ThemeToken::MainAccent));
            g.setFont(10.0f);
            g.drawText(badgeTxt, cardR.reduced(8.0f, 4.0f).withTrimmedTop(20.0f).withHeight(15.0f), juce::Justification::centredLeft, true);

            g.setColour(isInvalid ? theme::live(ThemeToken::InterfaceText).withAlpha(0.9f) : theme::live(ThemeToken::SecondaryText));
            g.setFont(10.5f);
            g.drawFittedText(juce::String(turn.summaryMarkdown),
                             cardR.reduced(8.0f, 4.0f).withTrimmedTop(38.0f).toNearestInt(),
                             juce::Justification::topLeft, isInvalid ? 4 : 3);
            if (turn.beforePatchSnapshot.is_object()) {
                const auto hintR = juce::Rectangle<float>(cardR.getRight() - 94.0f, cardR.getBottom() - 18.0f, 86.0f, 14.0f);
                g.setColour(theme::live(ThemeToken::MainAccent).withAlpha(0.75f));
                g.setFont(9.5f);
                g.drawText("Revert / Branch", hintR, juce::Justification::centredRight, true);
            }
            y += cardH + 8;
        }
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        int y = 6;
        size_t hitIdx = owner_.history_.size();
        for (size_t i = 0; i < owner_.history_.size(); ++i) {
            const auto& t = owner_.history_[i];
            const bool inv = !t.appliedToDocument && !t.validation.valid
                && t.summaryMarkdown.rfind("Invalid response", 0) == 0;
            const int cardH = t.appliedToDocument ? 94 : (inv ? 104 : 84);
            if (e.y >= y && e.y <= y + cardH) {
                hitIdx = i;
                break;
            }
            y += cardH + 8;
        }
        if (hitIdx >= owner_.history_.size())
            return;

        const bool hasSnap = owner_.history_[hitIdx].beforePatchSnapshot.is_object();
        const bool clickedHint = hasSnap && e.y >= y + 66 && e.x >= getWidth() - 108;
        if (!e.mods.isRightButtonDown() && !clickedHint)
            return;

        juce::PopupMenu m;
        m.addItem(1, "Revert to before this turn", hasSnap);
        m.addItem(2, "Branch & edit prompt from here", hasSnap);
        m.addSeparator();
        m.addItem(3, "Copy prompt");
        juce::Component::SafePointer<AssistDrawerComponent> safeOwner(&owner_);
        const std::string promptCopy = owner_.history_[hitIdx].userPrompt;
        m.showMenuAsync(juce::PopupMenu::Options(), [safeOwner, hitIdx, promptCopy](int r) {
            if (!safeOwner || r <= 0) return;
            if (r == 1) (void)safeOwner->revertTurnAt(hitIdx);
            else if (r == 2) (void)safeOwner->branchTurnAt(hitIdx);
            else if (r == 3) juce::SystemClipboard::copyTextToClipboard(promptCopy);
        });
    }

    void rebuildLayout(int width)
    {
        int totalH = 160;
        if (!owner_.history_.empty()) {
            totalH = 6;
            for (const auto& t : owner_.history_) {
                const bool inv = !t.appliedToDocument && !t.validation.valid
                    && t.summaryMarkdown.rfind("Invalid response", 0) == 0;
                totalH += (t.appliedToDocument ? 94 : (inv ? 104 : 84)) + 8;
            }
        }
        setSize(std::max(180, width), totalH);
        repaint();
    }

private:
    AssistDrawerComponent& owner_;
};

AssistDrawerComponent::AssistDrawerComponent(runtime::PlugitAudioProcessor& processor, StudioPreferences& prefs)
    : processor_(processor)
    , prefs_(prefs)
{
    effort_ = static_cast<model::AssistEffortTier>(std::clamp(prefs_.assistEffortTier, 0, 2));
    scope_ = static_cast<model::AssistEditScope>(std::clamp(prefs_.assistEditScope, 0, 3));

    titleLbl_.setFont(juce::FontOptions(13.5f, juce::Font::bold));
    titleLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
    addAndMakeVisible(titleLbl_);

    validateBtn_.onClick = [this]() { validateCurrentPatch(); };
    copyDiagBtn_.setTooltip("Copy latest validator/AI diagnostics report to clipboard");
    copyDiagBtn_.onClick = [this]() { copyLastDiagnostics(); };
    clearHistBtn_.onClick = [this]() {
        history_.clear();
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            processor_.patchDocument().clearAssistHistory();
        }
        resized();
    };
    addAndMakeVisible(validateBtn_);
    addAndMakeVisible(copyDiagBtn_);
    addAndMakeVisible(clearHistBtn_);

    styleTogglePill_.onClick = [this]() { setStyleEnabled(!prefs_.assistStyleEnabled); };
    styleMenuBtn_.onClick = [this]() { showStyleFolderMenu(); };
    addAndMakeVisible(styleTogglePill_);
    addAndMakeVisible(styleMenuBtn_);

    styleStatusLbl_.setFont(10.5f);
    addAndMakeVisible(styleStatusLbl_);
    rulesMeterLbl_.setFont(10.0f);
    rulesMeterLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    addAndMakeVisible(rulesMeterLbl_);

    histPanel_ = std::make_unique<HistoryListPanel>(*this);
    histViewport_.setScrollBarsShown(true, false);
    histViewport_.setViewedComponent(histPanel_.get(), false);
    StudioAccessibility::configureControlMetadata(histViewport_, "AI Assist History", "Scrollable prompt and validation history", true);
    addAndMakeVisible(histViewport_);

    engDetBtn_.setTooltip("Built-in instant deterministic DSP & patch planner");
    engLocalBtn_.setTooltip("Offline local LLM (assets/models/model.gguf + specialist LoRAs + GBNF grammar) with GPU/CPU acceleration");
    engCloudBtn_.setTooltip("Cloud / Ollama BYOK API endpoint configured in Settings");
    engDetBtn_.onClick = [this]() { setEngineMode("Deterministic"); };
    engLocalBtn_.onClick = [this]() { setEngineMode("Local"); };
    engCloudBtn_.onClick = [this]() { setEngineMode("Cloud"); };
    addAndMakeVisible(engDetBtn_);
    addAndMakeVisible(engLocalBtn_);
    addAndMakeVisible(engCloudBtn_);

    scopeNewBtn_.setTooltip("Create a complete new synth/FX patch from scratch");
    scopeEditBtn_.setTooltip("Modify nodes, params, or wiring on the open patch");
    scopeDspBtn_.setTooltip("Build or wire DSP nodes, cables & params while locking Scene UI/shaders");
    scopeUiBtn_.setTooltip("Modify Scene colors, widgets, GLSL shaders, or WebView2 UI only");
    scopeNewBtn_.onClick = [this]() { setEditScope(model::AssistEditScope::CreateNew); };
    scopeEditBtn_.onClick = [this]() { setEditScope(model::AssistEditScope::ModifyCurrent); };
    scopeDspBtn_.onClick = [this]() { setEditScope(model::AssistEditScope::BackendDspOnly); };
    scopeUiBtn_.onClick = [this]() { setEditScope(model::AssistEditScope::UiAndShaderOnly); };
    addAndMakeVisible(scopeNewBtn_);
    addAndMakeVisible(scopeEditBtn_);
    addAndMakeVisible(scopeDspBtn_);
    addAndMakeVisible(scopeUiBtn_);

    scopeSelBtn_.setClickingTogglesState(true);
    scopeSelBtn_.setTooltip("Restrict AI edits strictly to currently selected nodes/widgets");
    scopeSelBtn_.onClick = [this]() { setRestrictToSelection(scopeSelBtn_.getToggleState()); };
    addAndMakeVisible(scopeSelBtn_);

    candABtn_.onClick = [this]() { (void)selectCandidate(0); };
    candBBtn_.onClick = [this]() { (void)selectCandidate(1); };
    candCBtn_.onClick = [this]() { (void)selectCandidate(2); };
    candApplyBtn_.setColour(juce::TextButton::buttonColourId, theme::live(ThemeToken::MainAccent));
    candApplyBtn_.setColour(juce::TextButton::textColourOffId, theme::live(ThemeToken::TextOnAccent));
    candApplyBtn_.onClick = [this]() { (void)applySelectedCandidate(); };
    candCloseBtn_.onClick = [this]() { dismissCandidates(); };
    addChildComponent(candABtn_);
    addChildComponent(candBBtn_);
    addChildComponent(candCBtn_);
    addChildComponent(candApplyBtn_);
    addChildComponent(candCloseBtn_);

    effQuickBtn_.onClick = [this]() { setEffortTier(model::AssistEffortTier::Quick); };
    effStdBtn_.onClick = [this]() { setEffortTier(model::AssistEffortTier::Standard); };
    effCraftBtn_.onClick = [this]() { setEffortTier(model::AssistEffortTier::Crafted); };
    addAndMakeVisible(effQuickBtn_);
    addAndMakeVisible(effStdBtn_);
    addAndMakeVisible(effCraftBtn_);

    restyleOpenBtn_.onClick = [this]() {
        setPromptText("Restyle this open project using active style");
        submitPrompt(false);
    };
    promptsBtn_.onClick = [this]() {
        juce::PopupMenu m;
        m.addItem(9001, "Generate 3 Candidates (A / B / C)");
        m.addItem(9002, "Save Current Prompt to Library...");
        m.addItem(9003, "Attach Reference Audio (.wav)...");
        if (!prefs_.assistSavedPrompts.empty()) {
            m.addSeparator();
            m.addSectionHeader("Saved User Prompts");
            for (size_t i = 0; i < prefs_.assistSavedPrompts.size(); ++i)
                m.addItem(5000 + static_cast<int>(i), prefs_.assistSavedPrompts[i].first);
        }
        m.addSeparator();
        m.addSectionHeader("Built-in Examples");
        const auto& ex = model::AssistEngine::examplePrompts();
        for (size_t i = 0; i < ex.size(); ++i)
            m.addItem(static_cast<int>(i) + 1, ex[i].first + "  (" + ex[i].second.substr(0, 36) + "...)");
        juce::Component::SafePointer<AssistDrawerComponent> safeThis(this);
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&promptsBtn_), [safeThis](int r) {
            if (!safeThis || r <= 0) return;
            if (r == 9001) { safeThis->generateThreeCandidates(); return; }
            if (r == 9002) {
                const auto cur = safeThis->promptEdit_.getText().trim().toStdString();
                if (cur.empty()) return;
                auto* aw = new juce::AlertWindow("Save Prompt", "Preset label:", juce::AlertWindow::NoIcon);
                aw->addTextEditor("title", cur.substr(0, std::min<size_t>(24, cur.size())), "Label:");
                aw->addButton("Save", 1, juce::KeyPress(juce::KeyPress::returnKey));
                aw->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
                aw->enterModalState(true, juce::ModalCallbackFunction::create([safeThis, aw, cur](int btn) {
                    std::unique_ptr<juce::AlertWindow> holder(aw);
                    if (!safeThis || btn != 1) return;
                    const auto title = aw->getTextEditorContents("title").trim().toStdString();
                    if (!title.empty()) {
                        safeThis->prefs_.assistSavedPrompts.emplace_back(title, cur);
                        safeThis->prefs_.save();
                    }
                }), false);
                return;
            }
            if (r == 9003) {
                safeThis->fileChooser_ = std::make_unique<juce::FileChooser>("Attach Reference Audio (.wav)", juce::File(), "*.wav");
                safeThis->fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                    [safeThis](const juce::FileChooser& fc) {
                        if (!safeThis) return;
                        const auto f = fc.getResult();
                        if (f.existsAsFile())
                            safeThis->attachAudioReferenceWav(std::filesystem::path(f.getFullPathName().toStdString()));
                    });
                return;
            }
            if (r >= 5000 && static_cast<size_t>(r - 5000) < safeThis->prefs_.assistSavedPrompts.size()) {
                safeThis->setPromptText(safeThis->prefs_.assistSavedPrompts[static_cast<size_t>(r - 5000)].second);
                return;
            }
            const auto& prompts = model::AssistEngine::examplePrompts();
            if (static_cast<size_t>(r - 1) < prompts.size())
                safeThis->setPromptText(prompts[static_cast<size_t>(r - 1)].second);
        });
    };
    diffBtn_.onClick = [this]() {
        const auto q = promptEdit_.getText().trim().toStdString();
        if (q.empty())
            return;
        if (onOpenDiffDialog) {
            reloadActiveStyleProfile();
            model::AssistExecutionOptions opts;
            opts.effort = effort_;
            opts.scope = scope_;
            opts.applyStyle = prefs_.assistStyleEnabled && loadedStyle_.folderExists;
            opts.activeStyle = loadedStyle_;
            onOpenDiffDialog(q, opts);
        } else {
            submitPrompt(true);
        }
    };
    addAndMakeVisible(restyleOpenBtn_);
    addAndMakeVisible(promptsBtn_);
    addAndMakeVisible(diffBtn_);

    promptEdit_.setMultiLine(true, true);
    promptEdit_.setReturnKeyStartsNewLine(false);
    promptEdit_.setTextToShowWhenEmpty("Describe synth, FX, edit, or restyle (Enter sends)...", theme::live(ThemeToken::SecondaryText).withAlpha(0.55f));
    promptEdit_.onReturnKey = [this]() { submitPrompt(false); };
    addAndMakeVisible(promptEdit_);

    sendBtn_.setColour(juce::TextButton::buttonColourId, theme::live(ThemeToken::MainAccent));
    sendBtn_.setColour(juce::TextButton::textColourOffId, theme::live(ThemeToken::TextOnAccent));
    sendBtn_.onClick = [this]() {
        if (requestInFlight_)
            cancelActiveRequest();
        else
            submitPrompt(false);
    };
    addAndMakeVisible(sendBtn_);

    reloadActiveStyleProfile();
    syncHistoryFromDocument();
    setEffortTier(effort_);
    refreshModeButtonsUi();

    StudioAccessibility::configureControlMetadata(promptEdit_, "AI Assist Prompt", "Describe synth, FX, edit, or style goal and press Enter", true);
    StudioAccessibility::configureButton(engDetBtn_, "Deterministic Engine", "Use built-in instant rule engine");
    StudioAccessibility::configureButton(engLocalBtn_, "Local AI Engine", "Use offline model.gguf LLM");
    StudioAccessibility::configureButton(engCloudBtn_, "Cloud BYOK Engine", "Use external API endpoint");
    StudioAccessibility::configureButton(scopeNewBtn_, "Create New Patch", "Generate a full new patch");
    StudioAccessibility::configureButton(scopeEditBtn_, "Modify Open Patch", "Edit nodes or params on current patch");
    StudioAccessibility::configureButton(scopeDspBtn_, "DSP Backend Only", "Build or wire DSP nodes and parameters without changing Scene UI or shaders");
    StudioAccessibility::configureButton(scopeUiBtn_, "UI and Shader Only", "Update visuals, shaders, or WebView2 panel only");
    StudioAccessibility::configureButton(sendBtn_, "Run AI Assist", "Execute offline or BYOK patch mutation");
    StudioAccessibility::configureButton(validateBtn_, "Validate Patch", "Run audio and topology safety checks");
    StudioAccessibility::configureButton(copyDiagBtn_, "Copy Diagnostics", "Copy validator and assist diagnostics report");
    StudioAccessibility::configureButton(clearHistBtn_, "Clear History", "Clear conversation turns for this patch");
    StudioAccessibility::configureButton(styleTogglePill_, "Toggle Active Style", "Enable or disable style.md aesthetic styling");
    StudioAccessibility::configureButton(styleMenuBtn_, "Choose Style Folder", "Pick or create style.md folder");
    StudioAccessibility::configureButton(effQuickBtn_, "Quick Effort Tier", "Fast focused mutations");
    StudioAccessibility::configureButton(effStdBtn_, "Standard Effort Tier", "Balanced musical mutations");
    StudioAccessibility::configureButton(effCraftBtn_, "Crafted Effort Tier", "Full layered sound design + custom UI");
    StudioAccessibility::configureButton(restyleOpenBtn_, "Restyle Open Project", "Apply active style tokens and reference palette");
    StudioAccessibility::configureButton(promptsBtn_, "Example Prompts", "Insert curated prompt templates");
    StudioAccessibility::configureButton(diffBtn_, "Preview Diff Plan", "Inspect planned node/wire diffs before applying");
}

AssistDrawerComponent::~AssistDrawerComponent()
{
    if (cancelAsync_)
        cancelAsync_->store(true, std::memory_order_release);
}

void AssistDrawerComponent::setPromptText(const juce::String& text)
{
    promptEdit_.setText(text, juce::dontSendNotification);
}

void AssistDrawerComponent::setEffortTier(model::AssistEffortTier tier)
{
    effort_ = tier;
    prefs_.assistEffortTier = static_cast<int>(tier);
    prefs_.save();
    auto styleEff = [&](juce::TextButton& b, bool on) {
        b.setColour(juce::TextButton::buttonColourId,
                    on ? theme::live(ThemeToken::MainAccent).withAlpha(0.24f) : theme::live(ThemeToken::NodeBody));
        b.setColour(juce::TextButton::textColourOffId,
                    on ? theme::live(ThemeToken::MainAccent) : theme::live(ThemeToken::SecondaryText));
    };
    styleEff(effQuickBtn_, effort_ == model::AssistEffortTier::Quick);
    styleEff(effStdBtn_, effort_ == model::AssistEffortTier::Standard);
    styleEff(effCraftBtn_, effort_ == model::AssistEffortTier::Crafted);
}

void AssistDrawerComponent::setEngineMode(const std::string& mode)
{
    prefs_.assistEngineMode = (mode == "Local" || mode == "Cloud") ? mode : "Deterministic";
    if (prefs_.assistEngineMode == "Local") {
        const auto info = LocalGgufClient::inspectModelFile(LocalGgufClient::resolveModelPath(prefs_));
        if (info.isPlaceholder || !info.exists || !info.validMagic)
            lastSwatchNote_ = "Placeholder model.gguf - fallback to Det";
        else {
            const auto hw = LocalGgufClient::probeHardwareStatus(prefs_);
            const auto suite = LocalGgufClient::inspectMultiLoraSuite(prefs_);
            if (suite.readyCount > 0)
                lastSwatchNote_ = juce::String(hw.willUseGpu ? (hw.gpuBackend + " GPU") : "Local CPU")
                    + " (" + juce::String(suite.readyCount) + "/4 LoRAs)";
            else
                lastSwatchNote_ = juce::String(hw.willUseGpu ? (hw.gpuBackend + " GPU ready") : "Local CPU ready")
                    + (prefs_.assistLocalUseGrammar ? " + GBNF" : "");
            engLocalBtn_.setTooltip("Offline local LLM (" + juce::String(suite.summaryText) + ")");
        }
    } else if (prefs_.assistEngineMode == "Cloud" && !AssistByokClient::isConfigured(prefs_)) {
        lastSwatchNote_ = "Set BYOK endpoint/key in Settings";
    } else if (prefs_.assistEngineMode == "Deterministic") {
        lastSwatchNote_.clear();
    }
    prefs_.save();
    refreshModeButtonsUi();
    repaint();
}

void AssistDrawerComponent::setEditScope(model::AssistEditScope scope)
{
    scope_ = scope;
    prefs_.assistEditScope = static_cast<int>(scope);
    prefs_.save();
    refreshModeButtonsUi();
}

void AssistDrawerComponent::cancelActiveRequest()
{
    if (!requestInFlight_)
        return;
    if (cancelAsync_)
        cancelAsync_->store(true, std::memory_order_release);
    cancelAsync_ = std::make_shared<std::atomic<bool>>(false);
    requestInFlight_ = false;
    lastSwatchNote_ = "Cancelled";
    refreshModeButtonsUi();
    repaint();
}

void AssistDrawerComponent::refreshModeButtonsUi()
{
    const std::string& mode = prefs_.assistEngineMode;
    const bool isDet = (mode != "Local" && mode != "Cloud");
    const bool isLocal = (mode == "Local");
    const bool isCloud = (mode == "Cloud");

    auto stylePill = [&](juce::TextButton& b, bool on, bool dimmed = false) {
        b.setColour(juce::TextButton::buttonColourId,
                    on ? theme::live(ThemeToken::MainAccent).withAlpha(0.24f) : theme::live(ThemeToken::NodeBody));
        b.setColour(juce::TextButton::textColourOffId,
                    on ? theme::live(ThemeToken::MainAccent) : theme::live(ThemeToken::SecondaryText));
        b.setAlpha(dimmed ? 0.45f : 1.0f);
    };

    stylePill(engDetBtn_, isDet);
    stylePill(engLocalBtn_, isLocal);
    stylePill(engCloudBtn_, isCloud);

    stylePill(scopeNewBtn_, scope_ == model::AssistEditScope::CreateNew, false);
    stylePill(scopeEditBtn_, scope_ == model::AssistEditScope::ModifyCurrent, false);
    stylePill(scopeDspBtn_, scope_ == model::AssistEditScope::BackendDspOnly, false);
    stylePill(scopeUiBtn_, scope_ == model::AssistEditScope::UiAndShaderOnly, false);

    if (requestInFlight_) {
        sendBtn_.setButtonText("Stop");
        sendBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xfff59e0bu));
    } else {
        sendBtn_.setButtonText("Send");
        sendBtn_.setColour(juce::TextButton::buttonColourId, theme::live(ThemeToken::MainAccent));
    }
}

void AssistDrawerComponent::setStyleEnabled(bool enabled)
{
    prefs_.assistStyleEnabled = enabled;
    prefs_.save();
    reloadActiveStyleProfile();
}

void AssistDrawerComponent::syncHistoryFromDocument()
{
    std::vector<model::AssistHistoryItem> items;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        items = processor_.patchDocument().assistHistory();
    }
    history_.clear();
    history_.reserve(items.size());
    for (const auto& it : items) {
        model::AssistTurnRecord r;
        r.turnId = it.turnId;
        r.userPrompt = it.prompt;
        r.effort = static_cast<model::AssistEffortTier>(std::clamp(it.effort, 0, 2));
        r.activeStyleName = it.styleName;
        r.summaryMarkdown = it.summary;
        r.diff.nodesAdded = it.nodesAdded;
        r.diff.cablesAdded = it.cablesAdded;
        r.validation.sanity.rmsLevel = it.rmsLevel;
        r.appliedToDocument = it.applied;
        r.elapsedMs = it.elapsedMs;
        history_.push_back(std::move(r));
    }
    resized();
}

void AssistDrawerComponent::copyLastDiagnostics()
{
    model::PatchValidationReport rep;
    if (!history_.empty()) {
        rep = history_.back().validation;
    } else {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        rep = model::PatchValidator::inspectOnly(processor_.patchDocument(), processor_.registry());
    }
    const std::string text = model::PatchValidator::formatCopyableReport(rep);
    juce::SystemClipboard::copyTextToClipboard(text);
    lastSwatchNote_ = "Copied diagnostics";
    repaint();
}

void AssistDrawerComponent::validateCurrentPatch()
{
    model::PatchValidationReport rep;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        rep = model::PatchValidator::validateAndRepair(processor_.patchDocument(), processor_.registry(), true, 3);
    }
    processor_.recompileGraph();
    model::AssistTurnRecord r;
    r.userPrompt = "Validate & Repair Patch";
    r.effort = effort_;
    r.validation = rep;
    r.appliedToDocument = (rep.autoFixedCount > 0);
    r.summaryMarkdown = "Checked patch: " + std::to_string(rep.errorCount) + " err, "
        + std::to_string(rep.warningCount) + " warn, " + std::to_string(rep.autoFixedCount) + " auto-fixed.";
    history_.push_back(std::move(r));
    if (rep.autoFixedCount > 0 && onPatchMutated)
        onPatchMutated();
    resized();
}

void AssistDrawerComponent::handleAsyncResponse(
    const std::string& prompt,
    const model::AssistExecutionOptions& opts,
    bool dryRunDiffOnly,
    bool useLocal,
    ByokResponse resp,
    nlohmann::json beforeSnapshot)
{
    requestInFlight_ = false;
    refreshModeButtonsUi();

    if (!beforeSnapshot.is_object() && pendingBeforeSnap_.is_object())
        beforeSnapshot = std::move(pendingBeforeSnap_);
    pendingBeforeSnap_ = nullptr;

    model::AssistTurnRecord turn;
    bool didRemote = false;
    std::string applyExceptionErr;
    if (resp.success) {
        try {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            turn = model::AssistEngine::applyExternalPatchJson(
                processor_.patchDocument(), resp.candidatePatchJson, prompt, opts, processor_.registry());
            didRemote = dryRunDiffOnly ? turn.validation.sanity.compiledOk : turn.appliedToDocument;
        } catch (const std::exception& e) {
            didRemote = false;
            applyExceptionErr = e.what();
        }
    }

    if (!didRemote) {
        lastSwatchNote_ = "Invalid AI response";
        turn.userPrompt = prompt;
        turn.effort = opts.effort;
        turn.appliedToDocument = false;
        turn.validation.valid = false;
        const std::string errDetail = !resp.success
            ? resp.diagnostic
            : (!applyExceptionErr.empty() ? applyExceptionErr : turn.summaryMarkdown);
        turn.summaryMarkdown = std::string(useLocal
            ? "Invalid response from Local Model — patch unchanged. Try the Deterministic (Det) engine instead."
            : "Invalid response from Cloud model — patch unchanged. Try the Local Model or Deterministic (Det) engine instead.")
            + (errDetail.empty() ? "" : (" [" + errDetail + "]"));
        turn.turnId = history_.size() + 1;
        history_.push_back(std::move(turn));
        resized();
        repaint();
        return;
    }

    lastSwatchNote_ = juce::String(useLocal ? "Local AI applied" : "Cloud AI applied");
    if (!dryRunDiffOnly && turn.appliedToDocument) {
        if (beforeSnapshot.is_object())
            turn.beforePatchSnapshot = beforeSnapshot;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            model::AssistHistoryItem hi;
            hi.turnId = processor_.patchDocument().assistHistory().size() + 1;
            hi.prompt = turn.userPrompt;
            hi.effort = static_cast<int>(turn.effort);
            hi.styleName = turn.activeStyleName;
            hi.summary = turn.summaryMarkdown;
            hi.diagnosticsCopy = turn.validation.toCopyableString();
            hi.rmsLevel = turn.validation.sanity.rmsLevel;
            hi.nodesAdded = turn.diff.nodesAdded;
            hi.cablesAdded = turn.diff.cablesAdded;
            hi.applied = true;
            hi.elapsedMs = turn.elapsedMs;
            processor_.patchDocument().addAssistHistoryItem(std::move(hi));
        }
        processor_.recompileGraph();
        if (onPatchMutated) onPatchMutated();
        promptEdit_.clear();
        const nlohmann::json keepSnap = std::move(turn.beforePatchSnapshot);
        syncHistoryFromDocument();
        if (!history_.empty() && keepSnap.is_object())
            history_.back().beforePatchSnapshot = keepSnap;
    } else {
        turn.turnId = history_.size() + 1;
        history_.push_back(std::move(turn));
        resized();
    }
}

void AssistDrawerComponent::submitPrompt(bool dryRunDiffOnly)
{
    const auto q = promptEdit_.getText().trim().toStdString();
    if (q.empty() || requestInFlight_)
        return;

    // Live hot-reload style.md + references/ before every prompt without requiring restart (6.74)!
    reloadActiveStyleProfile();

    model::AssistExecutionOptions opts;
    opts.effort = effort_;
    opts.scope = scope_;
    opts.applyStyle = prefs_.assistStyleEnabled && (loadedStyle_.folderExists || loadedStyle_.referenceAnalysis.valid);
    opts.activeStyle = loadedStyle_;
    opts.dryRunDiffOnly = dryRunDiffOnly;
    opts.recordUndo = !dryRunDiffOnly;
    opts.restrictToSelection = restrictToSelection_;
    opts.selectedNodeIds = selectedNodeIds_;
    opts.selectedWidgetIds = selectedWidgetIds_;
    opts.attachedAudioDescriptor = attachedAudioDescriptor_;
    const size_t histStart = history_.size() > 3 ? (history_.size() - 3) : 0;
    for (size_t i = histStart; i < history_.size(); ++i)
        opts.conversationHistory.emplace_back(history_[i].userPrompt, history_[i].summaryMarkdown);

    auto finishTurn = [this, dryRunDiffOnly](model::AssistTurnRecord turn) {
        if (!dryRunDiffOnly && turn.appliedToDocument) {
            processor_.recompileGraph();
            if (onPatchMutated)
                onPatchMutated();
            promptEdit_.clear();
            syncHistoryFromDocument();
        } else {
            turn.turnId = history_.size() + 1;
            history_.push_back(std::move(turn));
            resized();
        }
    };

    const bool wantLocal = (prefs_.assistEngineMode == "Local");
    const bool wantCloud = (prefs_.assistEngineMode == "Cloud") && AssistByokClient::isConfigured(prefs_);

    auto runAsyncCallback = [this, q, opts, dryRunDiffOnly](bool useLocal) {
        nlohmann::json snapJson, sliceJson;
        std::string effPrompt = q;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            const auto& doc = processor_.patchDocument();
            snapJson = doc.toJson();
            sliceJson = model::AssistEngine::buildPromptContextSlice(doc, opts.scope);
            if (!opts.attachedAudioDescriptor.empty()) {
                sliceJson["attachedAudioRef"] = opts.attachedAudioDescriptor;
                effPrompt += " [Audio ref: " + opts.attachedAudioDescriptor + "]";
            }
            if (!opts.conversationHistory.empty()) {
                nlohmann::json rt = nlohmann::json::array();
                for (const auto& [hp, hs] : opts.conversationHistory)
                    rt.push_back({{"prompt", hp}, {"summary", hs}});
                sliceJson["recentTurns"] = std::move(rt);
            }
            if (opts.restrictToSelection && (!opts.selectedNodeIds.empty() || !opts.selectedWidgetIds.empty())) {
                nlohmann::json selNodes = nlohmann::json::array();
                nlohmann::json selWidgets = nlohmann::json::array();
                std::string lockLine = "[SELECTION LOCK: Only edit selected";
                if (!opts.selectedNodeIds.empty()) {
                    lockLine += " node IDs [";
                    for (size_t i = 0; i < opts.selectedNodeIds.size(); ++i) {
                        const uint64_t nid = opts.selectedNodeIds[i];
                        if (i > 0) lockLine += ",";
                        lockLine += std::to_string(nid);
                        if (const auto* n = doc.findNodeRecursive(nid))
                            selNodes.push_back({{"id", n->id}, {"typeId", n->typeId}, {"label", n->label}});
                    }
                    lockLine += "]";
                }
                if (!opts.selectedWidgetIds.empty()) {
                    lockLine += " widget IDs [";
                    for (size_t i = 0; i < opts.selectedWidgetIds.size(); ++i) {
                        const uint64_t wid = opts.selectedWidgetIds[i];
                        if (i > 0) lockLine += ",";
                        lockLine += std::to_string(wid);
                        if (const auto* w = doc.scene().findWidget(wid))
                            selWidgets.push_back({{"id", w->id}, {"kind", model::widgetKindToStr(w->kind)}, {"label", w->label}});
                    }
                    lockLine += "]";
                }
                lockLine += "; leave all other nodes and widgets unchanged]\n";
                effPrompt = lockLine + effPrompt;
                nlohmann::json selScope;
                if (!selNodes.empty()) selScope["nodes"] = std::move(selNodes);
                if (!selWidgets.empty()) selScope["widgets"] = std::move(selWidgets);
                sliceJson["selectionScope"] = std::move(selScope);
            }
        }
        pendingBeforeSnap_ = snapJson;
        cancelAsync_ = std::make_shared<std::atomic<bool>>(false);
        requestInFlight_ = true;
        refreshModeButtonsUi();
        bool runTwoStage = false;
        const auto activeLora = useLocal
            ? LocalGgufClient::selectLoraForRequest(prefs_, opts, q, sliceJson, &runTwoStage)
            : LocalLoraRole::None;
        lastSwatchNote_ = !useLocal
            ? ("Querying " + juce::String(prefs_.assistByokProvider) + "...")
            : (runTwoStage ? "Running 2-stage LoRA (DSP -> UI)..."
                           : (activeLora != LocalLoraRole::None ? "Running specialist LoRA..." : "Running local model.gguf..."));
        repaint();

        juce::Component::SafePointer<AssistDrawerComponent> safeThis(this);
        const nlohmann::json beforeCopy = snapJson;
        auto onDone = [safeThis, q, opts, dryRunDiffOnly, useLocal, beforeCopy](ByokResponse resp) mutable {
            if (!safeThis) return;
            safeThis->handleAsyncResponse(q, opts, dryRunDiffOnly, useLocal, std::move(resp), std::move(beforeCopy));
        };
        auto onProg = [safeThis](std::string progressNote) {
            if (!safeThis) return;
            safeThis->lastSwatchNote_ = juce::String(progressNote);
            safeThis->repaint();
        };

        if (useLocal) {
            LocalGgufClient::requestPatchJsonAsync(
                prefs_, effPrompt, std::move(snapJson), std::move(sliceJson), opts, cancelAsync_, std::move(onDone), std::move(onProg));
        } else {
            AssistByokClient::requestPatchJsonAsync(
                prefs_, effPrompt, std::move(snapJson), std::move(sliceJson), opts, cancelAsync_, std::move(onDone), std::move(onProg));
        }
    };

    if (wantLocal) {
        if (LocalGgufClient::isRealModelReady(prefs_)) {
            runAsyncCallback(true);
            return;
        }
        lastSwatchNote_ = "Placeholder model.gguf - using Det fallback";
    } else if (wantCloud && AssistByokClient::isConfigured(prefs_)) {
        runAsyncCallback(false);
        return;
    }

    model::AssistTurnRecord turn;
    nlohmann::json beforeSnap;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        beforeSnap = processor_.patchDocument().toJson();
        std::string effQ = q;
        if (!attachedAudioDescriptor_.empty())
            effQ += " [Audio ref: " + attachedAudioDescriptor_ + "]";
        turn = model::AssistEngine::executeOffline(processor_.patchDocument(), effQ, opts, processor_.registry());
    }
    turn.beforePatchSnapshot = std::move(beforeSnap);
    finishTurn(std::move(turn));
}

void AssistDrawerComponent::paint(juce::Graphics& g)
{
    g.fillAll(theme::live(ThemeToken::Chrome));
    g.setColour(theme::live(ThemeToken::Borders));
    g.drawVerticalLine(getWidth() - 1, 0.0f, static_cast<float>(getHeight()));

    // Render interactive extracted reference/style palette swatch dots inside Style strip
    if (swatchChips_.empty())
        rebuildSwatchChips();
    for (const auto& chip : swatchChips_) {
        g.setColour(juce::Colour(chip.argb));
        g.fillEllipse(chip.bounds);
        g.setColour(theme::live(ThemeToken::Borders));
        g.drawEllipse(chip.bounds, 0.9f);
    }
    if (!lastSwatchNote_.isEmpty()) {
        g.setColour(theme::live(ThemeToken::MainAccent));
        g.setFont(10.0f);
        const float noteX = swatchChips_.empty() ? 10.0f : (swatchChips_.back().bounds.getRight() + 6.0f);
        g.drawFittedText(lastSwatchNote_, static_cast<int>(noteX), 76,
                           std::max(40, getWidth() - static_cast<int>(noteX) - 8), 14,
                           juce::Justification::centredLeft, 1);
    }

    const int footerTop = getHeight() - 178;
    g.setColour(theme::live(ThemeToken::Surfaces));
    g.fillRect(0, footerTop, getWidth() - 1, 178);
    g.setColour(theme::live(ThemeToken::Borders));
    g.drawHorizontalLine(footerTop, 0.0f, static_cast<float>(getWidth() - 1));
}

void AssistDrawerComponent::resized()
{
    auto b = getLocalBounds().reduced(6, 6);
    auto top = b.removeFromTop(24);
    clearHistBtn_.setBounds(top.removeFromRight(42));
    top.removeFromRight(3);
    copyDiagBtn_.setBounds(top.removeFromRight(42));
    top.removeFromRight(3);
    validateBtn_.setBounds(top.removeFromRight(44));
    titleLbl_.setBounds(top);
    b.removeFromTop(4);

    auto styleRow = b.removeFromTop(22);
    styleMenuBtn_.setBounds(styleRow.removeFromRight(62));
    styleRow.removeFromRight(4);
    styleTogglePill_.setBounds(styleRow.removeFromLeft(78));
    styleRow.removeFromLeft(6);
    styleStatusLbl_.setBounds(styleRow);
    b.removeFromTop(2);

    auto metaRow = b.removeFromTop(16);
    rulesMeterLbl_.setBounds(metaRow);
    b.removeFromTop(18); // Dedicated clean row for swatchChips_ + lastSwatchNote_ at y=77!

    const bool showCands = !candidates_.empty();
    candABtn_.setVisible(showCands);
    candBBtn_.setVisible(showCands);
    candCBtn_.setVisible(showCands);
    candApplyBtn_.setVisible(showCands);
    candCloseBtn_.setVisible(showCands);
    if (showCands) {
        auto cRow = b.removeFromTop(24);
        candCloseBtn_.setBounds(cRow.removeFromRight(24));
        cRow.removeFromRight(3);
        candApplyBtn_.setBounds(cRow.removeFromRight(52));
        cRow.removeFromRight(3);
        const int cw = std::max(28, (cRow.getWidth() - 6) / 3);
        candABtn_.setBounds(cRow.removeFromLeft(cw));
        cRow.removeFromLeft(3);
        candBBtn_.setBounds(cRow.removeFromLeft(cw));
        cRow.removeFromLeft(3);
        candCBtn_.setBounds(cRow);
        b.removeFromTop(4);
    }

    auto footer = b.removeFromBottom(172);

    auto engRow = footer.removeFromTop(22);
    const int ew3 = std::max(40, (engRow.getWidth() - 6) / 3);
    engDetBtn_.setBounds(engRow.removeFromLeft(ew3));
    engRow.removeFromLeft(3);
    engLocalBtn_.setBounds(engRow.removeFromLeft(ew3));
    engRow.removeFromLeft(3);
    engCloudBtn_.setBounds(engRow);
    footer.removeFromTop(4);

    auto scopeRow = footer.removeFromTop(22);
    const int sw5 = std::max(30, (scopeRow.getWidth() - 12) / 5);
    scopeNewBtn_.setBounds(scopeRow.removeFromLeft(sw5));
    scopeRow.removeFromLeft(3);
    scopeEditBtn_.setBounds(scopeRow.removeFromLeft(sw5));
    scopeRow.removeFromLeft(3);
    scopeDspBtn_.setBounds(scopeRow.removeFromLeft(sw5));
    scopeRow.removeFromLeft(3);
    scopeUiBtn_.setBounds(scopeRow.removeFromLeft(sw5));
    scopeRow.removeFromLeft(3);
    scopeSelBtn_.setBounds(scopeRow);
    footer.removeFromTop(4);

    auto effRow = footer.removeFromTop(22);
    const int ew = std::max(44, (effRow.getWidth() - 8) / 3);
    effQuickBtn_.setBounds(effRow.removeFromLeft(ew));
    effRow.removeFromLeft(4);
    effStdBtn_.setBounds(effRow.removeFromLeft(ew));
    effRow.removeFromLeft(4);
    effCraftBtn_.setBounds(effRow);
    footer.removeFromTop(4);

    auto utilRow = footer.removeFromTop(22);
    const int restyleW = std::min(96, std::max(64, utilRow.getWidth() - 120));
    const int promptsW = std::min(76, std::max(48, (utilRow.getWidth() - restyleW - 8) / 2));
    restyleOpenBtn_.setBounds(utilRow.removeFromLeft(restyleW));
    utilRow.removeFromLeft(4);
    promptsBtn_.setBounds(utilRow.removeFromLeft(promptsW));
    utilRow.removeFromLeft(4);
    diffBtn_.setBounds(utilRow);
    footer.removeFromTop(4);

    auto sendRow = footer;
    sendBtn_.setBounds(sendRow.removeFromRight(56));
    sendRow.removeFromRight(4);
    promptEdit_.setBounds(sendRow);

    histViewport_.setBounds(b);
    rebuildSwatchChips();
    if (histPanel_)
        static_cast<HistoryListPanel*>(histPanel_.get())->rebuildLayout(std::max(180, histViewport_.getWidth() - 10));
}

} // namespace plugit::editor
