#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/ScenePerformComponent.h"
#include "plugit/editor/NodeInspectorComponent.h"
#include "plugit/editor/StudioPreferences.h"
#include <functional>

namespace plugit::editor {

/**
 * @brief Detached Front Panel Window supporting Always-On-Top (Stay on Top) and a dedicated Inspector pane.
 */
class DetachedPanelWindow final : public juce::DocumentWindow {
public:
    DetachedPanelWindow(runtime::PlugitAudioProcessor& processor, StudioPreferences& prefs, std::function<void()> onClose);
    ~DetachedPanelWindow() override;

    void closeButtonPressed() override;
    void resized() override;
    void inspectNode(uint64_t nodeId);
    void applyScaleAndMotion(float scale, bool reducedMotion);

private:
    class Content;
    StudioPreferences& prefs_;
    float uiScale_ = 1.0f;
    std::function<void()> onClose_;
};

} // namespace plugit::editor
