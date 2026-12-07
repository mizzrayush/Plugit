#pragma once
#include "plugit/model/PatchDocument.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <string>
#include <vector>

namespace plugit::editor {

struct BusChannelSummary {
    int channelIndex = 0;
    core::SignalType signalType = core::SignalType::Audio;
    bool isLocalSubBus = false;
    int senderCount = 0;
    int receiverCount = 0;
    std::string scopeLabel{"Root"};

    [[nodiscard]] bool isPaired() const noexcept { return senderCount > 0 && receiverCount > 0; }
    [[nodiscard]] bool isOrphan() const noexcept { return (senderCount > 0 && receiverCount == 0) || (senderCount == 0 && receiverCount > 0); }
};

// Live Wireless Bus Inspector Panel scanning global bus.* & local sub.* transmitters/receivers
class BusMonitorDrawer : public juce::Component,
                         private juce::ListBoxModel {
public:
    BusMonitorDrawer() = default;

    explicit BusMonitorDrawer(model::PatchDocument& doc);

    [[nodiscard]] static std::vector<BusChannelSummary> analyzeDocument(const model::PatchDocument& doc);
    void refreshFromDocument(const model::PatchDocument& doc);

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    int getNumRows() override;
    void paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool selected) override;

    std::vector<BusChannelSummary> rows_;
    juce::Label titleLbl_;
    juce::Label statsLbl_;
    juce::ListBox listBox_{"BusList", this};
};

} // namespace plugit::editor
