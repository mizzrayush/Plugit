#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "plugit/runtime/ScenePerformComponent.h"
#include "plugit/runtime/LicenseOverlayComponent.h"
#include <filesystem>

namespace plugit::runtime {

class PlugitAudioProcessor;

class PlugitPerformEditor : public juce::AudioProcessorEditor,
                            private juce::Timer {
public:
    static constexpr int kToolbarHeightPx = 28;

    explicit PlugitPerformEditor(PlugitAudioProcessor& processor);
    ~PlugitPerformEditor() override;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void visibilityChanged() override;
    bool keyPressed(const juce::KeyPress& key) override;
    bool keyStateChanged(bool isKeyDown) override;

    // Section I (7.154): UI scale (75%..200%) & persisted window geometry per plugin
    bool setUiScalePercent(int pct);
    [[nodiscard]] int uiScalePercent() const noexcept { return uiScalePct_; }
    [[nodiscard]] bool isHqSelectorVisible() const noexcept { return hqBox_.isVisible(); }
    [[nodiscard]] int selectedHqOversampling() const noexcept { return hqBox_.getSelectedId(); }
    void selectHqOversamplingForTest(int factor);
    [[nodiscard]] ScenePerformComponent& performView() noexcept { return performView_; }
    [[nodiscard]] LicenseOverlayComponent* licenseOverlay() noexcept { return licenseOverlay_.get(); }
    void showLicenseOverlay(bool visible);

    void setUiStateFilePath(std::filesystem::path p);
    void saveUiState() const;
    bool loadUiState();

    static std::filesystem::path defaultUiStateFilePath(const PlugitAudioProcessor& proc);
    static void setUiStatePathOverrideForTests(std::filesystem::path p);

private:
    void timerCallback() override;
    void syncToolbarLabels();

    PlugitAudioProcessor& processor_;
    ScenePerformComponent performView_;

    juce::TextButton prevPresetBtn_{"<"};
    juce::TextButton presetNameBtn_{"Presets"};
    juce::TextButton nextPresetBtn_{">"};
    juce::TextButton abToggleBtn_{"A"};
    juce::TextButton abCopyBtn_{"Copy"};
    juce::TextButton undoBtn_{"Undo"};
    juce::TextButton redoBtn_{"Redo"};
    juce::ComboBox hqBox_;
    juce::ComboBox scaleBox_;
    juce::TextButton licenseBadgeBtn_{"Unlock"};
    std::unique_ptr<LicenseOverlayComponent> licenseOverlay_;

    int uiScalePct_ = 100;
    bool uiStateLoaded_ = false;
    bool uiStateDirty_ = false;
    std::filesystem::path uiStatePath_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PlugitPerformEditor)
};

} // namespace plugit::runtime
