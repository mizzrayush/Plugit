#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace plugit::editor {

struct WebUiTemplate {
    std::string id;
    std::string name;
    std::string description;
    std::string html;
    std::string css;
    std::string js;
};

class SceneWebUiEditorPanel final : public juce::Component,
                                    private juce::Timer {
public:
    explicit SceneWebUiEditorPanel(runtime::PlugitAudioProcessor& processor);
    ~SceneWebUiEditorPanel() override;

    [[nodiscard]] static const std::vector<WebUiTemplate>& starterTemplates();
    [[nodiscard]] static const WebUiTemplate* findTemplate(std::string_view id);

    void refreshFromScene();
    void applyToScene();
    bool applyTemplateById(std::string_view id);
    bool exportToDirectory(const juce::File& dir);
    int importFromDirectory(const juce::File& dir);

    void paint(juce::Graphics& g) override;
    void resized() override;

    std::function<void()> onWebUiChanged;

private:
    void setActiveTab(int tabIdx);
    void timerCallback() override;
    void showFilesMenu();
    void toggleEditOutside();
    void pollExternalFiles();
    void syncEditorToWatchedFiles();
    void triggerImportFolder();
    void triggerImportSingleFile();
    void triggerExportFolder();

    runtime::PlugitAudioProcessor& processor_;
    bool syncing_ = false;
    bool suppressingWatchedWrite_ = false;
    int activeTab_ = 0; // 0 = HTML, 1 = CSS, 2 = JS

    juce::Label headerLbl_{"", "WEBVIEW2 HTML / CSS / JS"};
    juce::Label sdkStatusLbl_{"", ""};
    juce::ToggleButton useWebViewToggle_{"Enable WebView2 Custom UI"};
    juce::ComboBox templateCombo_;
    juce::TextButton loadTemplateBtn_{"Load Template"};

    juce::TextButton htmlTabBtn_{"HTML"};
    juce::TextButton cssTabBtn_{"CSS"};
    juce::TextButton jsTabBtn_{"JS"};
    juce::TextButton applyReloadBtn_{"Apply & Reload"};
    juce::TextButton filesSyncBtn_{"Files & IDE v"};
    juce::Label statusLbl_{"", "Ready"};

    juce::CodeDocument htmlDoc_, cssDoc_, jsDoc_;
    juce::CPlusPlusCodeTokeniser tokeniser_;
    std::unique_ptr<juce::CodeEditorComponent> htmlEditor_;
    std::unique_ptr<juce::CodeEditorComponent> cssEditor_;
    std::unique_ptr<juce::CodeEditorComponent> jsEditor_;

    bool watchingExternal_ = false;
    juce::File watchedDir_;
    std::array<juce::File, 3> watchedFiles_;
    std::array<juce::Time, 3> watchedMod_;
    std::array<int64_t, 3> watchedSize_{-1, -1, -1};
    int externalReloadCountdown_ = 0;
    std::unique_ptr<juce::FileChooser> fileChooser_;
};

} // namespace plugit::editor
