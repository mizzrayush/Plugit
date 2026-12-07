#include "plugit/editor/NodeHelpIndexSidebar.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include "plugit/editor/StudioAccessibility.h"
#include <algorithm>
#include <cctype>

namespace plugit::editor {
namespace {

class HelpSidebarA11y final : public juce::AccessibilityHandler {
public:
    explicit HelpSidebarA11y(NodeHelpIndexSidebar& sb)
        : AccessibilityHandler(sb, juce::AccessibilityRole::list), sb_(sb) {}
    juce::String getTitle() const override { return "Node Help Index Sidebar"; }
    juce::String getDescription() const override
    {
        return "Showing " + juce::String(sb_.filteredCount()) + " nodes; active: " + juce::String(sb_.selectedTypeId());
    }
private:
    NodeHelpIndexSidebar& sb_;
};

std::string lowerCopyHelp(std::string s)
{
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

} // namespace

NodeHelpIndexSidebar::NodeHelpIndexSidebar(const nodes::NodeRegistry& registry, const std::string& initialTypeId)
    : registry_(registry)
    , activeTypeId_(initialTypeId)
{
    headerLbl_.setFont(juce::FontOptions(11.0f, juce::Font::bold));
    headerLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
    addAndMakeVisible(headerLbl_);

    searchEdit_.setTextToShowWhenEmpty("Search nodes...", theme::live(ThemeToken::SecondaryText));
    searchEdit_.onTextChange = [this]() { refilter(activeTypeId_); };
    StudioAccessibility::configureControlMetadata(searchEdit_, "Search Help Node Index", "Filter all nodes by name, category, or ID", true);
    addAndMakeVisible(searchEdit_);

    listBox_.setRowHeight(24);
    listBox_.setColour(juce::ListBox::backgroundColourId, theme::live(ThemeToken::Background));
    listBox_.setColour(juce::ListBox::outlineColourId, theme::live(ThemeToken::Borders));
    listBox_.setOutlineThickness(1);
    StudioAccessibility::configureControlMetadata(listBox_, "Node Index List", "Click to switch documentation, drag to patch canvas", true);
    addAndMakeVisible(listBox_);

    refilter(initialTypeId);
}

void NodeHelpIndexSidebar::setSelectedTypeId(const std::string& typeId)
{
    activeTypeId_ = typeId;
    for (size_t i = 0; i < filtered_.size(); ++i) {
        if (filtered_[i]->typeId == typeId) {
            listBox_.selectRow(static_cast<int>(i), false, true);
            break;
        }
    }
    repaint();
}

void NodeHelpIndexSidebar::setSearchQuery(const juce::String& query)
{
    if (searchEdit_.getText() != query)
        searchEdit_.setText(query, juce::dontSendNotification);
    refilter(activeTypeId_);
}

std::string NodeHelpIndexSidebar::selectedTypeId() const
{
    const int row = listBox_.getSelectedRow();
    if (row >= 0 && static_cast<size_t>(row) < filtered_.size())
        return filtered_[static_cast<size_t>(row)]->typeId;
    return activeTypeId_;
}

void NodeHelpIndexSidebar::refilter(const std::string& preferTypeId)
{
    filtered_.clear();
    const std::string q = lowerCopyHelp(searchEdit_.getText().trim().toStdString());
    std::vector<const nodes::NodeMetadata*> all = registry_.allMetadata();
    std::sort(all.begin(), all.end(), [](const auto* a, const auto* b) {
        if (!a || !b) return a < b;
        if (a->category != b->category) return a->category < b->category;
        return a->displayName < b->displayName;
    });

    int matchRow = -1;
    for (const auto* m : all) {
        if (!m) continue;
        if (!q.empty()) {
            const std::string hay = lowerCopyHelp(m->displayName + " " + m->category + " " + m->typeId);
            if (hay.find(q) == std::string::npos) continue;
        }
        if (m->typeId == preferTypeId)
            matchRow = static_cast<int>(filtered_.size());
        filtered_.push_back(m);
    }

    listBox_.updateContent();
    if (matchRow >= 0)
        listBox_.selectRow(matchRow, false, true);
    repaint();
}

int NodeHelpIndexSidebar::getNumRows()
{
    return static_cast<int>(filtered_.size());
}

void NodeHelpIndexSidebar::paintListBoxItem(
    int rowNumber, juce::Graphics& g, int width, int height, bool rowIsSelected)
{
    if (rowNumber < 0 || static_cast<size_t>(rowNumber) >= filtered_.size())
        return;
    const auto* m = filtered_[static_cast<size_t>(rowNumber)];
    const bool isActive = (m->typeId == activeTypeId_);

    if (rowIsSelected || isActive) {
        g.setColour(theme::live(ThemeToken::MainAccent).withAlpha(rowIsSelected ? 0.28f : 0.14f));
        g.fillRoundedRectangle(2.0f, 1.0f, static_cast<float>(width) - 4.0f, static_cast<float>(height) - 2.0f, 4.0f);
    }
    g.setColour(rowIsSelected || isActive ? theme::live(ThemeToken::InterfaceText) : theme::live(ThemeToken::SecondaryText));
    g.setFont(juce::FontOptions(11.0f, (isActive ? juce::Font::bold : juce::Font::plain)));
    g.drawText(m->displayName, 6, 0, std::max(40, width - 64), height, juce::Justification::centredLeft, true);

    g.setColour(theme::live(ThemeToken::MainAccent).withAlpha(0.8f));
    g.setFont(9.0f);
    g.drawText(m->category, std::max(6, width - 58), 0, 52, height, juce::Justification::centredRight, true);
}

void NodeHelpIndexSidebar::listBoxItemClicked(int row, const juce::MouseEvent&)
{
    if (row < 0 || static_cast<size_t>(row) >= filtered_.size()) return;
    activeTypeId_ = filtered_[static_cast<size_t>(row)]->typeId;
    if (onTypeSelected)
        onTypeSelected(activeTypeId_);
    repaint();
}

void NodeHelpIndexSidebar::selectedRowsChanged(int lastRowSelected)
{
    if (lastRowSelected < 0 || static_cast<size_t>(lastRowSelected) >= filtered_.size()) return;
    const auto nextId = filtered_[static_cast<size_t>(lastRowSelected)]->typeId;
    if (nextId != activeTypeId_) {
        activeTypeId_ = nextId;
        if (onTypeSelected)
            onTypeSelected(activeTypeId_);
    }
}

void NodeHelpIndexSidebar::listBoxItemDoubleClicked(int row, const juce::MouseEvent& e)
{
    listBoxItemClicked(row, e);
}

juce::var NodeHelpIndexSidebar::getDragSourceDescription(const juce::SparseSet<int>& rowsToDescribe)
{
    if (rowsToDescribe.isEmpty()) return {};
    const int row = rowsToDescribe[0];
    if (row < 0 || static_cast<size_t>(row) >= filtered_.size()) return {};
    return juce::String("plugit-node:" + filtered_[static_cast<size_t>(row)]->typeId);
}

void NodeHelpIndexSidebar::paint(juce::Graphics& g)
{
    g.fillAll(theme::live(ThemeToken::Chrome));
    g.setColour(theme::live(ThemeToken::Borders));
    g.drawVerticalLine(getWidth() - 1, 0.0f, static_cast<float>(getHeight()));
}

void NodeHelpIndexSidebar::resized()
{
    auto area = getLocalBounds().reduced(6);
    headerLbl_.setBounds(area.removeFromTop(18));
    area.removeFromTop(4);
    searchEdit_.setBounds(area.removeFromTop(22));
    area.removeFromTop(4);
    listBox_.setBounds(area);
}

std::unique_ptr<juce::AccessibilityHandler> NodeHelpIndexSidebar::createAccessibilityHandler()
{
    return std::make_unique<HelpSidebarA11y>(*this);
}

} // namespace plugit::editor
