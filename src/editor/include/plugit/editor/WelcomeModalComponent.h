#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/editor/StudioPreferences.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <functional>
#include <memory>
#include <vector>

namespace plugit::editor {

/**
 * @brief 100% Local Start Screen ("Plugit Hub") with Home | Templates | Recent switch,
 *        Create New Project purpose wizard, custom-painted live thumbnail cards,
 *        and right-click Show in Explorer / Locate... on local recent projects (<=200).
 */
class WelcomeModalComponent final : public juce::Component,
                                    private juce::Timer {
public:
    WelcomeModalComponent(runtime::PlugitAudioProcessor& processor, StudioPreferences& prefs);
    ~WelcomeModalComponent() override;

    void paint(juce::Graphics& g) override;
    void resized() override;
    [[nodiscard]] static std::string resolveWizardPresetId(int menuId);

    std::function<void()> onOpenPerform;
    std::function<void()> onOpenCreate;
    std::function<void()> onNewBlankProject;
    std::function<void(bool isFactory, const std::string& idOrPath)> onLoadPatch;
    std::function<void()> onOpenFile;
    std::function<void()> onOpenLearn;
    std::function<void()> onDismiss;

    [[nodiscard]] bool isSkipOnStartupChecked() const noexcept { return skipToggle_.getToggleState(); }

private:
    enum class HubTab { Home = 0, Templates = 1, Recent = 2 };

    struct QuickCard {
        bool isFactory = true;
        bool isMissing = false;
        std::string idOrPath;
        juce::String title;
        juce::String subtitle;
        uint32_t accent = 0xff22d3ee;
    };

    void rebuildCards();
    void showNewProjectWizard();
    void timerCallback() override;

    runtime::PlugitAudioProcessor& processor_;
    StudioPreferences& prefs_;
    HubTab activeTab_ = HubTab::Home;
    float openAlpha_ = 0.0f;

    juce::TextButton tabHomeBtn_{"Home"};
    juce::TextButton tabTemplatesBtn_{"Local Templates"};
    juce::TextButton tabRecentBtn_{"Recent"};
    juce::TextButton closeBtn_{"x"};
    juce::TextButton performBtn_{"OPEN PERFORM"};
    juce::TextButton createBtn_{"OPEN CREATE"};
    juce::TextButton newBlankBtn_{"+ New Project..."};
    juce::TextButton openFileBtn_{"Open .plugit..."};
    juce::TextButton learnBtn_{"Learn (74 Lessons)"};
    juce::ToggleButton skipToggle_{"Skip this on startup"};
    juce::TextButton clearRecentBtn_{"Clear Recent"};

    juce::Viewport gridViewport_;
    juce::Component gridContent_;
    std::vector<QuickCard> cards_;
    std::vector<std::unique_ptr<juce::Component>> cardWidgets_;
    std::unique_ptr<juce::FileChooser> locateChooser_;

    juce::Rectangle<int> dialogBounds_;
    juce::Rectangle<int> performCardBounds_;
    juce::Rectangle<int> createCardBounds_;
    int sectionHeaderY_ = 0;
};

} // namespace plugit::editor
