#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/core/datit/DatitType.h"
#include <functional>
#include <string>
#include <vector>

namespace plugit::editor {

struct DatitRefEntry {
    std::string title;
    std::string badge;
    std::string description;
    std::string insertSnippet;
};

class DatitReferenceDrawer final : public juce::Component,
                                   private juce::ListBoxModel {
public:
    DatitReferenceDrawer();

    std::function<void(const juce::String& snippet)> onInsertSnippet;

    void paint(juce::Graphics& g) override;
    void resized() override;

private:
    void rebuildFiltered();
    int getNumRows() override;
    void paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool selected) override;
    void listBoxItemClicked(int row, const juce::MouseEvent&) override;

    juce::Label headerLbl_{{}, "Datit Language & DSP Reference"};
    juce::TextEditor searchBox_;
    juce::ListBox listBox_;
    std::vector<DatitRefEntry> allEntries_;
    std::vector<DatitRefEntry> filteredEntries_;
};

} // namespace plugit::editor
