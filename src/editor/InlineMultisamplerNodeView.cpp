#include "plugit/editor/InlineMultisamplerNodeView.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/editor/StudioAccessibility.h"
#include "plugit/nodes/MultisamplerNode.h"
#include <cstdio>

namespace plugit::editor {

InlineMultisamplerNodeView::InlineMultisamplerNodeView(runtime::PlugitAudioProcessor& processor, uint64_t nodeId)
    : processor_(processor)
    , nodeId_(nodeId)
{
    titleLbl_.setFont(juce::FontOptions(11.5f, juce::Font::bold));
    titleLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::InterfaceText));
    addAndMakeVisible(titleLbl_);

    statsLbl_.setFont(juce::FontOptions(10.5f));
    statsLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    addAndMakeVisible(statsLbl_);

    loadBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff103d52));
    loadBtn_.setColour(juce::TextButton::textColourOffId, juce::Colours::white);
    loadBtn_.onClick = [this]() {
        if (onRequestLoadLibrary)
            onRequestLoadLibrary(nodeId_);
    };
    addAndMakeVisible(loadBtn_);

    zonesBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff1e293b));
    zonesBtn_.setColour(juce::TextButton::textColourOffId, juce::Colours::white);
    zonesBtn_.onClick = [this]() {
        if (onRequestOpenZoneEditor)
            onRequestOpenZoneEditor(nodeId_);
    };
    addAndMakeVisible(zonesBtn_);

    StudioAccessibility::configureButton(loadBtn_, "Load Multisample Library", "Browse .sfz or .plugsamplepack bank");
    StudioAccessibility::configureButton(zonesBtn_, "Edit Sample Zones", "Open Multisampler Piano-Roll Zone Mapping Editor");

    refreshFromNode();
    if (isVisible())
        startTimerHz(12);
}

void InlineMultisamplerNodeView::visibilityChanged()
{
    if (isVisible())
        startTimerHz(12);
    else
        stopTimer();
}

void InlineMultisamplerNodeView::refreshFromNode()
{
    nodes::MultisamplerNode::BankSnapshot snap;
    bool hasSnap = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (const auto* nm = processor_.patchDocument().findNodeRecursive(nodeId_); nm && nm->processor) {
            if (const auto* ms = dynamic_cast<const nodes::MultisamplerNode*>(nm->processor.get())) {
                snap = ms->snapshot();
                hasSnap = true;
            }
        }
    }

    if (hasSnap) {
        loadState_ = static_cast<int>(snap.state);
        regions_ = static_cast<int>(snap.regionCount);
        activeVoices_ = static_cast<int>(snap.activeVoices);
        ramMb_ = static_cast<float>(snap.ramBytes) / (1024.0f * 1024.0f);

        juce::String bankTitle = snap.bankName.empty() ? "Multisampler (Empty)" : juce::String::fromUTF8(snap.bankName.c_str());
        if (snap.state == nodes::MultisamplerNode::LoadState::MissingLibrary)
            bankTitle = "Missing Library";
        else if (snap.state == nodes::MultisamplerNode::LoadState::CorruptOrInvalid)
            bankTitle = "Corrupt / Invalid Bank";
        titleLbl_.setText(bankTitle, juce::dontSendNotification);

        char sbuf[96]{};
        std::snprintf(sbuf, sizeof(sbuf), "%d zones | %d/64 v | %.1f MB | UR %llu",
                      regions_, activeVoices_, ramMb_, static_cast<unsigned long long>(snap.underruns));
        statsLbl_.setText(sbuf, juce::dontSendNotification);
        loadBtn_.setButtonText(snap.state == nodes::MultisamplerNode::LoadState::MissingLibrary ? "Locate..." : "Load...");
    } else {
        titleLbl_.setText("Multisampler", juce::dontSendNotification);
        statsLbl_.setText("0 zones | 0/64 v", juce::dontSendNotification);
    }
    repaint();
}

void InlineMultisamplerNodeView::resized()
{
    auto r = getLocalBounds().reduced(6, 5);
    auto top = r.removeFromTop(18);
    titleLbl_.setBounds(top);
    r.removeFromTop(2);
    auto mid = r.removeFromTop(16);
    statsLbl_.setBounds(mid);
    r.removeFromTop(6);
    auto btnRow = r.removeFromTop(24);
    const int half = std::max(40, (btnRow.getWidth() - 6) / 2);
    loadBtn_.setBounds(btnRow.removeFromLeft(half));
    btnRow.removeFromLeft(6);
    zonesBtn_.setBounds(btnRow);
}

void InlineMultisamplerNodeView::paint(juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    g.setColour(juce::Colour(0xff0b1220));
    g.fillRoundedRectangle(b, 5.0f);
    g.setColour(loadState_ == static_cast<int>(nodes::MultisamplerNode::LoadState::MissingLibrary)
                    ? juce::Colour(0xfff59e0bu)
                    : juce::Colour(0xff1e293b));
    g.drawRoundedRectangle(b.reduced(0.5f), 5.0f, 1.0f);

    // Subtle footer meter bar showing active voice load
    auto meterBar = getLocalBounds().reduced(6, 5).removeFromBottom(8).toFloat();
    if (meterBar.getHeight() >= 4.0f) {
        g.setColour(juce::Colour(0xff162032));
        g.fillRoundedRectangle(meterBar, 2.0f);
        const float frac = std::clamp(static_cast<float>(activeVoices_) / 64.0f, 0.0f, 1.0f);
        if (frac > 0.0f) {
            g.setColour(juce::Colour(0xff38bdf8));
            g.fillRoundedRectangle(meterBar.withWidth(std::max(4.0f, meterBar.getWidth() * frac)), 2.0f);
        }
    }
}

bool InlineMultisamplerNodeView::hasAnyChildOverlap() const noexcept
{
    for (int i = 0; i < getNumChildComponents(); ++i) {
        const auto* a = getChildComponent(i);
        if (!a || !a->isVisible()) continue;
        for (int j = i + 1; j < getNumChildComponents(); ++j) {
            const auto* b = getChildComponent(j);
            if (!b || !b->isVisible()) continue;
            if (a->getBounds().intersects(b->getBounds()))
                return true;
        }
    }
    return false;
}

} // namespace plugit::editor
