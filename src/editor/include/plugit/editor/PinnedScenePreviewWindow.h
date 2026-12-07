#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <cstdint>
#include <functional>

namespace plugit::editor {

// Floating always-on-top live Scene viewport window (`Pin Preview` on Scene/3D View/World cards).
// Shares LiveSceneRuntime with Perform mode and inline Canvas cards while providing quick
// Show/Edit Zones, Edit 3D Objects, Reset, and Copy-as-Script controls without toolbar overlap.
class PinnedScenePreviewWindow final : public juce::DocumentWindow {
public:
    PinnedScenePreviewWindow(
        runtime::PlugitAudioProcessor& processor,
        uint64_t sceneNodeId,
        std::function<void()> onClose);
    ~PinnedScenePreviewWindow() override;

    void closeButtonPressed() override;
    void resized() override;
    void applyScale(float scale);
    void setSceneNodeId(uint64_t sceneNodeId) noexcept;
    [[nodiscard]] uint64_t sceneNodeId() const noexcept { return sceneNodeId_; }

private:
    class Content;
    uint64_t sceneNodeId_ = 0;
    float uiScale_ = 1.0f;
    std::function<void()> onClose_;
};

} // namespace plugit::editor
