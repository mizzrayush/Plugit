#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/model/GraphDoctor6B.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <functional>

namespace plugit::editor {

// Live Graph Health Inspector & Auto-Fix Dialog (Phase 6B)
class GraphDoctorDialog final : public juce::Component {
public:
    explicit GraphDoctorDialog(runtime::PlugitAudioProcessor& processor);
    ~GraphDoctorDialog() override = default;

    void refreshReport();
    void applyAutoFixesAndRefresh();

    void setShowInfoIssues(bool show);
    void setShowWarnings(bool show);
    [[nodiscard]] const model::GraphDoctorReport& report() const noexcept { return report_; }

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseUp(const juce::MouseEvent& e) override;

    std::function<void(uint64_t)> onJumpToNode;
    std::function<void()> onPatchFixed;
    std::function<void()> onDismiss;

private:
    struct DisplayRow {
        model::GraphDoctorIssue issue;
        juce::Rectangle<int> bounds;
    };

    void rebuildVisibleRows();

    runtime::PlugitAudioProcessor& processor_;
    model::GraphDoctorReport report_;
    bool showWarnings_ = true;
    bool showInfo_ = true;
    std::vector<DisplayRow> visibleRows_;

    juce::Label titleLbl_{"", "GRAPH DOCTOR — SIGNAL & BUS HEALTH INSPECTOR"};
    juce::Label summaryLbl_{"", ""};
    juce::ToggleButton warningsToggle_{"Warnings"};
    juce::ToggleButton infoToggle_{"Info"};
    juce::TextButton refreshBtn_{"Refresh"};
    juce::TextButton autoFixBtn_{"Auto-Fix All"};
    juce::TextButton closeBtn_{"Close"};
};

} // namespace plugit::editor
