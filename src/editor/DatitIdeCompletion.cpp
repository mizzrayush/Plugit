#include "plugit/editor/DatitIdeCompletion.h"
#include "plugit/core/datit/DatitType.h"
#include <algorithm>
#include <cctype>

namespace plugit::editor {

namespace {

std::string toLowerAscii(std::string_view s)
{
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s)
        out.push_back(static_cast<char>(std::tolower(c)));
    return out;
}

std::string typeKindLabel(core::datit::TypeKind k)
{
    switch (k) {
    case core::datit::TypeKind::Float:  return "float";
    case core::datit::TypeKind::Int:    return "int";
    case core::datit::TypeKind::Bool:   return "bool";
    case core::datit::TypeKind::Buffer: return "buffer";
    case core::datit::TypeKind::Table:  return "table";
    case core::datit::TypeKind::Delay:  return "delay";
    case core::datit::TypeKind::Void:   return "void";
    default:                            return "any";
    }
}

std::string formatBuiltinSignature(const core::datit::BuiltinSignature& b)
{
    std::string sig(b.name);
    sig += "(";
    for (size_t i = 0; i < b.argTypes.size(); ++i) {
        if (i > 0) sig += ", ";
        if (i >= b.minArgs) sig += "[";
        sig += typeKindLabel(b.argTypes[i]);
        if (i >= b.minArgs) sig += "]";
    }
    if (b.maxArgs > b.argTypes.size())
        sig += ", ...";
    sig += ") -> ";
    sig += typeKindLabel(b.returnType);
    return sig;
}

} // namespace

const std::vector<DatitCompletionEntry>& DatitCompletionCatalog::all()
{
    static const std::vector<DatitCompletionEntry> kEntries = []() {
        std::vector<DatitCompletionEntry> list;
        for (const auto& b : core::datit::BuiltinCatalog::all()) {
            const bool isStateful = (b.kind == core::datit::BuiltinKind::StatefulDsp);
            list.push_back(DatitCompletionEntry{
                std::string(b.name),
                isStateful ? "DSP" : "MATH",
                formatBuiltinSignature(b),
                std::string(b.docSummary),
                true
            });
        }

        const std::pair<const char*, std::pair<const char*, const char*>> extraBuiltins[] = {
            {"z1", {"z1(x: float [, init: float]) -> float", "1-sample unit delay z^-1 with optional init value"}},
            {"prev", {"prev(historyVar) -> float", "Read previous sample value of a history declaration"}},
        };
        for (const auto& eb : extraBuiltins) {
            list.push_back({eb.first, "DSP", eb.second.first, eb.second.second, true});
        }

        const std::pair<const char*, const char*> keywords[] = {
            {"in", "Declare module audio/cv/midi/data input port"},
            {"out", "Declare module audio/cv/midi/data output port"},
            {"param", "Declare smoothed UI/automation parameter"},
            {"state", "Declare persistent scalar or struct state"},
            {"history", "Declare implicit z^-1 single-sample state"},
            {"buffer", "Declare fixed-capacity ring/sample buffer"},
            {"table", "Declare wavetable/lookup buffer with preset generator"},
            {"delay", "Declare dedicated fractional delay line"},
            {"shared", "Cross-node shared data/wavetable buffer"},
            {"data", "Host-accessible 1D/2D data buffer"},
            {"feed", "Background async feed worker function"},
            {"spectral", "STFT overlap-add spectral frequency-domain block"},
            {"latency", "Constant or SR-dependent PDC latency expression"},
            {"init", "Initialization block run on prepare/reset"},
            {"control", "Block-rate control execution stage"},
            {"sample", "Per-sample real-time audio execution stage"},
            {"fn", "Declare pure or stateful DSP helper function"},
            {"struct", "Declare custom aggregate DSP state struct"},
            {"let", "Declare immutable local variable"},
            {"var", "Declare mutable local variable"},
            {"if", "Conditional branch statement"},
            {"else", "Alternate branch for if statement"},
            {"for", "Bounded compile-time loop statement"},
            {"while", "Bounded loop with safety iteration guard"},
            {"switch", "Integer case dispatch statement"},
            {"case", "Branch arm inside switch block"},
            {"default", "Fallback arm inside switch block"},
            {"return", "Return value from helper function"},
            {"break", "Exit innermost loop or switch"},
            {"continue", "Advance to next iteration of loop"},
        };
        for (const auto& kw : keywords) {
            list.push_back({kw.first, "KW", std::string(kw.first) + " (keyword)", kw.second, false});
        }

        const std::pair<const char*, const char*> sysVars[] = {
            {"SR", "Active sample rate in Hz (oversampled if @oversample > 1)"},
            {"INV_SR", "Reciprocal sample rate 1.0 / SR"},
            {"NYQUIST", "Half the active sample rate (0.5 * SR)"},
            {"PI", "Pi constant (3.1415926535...)"},
            {"TAU", "Two Pi constant (2 * PI)"},
            {"E", "Euler constant e (2.718281828...)"},
            {"SAMPLE_INDEX", "Current sample counter since reset"},
            {"SUBBLOCK_SIZE", "Fixed internal sub-block size (64 samples)"},
            {"bin", "Current FFT bin index inside spectral block"},
            {"bins", "Total usable frequency bins in spectral block"},
            {"freq", "Center frequency (Hz) of current spectral bin"},
            {"mag", "Mutable magnitude of current spectral bin"},
            {"phase", "Mutable phase (radians) of current spectral bin"},
        };
        for (const auto& sv : sysVars) {
            list.push_back({sv.first, "SYS", std::string(sv.first) + " (system var)", sv.second, false});
        }

        return list;
    }();
    return kEntries;
}

std::vector<DatitCompletionEntry> DatitCompletionCatalog::queryPrefix(std::string_view prefix, size_t maxResults)
{
    const auto pLower = toLowerAscii(prefix);
    std::vector<DatitCompletionEntry> startsWith;
    std::vector<DatitCompletionEntry> contains;
    for (const auto& entry : all()) {
        const auto nLower = toLowerAscii(entry.name);
        if (pLower.empty()) {
            startsWith.push_back(entry);
        } else if (nLower.rfind(pLower, 0) == 0) {
            startsWith.push_back(entry);
        } else if (pLower.size() >= 2 && nLower.find(pLower) != std::string::npos) {
            contains.push_back(entry);
        }
    }

    auto byName = [](const DatitCompletionEntry& a, const DatitCompletionEntry& b) {
        return a.name.size() != b.name.size() ? (a.name.size() < b.name.size()) : (a.name < b.name);
    };
    std::sort(startsWith.begin(), startsWith.end(), byName);
    std::sort(contains.begin(), contains.end(), byName);

    std::vector<DatitCompletionEntry> out;
    out.reserve(maxResults);
    for (const auto& e : startsWith) {
        if (out.size() >= maxResults) break;
        out.push_back(e);
    }
    for (const auto& e : contains) {
        if (out.size() >= maxResults) break;
        out.push_back(e);
    }
    return out;
}

std::optional<DatitCompletionEntry> DatitCompletionCatalog::findExact(std::string_view symbol)
{
    for (const auto& entry : all()) {
        if (entry.name == symbol)
            return entry;
    }
    return std::nullopt;
}

DatitCompletionPopup::DatitCompletionPopup()
{
    setAlwaysOnTop(true);
    setWantsKeyboardFocus(false);
}

void DatitCompletionPopup::setItems(std::vector<DatitCompletionEntry> items)
{
    items_ = std::move(items);
    selectedIndex_ = items_.empty() ? 0 : std::clamp(selectedIndex_, 0, static_cast<int>(items_.size()) - 1);
    setSize(420, idealHeight());
    repaint();
}

void DatitCompletionPopup::moveSelection(int delta)
{
    if (items_.empty()) return;
    const int n = static_cast<int>(items_.size());
    selectedIndex_ = (selectedIndex_ + delta % n + n) % n;
    repaint();
}

std::optional<DatitCompletionEntry> DatitCompletionPopup::selectedItem() const
{
    if (selectedIndex_ >= 0 && static_cast<size_t>(selectedIndex_) < items_.size())
        return items_[static_cast<size_t>(selectedIndex_)];
    return std::nullopt;
}

int DatitCompletionPopup::idealHeight() const noexcept
{
    const int count = std::clamp(static_cast<int>(items_.size()), 1, kMaxVisibleRows);
    return count * kRowHeight + 8;
}

void DatitCompletionPopup::paint(juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    g.setColour(juce::Colour(0xf4101720));
    g.fillRoundedRectangle(r, 6.0f);
    g.setColour(juce::Colour(0xff38bdf8).withAlpha(0.75f));
    g.drawRoundedRectangle(r.reduced(0.5f), 6.0f, 1.0f);

    const int visible = std::min<int>(static_cast<int>(items_.size()), kMaxVisibleRows);
    int firstIdx = 0;
    if (selectedIndex_ >= kMaxVisibleRows)
        firstIdx = selectedIndex_ - kMaxVisibleRows + 1;

    for (int row = 0; row < visible && (firstIdx + row) < static_cast<int>(items_.size()); ++row) {
        const int idx = firstIdx + row;
        const auto& item = items_[static_cast<size_t>(idx)];
        const auto rowRect = juce::Rectangle<float>(4.0f, 4.0f + static_cast<float>(row * kRowHeight),
                                                    r.getWidth() - 8.0f, static_cast<float>(kRowHeight - 1));
        const bool sel = (idx == selectedIndex_);
        if (sel) {
            g.setColour(juce::Colour(0xff13384d));
            g.fillRoundedRectangle(rowRect, 4.0f);
        }

        const juce::Colour tagCol = (item.kindTag == "DSP") ? juce::Colour(0xff22d3ee)
                                  : (item.kindTag == "MATH") ? juce::Colour(0xff60a5fa)
                                  : (item.kindTag == "KW") ? juce::Colour(0xfff87171)
                                                           : juce::Colour(0xffc084fc);
        const auto tagRect = rowRect.withWidth(38.0f).reduced(2.0f, 3.0f);
        g.setColour(tagCol.withAlpha(0.22f));
        g.fillRoundedRectangle(tagRect, 3.0f);
        g.setColour(tagCol);
        g.setFont(juce::FontOptions(9.5f, juce::Font::bold));
        g.drawText(item.kindTag, tagRect, juce::Justification::centred);

        g.setColour(sel ? juce::Colours::white : juce::Colour(0xffe6edf3));
        g.setFont(juce::FontOptions(12.0f, juce::Font::bold));
        g.drawText(item.name, static_cast<int>(tagRect.getRight() + 6.0f), static_cast<int>(rowRect.getY()),
                   120, kRowHeight, juce::Justification::centredLeft, true);

        g.setColour(juce::Colour(0xff94a3b8));
        g.setFont(10.5f);
        g.drawText(item.summary, static_cast<int>(tagRect.getRight() + 130.0f), static_cast<int>(rowRect.getY()),
                   static_cast<int>(rowRect.getRight() - tagRect.getRight() - 134.0f), kRowHeight,
                   juce::Justification::centredLeft, true);
    }
}

void DatitCompletionPopup::mouseDown(const juce::MouseEvent& e)
{
    const int clicked = (static_cast<int>(e.position.y) - 4) / kRowHeight;
    int firstIdx = 0;
    if (selectedIndex_ >= kMaxVisibleRows)
        firstIdx = selectedIndex_ - kMaxVisibleRows + 1;
    const int idx = firstIdx + clicked;
    if (idx >= 0 && static_cast<size_t>(idx) < items_.size()) {
        selectedIndex_ = idx;
        if (onAccept)
            onAccept(items_[static_cast<size_t>(idx)]);
    }
}

void DatitHoverTooltip::setEntry(const DatitCompletionEntry& entry)
{
    entry_ = entry;
    const auto sz = idealSize();
    setSize(sz.x, sz.y);
    repaint();
}

juce::Point<int> DatitHoverTooltip::idealSize() const
{
    const int w = std::clamp(static_cast<int>(std::max(entry_.signature.size(), entry_.summary.size())) * 7 + 26, 220, 520);
    return {w, 44};
}

void DatitHoverTooltip::paint(juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    g.setColour(juce::Colour(0xf20b121a));
    g.fillRoundedRectangle(r, 6.0f);
    g.setColour(juce::Colour(0xff38bdf8).withAlpha(0.7f));
    g.drawRoundedRectangle(r.reduced(0.5f), 6.0f, 1.0f);

    g.setColour(juce::Colour(0xff79c0ff));
    g.setFont(juce::FontOptions(11.5f, juce::Font::bold));
    g.drawText(entry_.signature, 10, 4, getWidth() - 20, 18, juce::Justification::centredLeft, true);

    g.setColour(juce::Colour(0xffcbd5e1));
    g.setFont(10.5f);
    g.drawText(entry_.summary, 10, 22, getWidth() - 20, 18, juce::Justification::centredLeft, true);
}

} // namespace plugit::editor
