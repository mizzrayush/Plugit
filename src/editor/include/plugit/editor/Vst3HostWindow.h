#pragma once
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/Vst3WorkerSupervisor.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <cstdint>
#include <functional>
#include <memory>

namespace plugit::editor {

// Studio native child-HWND editor host window for an out-of-process VST3 plugin.
// Falls back gracefully in headless test environments where no native peer exists.
class Vst3HostContentComponent final : public juce::Component,
                                       private juce::Timer {
public:
    Vst3HostContentComponent(runtime::PlugitAudioProcessor& processor, uint64_t nodeId);
    ~Vst3HostContentComponent() override;

    void attachHostedEditor();
    void detachHostedEditor();
    void refreshTelemetryAndPrograms();

    void paint(juce::Graphics& g) override;
    void resized() override;
    void parentHierarchyChanged() override;

    std::function<void()> onRequestClose;
    std::function<void()> onMutated;

private:
    void timerCallback() override;

    runtime::PlugitAudioProcessor& processor_;
    uint64_t nodeId_ = 0;

    juce::Label titleLabel_;
    juce::Label statusBadge_;
    juce::Label telemetryLabel_;
    juce::ComboBox programCombo_;
    juce::TextButton reloadBtn_{"Reload Worker"};
    juce::TextButton reopenBtn_{"Reattach GUI"};
    juce::Component nativeHostContainer_;
    bool editorAttachRequested_ = false;
};

class Vst3HostWindow final : public juce::DocumentWindow {
public:
    Vst3HostWindow(runtime::PlugitAudioProcessor& processor,
                   uint64_t nodeId,
                   const juce::String& title);
    ~Vst3HostWindow() override;

    void closeButtonPressed() override;
    void resized() override;
    void applyScale(float scale);
    [[nodiscard]] uint64_t nodeId() const noexcept { return nodeId_; }
    [[nodiscard]] Vst3HostContentComponent* hostContent() noexcept { return content_; }

    std::function<void(uint64_t)> onClosed;

private:
    uint64_t nodeId_ = 0;
    float uiScale_ = 1.0f;
    Vst3HostContentComponent* content_ = nullptr; // Owned by DocumentWindow
};

} // namespace plugit::editor
