#include "plugit/editor/InlineLinearPhaseEqView.h"
#include "plugit/editor/PlugitLookAndFeel.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace plugit::editor {
namespace {

float readBandParam(const model::NodeModel& nm, const char* id, float defVal) noexcept
{
    if (const auto it = nm.params.find(id); it != nm.params.end())
        return it->second;
    return defVal;
}

} // namespace

InlineLinearPhaseEqView::InlineLinearPhaseEqView(runtime::PlugitAudioProcessor& processor, uint64_t nodeId)
    : processor_(processor)
    , nodeId_(nodeId)
{
    bands_ = core::dsp::LinearPhaseEqKernel::defaultBands();
    modeBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff182232));
    modeBtn_.setColour(juce::TextButton::textColourOffId, juce::Colour(0xff7dd3fc));
    modeBtn_.onClick = [this]() {
        const int nextMode = (mode_ + 1) % 3;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            processor_.patchDocument().setNodeParam(nodeId_, "mode", static_cast<float>(nextMode), true);
        }
        refreshFromModel();
    };
    addAndMakeVisible(modeBtn_);

    latencyLbl_.setColour(juce::Label::textColourId, juce::Colour(0xff94a3b8));
    latencyLbl_.setFont(juce::FontOptions(10.5f));
    latencyLbl_.setJustificationType(juce::Justification::centredRight);
    addAndMakeVisible(latencyLbl_);

    refreshFromModel();
    startTimerHz(15);
}

InlineLinearPhaseEqView::~InlineLinearPhaseEqView() { stopTimer(); }

void InlineLinearPhaseEqView::timerCallback() { refreshFromModel(); }

void InlineLinearPhaseEqView::refreshFromModel()
{
    std::lock_guard<std::mutex> lock(processor_.modelMutex());
    const auto* nm = processor_.patchDocument().findNodeRecursive(nodeId_);
    if (!nm)
        return;

    const auto defs = core::dsp::LinearPhaseEqKernel::defaultBands();
    for (size_t b = 0; b < core::dsp::LinearPhaseEqKernel::kNumBands; ++b) {
        char idEn[16]{}, idTp[16]{}, idFr[16]{}, idGn[16]{}, idQ[16]{};
        std::snprintf(idEn, sizeof(idEn), "b%zu_en", b);
        std::snprintf(idTp, sizeof(idTp), "b%zu_type", b);
        std::snprintf(idFr, sizeof(idFr), "b%zu_freq", b);
        std::snprintf(idGn, sizeof(idGn), "b%zu_gain", b);
        std::snprintf(idQ, sizeof(idQ), "b%zu_q", b);

        bands_[b].enabled = readBandParam(*nm, idEn, defs[b].enabled ? 1.0f : 0.0f) >= 0.5f;
        bands_[b].type = static_cast<core::dsp::EqFilterType>(
            std::clamp(static_cast<int>(std::round(readBandParam(*nm, idTp, static_cast<float>(defs[b].type)))), 0, 4));
        bands_[b].freqHz = std::clamp(readBandParam(*nm, idFr, defs[b].freqHz), 20.0f, 20000.0f);
        bands_[b].gainDb = std::clamp(readBandParam(*nm, idGn, defs[b].gainDb), -24.0f, 24.0f);
        bands_[b].q = std::clamp(readBandParam(*nm, idQ, defs[b].q), 0.2f, 12.0f);
    }

    mode_ = std::clamp(static_cast<int>(std::round(readBandParam(*nm, "mode", 2.0f))), 0, 2);
    sampleRate_ = std::max(8000.0, processor_.currentSampleRateHz());
    latencySamples_ = nm->processor ? nm->processor->getLatencySamples()
        : (mode_ == 2 ? 256u : (mode_ == 1 ? 1u : 0u));

    static constexpr const char* kModeNames[3] = {"Zero-Lat", "Natural 2x", "Linear-Phase"};
    modeBtn_.setButtonText(kModeNames[mode_]);
    latencyLbl_.setText("PDC: " + juce::String(static_cast<int>(latencySamples_)) + " spl",
                        juce::dontSendNotification);
    repaint();
}

float InlineLinearPhaseEqView::freqToX(float hz) const noexcept
{
    const float clamped = std::clamp(hz, 20.0f, 20000.0f);
    const float t = std::log10(clamped / 20.0f) / 3.0f;
    return plotBounds_.getX() + t * plotBounds_.getWidth();
}

float InlineLinearPhaseEqView::gainToY(float db) const noexcept
{
    const float norm = (24.0f - std::clamp(db, -24.0f, 24.0f)) / 48.0f;
    return plotBounds_.getY() + norm * plotBounds_.getHeight();
}

float InlineLinearPhaseEqView::xToFreq(float x) const noexcept
{
    const float w = std::max(1.0f, plotBounds_.getWidth());
    const float t = std::clamp((x - plotBounds_.getX()) / w, 0.0f, 1.0f);
    return std::clamp(20.0f * std::pow(10.0f, t * 3.0f), 20.0f, 20000.0f);
}

float InlineLinearPhaseEqView::yToGain(float y) const noexcept
{
    const float h = std::max(1.0f, plotBounds_.getHeight());
    const float norm = std::clamp((y - plotBounds_.getY()) / h, 0.0f, 1.0f);
    return std::clamp(24.0f - norm * 48.0f, -24.0f, 24.0f);
}

void InlineLinearPhaseEqView::applyBandFreqGain(size_t band, float freqHz, float gainDb, bool undoCheckpoint)
{
    if (band >= core::dsp::LinearPhaseEqKernel::kNumBands)
        return;
    const float cf = std::clamp(freqHz, 20.0f, 20000.0f);
    const float cg = std::clamp(gainDb, -24.0f, 24.0f);
    char idEn[16]{}, idFr[16]{}, idGn[16]{};
    std::snprintf(idEn, sizeof(idEn), "b%zu_en", band);
    std::snprintf(idFr, sizeof(idFr), "b%zu_freq", band);
    std::snprintf(idGn, sizeof(idGn), "b%zu_gain", band);
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = processor_.patchDocument();
        doc.setNodeParam(nodeId_, idEn, 1.0f, false);
        doc.setNodeParam(nodeId_, idFr, cf, undoCheckpoint);
        doc.setNodeParam(nodeId_, idGn, cg, false);
    }
    bands_[band].enabled = true;
    bands_[band].freqHz = cf;
    bands_[band].gainDb = cg;
    repaint();
}

void InlineLinearPhaseEqView::dragBandForTest(size_t bandIdx, float freqHz, float gainDb)
{
    selectedBand_ = static_cast<int>(bandIdx);
    applyBandFreqGain(bandIdx, freqHz, gainDb, true);
}

void InlineLinearPhaseEqView::mouseDown(const juce::MouseEvent& e)
{
    if (!plotBounds_.contains(e.position))
        return;

    int best = -1;
    float bestDist2 = 196.0f; // 14px radius
    for (size_t b = 0; b < core::dsp::LinearPhaseEqKernel::kNumBands; ++b) {
        const float bx = freqToX(bands_[b].freqHz);
        const float by = gainToY(bands_[b].gainDb);
        const float dx = e.position.x - bx;
        const float dy = e.position.y - by;
        const float d2 = dx * dx + dy * dy;
        if (d2 < bestDist2) {
            bestDist2 = d2;
            best = static_cast<int>(b);
        }
    }
    if (best >= 0) {
        selectedBand_ = best;
        draggingBand_ = best;
        if (e.mods.isRightButtonDown()) {
            const bool nextEn = !bands_[static_cast<size_t>(best)].enabled;
            char idEn[16]{};
            std::snprintf(idEn, sizeof(idEn), "b%d_en", best);
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            processor_.patchDocument().setNodeParam(nodeId_, idEn, nextEn ? 1.0f : 0.0f, true);
            bands_[static_cast<size_t>(best)].enabled = nextEn;
            draggingBand_ = -1;
            repaint();
            return;
        }
        applyBandFreqGain(static_cast<size_t>(best), xToFreq(e.position.x), yToGain(e.position.y), true);
    }
}

void InlineLinearPhaseEqView::mouseDrag(const juce::MouseEvent& e)
{
    if (draggingBand_ >= 0)
        applyBandFreqGain(static_cast<size_t>(draggingBand_), xToFreq(e.position.x), yToGain(e.position.y), false);
}

void InlineLinearPhaseEqView::mouseUp(const juce::MouseEvent&)
{
    draggingBand_ = -1;
}

void InlineLinearPhaseEqView::resized()
{
    auto area = getLocalBounds().reduced(6, 5);
    auto topBar = area.removeFromTop(20);
    modeBtn_.setBounds(topBar.removeFromLeft(94));
    topBar.removeFromLeft(6);
    latencyLbl_.setBounds(topBar);
    area.removeFromTop(4);
    plotBounds_ = area.toFloat();
}

std::vector<juce::Rectangle<int>> InlineLinearPhaseEqView::childBoundsForTest() const
{
    return {modeBtn_.getBounds(), latencyLbl_.getBounds()};
}

bool InlineLinearPhaseEqView::hasAnyChildOverlap() const noexcept
{
    const auto r = childBoundsForTest();
    return r[0].intersects(r[1]);
}

void InlineLinearPhaseEqView::paint(juce::Graphics& g)
{
    g.setColour(juce::Colour(0xff070c12));
    g.fillRoundedRectangle(getLocalBounds().toFloat(), 5.0f);
    g.setColour(juce::Colour(theme::kBorderSubtle));
    g.drawRoundedRectangle(getLocalBounds().toFloat(), 5.0f, 1.0f);

    if (plotBounds_.getWidth() < 24.0f || plotBounds_.getHeight() < 18.0f)
        return;

    g.setColour(juce::Colour(0xff0d1520));
    g.fillRoundedRectangle(plotBounds_, 4.0f);

    // Log frequency grid lines & dB zero reference
    g.setColour(juce::Colour(0x2294a3b8));
    for (float f : {50.0f, 100.0f, 500.0f, 1000.0f, 5000.0f, 10000.0f})
        g.drawVerticalLine(static_cast<int>(std::lround(freqToX(f))), plotBounds_.getY(), plotBounds_.getBottom());
    g.setColour(juce::Colour(0x4038bdf8));
    g.drawHorizontalLine(static_cast<int>(std::lround(gainToY(0.0f))), plotBounds_.getX(), plotBounds_.getRight());

    juce::Path curve;
    const int steps = 96;
    for (int i = 0; i <= steps; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(steps);
        const float hz = 20.0f * std::pow(10.0f, t * 3.0f);
        const float db = core::dsp::LinearPhaseEqKernel::evaluateMagnitudeDb(bands_, sampleRate_, hz);
        const float x = plotBounds_.getX() + t * plotBounds_.getWidth();
        const float y = gainToY(db);
        if (i == 0)
            curve.startNewSubPath(x, y);
        else
            curve.lineTo(x, y);
    }
    g.setColour(juce::Colour(0xff38bdf8));
    g.strokePath(curve, juce::PathStrokeType(1.8f));

    for (size_t b = 0; b < core::dsp::LinearPhaseEqKernel::kNumBands; ++b) {
        const float cx = freqToX(bands_[b].freqHz);
        const float cy = gainToY(bands_[b].gainDb);
        const bool isSel = (static_cast<int>(b) == selectedBand_);
        const juce::Colour col = bands_[b].enabled
            ? (isSel ? juce::Colour(0xfffbbf24) : juce::Colour(0xff38bdf8))
            : juce::Colour(0xff475569);
        g.setColour(col.withAlpha(0.28f));
        g.fillEllipse(cx - 5.5f, cy - 5.5f, 11.0f, 11.0f);
        g.setColour(col);
        g.drawEllipse(cx - 4.0f, cy - 4.0f, 8.0f, 8.0f, 1.5f);
    }
}

} // namespace plugit::editor
