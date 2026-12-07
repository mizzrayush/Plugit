#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/editor/ModulePackBrowserPanel.h"
#include "plugit/editor/RackModulePresetSelector.h"
#include "plugit/editor/StudioPreferences.h"
#include "plugit/model/ModulePackager.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <functional>
#include <memory>

namespace plugit::editor {

class ModulePackDialog final : public juce::Component {
public:
    ModulePackDialog(runtime::PlugitAudioProcessor& processor,
                     uint64_t selectedNodeId,
                     StudioPreferences* prefs = nullptr);

    void setActiveTab(int tabIndex);
    [[nodiscard]] int activeTab() const noexcept { return activeTab_; }
    void insertFactoryRackModule(const std::string& specId);

    void paint(juce::Graphics& g) override;
    void resized() override;

    std::function<void()> onDismiss;
    std::function<void()> onPatchMutated;

private:
    void exportSingleModule();
    void exportSelectedNodesAsPack();
    void saveNodePreset();
    void importModuleOrPack();

    runtime::PlugitAudioProcessor& processor_;
    uint64_t selectedNodeId_ = 0;
    StudioPreferences ownedFallbackPrefs_;
    StudioPreferences& prefs_;
    int activeTab_ = 0; // 0 = Pack & Export, 1 = Installed Packs, 2 = 30 Factory Racks & .plugmprst

    juce::Label titleLbl_{"", "Module Packager & Factory Rack Library (.plugmod / .plugmodpack / .plugmprst)"};
    juce::TextButton tabPackBtn_{"Pack & Export"};
    juce::TextButton tabBrowserBtn_{"Installed Packs"};
    juce::TextButton tabFactoryBtn_{"30 Factory Racks"};
    juce::TextButton closeBtn_{"Close"};

    // Tab 0: Pack & Export
    juce::TextEditor nameEdit_;
    juce::TextEditor authorEdit_;
    juce::TextEditor versionEdit_;
    juce::TextEditor categoryEdit_;
    juce::TextButton exportModBtn_{"Export Single .plugmod"};
    juce::TextButton exportPackBtn_{"Bundle Containers -> .plugmodpack"};
    juce::TextButton savePresetBtn_{"Save Node Preset (.plugmprst)"};
    juce::TextButton importBtn_{"Import & Instantiate..."};
    juce::Label statusLbl_;

    // Tab 1 & Tab 2 embedded sub-panels
    std::unique_ptr<ModulePackBrowserPanel> browserPanel_;
    std::unique_ptr<RackModulePresetSelector> rackSelector_;

    std::unique_ptr<juce::FileChooser> chooser_;
    juce::Rectangle<int> dialogBounds_;
};

} // namespace plugit::editor
