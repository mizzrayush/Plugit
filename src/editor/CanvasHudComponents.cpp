#include "plugit/editor/CanvasHudComponents.h"
#include "plugit/editor/CanvasGeometry.h"
#include "plugit/editor/NodeCanvasComponent.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include <algorithm>
#include <cmath>

namespace plugit::editor {

// ======================== GraphStatsHudComponent ========================

GraphStatsHudComponent::GraphStatsHudComponent(runtime::PlugitAudioProcessor& processor, NodeCanvasComponent& canvas)
    : processor_(processor)
    , canvas_(canvas)
{
}

void GraphStatsHudComponent::mouseDown(const juce::MouseEvent& e)
{
    if (e.position.y <= 26.0f) {
        collapsed_ = !collapsed_;
        setSize(getWidth(), collapsed_ ? 28 : 172);
        repaint();
    }
}

void GraphStatsHudComponent::paint(juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat().reduced(0.5f);
    g.setColour(theme::live(ThemeToken::Chrome).withAlpha(0.92f));
    g.fillRoundedRectangle(r, 8.0f);
    g.setColour(theme::live(ThemeToken::Borders));
    g.drawRoundedRectangle(r, 8.0f, 1.0f);

    g.setColour(theme::live(ThemeToken::InterfaceText));
    g.setFont(juce::FontOptions(12.0f, juce::Font::bold));
    g.drawText(collapsed_ ? "> Graph Stats" : "v Graph Stats", 12, 4, getWidth() - 24, 20, juce::Justification::centredLeft);

    if (collapsed_) return;

    size_t nodeCount = 0, edgeCount = 0;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto& doc = canvas_.activeDocument();
        nodeCount = doc.nodes().size();
        edgeCount = doc.cables().size();
    }

    const float cpuPct = processor_.audioCpuPercent();
    const uint32_t latSpl = processor_.reportedLatencySamples();
    const double sr = std::max(8000.0, processor_.currentSampleRateHz());
    const float latMs = static_cast<float>(latSpl) * 1000.0f / static_cast<float>(sr);
    const float drawMs = canvas_.lastPaintMs();
    const size_t selCount = canvas_.selectedCount();

    auto drawRow = [&g, this](int y, const char* key, const juce::String& val, juce::Colour col) {
        g.setColour(theme::live(ThemeToken::SecondaryText));
        g.setFont(11.0f);
        g.drawText(key, 18, y, 100, 16, juce::Justification::centredLeft);
        g.setColour(col);
        g.setFont(juce::FontOptions(11.0f, juce::Font::bold));
        g.drawText(val, getWidth() - 108, y, 94, 16, juce::Justification::centredRight);
    };

    g.setColour(theme::live(ThemeToken::SecondaryText));
    g.setFont(10.0f);
    g.drawText("Audio", 12, 28, 100, 14, juce::Justification::centredLeft);
    drawRow(44, "CPU Load", juce::String(cpuPct, 1) + " %",
            cpuPct > 75.0f ? juce::Colour(0xffef4444u) : (cpuPct > 40.0f ? theme::live(ThemeToken::WireAudio) : theme::live(ThemeToken::MainAccent)));
    drawRow(60, "Latency", juce::String(latSpl) + " (" + juce::String(latMs, 1) + " ms)",
            latSpl > 0 ? theme::live(ThemeToken::WireAudio) : theme::live(ThemeToken::SecondaryText));

    g.setColour(theme::live(ThemeToken::SecondaryText));
    g.setFont(10.0f);
    g.drawText("UI Render", 12, 80, 100, 14, juce::Justification::centredLeft);
    drawRow(96, "Draw Time", juce::String(drawMs, 2) + " ms", theme::live(ThemeToken::WireData));

    g.setColour(theme::live(ThemeToken::SecondaryText));
    g.setFont(10.0f);
    g.drawText("Graph", 12, 116, 100, 14, juce::Justification::centredLeft);
    drawRow(132, "Nodes / Edges", juce::String(nodeCount) + " / " + juce::String(edgeCount), theme::live(ThemeToken::InterfaceText));
    drawRow(148, "Selection", juce::String(selCount) + " selected", theme::live(ThemeToken::InterfaceText));
}

// ======================== CanvasMinimapComponent ========================

CanvasMinimapComponent::CanvasMinimapComponent(runtime::PlugitAudioProcessor& processor, NodeCanvasComponent& canvas)
    : processor_(processor)
    , canvas_(canvas)
{
}

void CanvasMinimapComponent::paint(juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat().reduced(0.5f);
    g.setColour(theme::live(ThemeToken::Chrome).withAlpha(0.92f));
    g.fillRoundedRectangle(r, 7.0f);
    g.setColour(theme::live(ThemeToken::Borders));
    g.drawRoundedRectangle(r, 7.0f, 1.0f);

    std::lock_guard<std::mutex> lock(processor_.modelMutex());
    const auto& doc = canvas_.activeDocument();

    float minX = 0.0f, minY = 0.0f, maxX = 1100.0f, maxY = 650.0f;
    if (!doc.nodes().empty()) {
        minX = 1.0e6f; minY = 1.0e6f; maxX = -1.0e6f; maxY = -1.0e6f;
        for (const auto& n : doc.nodes()) {
            const auto b = computeNodeLayout(n).bounds;
            minX = std::min(minX, b.getX() - 120.0f);
            minY = std::min(minY, b.getY() - 100.0f);
            maxX = std::max(maxX, b.getRight() + 120.0f);
            maxY = std::max(maxY, b.getBottom() + 100.0f);
        }
    }
    worldBounds_ = juce::Rectangle<float>(minX, minY, std::max(400.0f, maxX - minX), std::max(300.0f, maxY - minY));

    const auto inner = r.reduced(6.0f);
    const float sx = inner.getWidth() / worldBounds_.getWidth();
    const float sy = inner.getHeight() / worldBounds_.getHeight();
    const float scale = std::min(sx, sy);
    const float offX = inner.getX() + (inner.getWidth() - worldBounds_.getWidth() * scale) * 0.5f;
    const float offY = inner.getY() + (inner.getHeight() - worldBounds_.getHeight() * scale) * 0.5f;

    auto toMini = [&](float wx, float wy) -> juce::Point<float> {
        return {offX + (wx - worldBounds_.getX()) * scale, offY + (wy - worldBounds_.getY()) * scale};
    };

    for (const auto& f : doc.frames()) {
        const auto ftl = toMini(f.x, f.y);
        g.setColour(juce::Colour(f.accentColor).withAlpha(0.18f));
        g.drawRect(ftl.x, ftl.y, std::max(6.0f, f.w * scale), std::max(4.0f, f.h * scale), 1.0f);
    }

    for (const auto& c : doc.cables()) {
        const auto* s = doc.findNode(c.srcNodeId);
        const auto* d = doc.findNode(c.dstNodeId);
        if (!s || !d) continue;
        g.setColour(colourForSignal(c.signalType).withAlpha(0.35f));
        g.drawLine(juce::Line<float>(toMini(s->x + kNodeWidth, s->y + 20.0f), toMini(d->x, d->y + 20.0f)), 1.0f);
    }

    for (const auto& n : doc.nodes()) {
        const auto b = computeNodeLayout(n).bounds;
        const auto tl = toMini(b.getX(), b.getY());
        const bool sel = canvas_.isNodeSelected(n.id);
        g.setColour(sel ? theme::live(ThemeToken::MainAccent) : (n.customAccentColor ? juce::Colour(n.customAccentColor) : theme::live(ThemeToken::Borders)));
        g.fillRoundedRectangle(tl.x, tl.y, std::max(4.0f, b.getWidth() * scale), std::max(3.0f, b.getHeight() * scale), 1.5f);
    }

    const float z = std::max(0.2f, canvas_.zoom());
    const float vx = -canvas_.panOffset().x / z;
    const float vy = -canvas_.panOffset().y / z;
    const float vw = static_cast<float>(canvas_.getWidth()) / z;
    const float vh = static_cast<float>(canvas_.getHeight()) / z;
    const auto vtl = toMini(vx, vy);
    const auto vpRect = juce::Rectangle<float>(vtl.x, vtl.y, vw * scale, vh * scale).getIntersection(inner);
    g.setColour(theme::live(ThemeToken::MainAccent).withAlpha(0.14f));
    g.fillRect(vpRect);
    g.setColour(theme::live(ThemeToken::MainAccent).withAlpha(0.85f));
    g.drawRect(vpRect, 1.2f);
}

void CanvasMinimapComponent::panToMinimapPoint(juce::Point<float> pt)
{
    const auto inner = getLocalBounds().toFloat().reduced(6.0f);
    const float sx = inner.getWidth() / std::max(1.0f, worldBounds_.getWidth());
    const float sy = inner.getHeight() / std::max(1.0f, worldBounds_.getHeight());
    const float scale = std::min(sx, sy);
    const float offX = inner.getX() + (inner.getWidth() - worldBounds_.getWidth() * scale) * 0.5f;
    const float offY = inner.getY() + (inner.getHeight() - worldBounds_.getHeight() * scale) * 0.5f;

    const float wx = worldBounds_.getX() + (pt.x - offX) / std::max(1.0e-5f, scale);
    const float wy = worldBounds_.getY() + (pt.y - offY) / std::max(1.0e-5f, scale);
    canvas_.centerViewOnWorld(wx, wy);
    repaint();
}

void CanvasMinimapComponent::mouseDown(const juce::MouseEvent& e) { panToMinimapPoint(e.position); }
void CanvasMinimapComponent::mouseDrag(const juce::MouseEvent& e) { panToMinimapPoint(e.position); }

// ======================== CanvasBottomDockComponent ========================

CanvasBottomDockComponent::CanvasBottomDockComponent(NodeCanvasComponent& canvas)
    : canvas_(canvas)
{
    collapseBtn_.getProperties().set("plugitStyle", "ghost");
    collapseBtn_.setTooltip("Collapse / Expand Canvas HUD Dock");
    collapseBtn_.onClick = [this]() {
        collapsed_ = !collapsed_;
        collapseBtn_.setButtonText(collapsed_ ? "^" : "v");
        if (auto* p = getParentComponent()) p->resized();
        else resized();
    };
    addAndMakeVisible(collapseBtn_);

    gridBtn_.getProperties().set("plugitSegRole", "left");
    gridBtn_.getProperties().set("plugitIcon", static_cast<int>(PlugitLookAndFeel::RailIcon::Grid));
    gridBtn_.setClickingTogglesState(true);
    gridBtn_.setToggleState(canvas_.gridLinesMode(), juce::dontSendNotification);
    gridBtn_.onClick = [this]() { canvas_.setGridLinesMode(gridBtn_.getToggleState()); if (onPrefsChanged) onPrefsChanged(); };
    addAndMakeVisible(gridBtn_);

    snapBtn_.getProperties().set("plugitSegRole", "right");
    snapBtn_.getProperties().set("plugitIcon", static_cast<int>(PlugitLookAndFeel::RailIcon::Magnet));
    snapBtn_.setClickingTogglesState(true);
    snapBtn_.setToggleState(canvas_.snapEnabled(), juce::dontSendNotification);
    snapBtn_.onClick = [this]() { canvas_.setSnapEnabled(snapBtn_.getToggleState()); if (onPrefsChanged) onPrefsChanged(); };
    addAndMakeVisible(snapBtn_);

    gridStepLbl_.setFont(11.0f);
    gridStepLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    gridStepLbl_.setJustificationType(juce::Justification::centred);
    addAndMakeVisible(gridStepLbl_);

    fitBtn_.getProperties().set("plugitSegRole", "left");
    fitBtn_.getProperties().set("plugitIcon", static_cast<int>(PlugitLookAndFeel::RailIcon::Fit));
    fitBtn_.setTooltip("Fit all nodes in view (F)");
    fitBtn_.onClick = [this]() { canvas_.fitAllNodes(); };
    addAndMakeVisible(fitBtn_);

    tidyBtn_.getProperties().set("plugitSegRole", "mid");
    tidyBtn_.getProperties().set("plugitIcon", static_cast<int>(PlugitLookAndFeel::RailIcon::Layout));
    tidyBtn_.setTooltip("Auto-arrange graph topologically");
    tidyBtn_.onClick = [this]() { canvas_.autoArrangeGraph(); };
    addAndMakeVisible(tidyBtn_);

    frameBtn_.getProperties().set("plugitSegRole", "right");
    frameBtn_.getProperties().set("plugitIcon", static_cast<int>(PlugitLookAndFeel::RailIcon::Frame));
    frameBtn_.setTooltip("Wrap selection in Group Frame");
    frameBtn_.onClick = [this]() { canvas_.wrapSelectionInFrame(); };
    addAndMakeVisible(frameBtn_);

    zoomSlider_.setRange(0.35, 2.20, 0.01);
    zoomSlider_.setValue(canvas_.zoom(), juce::dontSendNotification);
    zoomSlider_.setSliderStyle(juce::Slider::LinearHorizontal);
    zoomSlider_.setTextBoxStyle(juce::Slider::NoTextBox, true, 0, 0);
    zoomSlider_.onValueChange = [this]() {
        canvas_.setZoomCentered(static_cast<float>(zoomSlider_.getValue()));
        zoomPctLbl_.setText(juce::String(static_cast<int>(std::round(zoomSlider_.getValue() * 100.0))) + "%", juce::dontSendNotification);
    };
    addAndMakeVisible(zoomSlider_);

    zoomPctLbl_.setFont(11.0f);
    zoomPctLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    zoomPctLbl_.setTooltip("Click to reset zoom to 100%");
    zoomPctLbl_.setInterceptsMouseClicks(false, false);
    addAndMakeVisible(zoomPctLbl_);

    panelBtn_.getProperties().set("plugitSegRole", "left");
    panelBtn_.setClickingTogglesState(true);
    panelBtn_.onClick = [this]() { if (onToggleFrontPanel) onToggleFrontPanel(); };
    addAndMakeVisible(panelBtn_);

    inspBtn_.getProperties().set("plugitSegRole", "mid");
    inspBtn_.setClickingTogglesState(true);
    inspBtn_.onClick = [this]() { if (onToggleInspector) onToggleInspector(); };
    addAndMakeVisible(inspBtn_);

    mapBtn_.getProperties().set("plugitSegRole", "right");
    mapBtn_.setClickingTogglesState(true);
    mapBtn_.setToggleState(true, juce::dontSendNotification);
    mapBtn_.onClick = [this]() { if (onToggleMinimap) onToggleMinimap(); };
    addAndMakeVisible(mapBtn_);

    overflowBtn_.setTooltip("More canvas options (Grid step, Tidy, Frame)");
    overflowBtn_.onClick = [this]() {
        juce::PopupMenu m;
        m.addItem(1, "Tidy / Auto-Layout Graph");
        m.addItem(2, "Wrap Selection in Frame");
        m.addSeparator();
        m.addItem(10, "Grid Step: 12px", true, static_cast<int>(canvas_.gridStep()) == 12);
        m.addItem(11, "Grid Step: 24px", true, static_cast<int>(canvas_.gridStep()) == 24);
        m.addItem(12, "Grid Step: 32px", true, static_cast<int>(canvas_.gridStep()) == 32);
        m.addSeparator();
        m.addItem(20, "Toggle Inspector", true, inspBtn_.getToggleState());
        m.addItem(21, "Toggle Minimap", true, mapBtn_.getToggleState());
        juce::Component::SafePointer<CanvasBottomDockComponent> safeThis(this);
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&overflowBtn_), [safeThis](int r) {
            if (!safeThis) return;
            if (r == 1) safeThis->canvas_.autoArrangeGraph();
            else if (r == 2) safeThis->canvas_.wrapSelectionInFrame();
            else if (r == 10) safeThis->canvas_.setGridStep(12.0f);
            else if (r == 11) safeThis->canvas_.setGridStep(24.0f);
            else if (r == 12) safeThis->canvas_.setGridStep(32.0f);
            else if (r == 20 && safeThis->onToggleInspector) safeThis->onToggleInspector();
            else if (r == 21 && safeThis->onToggleMinimap) safeThis->onToggleMinimap();
        });
    };
    addChildComponent(overflowBtn_);
}

void CanvasBottomDockComponent::syncFromCanvas(bool frontPanelVisible, bool inspectorVisible)
{
    gridBtn_.setToggleState(canvas_.gridLinesMode(), juce::dontSendNotification);
    snapBtn_.setToggleState(canvas_.snapEnabled(), juce::dontSendNotification);
    gridStepLbl_.setText(juce::String(static_cast<int>(canvas_.gridStep())), juce::dontSendNotification);
    zoomSlider_.setValue(canvas_.zoom(), juce::dontSendNotification);
    zoomPctLbl_.setText(juce::String(static_cast<int>(std::round(canvas_.zoom() * 100.0f))) + "%", juce::dontSendNotification);
    panelBtn_.setToggleState(frontPanelVisible, juce::dontSendNotification);
    inspBtn_.setToggleState(inspectorVisible, juce::dontSendNotification);
    mapBtn_.setToggleState(canvas_.showMinimap(), juce::dontSendNotification);
}

void CanvasBottomDockComponent::paint(juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat().reduced(0.5f);
    const auto bg = theme::live(ThemeToken::Chrome).withAlpha(0.95f);
    g.setGradientFill(juce::ColourGradient::vertical(bg.brighter(0.06f), r.getY(), bg.darker(0.08f), r.getBottom()));
    g.fillRoundedRectangle(r, 10.0f);
    g.setColour(juce::Colours::white.withAlpha(0.06f));
    g.drawHorizontalLine(static_cast<int>(r.getY() + 1.0f), r.getX() + 10.0f, r.getRight() - 10.0f);
    g.setColour(theme::live(ThemeToken::Borders).withAlpha(0.75f));
    g.drawRoundedRectangle(r, 10.0f, 1.0f);
}

void CanvasBottomDockComponent::mouseDown(const juce::MouseEvent& e)
{
    if (zoomPctLbl_.isVisible() && zoomPctLbl_.getBounds().contains(e.getPosition())) {
        canvas_.setZoomCentered(1.0f);
        zoomSlider_.setValue(1.0, juce::dontSendNotification);
        zoomPctLbl_.setText("100%", juce::dontSendNotification);
    }
}

void CanvasBottomDockComponent::resized()
{
    auto b = getLocalBounds().reduced(8, 5);
    auto addBtn = [&b](juce::Component& c, int w) {
        c.setVisible(true);
        c.setBounds(b.removeFromLeft(std::min(w, std::max(0, b.getWidth()))));
        b.removeFromLeft(4);
    };

    if (collapsed_) {
        gridBtn_.setVisible(false);
        snapBtn_.setVisible(false);
        gridStepLbl_.setVisible(false);
        fitBtn_.setVisible(false);
        tidyBtn_.setVisible(false);
        frameBtn_.setVisible(false);
        zoomSlider_.setVisible(false);
        panelBtn_.setVisible(false);
        inspBtn_.setVisible(false);
        mapBtn_.setVisible(false);
        overflowBtn_.setVisible(false);
        addBtn(collapseBtn_, 24);
        addBtn(zoomPctLbl_, 42);
        return;
    }

    const bool compact = b.getWidth() < 540;
    addBtn(collapseBtn_, 22);
    if (compact) {
        tidyBtn_.setVisible(false);
        frameBtn_.setVisible(false);
        gridStepLbl_.setVisible(false);
        inspBtn_.setVisible(false);
        mapBtn_.setVisible(false);

        addBtn(gridBtn_, 38);
        addBtn(snapBtn_, 48);
        addBtn(fitBtn_, 32);
        addBtn(zoomSlider_, std::max(44, b.getWidth() - 128));
        addBtn(zoomPctLbl_, 36);
        addBtn(panelBtn_, 44);
        addBtn(overflowBtn_, 28);
    } else {
        auto addTightBtn = [&b](juce::Component& c, int w) {
            c.setVisible(true);
            c.setBounds(b.removeFromLeft(std::min(w, std::max(0, b.getWidth()))));
        };
        overflowBtn_.setVisible(false);
        addTightBtn(gridBtn_, 46);
        addBtn(snapBtn_, 54);
        addBtn(gridStepLbl_, 20);
        addTightBtn(fitBtn_, 40);
        addTightBtn(tidyBtn_, 46);
        addBtn(frameBtn_, 58);
        addBtn(zoomSlider_, 64);
        addBtn(zoomPctLbl_, 36);
        addTightBtn(panelBtn_, 46);
        addTightBtn(inspBtn_, 42);
        addTightBtn(mapBtn_, 40);
    }
}

} // namespace plugit::editor
