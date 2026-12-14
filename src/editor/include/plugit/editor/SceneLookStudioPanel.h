#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include "plugit/model/LookLibraryStore.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <array>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace plugit::editor {

class SceneLookStudioPanel final : public juce::Component {
public:
    explicit SceneLookStudioPanel(runtime::PlugitAudioProcessor& processor);
    ~SceneLookStudioPanel() override;

    void setUserLooksDirectory(std::filesystem::path dir);
    [[nodiscard]] const std::filesystem::path& userLooksDirectory() const noexcept { return userLooksDir_; }

    void refreshFromScene();
    void refreshLookCards();

    bool applyLookById(const std::string& id);
    bool saveCurrentLookPack(const std::string& name, const std::string& category, const std::string& desc = {});
    bool importFontFile(const juce::File& fontFile);
    bool embedBackgroundImageFile(const juce::File& imageFile);
    bool compileAndApplyGlslFromEditor();

    [[nodiscard]] size_t loadedLookCount() const noexcept { return looks_.size(); }
    [[nodiscard]] juce::String lastShaderStatus() const { return shaderStatusLbl_.getText(); }

    void paint(juce::Graphics& g) override;
    void resized() override;

    std::function<void()> onLookChanged;

private:
    friend class LookCardsGridComponent;

    class LookCardsGridComponent final : public juce::Component {
    public:
        explicit LookCardsGridComponent(SceneLookStudioPanel& owner) : owner_(owner) {}
        void paint(juce::Graphics& g) override;
        void mouseMove(const juce::MouseEvent& e) override;
        void mouseExit(const juce::MouseEvent&) override { hoveredIdx_ = -1; repaint(); }
        void mouseDown(const juce::MouseEvent& e) override;
        [[nodiscard]] int preferredHeight(int widthPx) const;
    private:
        [[nodiscard]] int hitCard(juce::Point<int> p) const;
        SceneLookStudioPanel& owner_;
        int hoveredIdx_ = -1;
    };

    class ColorChangeRelay final : public juce::ChangeListener {
    public:
        std::function<void(juce::Colour)> onChanged;
        void changeListenerCallback(juce::ChangeBroadcaster* src) override
        {
            if (auto* cs = dynamic_cast<juce::ColourSelector*>(src); cs && onChanged)
                onChanged(cs->getCurrentColour());
        }
    };

    struct ParamRef {
        uint64_t nodeId = 0;
        std::string paramName;
        float minVal = 0.0f;
        float maxVal = 1.0f;
        float skew = 1.0f;
        std::string displayLabel;
    };

    void setupControls();
    void wireCallbacks();
    void populateParamChoices();
    void updateColorSwatchButtons();
    void openColorPickerForToken(int tokenIdx, juce::Button& anchor);
    void writeUniformBinding(uint32_t uniformIdx, int selectedComboId);
    void notifyMutated(bool refreshSelf = true);

    runtime::PlugitAudioProcessor& processor_;
    std::filesystem::path userLooksDir_;
    std::vector<model::LookPackEntry> looks_;
    std::string activeLookId_;
    bool syncing_ = false;

    juce::Label headerLbl_{"", "LOOK & SHADER STUDIO"};
    juce::Label statusToastLbl_{"", ""};
    juce::Viewport viewport_;
    juce::Component content_;

    std::unique_ptr<LookCardsGridComponent> lookCardsGrid_;
    juce::TextEditor lookNameEdit_;
    juce::ComboBox lookCategoryCombo_;
    juce::TextButton saveLookPackBtn_{"+ Save Look Pack"};
    juce::TextButton loadLookFileBtn_{"Load..."};
    juce::TextButton exportLookFileBtn_{"Export..."};

    juce::ComboBox layoutStyleCombo_;
    juce::ComboBox headerStyleCombo_;
    juce::ComboBox dockPosCombo_;
    juce::Slider dockSizeSlider_;
    juce::ToggleButton showPlatesToggle_{"Plates"};
    juce::ToggleButton uppercaseToggle_{"Uppercase"};
    juce::ToggleButton woodCheeksToggle_{"Wood"};
    juce::ToggleButton gpuShaderToggle_{"GPU"};
    juce::ToggleButton cornerScrewsToggle_{"Screws"};
    juce::ToggleButton bevelChromeToggle_{"Bevel"};

    juce::Slider borderRadiusSlider_;
    juce::Slider borderOpacitySlider_;
    juce::Slider letterTrackingSlider_;

    juce::ComboBox fontCombo_;
    juce::TextButton importFontBtn_{"Import .ttf..."};

    juce::ComboBox knobStyleCombo_;
    juce::ComboBox sliderStyleCombo_;
    juce::ComboBox toggleStyleCombo_;
    juce::ComboBox keyboardStyleCombo_;
    juce::ComboBox meterStyleCombo_;

    std::array<juce::TextButton, 5> colorSwatchBtns_;
    juce::TextButton embedBgBtn_{"Embed BG Img..."};
    juce::TextButton clearBgBtn_{"Clear BG"};
    juce::ComboBox bgModeCombo_;

    juce::ComboBox shaderPresetCombo_;
    juce::CodeDocument glslDoc_;
    juce::CPlusPlusCodeTokeniser glslTokeniser_;
    std::unique_ptr<juce::CodeEditorComponent> glslEditor_;
    juce::TextButton compileShaderBtn_{"Compile & Apply GLSL"};
    juce::Label shaderStatusLbl_{"", "GLSL Ready"};

    std::vector<ParamRef> paramRefs_;
    std::array<juce::ComboBox, 8> uParamCombos_;

    std::vector<std::unique_ptr<juce::Label>> rowLabels_;
    std::vector<std::unique_ptr<juce::Label>> sectionHeaders_;
    ColorChangeRelay colorRelay_;
    juce::Component::SafePointer<juce::ColourSelector> activeSelector_;
    std::unique_ptr<juce::FileChooser> fileChooser_;
};

} // namespace plugit::editor
