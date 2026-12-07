#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace plugit::editor {

struct DatitCompletionEntry {
    std::string name;
    std::string kindTag;
    std::string signature;
    std::string summary;
    bool isFunction = false;
};

class DatitCompletionCatalog {
public:
    [[nodiscard]] static const std::vector<DatitCompletionEntry>& all();
    [[nodiscard]] static std::vector<DatitCompletionEntry> queryPrefix(std::string_view prefix, size_t maxResults = 10);
    [[nodiscard]] static std::optional<DatitCompletionEntry> findExact(std::string_view symbol);
};

class DatitCompletionPopup final : public juce::Component {
public:
    DatitCompletionPopup();

    void setItems(std::vector<DatitCompletionEntry> items);
    void moveSelection(int delta);
    [[nodiscard]] std::optional<DatitCompletionEntry> selectedItem() const;
    [[nodiscard]] int idealHeight() const noexcept;

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& e) override;

    std::function<void(const DatitCompletionEntry&)> onAccept;

private:
    static constexpr int kRowHeight = 24;
    static constexpr int kMaxVisibleRows = 8;
    std::vector<DatitCompletionEntry> items_;
    int selectedIndex_ = 0;
};

class DatitHoverTooltip final : public juce::Component {
public:
    void setEntry(const DatitCompletionEntry& entry);
    [[nodiscard]] juce::Point<int> idealSize() const;
    void paint(juce::Graphics& g) override;

private:
    DatitCompletionEntry entry_;
};

} // namespace plugit::editor
