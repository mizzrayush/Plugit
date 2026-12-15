#pragma once
#include "plugit/model/SceneModel.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <memory>

namespace plugit::editor {

class AraTimelineViewportComponent final : public juce::Component {
public:
    explicit AraTimelineViewportComponent(runtime::PlugitAudioProcessor& processor);
    void setAnimPhase(float sec) noexcept { animSec_ = sec; }

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseDoubleClick(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;

private:
    runtime::PlugitAudioProcessor& processor_;
    model::SceneWidgetModel widgetTemplate_;
    juce::Point<float> dragStart_;
    float animSec_ = 0.0f;
};

class AraTimelineEditorPanel final : public juce::Component,
                                     private juce::Timer {
public:
    explicit AraTimelineEditorPanel(runtime::PlugitAudioProcessor& processor);
    ~AraTimelineEditorPanel() override;

    void resized() override;
    void paint(juce::Graphics& g) override;

    [[nodiscard]] bool hasAnyChildOverlap() const noexcept;
    [[nodiscard]] AraTimelineViewportComponent& viewport() noexcept { return viewport_; }

private:
    void timerCallback() override;
    void syncUiFromSession();

    runtime::PlugitAudioProcessor& processor_;
    AraTimelineViewportComponent viewport_;

    juce::TextButton loadBtn_{"Load Audio..."};
    juce::TextButton demoBtn_{"Demo Clip"};
    juce::ComboBox rootBox_;
    juce::ComboBox scaleBox_;
    juce::ComboBox harmBox_;
    juce::TextButton snapBtn_{"Snap Scale"};
    juce::TextButton flattenBtn_{"Flatten Drift"};
    juce::TextButton quantBtn_{"Quantize 1/16"};
    juce::TextButton levelBtn_{"Level -16dB"};
    juce::TextButton undoBtn_{"Undo"};
    juce::TextButton redoBtn_{"Redo"};
    juce::TextButton exportMidiBtn_{"Export MIDI"};
    juce::TextButton exportWavBtn_{"Export WAV"};
    juce::TextButton playBtn_{"Play"};
    juce::Label statusLbl_;
    float animSec_ = 0.0f;
};

class AraTimelineEditorWindow {
public:
    static void launch(runtime::PlugitAudioProcessor& processor, juce::Component* anchor = nullptr);
};

} // namespace plugit::editor
