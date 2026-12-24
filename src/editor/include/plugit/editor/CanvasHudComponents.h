#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <functional>

namespace plugit::editor {

class NodeCanvasComponent;

class GraphStatsHudComponent final : public juce::Component {
public:
    explicit GraphStatsHudComponent(runtime::PlugitAudioProcessor& processor, NodeCanvasComponent& canvas);

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;

private:
    runtime::PlugitAudioProcessor& processor_;
    NodeCanvasComponent& canvas_;
    bool collapsed_ = false;
};

class CanvasMinimapComponent final : public juce::Component {
public:
    explicit CanvasMinimapComponent(runtime::PlugitAudioProcessor& processor, NodeCanvasComponent& canvas);

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;

private:
    void panToMinimapPoint(juce::Point<float> pt);

    runtime::PlugitAudioProcessor& processor_;
    NodeCanvasComponent& canvas_;
    juce::Rectangle<float> worldBounds_{-200.0f, -200.0f, 1400.0f, 900.0f};
};

class CanvasBottomDockComponent final : public juce::Component {
public:
    explicit CanvasBottomDockComponent(NodeCanvasComponent& canvas);

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& e) override;
    void syncFromCanvas(bool frontPanelVisible, bool inspectorVisible);
    [[nodiscard]] bool isCollapsed() const noexcept { return collapsed_; }

    std::function<void()> onToggleFrontPanel;
    std::function<void()> onToggleInspector;
    std::function<void()> onToggleMinimap;
    std::function<void()> onPrefsChanged;

private:
    NodeCanvasComponent& canvas_;
    bool collapsed_ = false;
    juce::TextButton collapseBtn_{"v"};
    juce::TextButton gridBtn_{"Grid"};
    juce::TextButton snapBtn_{"# Snap"};
    juce::Label gridStepLbl_{"", "24"};
    juce::TextButton fitBtn_{"Fit"};
    juce::TextButton tidyBtn_{"Tidy"};
    juce::TextButton frameBtn_{"+Frame"};
    juce::Slider zoomSlider_;
    juce::Label zoomPctLbl_{"", "100%"};
    juce::TextButton panelBtn_{"Panel"};
    juce::TextButton inspBtn_{"Insp"};
    juce::TextButton mapBtn_{"Map"};
    juce::TextButton viewsBtn_{"Views"};
    juce::TextButton overflowBtn_{"..."};
};

} // namespace plugit::editor
