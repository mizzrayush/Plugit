#include "plugit/editor/SettingsAiAssistTab.h"
#include "plugit/editor/AssistByokClient.h"
#include "plugit/editor/LocalGgufClient.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/model/McpbArchiveWriter.h"
#include <nlohmann/json.hpp>

namespace plugit::editor {

SettingsAiAssistTab::SettingsAiAssistTab(StudioPreferences& prefs, runtime::PlugitAudioProcessor& processor)
    : prefs_(prefs)
    , processor_(processor)
{
    hdrLbl_.setFont(juce::FontOptions(13.5f, juce::Font::bold));
    hdrLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
    addAndMakeVisible(hdrLbl_);

    auto setupLbl = [this](juce::Label& l) {
        l.setFont(11.0f);
        l.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
        addAndMakeVisible(l);
    };
    setupLbl(providerLbl_);
    setupLbl(localModelLbl_);
    setupLbl(gpuModeLbl_);
    setupLbl(tokenLimitLbl_);
    setupLbl(endpointLbl_);
    setupLbl(modelLbl_);
    setupLbl(keyLbl_);
    setupLbl(styleLbl_);

    providerCombo_.addItem("Offline (Built-in Deterministic Engine)", 1);
    providerCombo_.addItem("Local AI (Built-in model.gguf - CPU / GPU)", 2);
    providerCombo_.addItem("Ollama (Local REST)", 3);
    providerCombo_.addItem("OpenAI Compatible", 4);
    providerCombo_.addItem("Anthropic Compatible", 5);
    providerCombo_.addItem("Gemini (Google AI)", 6);
    providerCombo_.addItem("Custom OpenAI Endpoint", 7);

    int selId = 1;
    if (prefs_.assistEngineMode == "Local" || prefs_.assistByokProvider == "LocalGguf") selId = 2;
    else if (prefs_.assistByokProvider == "Ollama") selId = 3;
    else if (prefs_.assistByokProvider == "OpenAI") selId = 4;
    else if (prefs_.assistByokProvider == "Anthropic") selId = 5;
    else if (prefs_.assistByokProvider == "Gemini") selId = 6;
    else if (prefs_.assistByokProvider == "Custom") selId = 7;
    providerCombo_.setSelectedId(selId, juce::dontSendNotification);
    providerCombo_.onChange = [this]() {
        const int sid = providerCombo_.getSelectedId();
        if (endpointEdit_.getText().trim().isEmpty()) {
            if (sid == 3) endpointEdit_.setTextToShowWhenEmpty("http://127.0.0.1:11434/api/chat", theme::live(ThemeToken::SecondaryText).withAlpha(0.5f));
            else if (sid == 4 || sid == 7) endpointEdit_.setTextToShowWhenEmpty("https://api.openai.com/v1/chat/completions", theme::live(ThemeToken::SecondaryText).withAlpha(0.5f));
            else if (sid == 5) endpointEdit_.setTextToShowWhenEmpty("https://api.anthropic.com/v1/messages", theme::live(ThemeToken::SecondaryText).withAlpha(0.5f));
            else if (sid == 6) endpointEdit_.setTextToShowWhenEmpty("https://generativelanguage.googleapis.com/v1beta/models/gemini-2.5-flash:generateContent", theme::live(ThemeToken::SecondaryText).withAlpha(0.5f));
        }
    };
    addAndMakeVisible(providerCombo_);

    auto setupEdit = [this](juce::TextEditor& e, const std::string& val, const char* emptyHint, bool password = false) {
        if (password) e.setPasswordCharacter(0x2022);
        e.setTextToShowWhenEmpty(emptyHint, theme::live(ThemeToken::SecondaryText).withAlpha(0.5f));
        e.setText(val, juce::dontSendNotification);
        addAndMakeVisible(e);
    };

    const std::string defModelHint = "Auto: " + LocalGgufClient::defaultModelPath().string();
    setupEdit(localModelEdit_, prefs_.assistLocalModelPath, defModelHint.c_str());

    browseModelBtn_.onClick = [this]() {
        const auto startFile = juce::File(LocalGgufClient::resolveModelPath(prefs_).string());
        chooser_ = std::make_unique<juce::FileChooser>("Select GGUF Model (model.gguf)", startFile, "*.gguf");
        juce::Component::SafePointer<SettingsAiAssistTab> safeThis(this);
        chooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safeThis](const juce::FileChooser& fc) {
                if (!safeThis) return;
                const auto f = fc.getResult();
                if (f.existsAsFile()) {
                    safeThis->localModelEdit_.setText(f.getFullPathName(), juce::dontSendNotification);
                    const auto info = LocalGgufClient::inspectModelFile(
                        std::filesystem::path(f.getFullPathName().toStdString()));
                    safeThis->statusLbl_.setColour(
                        juce::Label::textColourId,
                        (info.validMagic && !info.isPlaceholder) ? theme::live(ThemeToken::WireCv) : juce::Colour(0xfff59e0bu));
                    safeThis->statusLbl_.setText(juce::String(info.diagnostic), juce::dontSendNotification);
                    StudioPreferences tmp = safeThis->prefs_;
                    safeThis->applyPreferencesTo(tmp);
                    const auto suite = LocalGgufClient::inspectMultiLoraSuite(tmp);
                    safeThis->loraStatusLbl_.setColour(
                        juce::Label::textColourId,
                        suite.readyCount > 0 ? theme::live(ThemeToken::WireCv) : theme::live(ThemeToken::SecondaryText));
                    safeThis->loraStatusLbl_.setText(juce::String(suite.summaryText), juce::dontSendNotification);
                }
            });
    };
    addAndMakeVisible(browseModelBtn_);

    gpuModeCombo_.addItem("Auto (GPU when available)", 1);
    gpuModeCombo_.addItem("Prefer GPU (Vulkan / CUDA)", 2);
    gpuModeCombo_.addItem("CPU Only (AVX2)", 3);
    int gpuId = 1;
    if (prefs_.assistLocalGpuMode == "GPU") gpuId = 2;
    else if (prefs_.assistLocalGpuMode == "CPU") gpuId = 3;
    gpuModeCombo_.setSelectedId(gpuId, juce::dontSendNotification);
    addAndMakeVisible(gpuModeCombo_);

    gpuLayersCombo_.addItem("All Layers (99)", 1);
    gpuLayersCombo_.addItem("48 GPU Layers", 2);
    gpuLayersCombo_.addItem("24 GPU Layers", 3);
    gpuLayersCombo_.addItem("0 Layers (CPU)", 4);
    int layId = 1;
    if (prefs_.assistLocalGpuLayers == 48) layId = 2;
    else if (prefs_.assistLocalGpuLayers == 24) layId = 3;
    else if (prefs_.assistLocalGpuLayers == 0) layId = 4;
    gpuLayersCombo_.setSelectedId(layId, juce::dontSendNotification);
    addAndMakeVisible(gpuLayersCombo_);

    tokenLimitCombo_.addItem("Auto (Trained Default: 1.5K - 3.5K tok)", 1);
    tokenLimitCombo_.addItem("Extended (4,096 tok override)", 2);
    tokenLimitCombo_.addItem("Large Single-Shot (6,144 tok override)", 3);
    tokenLimitCombo_.addItem("Max Single-Shot (8,192 tok override)", 4);
    int tokId = 1;
    if (prefs_.assistLocalMaxTokensOverride >= 8192) tokId = 4;
    else if (prefs_.assistLocalMaxTokensOverride >= 6144) tokId = 3;
    else if (prefs_.assistLocalMaxTokensOverride >= 4096) tokId = 2;
    tokenLimitCombo_.setSelectedId(tokId, juce::dontSendNotification);

    auto refreshTokenWarn = [this]() {
        const int sid = tokenLimitCombo_.getSelectedId();
        if (sid > 1) {
            tokenWarnLbl_.setColour(juce::Label::textColourId, juce::Colour(0xfff59e0bu));
            tokenWarnLbl_.setText("Warning: model was not trained above ~3,584 tok; higher caps are slower & may drift or loop.",
                                  juce::dontSendNotification);
        } else {
            tokenWarnLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
            tokenWarnLbl_.setText("Default uses trained budgets (1.5K-3.5K tok) with repeat-loop, scope-lock & GLSL/WebView guards.",
                                  juce::dontSendNotification);
        }
    };
    tokenLimitCombo_.onChange = refreshTokenWarn;
    tokenLimitCombo_.setTooltip("Override max tokens generated by local model.gguf (default matches fine-tuned training length)");
    addAndMakeVisible(tokenLimitCombo_);

    tokenWarnLbl_.setFont(10.0f);
    refreshTokenWarn();
    addAndMakeVisible(tokenWarnLbl_);

    setupEdit(endpointEdit_, prefs_.assistByokEndpoint, "http://127.0.0.1:11434/api/chat");
    setupEdit(modelEdit_, prefs_.assistByokModel, "llama3.2 / gpt-4o-mini / claude-sonnet-4");
    setupEdit(keyEdit_, prefs_.assistByokApiKey, "Optional - offline/local modes require zero API keys", true);
    setupEdit(styleFolderEdit_, prefs_.assistStyleFolder, "Optional folder containing style.md + references/");

    browseStyleBtn_.onClick = [this]() {
        chooser_ = std::make_unique<juce::FileChooser>("Choose AI Style Folder", StudioPreferences::libraryRootDir());
        juce::Component::SafePointer<SettingsAiAssistTab> safeThis(this);
        chooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
            [safeThis](const juce::FileChooser& fc) {
                if (!safeThis) return;
                const auto dir = fc.getResult();
                if (dir.isDirectory())
                    safeThis->styleFolderEdit_.setText(dir.getFullPathName(), juce::dontSendNotification);
            });
    };
    addAndMakeVisible(browseStyleBtn_);

    styleEnableToggle_.setToggleState(prefs_.assistStyleEnabled, juce::dontSendNotification);
    addAndMakeVisible(styleEnableToggle_);

    mcpSyncToggle_.setToggleState(prefs_.mcpLiveSyncEnabled, juce::dontSendNotification);
    addAndMakeVisible(mcpSyncToggle_);

    multiLoraToggle_.setToggleState(prefs_.assistLocalMultiLoraEnabled, juce::dontSendNotification);
    multiLoraToggle_.setTooltip("Automatically route DSP, UI/Shaders, Edit, and Game scopes to lora_<role>.gguf adapters when real weights exist");
    addAndMakeVisible(multiLoraToggle_);

    grammarToggle_.setToggleState(prefs_.assistLocalUseGrammar, juce::dontSendNotification);
    grammarToggle_.setTooltip("Constrain local GGUF output tokens with assets/models/plugit_json.gbnf so syntax errors cannot occur");
    addAndMakeVisible(grammarToggle_);

    exportMcpbBtn_.setColour(juce::TextButton::buttonColourId, theme::live(ThemeToken::Hover));
    exportMcpbBtn_.setColour(juce::TextButton::textColourOffId, theme::live(ThemeToken::MainAccent));
    exportMcpbBtn_.onClick = [this]() {
        const auto defaultOut = StudioPreferences::libraryRootDir().getChildFile("plugit-docs.mcpb");
        chooser_ = std::make_unique<juce::FileChooser>("Export plugit-docs.mcpb Bundle", defaultOut, "*.mcpb");
        juce::Component::SafePointer<SettingsAiAssistTab> safeThis(this);
        chooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
            [safeThis](const juce::FileChooser& fc) {
                if (!safeThis) return;
                auto f = fc.getResult();
                if (f == juce::File{}) return;
                if (!f.hasFileExtension(".mcpb")) f = f.withFileExtension(".mcpb");
                std::string err;
                const bool ok = model::McpbArchiveWriter::buildPlugitDocsMcpb(
                    std::filesystem::path(f.getFullPathName().toStdString()),
                    safeThis->processor_.registry(),
                    "plugit-mcp",
                    &err);
                safeThis->statusLbl_.setText(
                    ok ? ("Exported zero-key plugit-docs.mcpb (" + f.getFileName() + ")") : juce::String(err),
                    juce::dontSendNotification);
            });
    };
    addAndMakeVisible(exportMcpbBtn_);

    copyMcpConfigBtn_.onClick = [this]() {
        const nlohmann::json cfg = {
            {"mcpServers", {
                {"plugit-docs", {
                    {"command", "plugit-mcp"},
                    {"args", {"--stdio"}}
                }}
            }}
        };
        juce::SystemClipboard::copyTextToClipboard(cfg.dump(2));
        statusLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::WireCv));
        statusLbl_.setText("Copied Claude Desktop / Cursor plugit-mcp JSON config to clipboard.", juce::dontSendNotification);
    };
    addAndMakeVisible(copyMcpConfigBtn_);

    testByokBtn_.onClick = [this]() {
        const int id = providerCombo_.getSelectedId();
        if (id == 1) {
            statusLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::WireCv));
            statusLbl_.setText("Offline Deterministic Assist Engine READY ("
                                   + juce::String(processor_.registry().count())
                                   + " nodes, 0 API keys required).", juce::dontSendNotification);
            return;
        }
        if (id == 2) {
            StudioPreferences tmp = prefs_;
            applyPreferencesTo(tmp);
            const auto info = LocalGgufClient::inspectModelFile(LocalGgufClient::resolveModelPath(tmp));
            const auto hw = LocalGgufClient::probeHardwareStatus(tmp);
            const auto suite = LocalGgufClient::inspectMultiLoraSuite(tmp);
            const bool realOk = info.exists && info.validMagic && !info.isPlaceholder;
            statusLbl_.setColour(juce::Label::textColourId,
                                 realOk ? theme::live(ThemeToken::WireCv) : juce::Colour(0xfff59e0bu));
            statusLbl_.setText(juce::String(info.diagnostic + " | " + hw.summaryText), juce::dontSendNotification);
            loraStatusLbl_.setColour(juce::Label::textColourId,
                                     suite.readyCount > 0 ? theme::live(ThemeToken::WireCv) : theme::live(ThemeToken::SecondaryText));
            loraStatusLbl_.setText(juce::String(suite.summaryText), juce::dontSendNotification);
            return;
        }
        StudioPreferences tmpPrefs = prefs_;
        tmpPrefs.assistByokProvider = (id == 3) ? "Ollama" : (id == 4 ? "OpenAI" : (id == 5 ? "Anthropic" : (id == 6 ? "Gemini" : "Custom")));
        tmpPrefs.assistByokEndpoint = endpointEdit_.getText().trim().toStdString();
        tmpPrefs.assistByokModel = modelEdit_.getText().trim().toStdString();
        tmpPrefs.assistByokApiKey = keyEdit_.getText().trim().toStdString();

        nlohmann::json outline;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            outline = model::AssistEngine::buildStructuralOutline(processor_.patchDocument());
        }
        statusLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
        statusLbl_.setText("Testing " + juce::String(tmpPrefs.assistByokProvider) + " endpoint...", juce::dontSendNotification);

        cancelTestFlag_->store(true, std::memory_order_release);
        cancelTestFlag_ = std::make_shared<std::atomic<bool>>(false);
        juce::Component::SafePointer<SettingsAiAssistTab> safeThis(this);
        AssistByokClient::testEndpointAsync(
            std::move(tmpPrefs), std::move(outline), cancelTestFlag_,
            [safeThis](bool ok, std::string message) {
                if (!safeThis) return;
                safeThis->statusLbl_.setColour(
                    juce::Label::textColourId,
                    ok ? theme::live(ThemeToken::WireCv) : juce::Colour(0xfff59e0bu));
                safeThis->statusLbl_.setText(juce::String(message), juce::dontSendNotification);
            });
    };
    addAndMakeVisible(testByokBtn_);

    const auto initInfo = LocalGgufClient::inspectModelFile(LocalGgufClient::resolveModelPath(prefs_));
    const auto initHw = LocalGgufClient::probeHardwareStatus(prefs_);
    const auto initSuite = LocalGgufClient::inspectMultiLoraSuite(prefs_);
    statusLbl_.setFont(10.5f);
    statusLbl_.setColour(juce::Label::textColourId,
                         (initInfo.validMagic && !initInfo.isPlaceholder) ? theme::live(ThemeToken::WireCv) : theme::live(ThemeToken::MainAccent));
    statusLbl_.setText(juce::String(initInfo.diagnostic + " | " + initHw.summaryText), juce::dontSendNotification);
    addAndMakeVisible(statusLbl_);

    loraStatusLbl_.setFont(10.0f);
    loraStatusLbl_.setColour(juce::Label::textColourId,
                             initSuite.readyCount > 0 ? theme::live(ThemeToken::WireCv) : theme::live(ThemeToken::SecondaryText));
    loraStatusLbl_.setText(juce::String(initSuite.summaryText), juce::dontSendNotification);
    addAndMakeVisible(loraStatusLbl_);

    const auto inboxDir = StudioPreferences::prefsFile().getParentDirectory().getChildFile("mcp_inbox");
    inboxInfoLbl_.setFont(10.5f);
    inboxInfoLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    inboxInfoLbl_.setText("MCP Live Inbox: " + inboxDir.getFullPathName(), juce::dontSendNotification);
    addAndMakeVisible(inboxInfoLbl_);
}

SettingsAiAssistTab::~SettingsAiAssistTab()
{
    if (cancelTestFlag_)
        cancelTestFlag_->store(true, std::memory_order_release);
}

void SettingsAiAssistTab::applyPreferences()
{
    applyPreferencesTo(prefs_);
}

void SettingsAiAssistTab::applyPreferencesTo(StudioPreferences& target) const
{
    const int id = providerCombo_.getSelectedId();
    if (id == 1) {
        target.assistEngineMode = "Deterministic";
        target.assistByokProvider = "Offline";
    } else if (id == 2) {
        target.assistEngineMode = "Local";
        target.assistByokProvider = "LocalGguf";
    } else {
        target.assistEngineMode = "Cloud";
        target.assistByokProvider = (id == 3) ? "Ollama"
            : (id == 4 ? "OpenAI"
            : (id == 5 ? "Anthropic"
            : (id == 6 ? "Gemini" : "Custom")));
    }

    target.assistLocalModelPath = localModelEdit_.getText().trim().toStdString();
    const int gpuSel = gpuModeCombo_.getSelectedId();
    target.assistLocalGpuMode = (gpuSel == 2) ? "GPU" : (gpuSel == 3 ? "CPU" : "Auto");
    const int laySel = gpuLayersCombo_.getSelectedId();
    target.assistLocalGpuLayers = (laySel == 2) ? 48 : (laySel == 3 ? 24 : (laySel == 4 ? 0 : 99));
    const int tokSel = tokenLimitCombo_.getSelectedId();
    target.assistLocalMaxTokensOverride = (tokSel == 2) ? 4096 : (tokSel == 3 ? 6144 : (tokSel == 4 ? 8192 : 0));

    target.assistByokEndpoint = endpointEdit_.getText().trim().toStdString();
    target.assistByokModel = modelEdit_.getText().trim().toStdString();
    target.assistByokApiKey = keyEdit_.getText().trim().toStdString();
    target.assistStyleFolder = styleFolderEdit_.getText().trim().toStdString();
    target.assistStyleEnabled = styleEnableToggle_.getToggleState();
    target.mcpLiveSyncEnabled = mcpSyncToggle_.getToggleState();
    target.assistLocalMultiLoraEnabled = multiLoraToggle_.getToggleState();
    target.assistLocalUseGrammar = grammarToggle_.getToggleState();
}

void SettingsAiAssistTab::paint(juce::Graphics& g)
{
    g.fillAll(theme::live(ThemeToken::Surfaces));
}

void SettingsAiAssistTab::resized()
{
    auto b = getLocalBounds();
    hdrLbl_.setBounds(b.removeFromTop(20));
    b.removeFromTop(4);

    auto placeRow = [&](juce::Label& l, juce::Component& c) {
        auto r = b.removeFromTop(22);
        l.setBounds(r.removeFromLeft(144));
        c.setBounds(r);
        b.removeFromTop(4);
    };

    placeRow(providerLbl_, providerCombo_);

    {
        auto r = b.removeFromTop(22);
        localModelLbl_.setBounds(r.removeFromLeft(144));
        browseModelBtn_.setBounds(r.removeFromRight(84));
        r.removeFromRight(6);
        localModelEdit_.setBounds(r);
        b.removeFromTop(4);
    }

    {
        auto r = b.removeFromTop(22);
        gpuModeLbl_.setBounds(r.removeFromLeft(144));
        const int halfW = std::max(80, (r.getWidth() - 6) / 2);
        gpuModeCombo_.setBounds(r.removeFromLeft(halfW));
        r.removeFromLeft(6);
        gpuLayersCombo_.setBounds(r);
        b.removeFromTop(4);
    }

    placeRow(tokenLimitLbl_, tokenLimitCombo_);
    {
        auto wr = b.removeFromTop(14);
        tokenWarnLbl_.setBounds(wr.withTrimmedLeft(144));
        b.removeFromTop(3);
    }

    placeRow(endpointLbl_, endpointEdit_);
    placeRow(modelLbl_, modelEdit_);
    placeRow(keyLbl_, keyEdit_);

    {
        auto r = b.removeFromTop(22);
        styleLbl_.setBounds(r.removeFromLeft(144));
        browseStyleBtn_.setBounds(r.removeFromRight(84));
        r.removeFromRight(6);
        styleFolderEdit_.setBounds(r);
        b.removeFromTop(5);
    }

    {
        auto r = b.removeFromTop(22);
        const int half = std::max(120, (r.getWidth() - 8) / 2);
        styleEnableToggle_.setBounds(r.removeFromLeft(half));
        r.removeFromLeft(8);
        mcpSyncToggle_.setBounds(r);
        b.removeFromTop(3);
    }
    {
        auto r = b.removeFromTop(22);
        const int half = std::max(120, (r.getWidth() - 8) / 2);
        multiLoraToggle_.setBounds(r.removeFromLeft(half));
        r.removeFromLeft(8);
        grammarToggle_.setBounds(r);
        b.removeFromTop(6);
    }

    auto btnRow = b.removeFromTop(25);
    exportMcpbBtn_.setBounds(btnRow.removeFromLeft(195));
    btnRow.removeFromLeft(8);
    copyMcpConfigBtn_.setBounds(btnRow.removeFromLeft(175));
    btnRow.removeFromLeft(8);
    testByokBtn_.setBounds(btnRow.removeFromLeft(168));
    b.removeFromTop(5);
    statusLbl_.setBounds(b.removeFromTop(18));
    b.removeFromTop(2);
    loraStatusLbl_.setBounds(b.removeFromTop(17));
    b.removeFromTop(2);
    inboxInfoLbl_.setBounds(b.removeFromTop(17));
}

} // namespace plugit::editor
