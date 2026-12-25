#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/editor/StudioPreferences.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <functional>
#include <memory>

namespace plugit::editor {

class SettingsAiAssistTab final : public juce::Component {
public:
    SettingsAiAssistTab(StudioPreferences& prefs, runtime::PlugitAudioProcessor& processor);
    ~SettingsAiAssistTab() override;

    void applyPreferences();
    void applyPreferencesTo(StudioPreferences& target) const;
    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    StudioPreferences& prefs_;
    runtime::PlugitAudioProcessor& processor_;

    juce::Label hdrLbl_{"", "AI Assist, Style Folders & Local plugit-mcp"};
    juce::Label providerLbl_{"", "AI Engine Mode"};
    juce::ComboBox providerCombo_;
    juce::Label localModelLbl_{"", "Local GGUF Model"};
    juce::TextEditor localModelEdit_;
    juce::TextButton browseModelBtn_{"Browse..."};
    juce::Label gpuModeLbl_{"", "GPU Acceleration"};
    juce::ComboBox gpuModeCombo_;
    juce::ComboBox gpuLayersCombo_;
    juce::Label tokenLimitLbl_{"", "Local Token Cap"};
    juce::ComboBox tokenLimitCombo_;
    juce::Label tokenWarnLbl_;
    juce::Label endpointLbl_{"", "BYOK Endpoint URL"};
    juce::TextEditor endpointEdit_;
    juce::Label modelLbl_{"", "Model ID"};
    juce::TextEditor modelEdit_;
    juce::Label keyLbl_{"", "API Key (Optional)"};
    juce::TextEditor keyEdit_;

    juce::Label styleLbl_{"", "Active style.md Folder"};
    juce::TextEditor styleFolderEdit_;
    juce::TextButton browseStyleBtn_{"Browse..."};
    juce::ToggleButton styleEnableToggle_{"Enable Style Rules & References Image Extraction"};
    juce::ToggleButton mcpSyncToggle_{"Enable plugit-mcp Live Studio Undo Sync Bridge"};
    juce::ToggleButton multiLoraToggle_{"Use Specialist LoRAs (dsp / ui / edit / game)"};
    juce::ToggleButton grammarToggle_{"Enforce GBNF JSON Grammar"};
    juce::TextButton exportMcpbBtn_{"Export plugit-docs.mcpb..."};
    juce::TextButton copyMcpConfigBtn_{"Copy MCP Client JSON"};
    juce::TextButton testByokBtn_{"Test Engine / Endpoint"};
    juce::Label statusLbl_;
    juce::Label loraStatusLbl_;
    juce::Label inboxInfoLbl_;
    std::unique_ptr<juce::FileChooser> chooser_;
    std::shared_ptr<std::atomic<bool>> cancelTestFlag_{std::make_shared<std::atomic<bool>>(false)};
};

} // namespace plugit::editor
