#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include "plugit/runtime/PlugitAudioProcessor.h"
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

class SceneWebUiEditorPanel final : public juce::Component {
public:
    explicit SceneWebUiEditorPanel(runtime::PlugitAudioProcessor& processor);
    ~SceneWebUiEditorPanel() override = default;

    [[nodiscard]] static const std::vector<WebUiTemplate>& starterTemplates();
    [[nodiscard]] static const WebUiTemplate* findTemplate(std::string_view id);

    void refreshFromScene();
    void applyToScene();
    bool applyTemplateById(std::string_view id);

    void paint(juce::Graphics& g) override;
    void resized() override;

    std::function<void()> onWebUiChanged;

private:
    void setActiveTab(int tabIdx);

    runtime::PlugitAudioProcessor& processor_;
    bool syncing_ = false;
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
    juce::Label statusLbl_{"", "Ready"};

    juce::CodeDocument htmlDoc_, cssDoc_, jsDoc_;
    juce::CPlusPlusCodeTokeniser tokeniser_;
    std::unique_ptr<juce::CodeEditorComponent> htmlEditor_;
    std::unique_ptr<juce::CodeEditorComponent> cssEditor_;
    std::unique_ptr<juce::CodeEditorComponent> jsEditor_;
};

} // namespace plugit::editor
