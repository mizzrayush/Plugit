#include "plugit/editor/BusMonitorDrawer.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <algorithm>
#include <cmath>
#include <map>

namespace plugit::editor {
namespace {

struct BusNodeClass {
    bool isBusNode = false;
    bool isLocal = false;
    bool isSender = false;
    core::SignalType sigType = core::SignalType::Audio;
};

BusNodeClass classifyBusType(std::string_view tid) noexcept
{
    const bool glob = (tid.rfind("bus.", 0) == 0);
    const bool sub = (tid.rfind("sub.", 0) == 0);
    if (!glob && !sub) return {};

    const std::string_view suffix = tid.substr(4);
    bool snd = false;
    std::string_view typeName;
    if (suffix.rfind("send_", 0) == 0) { snd = true; typeName = suffix.substr(5); }
    else if (suffix.rfind("recv_", 0) == 0) { snd = false; typeName = suffix.substr(5); }
    else return {};

    core::SignalType st = core::SignalType::Audio;
    if (typeName == "audio") st = core::SignalType::Audio;
    else if (typeName == "cv") st = core::SignalType::CV;
    else if (typeName == "midi") st = core::SignalType::Midi;
    else if (typeName == "data") st = core::SignalType::Data;
    else if (typeName == "scene_object") st = core::SignalType::SceneObject;
    else if (typeName == "scene_material") st = core::SignalType::SceneMaterial;
    else if (typeName == "scene_surface") st = core::SignalType::SceneSurface;
    else return {};

    return {true, sub, snd, st};
}

const char* signalBadgeName(core::SignalType st) noexcept
{
    switch (st) {
    case core::SignalType::Audio: return "AUD";
    case core::SignalType::CV: return "CV";
    case core::SignalType::Midi: return "MIDI";
    case core::SignalType::Data: return "DATA";
    case core::SignalType::SceneObject: return "3DOBJ";
    case core::SignalType::SceneMaterial: return "MAT";
    case core::SignalType::SceneSurface: return "SURF";
    }
    return "SIG";
}

void collectRecursive(const model::PatchDocument& doc,
                      const std::string& scopeLabel,
                      std::map<std::tuple<int, int, bool, std::string>, BusChannelSummary>& agg)
{
    for (const auto& n : doc.nodes()) {
        const auto cls = classifyBusType(n.typeId);
        if (cls.isBusNode) {
            int ch = 0;
            if (auto it = n.params.find("channel"); it != n.params.end())
                ch = static_cast<int>(std::round(it->second));
            else if (auto it2 = n.params.find("busCh"); it2 != n.params.end())
                ch = static_cast<int>(std::round(it2->second));
            ch = std::clamp(ch, 0, 63);

            const std::string effectiveScope = cls.isLocal ? scopeLabel : "Global";
            const auto key = std::make_tuple(ch, static_cast<int>(cls.sigType), cls.isLocal, effectiveScope);
            auto& entry = agg[key];
            entry.channelIndex = ch;
            entry.signalType = cls.sigType;
            entry.isLocalSubBus = cls.isLocal;
            entry.scopeLabel = effectiveScope;
            if (cls.isSender) ++entry.senderCount;
            else ++entry.receiverCount;
        }
        if (n.subgraph)
            collectRecursive(*n.subgraph, n.label.empty() ? n.typeId : n.label, agg);
    }
}

} // namespace

BusMonitorDrawer::BusMonitorDrawer(model::PatchDocument& doc)
{
    titleLbl_.setText("Wireless BusBank Monitor", juce::dontSendNotification);
    titleLbl_.setFont(juce::FontOptions(13.0f, juce::Font::bold));
    titleLbl_.setColour(juce::Label::textColourId, juce::Colour(theme::kAccentCyan));
    addAndMakeVisible(titleLbl_);

    statsLbl_.setFont(juce::FontOptions(10.5f));
    statsLbl_.setColour(juce::Label::textColourId, juce::Colour(theme::kTextMuted));
    addAndMakeVisible(statsLbl_);

    listBox_.setRowHeight(28);
    listBox_.setColour(juce::ListBox::backgroundColourId, juce::Colour(theme::kBgDeep));
    addAndMakeVisible(listBox_);

    refreshFromDocument(doc);
}

std::vector<BusChannelSummary> BusMonitorDrawer::analyzeDocument(const model::PatchDocument& doc)
{
    std::map<std::tuple<int, int, bool, std::string>, BusChannelSummary> agg;
    collectRecursive(doc, "Root", agg);
    std::vector<BusChannelSummary> out;
    out.reserve(agg.size());
    for (const auto& [k, v] : agg) {
        (void)k;
        out.push_back(v);
    }
    return out;
}

void BusMonitorDrawer::refreshFromDocument(const model::PatchDocument& doc)
{
    rows_ = analyzeDocument(doc);
    maxAuxBusActive_ = std::max(0, doc.exportConfig().auxOutputBusCount);
    for (const auto& n : doc.nodes()) {
        if (n.typeId == "core.audio_out_bus") {
            int bi = 2;
            if (const auto it = n.params.find("busIndex"); it != n.params.end())
                bi = std::clamp(static_cast<int>(std::round(it->second)), 1, 16);
            maxAuxBusActive_ = std::max(maxAuxBusActive_, bi - 1);
        }
    }
    int paired = 0, orphans = 0;
    for (const auto& r : rows_) {
        if (r.isPaired()) ++paired;
        if (r.isOrphan()) ++orphans;
    }
    statsLbl_.setText(juce::String(static_cast<int>(rows_.size())) + " wireless | "
                          + juce::String(paired) + " paired | "
                          + juce::String(1 + maxAuxBusActive_) + " stereo outs",
                      juce::dontSendNotification);
    listBox_.updateContent();
    repaint();
}

int BusMonitorDrawer::getNumRows() { return static_cast<int>(rows_.size()); }

void BusMonitorDrawer::paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool selected)
{
    if (row < 0 || static_cast<size_t>(row) >= rows_.size()) return;
    const auto& r = rows_[static_cast<size_t>(row)];
    g.fillAll(selected ? juce::Colour(0xff10364a) : juce::Colour(theme::kBgDeep));
    g.setColour(r.isPaired() ? juce::Colour(theme::kAccentGreen) : juce::Colour(theme::kAccentAmber));
    g.fillEllipse(8.0f, (static_cast<float>(h) - 8.0f) * 0.5f, 8.0f, 8.0f);

    g.setColour(juce::Colours::white);
    g.setFont(juce::FontOptions(11.5f, juce::Font::bold));
    const juce::String title = (r.isLocalSubBus ? "sub." : "bus.")
                             + juce::String(signalBadgeName(r.signalType))
                             + " Ch " + juce::String(r.channelIndex)
                             + " [" + juce::String(r.scopeLabel) + "]";
    g.drawText(title, 22, 0, w - 110, h, juce::Justification::centredLeft, true);

    g.setColour(juce::Colour(theme::kTextSecondary));
    g.setFont(juce::FontOptions(10.5f));
    g.drawText("Tx:" + juce::String(r.senderCount) + "  Rx:" + juce::String(r.receiverCount),
               w - 86, 0, 80, h, juce::Justification::centredRight);
}

void BusMonitorDrawer::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(theme::kBgPanel));
    if (maxAuxBusActive_ > 0 && getHeight() > 140) {
        const int stripH = std::min(120, 22 + std::min(6, maxAuxBusActive_) * 14);
        auto strip = getLocalBounds().reduced(6).removeFromBottom(stripH);
        g.setColour(juce::Colour(theme::kBgDeep));
        g.fillRoundedRectangle(strip.toFloat(), 4.0f);
        g.setColour(juce::Colour(theme::kTextSecondary));
        g.setFont(juce::FontOptions(10.5f, juce::Font::bold));
        g.drawText("Multi-Out Aux Buses", strip.getX() + 6, strip.getY() + 2, strip.getWidth() - 12, 16,
                   juce::Justification::centredLeft);

        const int showBuses = std::min(6, maxAuxBusActive_);
        for (int b = 0; b < showBuses; ++b) {
            const int y = strip.getY() + 20 + b * 14;
            const int chLo = 3 + b * 2;
            const int chHi = chLo + 1;
            const float peak = processor_
                ? std::max(processor_->auxBusPeakLeft(static_cast<size_t>(b)),
                           processor_->auxBusPeakRight(static_cast<size_t>(b)))
                : 0.0f;
            g.setColour(juce::Colours::white.withAlpha(0.8f));
            g.setFont(juce::FontOptions(10.0f));
            g.drawText("Out " + juce::String(chLo) + "-" + juce::String(chHi),
                       strip.getX() + 6, y, 64, 12, juce::Justification::centredLeft);
            const auto barRect = juce::Rectangle<float>(
                static_cast<float>(strip.getX() + 72), static_cast<float>(y + 2),
                static_cast<float>(std::max(24, strip.getWidth() - 80)), 8.0f);
            g.setColour(juce::Colour(0xff1e293bu));
            g.fillRoundedRectangle(barRect, 2.0f);
            g.setColour(juce::Colour(theme::kAccentCyan));
            g.fillRoundedRectangle(barRect.withWidth(barRect.getWidth() * std::clamp(peak, 0.0f, 1.0f)), 2.0f);
        }
    }
}

void BusMonitorDrawer::resized()
{
    auto area = getLocalBounds().reduced(6);
    titleLbl_.setBounds(area.removeFromTop(20));
    statsLbl_.setBounds(area.removeFromTop(16));
    area.removeFromTop(4);
    if (maxAuxBusActive_ > 0 && area.getHeight() > 140) {
        const int stripH = std::min(120, 22 + std::min(6, maxAuxBusActive_) * 14);
        area.removeFromBottom(stripH + 4);
    }
    listBox_.setBounds(area);
}

} // namespace plugit::editor
