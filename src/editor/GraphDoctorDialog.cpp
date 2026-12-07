#include "plugit/editor/GraphDoctorDialog.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/editor/StudioAccessibility.h"
#include <algorithm>
#include <sstream>

namespace plugit::editor {

GraphDoctorDialog::GraphDoctorDialog(runtime::PlugitAudioProcessor& processor)
    : processor_(processor)
{
    titleLbl_.setFont(juce::FontOptions(14.0f, juce::Font::bold));
    titleLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
    addAndMakeVisible(titleLbl_);

    summaryLbl_.setFont(juce::FontOptions(12.0f));
    summaryLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    addAndMakeVisible(summaryLbl_);

    warningsToggle_.setToggleState(true, juce::dontSendNotification);
    warningsToggle_.onClick = [this]() {
        setShowWarnings(warningsToggle_.getToggleState());
    };
    addAndMakeVisible(warningsToggle_);

    infoToggle_.setToggleState(true, juce::dontSendNotification);
    infoToggle_.onClick = [this]() {
        setShowInfoIssues(infoToggle_.getToggleState());
    };
    addAndMakeVisible(infoToggle_);

    refreshBtn_.onClick = [this]() { refreshReport(); };
    addAndMakeVisible(refreshBtn_);

    autoFixBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff0f4c5c));
    autoFixBtn_.setColour(juce::TextButton::textColourOffId, juce::Colours::white);
    autoFixBtn_.onClick = [this]() { applyAutoFixesAndRefresh(); };
    addAndMakeVisible(autoFixBtn_);

    closeBtn_.onClick = [this]() { if (onDismiss) onDismiss(); };
    addAndMakeVisible(closeBtn_);

    StudioAccessibility::configureControlMetadata(warningsToggle_, "Show Warnings", "Include non-fatal warnings in diagnostics list", true);
    StudioAccessibility::configureControlMetadata(infoToggle_, "Show Info Items", "Include informational diagnostics in list", true);
    StudioAccessibility::configureButton(refreshBtn_, "Refresh Graph Doctor", "Re-run signal and bus diagnostics");
    StudioAccessibility::configureButton(autoFixBtn_, "Auto-Fix All Issues", "Automatically resolve all fixable graph issues");
    StudioAccessibility::configureButton(closeBtn_, "Close Graph Doctor", "Dismiss Graph Doctor dialog");

    setSize(720, 480);
    refreshReport();
}

void GraphDoctorDialog::refreshReport()
{
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        report_ = model::GraphDoctor6B::analyze(processor_.patchDocument(), processor_.registry());
    }

    std::ostringstream ss;
    ss << (report_.healthy ? "HEALTHY" : "DIAGNOSTICS")
       << "  |  Nodes: " << report_.nodeCount
       << "  Cables: " << report_.cableCount
       << "  |  Err: " << report_.errorCount
       << "  Warn: " << report_.warningCount
       << "  Info: " << report_.infoCount
       << "  |  Est. Voices: " << report_.estimatedTotalVoices
       << "  Max OS: " << report_.maxOversampleFactor << "x"
       << "  Buses: " << report_.busPairings.size();
    summaryLbl_.setText(ss.str(), juce::dontSendNotification);
    autoFixBtn_.setEnabled(report_.fixableCount > 0);
    rebuildVisibleRows();
    repaint();
}

void GraphDoctorDialog::applyAutoFixesAndRefresh()
{
    bool fixed = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        const auto res = model::GraphDoctor6B::applyAutoFixes(processor_.patchDocument(), processor_.registry(), true);
        fixed = res.modified;
    }
    if (fixed) {
        processor_.recompileGraph();
        if (onPatchFixed)
            onPatchFixed();
    }
    refreshReport();
}

void GraphDoctorDialog::setShowInfoIssues(bool show)
{
    showInfo_ = show;
    infoToggle_.setToggleState(show, juce::dontSendNotification);
    rebuildVisibleRows();
    repaint();
}

void GraphDoctorDialog::setShowWarnings(bool show)
{
    showWarnings_ = show;
    warningsToggle_.setToggleState(show, juce::dontSendNotification);
    rebuildVisibleRows();
    repaint();
}

void GraphDoctorDialog::rebuildVisibleRows()
{
    visibleRows_.clear();
    for (const auto& iss : report_.issues) {
        if (iss.severity == model::GraphDoctorIssue::Severity::Warning && !showWarnings_)
            continue;
        if (iss.severity == model::GraphDoctorIssue::Severity::Info && !showInfo_)
            continue;
        DisplayRow row;
        row.issue = iss;
        visibleRows_.push_back(std::move(row));
    }
    const auto listArea = getLocalBounds().reduced(14).withTrimmedTop(84);
    int y = listArea.getY();
    const int rowH = 54;
    for (auto& r : visibleRows_) {
        r.bounds = juce::Rectangle<int>(listArea.getX(), y, listArea.getWidth(), rowH - 6);
        y += rowH;
    }
}

void GraphDoctorDialog::resized()
{
    auto area = getLocalBounds().reduced(14);
    auto header = area.removeFromTop(28);
    const int closeW = std::min(62, std::max(44, header.getWidth() / 8));
    closeBtn_.setBounds(header.removeFromRight(closeW));
    header.removeFromRight(4);
    const int fixW = std::min(106, std::max(68, header.getWidth() / 5));
    autoFixBtn_.setBounds(header.removeFromRight(fixW));
    header.removeFromRight(4);
    const int refW = std::min(84, std::max(54, header.getWidth() / 6));
    refreshBtn_.setBounds(header.removeFromRight(refW));
    header.removeFromRight(4);
    const int infoW = std::min(68, std::max(48, header.getWidth() / 7));
    infoToggle_.setBounds(header.removeFromRight(infoW));
    const int warnW = std::min(86, std::max(56, header.getWidth() / 6));
    warningsToggle_.setBounds(header.removeFromRight(warnW));
    titleLbl_.setBounds(header);

    area.removeFromTop(6);
    summaryLbl_.setBounds(area.removeFromTop(22));
    rebuildVisibleRows();
}

void GraphDoctorDialog::paint(juce::Graphics& g)
{
    g.fillAll(theme::live(ThemeToken::Background));
    const auto panel = getLocalBounds().toFloat().reduced(8.0f);
    g.setColour(juce::Colour(theme::kBgPanel));
    g.fillRoundedRectangle(panel, 8.0f);
    g.setColour(theme::live(ThemeToken::Borders));
    g.drawRoundedRectangle(panel, 8.0f, 1.0f);

    if (visibleRows_.empty()) {
        g.setColour(juce::Colour(0xff4ade80u));
        g.setFont(juce::FontOptions(13.5f, juce::Font::bold));
        g.drawText("No active diagnostics matching current filters — graph is clean.",
                   getLocalBounds().reduced(24).withTrimmedTop(84),
                   juce::Justification::centred);
        return;
    }

    const auto clip = getLocalBounds().reduced(12).withTrimmedTop(80);
    g.saveState();
    g.reduceClipRegion(clip);

    for (const auto& row : visibleRows_) {
        if (!row.bounds.intersects(clip))
            continue;
        const auto rf = row.bounds.toFloat();
        g.setColour(juce::Colour(theme::kBgCard));
        g.fillRoundedRectangle(rf, 6.0f);
        g.setColour(theme::live(ThemeToken::Borders).withAlpha(0.55f));
        g.drawRoundedRectangle(rf, 6.0f, 1.0f);

        juce::Colour sevCol(0xff38bdf8u);
        juce::String sevTxt = "INFO";
        if (row.issue.severity == model::GraphDoctorIssue::Severity::Error) {
            sevCol = juce::Colour(0xfff43f5eu);
            sevTxt = "ERROR";
        } else if (row.issue.severity == model::GraphDoctorIssue::Severity::Warning) {
            sevCol = juce::Colour(0xfff59e0bu);
            sevTxt = "WARN";
        }

        const auto badge = juce::Rectangle<float>(rf.getX() + 10.0f, rf.getY() + 10.0f, 52.0f, 20.0f);
        g.setColour(sevCol.withAlpha(0.18f));
        g.fillRoundedRectangle(badge, 4.0f);
        g.setColour(sevCol);
        g.drawRoundedRectangle(badge, 4.0f, 1.0f);
        g.setFont(juce::FontOptions(10.5f, juce::Font::bold));
        g.drawText(sevTxt, badge, juce::Justification::centred);

        g.setColour(theme::live(ThemeToken::InterfaceText));
        g.setFont(juce::FontOptions(12.5f, juce::Font::bold));
        const juce::String hdrText = juce::String(row.issue.title) + "  [" + juce::String(row.issue.code) + "]";
        g.drawText(hdrText,
                   juce::Rectangle<float>(badge.getRight() + 10.0f, rf.getY() + 7.0f, rf.getWidth() - 160.0f, 20.0f),
                   juce::Justification::centredLeft, true);

        g.setColour(theme::live(ThemeToken::SecondaryText));
        g.setFont(juce::FontOptions(11.0f));
        g.drawText(row.issue.detail,
                   juce::Rectangle<float>(badge.getRight() + 10.0f, rf.getY() + 26.0f, rf.getWidth() - 160.0f, 18.0f),
                   juce::Justification::centredLeft, true);

        if (row.issue.nodeId != 0) {
            g.setColour(theme::live(ThemeToken::MainAccent));
            g.setFont(juce::FontOptions(11.0f, juce::Font::bold));
            g.drawText("Jump #" + juce::String(row.issue.nodeId),
                       juce::Rectangle<float>(rf.getRight() - 88.0f, rf.getY() + 14.0f, 78.0f, 20.0f),
                       juce::Justification::centredRight);
        }
    }
    g.restoreState();
}

void GraphDoctorDialog::mouseUp(const juce::MouseEvent& e)
{
    for (const auto& row : visibleRows_) {
        if (row.bounds.contains(e.getPosition()) && row.issue.nodeId != 0) {
            if (onJumpToNode)
                onJumpToNode(row.issue.nodeId);
            return;
        }
    }
}

} // namespace plugit::editor
