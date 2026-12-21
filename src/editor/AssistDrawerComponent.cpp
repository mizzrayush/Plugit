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
            y += cardH + 8;
        }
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
        const auto& ex = model::AssistEngine::examplePrompts();
        for (size_t i = 0; i < ex.size(); ++i)
            m.addItem(static_cast<int>(i) + 1, ex[i].first + "  (" + ex[i].second.substr(0, 36) + "...)");
        juce::Component::SafePointer<AssistDrawerComponent> safeThis(this);
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&promptsBtn_), [safeThis](int r) {
            if (!safeThis || r <= 0) return;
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
    ByokResponse resp)
{
    requestInFlight_ = false;
    refreshModeButtonsUi();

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
        syncHistoryFromDocument();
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
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            snapJson = processor_.patchDocument().toJson();
            sliceJson = model::AssistEngine::buildPromptContextSlice(processor_.patchDocument(), opts.scope);
        }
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
        auto onDone = [safeThis, q, opts, dryRunDiffOnly, useLocal](ByokResponse resp) mutable {
            if (!safeThis) return;
            safeThis->handleAsyncResponse(q, opts, dryRunDiffOnly, useLocal, std::move(resp));
        };
        auto onProg = [safeThis](std::string progressNote) {
            if (!safeThis) return;
            safeThis->lastSwatchNote_ = juce::String(progressNote);
            safeThis->repaint();
        };

        if (useLocal) {
            LocalGgufClient::requestPatchJsonAsync(
                prefs_, q, std::move(snapJson), std::move(sliceJson), opts, cancelAsync_, std::move(onDone), std::move(onProg));
        } else {
            AssistByokClient::requestPatchJsonAsync(
                prefs_, q, std::move(snapJson), std::move(sliceJson), opts, cancelAsync_, std::move(onDone), std::move(onProg));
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
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        turn = model::AssistEngine::executeOffline(processor_.patchDocument(), q, opts, processor_.registry());
    }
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
    const int sw4 = std::max(36, (scopeRow.getWidth() - 9) / 4);
    scopeNewBtn_.setBounds(scopeRow.removeFromLeft(sw4));
    scopeRow.removeFromLeft(3);
    scopeEditBtn_.setBounds(scopeRow.removeFromLeft(sw4));
    scopeRow.removeFromLeft(3);
    scopeDspBtn_.setBounds(scopeRow.removeFromLeft(sw4));
    scopeRow.removeFromLeft(3);
    scopeUiBtn_.setBounds(scopeRow);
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
