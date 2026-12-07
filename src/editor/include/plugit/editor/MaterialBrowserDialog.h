#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/core/scene/HdrEnvironmentLoader.h"
#include "plugit/core/scene/SceneGraphTypes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace plugit::editor {

// Dedicated non-overlapping PBR Material & HDR Environment IBL Studio (Wave 7):
// interactive drag-rotatable preview sphere, all 17 calibrated factory PBR presets,
// searchable category filter, .hdr file loader, Show Backdrop, Rotation, Intensity & Blur controls.
class MaterialBrowserDialog final : public juce::Component {
public:
    enum class Category : uint8_t { All = 0, Metals = 1, Dielectrics = 2, Architectural = 3, Emissive = 4 };

    MaterialBrowserDialog(
        runtime::PlugitAudioProcessor& processor,
        uint64_t targetNodeId,
        std::function<void()> onApplied);
    ~MaterialBrowserDialog() override;

    static void launch(
        runtime::PlugitAudioProcessor& processor,
        uint64_t targetNodeId,
        juce::Component* relativeTo,
        std::function<void()> onApplied);

    void paint(juce::Graphics& g) override;
    void resized() override;

    // Programmatic APIs shared between interactive UI and Catch2 tests
    void selectPreset(core::scene::PbrMaterialPreset preset);
    void setCategoryFilter(Category cat);
    void setSearchText(const std::string& query);
    void setEnvControls(core::scene::BuiltinHdrPreset hdrPreset, bool showBackdrop, float rotDeg, float intensity, float blur);
    void applyToTargetNode();
    bool saveCustomPresetToFile(const juce::File& file) const;
    bool loadCustomPresetFromFile(const juce::File& file);

    [[nodiscard]] core::scene::PbrMaterialPreset selectedPreset() const noexcept { return editedMat_.preset; }
    [[nodiscard]] const core::scene::PbrMaterialDesc& editedMaterial() const noexcept { return editedMat_; }
    [[nodiscard]] core::scene::BuiltinHdrPreset selectedEnvPreset() const noexcept { return envPreset_; }
    [[nodiscard]] bool isBackdropShown() const noexcept { return showBackdrop_; }
    [[nodiscard]] int visiblePresetCount() const noexcept { return static_cast<int>(filteredPresets_.size()); }
    [[nodiscard]] const juce::Image& thumbnailForPreset(core::scene::PbrMaterialPreset p);
    [[nodiscard]] bool verifyNonOverlappingLayout() const noexcept;

private:
    class SpherePreviewPane;
    class PresetGridPane;

    void rebuildFilteredList();
    void syncSlidersFromMaterial();
    void updateMaterialFromSliders();

    runtime::PlugitAudioProcessor& processor_;
    uint64_t targetNodeId_ = 0;
    std::function<void()> onApplied_;

    core::scene::PbrMaterialDesc editedMat_{};
    core::scene::BuiltinHdrPreset envPreset_ = core::scene::BuiltinHdrPreset::StudioSoftbox;
    std::string customHdrPath_;
    bool showBackdrop_ = true;
    float envRotationDeg_ = 0.0f;
    float envIntensity_ = 1.0f;
    float envBlur_ = 0.15f;
    float sphereYawDeg_ = 35.0f;

    Category activeCat_ = Category::All;
    std::vector<core::scene::PbrMaterialPreset> filteredPresets_;
    std::array<juce::Image, 17> sphereThumbs_{};

    std::unique_ptr<SpherePreviewPane> spherePane_;
    std::unique_ptr<PresetGridPane> gridContent_;
    juce::Viewport cardViewport_;

    juce::ComboBox envPresetBox_;
    juce::TextButton loadHdrBtn_{"Load .hdr..."};
    juce::ToggleButton backdropBtn_{"Show Env Backdrop"};

    struct LabeledSlider {
        juce::Label label;
        juce::Slider slider;
    };
    std::array<LabeledSlider, 9> sliders_; // 0..2: Env Rot/Int/Blur; 3..8: Met/Rough/Coat/Trans/IOR/Emit
    juce::TextButton applyBtn_{"Apply Material"};
    juce::TextButton savePresetBtn_{"Save .plugmat"};

    juce::TextEditor searchBox_;
    std::array<juce::TextButton, 5> catButtons_{
        juce::TextButton{"All"}, juce::TextButton{"Metals"},
        juce::TextButton{"Dielectric"}, juce::TextButton{"Arch"}, juce::TextButton{"Emissive"}
    };

    std::unique_ptr<juce::FileChooser> fileChooser_;
};

} // namespace plugit::editor
