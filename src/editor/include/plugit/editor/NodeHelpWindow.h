#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/editor/NodeHelpIndexSidebar.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <functional>
#include <string>

namespace plugit::editor {

/**
 * @brief Interactive F1 Node Documentation, Searchable Index Sidebar & Live Audition Popout Window.
 * Builds a live self-contained example mini-patch (Sine/Saw -> TargetNode -> Output),
 * renders real-time waveform output, and supports one-click Insert Example or drag into Patch.
 */
class NodeHelpWindow final : public juce::DocumentWindow {
public:
    NodeHelpWindow(
        runtime::PlugitAudioProcessor& hostProcessor,
        const std::string& typeId,
        std::function<void(const std::string& typeId)> onInsertExample,
        std::function<void()> onClose);
    ~NodeHelpWindow() override;

    void switchNodeType(const std::string& typeId);
    [[nodiscard]] std::string currentNodeTypeId() const;
    [[nodiscard]] NodeHelpIndexSidebar* indexSidebar() noexcept;

    void closeButtonPressed() override;
    void resized() override;
    void applyScale(float scale);

private:
    class Content;
    float uiScale_ = 1.0f;
    std::function<void()> onClose_;
};

} // namespace plugit::editor
