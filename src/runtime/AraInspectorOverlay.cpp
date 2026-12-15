#include "plugit/runtime/AraTimelinePainter.h"
#include "plugit/runtime/PlugitFontManager.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace plugit::runtime {

namespace {

juce::String noteNameFromMidi(float midi)
{
    static constexpr const char* kNames[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};
    const int m = static_cast<int>(std::lround(midi));
    const int pc = ((m % 12) + 12) % 12;
    const int oct = (m / 12) - 1;
    return juce::String(kNames[pc]) + juce::String(oct);
}

juce::String harmonyModeShort(core::ara::AraHarmonyVoicingMode mode)
{
    switch (mode) {
    case core::ara::AraHarmonyVoicingMode::Off:         return "HARM OFF";
    case core::ara::AraHarmonyVoicingMode::ThirdAbove:  return "HARM 3RD";
    case core::ara::AraHarmonyVoicingMode::FifthAbove:  return "HARM 5TH";
    case core::ara::AraHarmonyVoicingMode::Triad:       return "HARM TRI";
    case core::ara::AraHarmonyVoicingMode::Octaves:     return "HARM OCT";
    case core::ara::AraHarmonyVoicingMode::Gospel4:     return "HARM GOSP";
    case core::ara::AraHarmonyVoicingMode::ChordFollow: return "HARM CHRD";
    }
    return "HARM OFF";
}

struct ToolRectItem {
    AraTimelineHitResult::Zone zone;
    juce::String label;
    juce::Colour color;
    float extraGapAfter = 0.0f;
};

std::array<std::pair<AraTimelineHitResult::Zone, juce::Rectangle<float>>, 11> buildToolStripRects(
    juce::Rectangle<float> bounds,
    const PlugitAudioProcessor* proc)
{
    const auto& ara = proc ? &proc->araSession() : nullptr;
    const auto harmMode = ara ? ara->harmonyConfig().mode : core::ara::AraHarmonyVoicingMode::Off;

    auto row = bounds.withTrimmedTop(AraInspectorOverlay::kHeaderH)
                     .withHeight(AraInspectorOverlay::kToolStripH)
                     .reduced(8.0f, 2.0f);
    const float gap = 4.0f;
    const float w = std::clamp((row.getWidth() - 56.0f) / 11.0f, 36.0f, 76.0f);

    std::array<ToolRectItem, 11> specs = {{
        {AraTimelineHitResult::Zone::ToolSelectPitch,   "PITCH",   juce::Colour(0xff38bdf8u), 0.0f},
        {AraTimelineHitResult::Zone::ToolSelectVibrato, "VIB",     juce::Colour(0xff60a5fau), 0.0f},
        {AraTimelineHitResult::Zone::ToolSelectFormant, "FORM",    juce::Colour(0xfff59e0bu), 0.0f},
        {AraTimelineHitResult::Zone::ToolSelectGain,    "GAIN",    juce::Colour(0xff2dd4bfu), 0.0f},
        {AraTimelineHitResult::Zone::ToolSelectSplit,   "SPLIT",   juce::Colour(0xfff472b6u), 0.0f},
        {AraTimelineHitResult::Zone::ToolSelectWarp,    "WARP",    juce::Colour(0xfffbbf24u), 6.0f},
        {AraTimelineHitResult::Zone::ToolUndo,          "UNDO",    juce::Colour(0xff94a3b8u), 0.0f},
        {AraTimelineHitResult::Zone::ToolRedo,          "REDO",    juce::Colour(0xff94a3b8u), 6.0f},
        {AraTimelineHitResult::Zone::ToolHarmonyPreset, harmonyModeShort(harmMode), juce::Colour(0xffa78bfau), 6.0f},
        {AraTimelineHitResult::Zone::ToolExportMidi,    "MIDI",    juce::Colour(0xff34d399u), 0.0f},
        {AraTimelineHitResult::Zone::ToolExportWav,     "WAV",     juce::Colour(0xff34d399u), 0.0f}
    }};

    std::array<std::pair<AraTimelineHitResult::Zone, juce::Rectangle<float>>, 11> out;
    for (size_t i = 0; i < specs.size(); ++i) {
        const auto r = row.removeFromLeft(w);
        out[i] = {specs[i].zone, r};
        row.removeFromLeft(gap + specs[i].extraGapAfter);
    }
    return out;
}

} // namespace

void AraInspectorOverlay::paintToolStrip(
    juce::Graphics& g,
    juce::Rectangle<float> bounds,
    const model::SceneModel& scene,
    const PlugitAudioProcessor& processor,
    juce::Colour)
{
    const auto rowBg = bounds.withTrimmedTop(kHeaderH).withHeight(kToolStripH);
    g.setColour(juce::Colour(0xba0a1220u));
    g.fillRect(rowBg);
    g.setColour(juce::Colour(0x20ffffffu));
    g.drawHorizontalLine(static_cast<int>(rowBg.getBottom()), rowBg.getX(), rowBg.getRight());

    const auto& ara = processor.araSession();
    const auto activeTool = ara.activeTool();
    const bool canU = ara.canUndo();
    const bool canR = ara.canRedo();
    const auto harmMode = ara.harmonyConfig().mode;
    const auto fBtn = PlugitFontManager::instance().makeFont(&scene, 8.8f, true);
    g.setFont(fBtn);

    const auto rects = buildToolStripRects(bounds, &processor);
    static constexpr const char* kLabels[11] = {
        "PITCH", "VIB", "FORM", "GAIN", "SPLIT", "WARP", "UNDO", "REDO", "HARM", "MIDI", "WAV"
    };
    static constexpr uint32_t kCols[11] = {
        0xff38bdf8u, 0xff60a5fau, 0xfff59e0bu, 0xff2dd4bfu, 0xfff472b6u, 0xfffbbf24u,
        0xff94a3b8u, 0xff94a3b8u, 0xffa78bfau, 0xff34d399u, 0xff34d399u
    };

    for (size_t i = 0; i < rects.size(); ++i) {
        const auto zone = rects[i].first;
        const auto r = rects[i].second;
        bool isActive = false;
        bool isEnabled = true;
        juce::String text = kLabels[i];

        if (i < 6) {
            isActive = (static_cast<size_t>(activeTool) == i);
        } else if (zone == AraTimelineHitResult::Zone::ToolUndo) {
            isEnabled = canU;
        } else if (zone == AraTimelineHitResult::Zone::ToolRedo) {
            isEnabled = canR;
        } else if (zone == AraTimelineHitResult::Zone::ToolHarmonyPreset) {
            text = harmonyModeShort(harmMode);
            isActive = (harmMode != core::ara::AraHarmonyVoicingMode::Off);
        }

        const auto col = juce::Colour(kCols[i]).withAlpha(isEnabled ? 1.0f : 0.35f);
        g.setColour(isActive ? col.withAlpha(0.28f) : juce::Colour(0xff101828u));
        g.fillRoundedRectangle(r, 4.0f);
        g.setColour(isActive ? col : col.withAlpha(0.38f));
        g.drawRoundedRectangle(r, 4.0f, 1.0f);
        g.setColour(isActive ? juce::Colours::white : juce::Colour(isEnabled ? 0xffcbd5e1u : 0xff64748bu));
        g.drawText(text, r, juce::Justification::centred);
    }
}

void AraInspectorOverlay::paintChordTrackStrip(
    juce::Graphics& g,
    juce::Rectangle<float> rulerRect,
    juce::Rectangle<float> grid,
    const core::ara::AraRenderedClip& clip,
    const PlugitAudioProcessor& processor,
    const model::SceneModel& scene)
{
    const int64_t totalSmp = clip.numSamples();
    if (totalSmp <= 0 || clip.chords.empty())
        return;

    const auto& ara = processor.araSession();
    const float hZoom = ara.horizontalZoom();
    const float scrollX = ara.scrollX();
    const double winLen = static_cast<double>(totalSmp) / static_cast<double>(std::clamp(hZoom, 0.5f, 8.0f));
    const double winStart = static_cast<double>(scrollX) * std::max(0.0, static_cast<double>(totalSmp) - winLen);

    const auto fChord = PlugitFontManager::instance().makeFont(&scene, 8.5f, true);
    g.setFont(fChord);

    for (const auto& ch : clip.chords) {
        const float x0 = grid.getX() + static_cast<float>((static_cast<double>(ch.startSample) - winStart) / std::max(1.0, winLen)) * grid.getWidth();
        const float x1 = grid.getX() + static_cast<float>((static_cast<double>(ch.endSample) - winStart) / std::max(1.0, winLen)) * grid.getWidth();
        if (x1 < grid.getX() || x0 > grid.getRight())
            continue;
        const auto pill = juce::Rectangle<float>(std::max(grid.getX(), x0 + 2.0f), rulerRect.getY() + 2.0f,
                                                 std::max(28.0f, std::min(grid.getRight(), x1) - std::max(grid.getX(), x0) - 4.0f),
                                                 rulerRect.getHeight() - 4.0f);
        if (pill.getWidth() < 18.0f)
            continue;
        g.setColour(juce::Colour(0x28a78bfau));
        g.fillRoundedRectangle(pill, 3.0f);
        g.setColour(juce::Colour(0x88c4b5fdu));
        g.drawText(ch.label, pill.reduced(3.0f, 0.0f), juce::Justification::centredRight);
    }
}

void AraInspectorOverlay::paintFooterInspector(
    juce::Graphics& g,
    juce::Rectangle<float> bounds,
    const model::SceneModel& scene,
    const PlugitAudioProcessor& processor,
    juce::Colour accent)
{
    const auto bar = bounds.withTop(bounds.getBottom() - kFooterH);
    g.setColour(juce::Colour(0xd909101eu));
    g.fillRect(bar);
    g.setColour(accent.withAlpha(0.24f));
    g.drawHorizontalLine(static_cast<int>(bar.getY()), bar.getX(), bar.getRight());

    const auto& ara = processor.araSession();
    const auto fInfo = PlugitFontManager::instance().makeFont(&scene, 9.2f, false);
    g.setFont(fInfo);

    core::ara::AraNoteSegment note;
    juce::String status;
    if (ara.copySelectedNote(note)) {
        const float editedMidi = note.detectedMidiPitch + note.pitchOffsetSemitones + note.fineTuneCents * 0.01f;
        const int driftPct = static_cast<int>(std::lround(note.pitchDriftScale * 100.0f));
        const int vibPct = static_cast<int>(std::lround(note.vibratoScale * 100.0f));
        const int sibPct = static_cast<int>(std::lround(note.sibilanceRatio * 100.0f));
        const auto chord = ara.chordLabelAtSample((note.startSample + note.endSample) / 2);

        status = "SEL #" + juce::String(note.id)
            + "  " + noteNameFromMidi(editedMidi)
            + " (" + (note.pitchOffsetSemitones >= 0.0f ? "+" : "") + juce::String(note.pitchOffsetSemitones, 1) + "st, "
            + juce::String(static_cast<int>(std::lround(note.fineTuneCents))) + "c)"
            + "  |  Drift " + juce::String(driftPct) + "%"
            + "  Vib " + juce::String(vibPct) + "%"
            + "  Fmt " + juce::String(note.formantShiftSemitones, 1) + "st"
            + "  Gain " + juce::String(note.gainDb, 1) + "dB"
            + "  Sib " + juce::String(sibPct) + "%"
            + "  |  Chord: " + juce::String(chord);
        if (note.muted)
            status += " [MUTED]";
    } else {
        const auto tel = ara.getTelemetrySnapshot();
        const double ms = (tel.clipLengthSamples > 0)
            ? (static_cast<double>(tel.playheadSample) / 48000.0) : 0.0;
        status = "Playhead: " + juce::String(ms, 2) + "s"
            + "  |  Pitch: " + noteNameFromMidi(tel.currentEditedMidi)
            + "  |  Chord: " + juce::String(ara.chordLabelAtSample(tel.playheadSample))
            + "  |  Wheel: Scroll Pitch   Shift+Wheel: Time   Ctrl+Wheel: Zoom   Alt+Click: Reset   R-Click: Menu";
    }

    g.setColour(juce::Colour(0xffcbd5e1u));
    g.drawText(status, bar.reduced(10.0f, 1.0f), juce::Justification::centredLeft);
}

AraTimelineHitResult AraInspectorOverlay::hitTestToolStrip(
    juce::Rectangle<float> bounds,
    juce::Point<float> scenePt)
{
    AraTimelineHitResult res;
    const auto row = bounds.withTrimmedTop(kHeaderH).withHeight(kToolStripH);
    if (!row.contains(scenePt))
        return res;

    const auto rects = buildToolStripRects(bounds, nullptr);
    for (const auto& [zone, r] : rects) {
        if (r.contains(scenePt)) {
            res.zone = zone;
            return res;
        }
    }
    return res;
}

} // namespace plugit::runtime
