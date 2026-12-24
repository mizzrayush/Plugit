#include "plugit/editor/DatitDspAnalyzerPanel.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <sstream>

namespace plugit::editor {

namespace {

std::vector<std::string> parseWatchNames(const std::string& source)
{
    std::vector<std::string> names;
    std::istringstream iss(source);
    std::string line;
    while (std::getline(iss, line) && names.size() < 4) {
        const auto pos = line.find("@watch");
        if (pos == std::string::npos) continue;
        std::string tail = line.substr(pos + 6);
        while (!tail.empty() && (tail.front() == ' ' || tail.front() == '\t' || tail.front() == ':'))
            tail.erase(tail.begin());
        std::string ident;
        for (char c : tail) {
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')
                ident.push_back(c);
            else
                break;
        }
        if (!ident.empty())
            names.push_back(std::move(ident));
    }
    return names;
}

} // namespace

DatitAnalyzerMetrics DatitDspAnalyzerPanel::evaluateOffline(
    const core::datit::DatitBytecodeProgram& program,
    const std::string& sourceText,
    double sampleRateHz)
{
    DatitAnalyzerMetrics m;
    const double sr = std::max(8000.0, sampleRateHz);
    auto progPtr = std::make_shared<core::datit::DatitBytecodeProgram>(program);
    core::datit::DatitVmInstance vm;
    vm.prepare(progPtr, sr, 64);
    vm.reset();

    std::array<float, 64> inL{};
    std::array<float, 64> outL{};
    std::array<float, 64> outR{};

    double sum = 0.0;
    float peak = 0.0f;
    int lastAbove60 = 0;

    const auto t0 = std::chrono::steady_clock::now();
    constexpr size_t kBlocks = 8; // 8 * 64 = 512 samples
    for (size_t blk = 0; blk < kBlocks; ++blk) {
        inL.fill(0.0f);
        if (blk == 0) inL[0] = 1.0f; // Unit impulse
        outL.fill(0.0f);
        outR.fill(0.0f);
        std::array<std::span<const float>, 1> ins{std::span<const float>(inL)};
        std::array<std::span<float>, 2> outs{std::span<float>(outL), std::span<float>(outR)};
        vm.executeSubBlock(ins, outs, 64);
        for (size_t i = 0; i < 64; ++i) {
            const size_t idx = blk * 64 + i;
            float s = outL[i];
            if (!std::isfinite(s)) {
                ++m.nanCount;
                s = 0.0f;
            }
            m.impulseResponse[idx] = s;
            sum += s;
            const float a = std::abs(s);
            if (a > peak) peak = a;
            if (a > 0.001f) lastAbove60 = static_cast<int>(idx);
        }
    }
    const auto t1 = std::chrono::steady_clock::now();
    const double elapsedNs = std::chrono::duration<double, std::nano>(t1 - t0).count();
    m.nsPerSample = elapsedNs / static_cast<double>(m.impulseResponse.size());
    m.dcOffset = static_cast<float>(sum / static_cast<double>(m.impulseResponse.size()));
    m.peakDbFs = (peak > 1.0e-6f) ? (20.0f * std::log10(peak)) : -120.0f;
    m.tail60DbMs = static_cast<float>(lastAbove60) * 1000.0f / static_cast<float>(sr);

    // 64-band log-frequency DFT Bode magnitude & phase (20 Hz -> Nyquist * 0.9)
    constexpr double kPi = 3.14159265358979323846;
    const double fMin = 20.0;
    const double fMax = sr * 0.45;
    for (size_t b = 0; b < 64; ++b) {
        const double t = static_cast<double>(b) / 63.0;
        const double freq = fMin * std::pow(fMax / fMin, t);
        const double omega = 2.0 * kPi * freq / sr;
        double re = 0.0, im = 0.0;
        for (size_t n = 0; n < m.impulseResponse.size(); ++n) {
            const double ang = omega * static_cast<double>(n);
            re += m.impulseResponse[n] * std::cos(ang);
            im -= m.impulseResponse[n] * std::sin(ang);
        }
        const double mag = std::sqrt(re * re + im * im);
        m.bodeMagDb[b] = static_cast<float>(std::clamp(20.0 * std::log10(std::max(1.0e-5, mag)), -60.0, 24.0));
        m.bodePhaseRad[b] = static_cast<float>(std::atan2(im, re));
    }

    for (const auto& wn : parseWatchNames(sourceText)) {
        float val = 0.0f;
        for (const auto& p : program.params) {
            if (p.name == wn) {
                val = static_cast<float>(p.defaultVal);
                break;
            }
        }
        m.watchValues.emplace_back(wn, val);
    }

    m.valid = true;
    return m;
}

void DatitDspAnalyzerPanel::analyzeProgram(
    const std::shared_ptr<const core::datit::DatitBytecodeProgram>& program,
    const std::string& sourceText,
    double sampleRateHz)
{
    if (!program) {
        metrics_ = {};
        repaint();
        return;
    }
    metrics_ = evaluateOffline(*program, sourceText, sampleRateHz);
    repaint();
}

void DatitDspAnalyzerPanel::paint(juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    g.fillAll(juce::Colour(0xff0b1017));
    g.setColour(juce::Colour(0xff1e293b));
    g.drawRect(bounds, 1.0f);

    if (!metrics_.valid) {
        g.setColour(theme::live(ThemeToken::SecondaryText));
        g.setFont(11.5f);
        g.drawText("Compile a Datit program to inspect Impulse Response, Bode plot & DSP health metrics.",
                   bounds.reduced(12.0f), juce::Justification::centred, true);
        return;
    }

    auto inner = bounds.reduced(8.0f, 6.0f);
    auto statsBar = inner.removeFromTop(18.0f);
    const juce::String stats =
        "Peak: " + juce::String(metrics_.peakDbFs, 1) + " dBFS   |   DC: " + juce::String(metrics_.dcOffset, 4)
        + "   |   NaN/Inf: " + juce::String(metrics_.nanCount)
        + "   |   Tail(-60dB): " + juce::String(metrics_.tail60DbMs, 1) + " ms"
        + "   |   Eval: " + juce::String(metrics_.nsPerSample, 0) + " ns/spl";
    g.setColour(metrics_.nanCount > 0 ? juce::Colour(0xfff87171u) : theme::live(ThemeToken::MainAccent));
    g.setFont(juce::FontOptions(10.5f, juce::Font::bold));
    g.drawText(stats, statsBar, juce::Justification::centredLeft, true);

    inner.removeFromTop(4.0f);
    const float halfW = (inner.getWidth() - 8.0f) * 0.5f;
    auto bodeRect = inner.removeFromLeft(halfW);
    inner.removeFromLeft(8.0f);
    auto irRect = inner;

    // Bode magnitude/phase card
    g.setColour(juce::Colour(0xff101822));
    g.fillRoundedRectangle(bodeRect, 4.0f);
    g.setColour(juce::Colour(0xff263447));
    g.drawRoundedRectangle(bodeRect, 4.0f, 1.0f);
    g.setColour(theme::live(ThemeToken::SecondaryText));
    g.setFont(9.5f);
    g.drawText("Bode Mag (dB) / Phase", bodeRect.reduced(6.0f, 2.0f).withHeight(14.0f), juce::Justification::topLeft);

    const auto bPlot = bodeRect.reduced(6.0f, 6.0f).withTrimmedTop(12.0f);
    if (bPlot.getHeight() > 10.0f && bPlot.getWidth() > 10.0f) {
        juce::Path magPath, phPath;
        for (size_t b = 0; b < 64; ++b) {
            const float x = bPlot.getX() + (static_cast<float>(b) / 63.0f) * bPlot.getWidth();
            const float magNorm = (metrics_.bodeMagDb[b] + 60.0f) / 84.0f;
            const float my = bPlot.getBottom() - std::clamp(magNorm, 0.0f, 1.0f) * bPlot.getHeight();
            const float phNorm = (metrics_.bodePhaseRad[b] + 3.14159265f) / 6.2831853f;
            const float py = bPlot.getBottom() - std::clamp(phNorm, 0.0f, 1.0f) * bPlot.getHeight();
            if (b == 0) { magPath.startNewSubPath(x, my); phPath.startNewSubPath(x, py); }
            else { magPath.lineTo(x, my); phPath.lineTo(x, py); }
        }
        g.setColour(juce::Colour(0xffa78bfau).withAlpha(0.45f));
        g.strokePath(phPath, juce::PathStrokeType(1.0f));
        g.setColour(theme::live(ThemeToken::MainAccent));
        g.strokePath(magPath, juce::PathStrokeType(1.6f));
    }

    // Impulse Response card
    g.setColour(juce::Colour(0xff101822));
    g.fillRoundedRectangle(irRect, 4.0f);
    g.setColour(juce::Colour(0xff263447));
    g.drawRoundedRectangle(irRect, 4.0f, 1.0f);
    g.setColour(theme::live(ThemeToken::SecondaryText));
    g.setFont(9.5f);
    juce::String irTitle = "Impulse Response (512 spl)";
    if (!metrics_.watchValues.empty()) {
        irTitle += "  |  @watch: ";
        for (size_t i = 0; i < metrics_.watchValues.size(); ++i) {
            if (i > 0) irTitle += ", ";
            irTitle += juce::String(metrics_.watchValues[i].first) + "=" + juce::String(metrics_.watchValues[i].second, 2);
        }
    }
    g.drawText(irTitle, irRect.reduced(6.0f, 2.0f).withHeight(14.0f), juce::Justification::topLeft, true);

    const auto iPlot = irRect.reduced(6.0f, 6.0f).withTrimmedTop(12.0f);
    if (iPlot.getHeight() > 10.0f && iPlot.getWidth() > 10.0f) {
        g.setColour(juce::Colour(0xff2b3a4f));
        g.drawHorizontalLine(static_cast<int>(iPlot.getCentreY()), iPlot.getX(), iPlot.getRight());
        juce::Path irPath;
        for (size_t n = 0; n < metrics_.impulseResponse.size(); ++n) {
            const float x = iPlot.getX() + (static_cast<float>(n) / static_cast<float>(metrics_.impulseResponse.size() - 1)) * iPlot.getWidth();
            const float y = iPlot.getCentreY() - std::clamp(metrics_.impulseResponse[n], -1.0f, 1.0f) * iPlot.getHeight() * 0.45f;
            if (n == 0) irPath.startNewSubPath(x, y);
            else irPath.lineTo(x, y);
        }
        g.setColour(theme::live(ThemeToken::WireCv));
        g.strokePath(irPath, juce::PathStrokeType(1.4f));
    }
}

} // namespace plugit::editor
