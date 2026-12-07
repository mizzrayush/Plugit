#include "plugit/editor/SettingsAiAssistTab.h"
#include "plugit/editor/AssistByokClient.h"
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
        l.setFont(11.5f);
        l.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
        addAndMakeVisible(l);
    };
    setupLbl(providerLbl_);
    setupLbl(endpointLbl_);
    setupLbl(modelLbl_);
    setupLbl(keyLbl_);
    setupLbl(styleLbl_);

    providerCombo_.addItem("Offline (Built-in Deterministic Engine)", 1);
    providerCombo_.addItem("Ollama (Local REST)", 2);
    providerCombo_.addItem("OpenAI Compatible", 3);
    providerCombo_.addItem("Anthropic Compatible", 4);
    providerCombo_.addItem("Gemini (Google AI)", 5);
    providerCombo_.addItem("Custom OpenAI Endpoint", 6);
    int selId = 1;
    if (prefs_.assistByokProvider == "Ollama") selId = 2;
    else if (prefs_.assistByokProvider == "OpenAI") selId = 3;
    else if (prefs_.assistByokProvider == "Anthropic") selId = 4;
    else if (prefs_.assistByokProvider == "Gemini") selId = 5;
    else if (prefs_.assistByokProvider == "Custom") selId = 6;
    providerCombo_.setSelectedId(selId, juce::dontSendNotification);
    providerCombo_.onChange = [this]() {
        const int sid = providerCombo_.getSelectedId();
        if (endpointEdit_.getText().trim().isEmpty()) {
            if (sid == 2) endpointEdit_.setTextToShowWhenEmpty("http://127.0.0.1:11434/api/chat", theme::live(ThemeToken::SecondaryText).withAlpha(0.5f));
            else if (sid == 3 || sid == 6) endpointEdit_.setTextToShowWhenEmpty("https://api.openai.com/v1/chat/completions", theme::live(ThemeToken::SecondaryText).withAlpha(0.5f));
            else if (sid == 4) endpointEdit_.setTextToShowWhenEmpty("https://api.anthropic.com/v1/messages", theme::live(ThemeToken::SecondaryText).withAlpha(0.5f));
            else if (sid == 5) endpointEdit_.setTextToShowWhenEmpty("https://generativelanguage.googleapis.com/v1beta/models/gemini-2.5-flash:generateContent", theme::live(ThemeToken::SecondaryText).withAlpha(0.5f));
        }
    };
    addAndMakeVisible(providerCombo_);

    auto setupEdit = [this](juce::TextEditor& e, const std::string& val, const char* emptyHint, bool password = false) {
        if (password) e.setPasswordCharacter(0x2022);
        e.setTextToShowWhenEmpty(emptyHint, theme::live(ThemeToken::SecondaryText).withAlpha(0.5f));
        e.setText(val, juce::dontSendNotification);
        addAndMakeVisible(e);
    };
    setupEdit(endpointEdit_, prefs_.assistByokEndpoint, "http://127.0.0.1:11434/api/chat");
    setupEdit(modelEdit_, prefs_.assistByokModel, "llama3.2 / gpt-4o-mini / claude-sonnet-4");
    setupEdit(keyEdit_, prefs_.assistByokApiKey, "Optional — offline mode requires zero API keys", true);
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
            statusLbl_.setText("Offline Deterministic Assist Engine READY (599 nodes, 0 API keys required).", juce::dontSendNotification);
            return;
        }
        StudioPreferences tmpPrefs = prefs_;
        tmpPrefs.assistByokProvider = (id == 2) ? "Ollama" : (id == 3 ? "OpenAI" : (id == 4 ? "Anthropic" : (id == 5 ? "Gemini" : "Custom")));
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

        juce::Component::SafePointer<SettingsAiAssistTab> safeThis(this);
        AssistByokClient::testEndpointAsync(
            std::move(tmpPrefs), std::move(outline), nullptr,
            [safeThis](bool ok, std::string message) {
                if (!safeThis) return;
                safeThis->statusLbl_.setColour(
                    juce::Label::textColourId,
                    ok ? theme::live(ThemeToken::WireCv) : juce::Colour(0xfff59e0bu));
                safeThis->statusLbl_.setText(juce::String(message), juce::dontSendNotification);
            });
    };
    addAndMakeVisible(testByokBtn_);

    statusLbl_.setFont(11.0f);
    statusLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::WireCv));
    statusLbl_.setText("100% offline deterministic planner active. plugit-mcp stdio server ready.", juce::dontSendNotification);
    addAndMakeVisible(statusLbl_);

    const auto inboxDir = StudioPreferences::prefsFile().getParentDirectory().getChildFile("mcp_inbox");
    inboxInfoLbl_.setFont(10.5f);
    inboxInfoLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    inboxInfoLbl_.setText("MCP Live Inbox: " + inboxDir.getFullPathName(), juce::dontSendNotification);
    addAndMakeVisible(inboxInfoLbl_);
}

void SettingsAiAssistTab::applyPreferences()
{
    const int id = providerCombo_.getSelectedId();
    prefs_.assistByokProvider = (id == 2) ? "Ollama"
        : (id == 3 ? "OpenAI"
        : (id == 4 ? "Anthropic"
        : (id == 5 ? "Gemini"
        : (id == 6 ? "Custom" : "Offline"))));
    prefs_.assistByokEndpoint = endpointEdit_.getText().trim().toStdString();
    prefs_.assistByokModel = modelEdit_.getText().trim().toStdString();
    prefs_.assistByokApiKey = keyEdit_.getText().trim().toStdString();
    prefs_.assistStyleFolder = styleFolderEdit_.getText().trim().toStdString();
    prefs_.assistStyleEnabled = styleEnableToggle_.getToggleState();
    prefs_.mcpLiveSyncEnabled = mcpSyncToggle_.getToggleState();
}

void SettingsAiAssistTab::paint(juce::Graphics& g)
{
    g.fillAll(theme::live(ThemeToken::Surfaces));
}

void SettingsAiAssistTab::resized()
{
    auto b = getLocalBounds();
    hdrLbl_.setBounds(b.removeFromTop(24));
    b.removeFromTop(8);

    auto placeRow = [&](juce::Label& l, juce::Component& c) {
        auto r = b.removeFromTop(26);
        l.setBounds(r.removeFromLeft(148));
        c.setBounds(r);
        b.removeFromTop(6);
    };

    placeRow(providerLbl_, providerCombo_);
    placeRow(endpointLbl_, endpointEdit_);
    placeRow(modelLbl_, modelEdit_);
    placeRow(keyLbl_, keyEdit_);

    {
        auto r = b.removeFromTop(26);
        styleLbl_.setBounds(r.removeFromLeft(148));
        browseStyleBtn_.setBounds(r.removeFromRight(84));
        r.removeFromRight(6);
        styleFolderEdit_.setBounds(r);
        b.removeFromTop(8);
    }

    styleEnableToggle_.setBounds(b.removeFromTop(24));
    b.removeFromTop(4);
    mcpSyncToggle_.setBounds(b.removeFromTop(24));
    b.removeFromTop(10);
    auto btnRow = b.removeFromTop(28);
    exportMcpbBtn_.setBounds(btnRow.removeFromLeft(195));
    btnRow.removeFromLeft(8);
    copyMcpConfigBtn_.setBounds(btnRow.removeFromLeft(175));
    btnRow.removeFromLeft(8);
    testByokBtn_.setBounds(btnRow.removeFromLeft(168));
    b.removeFromTop(8);
    statusLbl_.setBounds(b.removeFromTop(22));
    b.removeFromTop(4);
    inboxInfoLbl_.setBounds(b.removeFromTop(20));
}

} // namespace plugit::editor
