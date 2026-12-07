#include "plugit/editor/DatitReferenceDrawer.h"
#include "plugit/editor/PlugitLookAndFeel.h"

namespace plugit::editor {

DatitReferenceDrawer::DatitReferenceDrawer()
{
    allEntries_ = {
        {"param cutoff = 1200 (20 .. 20000)", "SYNTAX", "Automatable host parameter with range, default, and optional step", "param cutoff = 1200.0 (20.0 .. 20000.0)\n"},
        {"param mode = 1 (0 .. 3 step 1)", "SYNTAX", "Stepped integer/float parameter quantized to discrete increments", "param mode = 1 (0 .. 3 step 1)\n"},
        {"history z1 = 0", "SYNTAX", "Single-sample z^-1 feedback register (prev/next sample)", "history z1 = 0.0\n"},
        {"var x = 0, y = 1", "SYNTAX", "Comma-separated or multi-return tuple variable declaration", "var a, b = 0.0\n"},
        {"delay dly(48000)", "SYNTAX", "Zero-alloc circular delay line (.write, .read, .cubic, .size)", "delay dly(48000)\n"},
        {"dly.cubic(tapSamples)", "METHOD", "4-point Catmull-Rom cubic fractional delay interpolation", "dly.cubic(tapSamples)"},
        {"dly.read(tapSamples)", "METHOD", "Linear fractional delay read clamped to buffer capacity", "dly.read(tapSamples)"},
        {"shared data wave(2048)", "SYNTAX", "Voice-shared table allocated once across all 16 polyphonic voices", "shared data wave(2048)\n"},
        {"wave.lookup(phase)", "METHOD", "Linearly interpolated normalized 0..1 wavetable lookup", "wave.lookup(phase)"},
        {"wave.write(idx, val)", "METHOD", "Write sample value into data or shared data slot at index", "wave.write(idx, val)"},
        {"spectral spec(1024, 4) { ... }", "STFT", "Native double-precision STFT OLA spectral processor (bin, bins, freq, mag, phase)", "spectral mySpec(1024, 4) {\n    // bin, bins, freq, mag, phase\n    mag = mag * 1.0\n}\n"},
        {"feed source { ... }", "WORKER", "Off-audio-thread background baker writing shared tables from WAV/noise", "feed src {\n    wave.write(sampleIdx, in1)\n}\n"},
        {"latency 0.005 * samplerate", "PDC", "Declare lookahead latency in samples for automatic parallel PDC alignment", "latency 0.005 * samplerate\n"},
        {"function fn(x: float) -> (float, float)", "SYNTAX", "Per-callsite stateful or multi-return DSP helper function", "function pairFn(x: float) -> (float, float) {\n    return x, -x\n}\n"},
        {"switch (mode) { case 0: ... }", "FLOW", "Multi-branch switch supporting shared labels, break, and default", "switch (mode) {\n    case 0:\n        y = x\n        break\n    default:\n        y = tanh(x)\n        break\n}\n"},
        {"for (var i = 0; i < 8; ++i) { ... }", "FLOW", "Bounded C-style loop sharing 2,048 avg iter/sample safety budget", "for (var i = 0; i < 8; ++i) {\n    acc += i * 0.1\n}\n"},
        {"while (cond) { ... }", "FLOW", "Bounded conditional loop with automatic trap guard", "while (k < 4) {\n    ++k\n}\n"},
        {"a ** b  |  ++i  |  === / !==", "OPER", "Right-associative power (**), prefix/postfix inc/dec, strict equality", "powVal = base ** 2.0"},
        {"cond ? a : b (Eager Ternary)", "FLOW", "Evaluates both branches deterministically for glitch-free audio switching", "var y = (mode > 0) ? wet : dry"},
        {"init { ... }", "STAGE", "Executed on prepare/reset/Run before audio blocks (e.g. bake wavetables)", "init {\n    for (var i = 0; i < 2048; ++i) {\n        wave.write(i, sin(twopi * i / 2048.0))\n    }\n}\n"},
        {"dcblock(x)  /  delta(x)", "STATEFUL", "10 Hz DC blocker and 1-sample differentiator (x[n] - x[n-1])", "dcblock(x)"},
        {"cycle(freqHz)  /  phasor(freqHz)", "STATEFUL", "Phase-accumulating sine oscillator and 0..1 anti-reset ramp", "cycle(220.0)"},
        {"lowpass(x, fc)  /  highpass(x, fc)", "STATEFUL", "Zero-delay-feedback 1-pole lowpass and complementary highpass filters", "lowpass(x, 1200.0)"},
        {"sah(x, trig)  /  slew(x, r, f)", "STATEFUL", "Sample-and-hold on rising trigger and asymmetric exponential slew limiter", "sah(noise(), phasor(4.0))"},
        {"wrap(x, lo, hi)  /  fold(x, lo, hi)", "MATH", "Modular phase wrap and wavefolding within [lo, hi] (default [0, 1])", "fold(x * 2.5, -1.0, 1.0)"},
        {"Math.sin / hypot(a, b) / halfpi", "MATH", "Standard Math.* namespace, Euclidean hypot(x,y), and halfpi / twopi constants", "hypot(a, b)"},
    };

    for (const auto& b : core::datit::BuiltinCatalog::all()) {
        DatitRefEntry e;
        e.title = std::string(b.name) + "(" + std::to_string(b.minArgs) + (b.maxArgs > b.minArgs ? (".." + std::to_string(b.maxArgs)) : "") + " args)";
        e.badge = (b.kind == core::datit::BuiltinKind::StatefulDsp) ? "STATEFUL DSP" : "MATH";
        e.description = std::string(b.docSummary);
        e.insertSnippet = std::string(b.name) + "(";
        for (uint8_t i = 0; i < b.minArgs; ++i) {
            if (i > 0) e.insertSnippet += ", ";
            e.insertSnippet += "x" + std::to_string(i);
        }
        e.insertSnippet += ")";
        allEntries_.push_back(std::move(e));
    }

    headerLbl_.setFont(juce::FontOptions(13.0f, juce::Font::bold));
    headerLbl_.setColour(juce::Label::textColourId, juce::Colour(theme::kAccentCyan));
    addAndMakeVisible(headerLbl_);

    searchBox_.setTextToShowWhenEmpty("Filter syntax & builtins...", juce::Colour(theme::kTextMuted));
    searchBox_.setColour(juce::TextEditor::backgroundColourId, juce::Colour(0xff0b1219));
    searchBox_.setColour(juce::TextEditor::textColourId, juce::Colours::white);
    searchBox_.onTextChange = [this]() { rebuildFiltered(); };
    addAndMakeVisible(searchBox_);

    listBox_.setModel(this);
    listBox_.setRowHeight(44);
    listBox_.setColour(juce::ListBox::backgroundColourId, juce::Colour(0xff0d141c));
    addAndMakeVisible(listBox_);

    rebuildFiltered();
}

void DatitReferenceDrawer::rebuildFiltered()
{
    filteredEntries_.clear();
    const auto q = searchBox_.getText().trim().toLowerCase();
    for (const auto& e : allEntries_) {
        if (q.isEmpty()
            || juce::String(e.title).toLowerCase().contains(q)
            || juce::String(e.description).toLowerCase().contains(q)
            || juce::String(e.badge).toLowerCase().contains(q))
        {
            filteredEntries_.push_back(e);
        }
    }
    listBox_.updateContent();
    repaint();
}

int DatitReferenceDrawer::getNumRows()
{
    return static_cast<int>(filteredEntries_.size());
}

void DatitReferenceDrawer::paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool selected)
{
    if (row < 0 || static_cast<size_t>(row) >= filteredEntries_.size())
        return;
    const auto& e = filteredEntries_[static_cast<size_t>(row)];

    if (selected) {
        g.setColour(juce::Colour(0xff102c3d));
        g.fillRoundedRectangle(2.0f, 1.0f, static_cast<float>(w - 4), static_cast<float>(h - 2), 4.0f);
    }
    g.setColour(juce::Colours::white);
    g.setFont(juce::FontOptions(11.8f, juce::Font::bold));
    g.drawText(e.title, 8, 3, w - 92, 18, juce::Justification::centredLeft, true);

    const auto badgeCol = (e.badge == "STATEFUL DSP" || e.badge == "STATEFUL" || e.badge == "STFT") ? juce::Colour(theme::kAccentCyan)
                        : ((e.badge == "SYNTAX" || e.badge == "PDC" || e.badge == "WORKER") ? juce::Colour(0xffa78bfa)
                        : ((e.badge == "FLOW" || e.badge == "METHOD") ? juce::Colour(0xffd8b65a) : juce::Colour(0xff34d399)));
    g.setColour(badgeCol);
    g.setFont(9.5f);
    g.drawText(e.badge, w - 88, 4, 80, 16, juce::Justification::centredRight);

    g.setColour(juce::Colour(theme::kTextSecondary));
    g.setFont(10.5f);
    g.drawText(e.description, 8, 21, w - 16, 18, juce::Justification::centredLeft, true);
}

void DatitReferenceDrawer::listBoxItemClicked(int row, const juce::MouseEvent&)
{
    if (row >= 0 && static_cast<size_t>(row) < filteredEntries_.size() && onInsertSnippet)
        onInsertSnippet(filteredEntries_[static_cast<size_t>(row)].insertSnippet);
}

void DatitReferenceDrawer::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(theme::kBgPanel));
    g.setColour(juce::Colour(theme::kBorderSubtle));
    g.drawRect(getLocalBounds(), 1);
}

void DatitReferenceDrawer::resized()
{
    auto area = getLocalBounds().reduced(8);
    headerLbl_.setBounds(area.removeFromTop(24));
    area.removeFromTop(4);
    searchBox_.setBounds(area.removeFromTop(26));
    area.removeFromTop(6);
    listBox_.setBounds(area);
}

} // namespace plugit::editor
