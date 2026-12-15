#include "plugit/runtime/AraTimelinePainter.h"
#include "plugit/core/ara/AraPitchAnalyzer.h"
#include "plugit/runtime/PlugitFontManager.h"
#include <algorithm>
#include <cmath>

namespace plugit::runtime {

namespace {

constexpr int kMinMidiPitch = 24; // C1
constexpr int kMaxMidiPitch = 96; // C7
constexpr float kBaseVisibleSemis = 28.0f;
constexpr float kHeaderH = AraInspectorOverlay::kHeaderH;
constexpr float kToolStripH = AraInspectorOverlay::kToolStripH;
constexpr float kPianoW = AraInspectorOverlay::kPianoW;
constexpr float kRulerH = AraInspectorOverlay::kRulerH;

juce::Rectangle<float> gridArea(juce::Rectangle<float> bounds) noexcept
{
    return AraInspectorOverlay::computeGridArea(bounds);
}

juce::String midiNoteLabel(int midi)
{
    static constexpr const char* kNames[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    const int pc = ((midi % 12) + 12) % 12;
    const int oct = (midi / 12) - 1;
    return juce::String(kNames[pc]) + juce::String(oct);
}

bool isBlackKey(int midi) noexcept
{
    const int pc = ((midi % 12) + 12) % 12;
    return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
}

float midiToGridY(float midi, juce::Rectangle<float> grid, float vZoom, float scrollY) noexcept
{
    const float span = std::clamp(kBaseVisibleSemis / std::clamp(vZoom, 0.5f, 4.0f), 8.0f, static_cast<float>(kMaxMidiPitch - kMinMidiPitch));
    const float minCenter = static_cast<float>(kMinMidiPitch) + span * 0.5f;
    const float maxCenter = static_cast<float>(kMaxMidiPitch) - span * 0.5f;
    const float center = maxCenter - std::clamp(scrollY, 0.0f, 1.0f) * std::max(0.0f, maxCenter - minCenter);
    const float lo = center - span * 0.5f;
    const float norm = (midi - lo) / std::max(1.0f, span);
    return grid.getBottom() - norm * grid.getHeight();
}

float sampleToGridX(int64_t sample, int64_t totalSamples, juce::Rectangle<float> grid, float hZoom, float scrollX) noexcept
{
    if (totalSamples <= 1) return grid.getX();
    const double winLen = static_cast<double>(totalSamples) / static_cast<double>(std::clamp(hZoom, 0.5f, 12.0f));
    const double maxStart = std::max(0.0, static_cast<double>(totalSamples) - winLen);
    const double winStart = static_cast<double>(scrollX) * maxStart;
    const double frac = (static_cast<double>(sample) - winStart) / std::max(1.0, winLen);
    return grid.getX() + static_cast<float>(frac) * grid.getWidth();
}

juce::Rectangle<float> verticalScrollTrack(juce::Rectangle<float> grid) noexcept
{
    return {grid.getRight() - 8.0f, grid.getY() + 2.0f, 6.0f, std::max(20.0f, grid.getHeight() - 12.0f)};
}

juce::Rectangle<float> horizontalScrollTrack(juce::Rectangle<float> grid) noexcept
{
    return {grid.getX() + 2.0f, grid.getBottom() - 8.0f, std::max(20.0f, grid.getWidth() - 12.0f), 6.0f};
}

} // namespace

void AraTimelinePainter::paintTimeline(
    juce::Graphics& g,
    juce::Rectangle<float> bounds,
    const model::SceneWidgetModel& w,
    const model::SceneModel& scene,
    const PlugitAudioProcessor& processor,
    float animPhaseSec)
{
    const auto accent = juce::Colour(w.accentColor != 0u ? w.accentColor : 0xff38bdf8u);
    const auto bg = juce::Colour(w.bgColor != 0xff1c222eu ? w.bgColor : 0xff090f1cu);
    const auto fTitle = PlugitFontManager::instance().makeFont(&scene, 10.5f, true);
    const auto fSmall = PlugitFontManager::instance().makeFont(&scene, 9.2f, false);

    g.saveState();
    g.reduceClipRegion(bounds.toNearestInt());

    g.setColour(bg);
    g.fillRoundedRectangle(bounds, w.cornerRadius);
    g.setColour(accent.withAlpha(0.32f));
    g.drawRoundedRectangle(bounds, w.cornerRadius, 1.15f);

    const auto& ara = processor.araSession();
    const bool pitchMode = ara.pitchViewMode();
    const bool isPlaying = ara.clipStore().isAuditionPlaying();
    const float hZoom = ara.horizontalZoom();
    const float vZoom = ara.verticalZoom();
    const float scrollX = ara.scrollX();
    const float scrollY = ara.verticalScroll();
    const auto tel = ara.getTelemetrySnapshot();

    // 1. Top Compact Action Toolbar
    auto hdr = bounds.withHeight(kHeaderH).reduced(8.0f, 4.0f);
    g.setColour(juce::Colour(0xaa0b1322u));
    g.fillRoundedRectangle(bounds.withHeight(kHeaderH), w.cornerRadius);

    auto drawPill = [&](juce::Rectangle<float> r, const juce::String& txt, bool active, juce::Colour col) {
        g.setColour(active ? col.withAlpha(0.28f) : juce::Colour(0xff131c2eu));
        g.fillRoundedRectangle(r, 5.0f);
        g.setColour(active ? col : col.withAlpha(0.42f));
        g.drawRoundedRectangle(r, 5.0f, 1.0f);
        g.setFont(fTitle);
        g.setColour(active ? juce::Colours::white : juce::Colour(0xffcbd5e1u));
        g.drawText(txt, r, juce::Justification::centred);
    };

    const float pw = std::clamp((hdr.getWidth() - 48.0f) / 7.0f, 54.0f, 106.0f);
    drawPill(hdr.removeFromLeft(pw), "PITCH", pitchMode, accent);
    hdr.removeFromLeft(5.0f);
    drawPill(hdr.removeFromLeft(pw), "WARP", !pitchMode, juce::Colour(0xfff59e0bu));
    hdr.removeFromLeft(8.0f);
    drawPill(hdr.removeFromLeft(pw), "SNAP", false, accent);
    hdr.removeFromLeft(5.0f);
    drawPill(hdr.removeFromLeft(pw), "QUANT 16", false, juce::Colour(0xff2dd4bfu));
    hdr.removeFromLeft(8.0f);
    drawPill(hdr.removeFromLeft(pw), isPlaying ? "STOP" : "PLAY", isPlaying, juce::Colour(0xff34d399u));
    hdr.removeFromLeft(5.0f);
    drawPill(hdr.removeFromLeft(pw), "DEMO", false, juce::Colour(0xffa78bfau));
    hdr.removeFromLeft(5.0f);
    drawPill(hdr.removeFromLeft(pw), "LOAD...", false, juce::Colour(0xff94a3b8u));

    AraInspectorOverlay::paintToolStrip(g, bounds, scene, processor, accent);

    core::ara::AraRenderedClip clip;
    const bool hasClip = ara.clipStore().copySnapshotClip(clip);

    // 2. Bar/Beat Ruler + Chord Track
    const auto grid = gridArea(bounds);
    const auto ruler = juce::Rectangle<float>(grid.getX(), bounds.getY() + kHeaderH + kToolStripH, grid.getWidth(), kRulerH);
    g.setColour(juce::Colour(0xff0d1526u));
    g.fillRect(ruler);
    g.setColour(accent.withAlpha(0.20f));
    g.drawLine(ruler.getX(), ruler.getBottom(), ruler.getRight(), ruler.getBottom(), 1.0f);
    if (hasClip)
        AraInspectorOverlay::paintChordTrackStrip(g, ruler, grid, clip, processor, scene);

    // 3. Piano-Roll Left Strip + Semitone Lanes (clipped to grid band cleanly)
    const auto pianoR = juce::Rectangle<float>(bounds.getX() + 2.0f, grid.getY(), kPianoW - 4.0f, grid.getHeight());
    g.setColour(juce::Colour(0xff0a101du));
    g.fillRect(pianoR);

    {
        juce::Graphics::ScopedSaveState clipGrid(g);
        g.reduceClipRegion(pianoR.getUnion(grid).toNearestInt());
        for (int m = kMinMidiPitch; m < kMaxMidiPitch; ++m) {
            const float yBot = midiToGridY(static_cast<float>(m) - 0.5f, grid, vZoom, scrollY);
            const float yTop = midiToGridY(static_cast<float>(m) + 0.5f, grid, vZoom, scrollY);
            const float rowH = std::max(1.0f, yBot - yTop);
            if (yBot < grid.getY() || yTop > grid.getBottom())
                continue;

            const bool blk = isBlackKey(m);
            const bool isC = (m % 12) == 0;
            g.setColour(blk ? juce::Colour(0x16000000u) : juce::Colour(isC ? 0x1638bdf8u : 0x09ffffffu));
            g.fillRect(grid.getX(), yTop, grid.getWidth(), rowH);
            g.setColour(juce::Colour(isC ? 0x2a38bdf8u : 0x10ffffffu));
            g.drawHorizontalLine(static_cast<int>(yBot), grid.getX(), grid.getRight());

            g.setColour(blk ? juce::Colour(0xff111827u) : juce::Colour(isC ? 0xff334155u : 0xff1e293bu));
            g.fillRect(pianoR.getX(), yTop, pianoR.getWidth(), std::max(1.0f, rowH - 0.5f));
            if (isC && rowH >= 6.0f) {
                g.setFont(fSmall);
                g.setColour(juce::Colour(0xff93c5fdu));
                g.drawText(midiNoteLabel(m), pianoR.getX(), yTop - 2.0f, pianoR.getWidth() - 2.0f, std::max(11.0f, rowH + 2.0f),
                           juce::Justification::centredRight);
            }
        }
    }

    if (!hasClip || clip.numSamples() <= 0) {
        g.setFont(fTitle);
        g.setColour(juce::Colour(0xff94a3b8u));
        g.drawText("No audio clip loaded — click DEMO or LOAD... (or right-click) to analyze audio with ARA2",
                   grid, juce::Justification::centred);
        AraInspectorOverlay::paintFooterInspector(g, bounds, scene, processor, accent);
        g.restoreState();
        return;
    }

    const int64_t totalSmp = clip.numSamples();
    const double beatSamples = (60.0 / std::clamp(clip.musicalContext.tempoBpm, 40.0, 240.0)) * clip.sampleRate;
    const int numBeats = std::min(128, static_cast<int>(static_cast<double>(totalSmp) / std::max(1.0, beatSamples)) + 1);
    for (int b = 0; b <= numBeats; ++b) {
        const float x = sampleToGridX(static_cast<int64_t>(b * beatSamples), totalSmp, grid, hZoom, scrollX);
        if (x < grid.getX() || x > grid.getRight()) continue;
        const bool isBar = (b % std::max(1, clip.musicalContext.timeSigNum)) == 0;
        g.setColour(juce::Colour(isBar ? 0x3094a3b8u : 0x1494a3b8u));
        g.drawVerticalLine(static_cast<int>(x), grid.getY(), grid.getBottom());
        if (isBar) {
            g.setFont(fSmall);
            g.setColour(juce::Colour(0xff94a3b8u));
            g.drawText("Bar " + juce::String(b / std::max(1, clip.musicalContext.timeSigNum) + 1),
                       x + 3.0f, ruler.getY(), 46.0f, ruler.getHeight(), juce::Justification::centredLeft);
        }
    }

    // 4. Waveform Peak Backdrop
    juce::Path wavePath;
    const float midY = grid.getCentreY();
    const float ampH = grid.getHeight() * (pitchMode ? 0.18f : 0.42f);
    for (size_t i = 0; i < clip.peaksMax.size(); ++i) {
        const int64_t smp = static_cast<int64_t>((static_cast<double>(i) / 511.0) * static_cast<double>(totalSmp));
        const float px = sampleToGridX(smp, totalSmp, grid, hZoom, scrollX);
        const float py = midY - clip.peaksMax[i] * ampH;
        if (i == 0) wavePath.startNewSubPath(px, py);
        else wavePath.lineTo(px, py);
    }
    for (size_t i = clip.peaksMin.size(); i-- > 0;) {
        const int64_t smp = static_cast<int64_t>((static_cast<double>(i) / 511.0) * static_cast<double>(totalSmp));
        const float px = sampleToGridX(smp, totalSmp, grid, hZoom, scrollX);
        wavePath.lineTo(px, midY - clip.peaksMin[i] * ampH);
    }
    wavePath.closeSubPath();
    g.setColour(accent.withAlpha(pitchMode ? 0.14f : 0.26f));
    g.fillPath(wavePath);

    // 5. Melodyne-Style Note Blobs + Vibrato Pitch Trace (clipped strictly inside grid)
    const uint64_t selNote = ara.selectedNoteId();
    {
        juce::Graphics::ScopedSaveState clipNotes(g);
        g.reduceClipRegion(grid.toNearestInt());
        const float spanSemis = std::clamp(kBaseVisibleSemis / std::clamp(vZoom, 0.5f, 4.0f), 8.0f, static_cast<float>(kMaxMidiPitch - kMinMidiPitch));
        const float blobH = std::max(12.0f, grid.getHeight() / spanSemis * 0.92f);
        for (const auto& n : clip.notes) {
            const int64_t ns = n.startSample + n.timeOffsetSamples;
            const int64_t ne = n.endSample + n.timeOffsetSamples;
            const float x0 = sampleToGridX(ns, totalSmp, grid, hZoom, scrollX);
            const float x1 = sampleToGridX(ne, totalSmp, grid, hZoom, scrollX);
            if (x1 < grid.getX() || x0 > grid.getRight()) continue;

            const float editedMidi = n.detectedMidiPitch + n.pitchOffsetSemitones + n.fineTuneCents * 0.01f;
            const float cy = midiToGridY(editedMidi, grid, vZoom, scrollY);
            if (cy + blobH < grid.getY() || cy - blobH > grid.getBottom()) continue;
            const juce::Rectangle<float> blob(x0, cy - blobH * 0.5f, std::max(10.0f, x1 - x0), blobH);

            const bool isSel = (n.id == selNote);
            const juce::Colour blobCol = n.muted ? juce::Colour(0xff475569u)
                : (isSel ? juce::Colour(0xff38bdf8u)
                         : (std::abs(n.pitchOffsetSemitones) > 0.05f ? juce::Colour(0xfff59e0bu) : accent));

            g.setColour(blobCol.withAlpha(isSel ? 0.42f : 0.28f));
            g.fillRoundedRectangle(blob, 5.0f);
            g.setColour(blobCol.withAlpha(isSel ? 0.98f : 0.80f));
            g.drawRoundedRectangle(blob, 5.0f, isSel ? 1.8f : 1.1f);

            juce::Path curve;
            const float driftMul = std::clamp(n.pitchDriftScale, 0.0f, 1.0f);
            for (size_t k = 0; k < n.pitchCurve.size(); ++k) {
                const float px = blob.getX() + (static_cast<float>(k) / 31.0f) * blob.getWidth();
                const float py = cy - (n.pitchCurve[k] * driftMul) * (blobH * 0.42f);
                if (k == 0) curve.startNewSubPath(px, py);
                else curve.lineTo(px, py);
            }
            g.setColour(juce::Colours::white.withAlpha(0.75f));
            g.strokePath(curve, juce::PathStrokeType(1.25f));

            if (blob.getWidth() >= 28.0f) {
                g.setFont(fSmall);
                g.setColour(juce::Colours::white);
                g.drawText(midiNoteLabel(static_cast<int>(std::lround(editedMidi))),
                           blob.reduced(4.0f, 1.0f), juce::Justification::centredLeft);
            }
        }
    }

    // 6. Transient Warp Markers
    const uint64_t selMarker = ara.selectedWarpMarkerId();
    for (const auto& wm : clip.warpMarkers) {
        const float tx = sampleToGridX(wm.targetSample, totalSmp, grid, hZoom, scrollX);
        if (tx < grid.getX() || tx > grid.getRight()) continue;
        const bool isSel = (wm.id == selMarker);
        const auto mCol = isSel ? juce::Colour(0xfffde047u) : juce::Colour(0xfff59e0bu);
        g.setColour(mCol.withAlpha(pitchMode ? 0.42f : 0.88f));
        g.drawVerticalLine(static_cast<int>(tx), grid.getY(), grid.getBottom());

        juce::Path tri;
        tri.addTriangle(tx - 5.0f, grid.getY(), tx + 5.0f, grid.getY(), tx, grid.getY() + 8.0f);
        g.fillPath(tri);
    }

    // 7. Playhead Scrubber (always wrapped inside [0, totalSmp) cleanly for looped audition)
    const int64_t wrappedPlayhead = (totalSmp > 0) ? (((tel.playheadSample % totalSmp) + totalSmp) % totalSmp) : 0;
    const float phX = sampleToGridX(wrappedPlayhead, totalSmp, grid, hZoom, scrollX);
    if (phX >= grid.getX() && phX <= grid.getRight()) {
        g.setColour(juce::Colour(0xff34d399u));
        g.drawVerticalLine(static_cast<int>(phX), ruler.getY(), grid.getBottom());
        juce::Path head;
        head.addTriangle(phX - 5.0f, ruler.getY(), phX + 5.0f, ruler.getY(), phX, ruler.getY() + 8.0f);
        g.fillPath(head);
    }

    // 7b. Interactive Vertical & Horizontal Scrollbars
    {
        const auto vTrack = verticalScrollTrack(grid);
        const float spanSemis = std::clamp(kBaseVisibleSemis / std::clamp(vZoom, 0.5f, 4.0f), 8.0f, static_cast<float>(kMaxMidiPitch - kMinMidiPitch));
        const float thumbFracY = std::clamp(spanSemis / static_cast<float>(kMaxMidiPitch - kMinMidiPitch), 0.12f, 1.0f);
        const float thumbHY = std::max(14.0f, vTrack.getHeight() * thumbFracY);
        const float thumbYY = vTrack.getY() + scrollY * (vTrack.getHeight() - thumbHY);
        g.setColour(juce::Colour(0x400f172au));
        g.fillRoundedRectangle(vTrack, 3.0f);
        g.setColour(accent.withAlpha(0.55f));
        g.fillRoundedRectangle(vTrack.getX(), thumbYY, vTrack.getWidth(), thumbHY, 3.0f);

        const auto hTrack = horizontalScrollTrack(grid);
        const float thumbFracX = std::clamp(1.0f / std::clamp(hZoom, 1.0f, 12.0f), 0.08f, 1.0f);
        const float thumbWX = std::max(18.0f, hTrack.getWidth() * thumbFracX);
        const float thumbXX = hTrack.getX() + scrollX * (hTrack.getWidth() - thumbWX);
        g.setColour(juce::Colour(0x400f172au));
        g.fillRoundedRectangle(hTrack, 3.0f);
        g.setColour(accent.withAlpha(hZoom > 1.01f ? 0.65f : 0.30f));
        g.fillRoundedRectangle(thumbXX, hTrack.getY(), thumbWX, hTrack.getHeight(), 3.0f);
    }

    // 8. Analysis progress overlay when worker is crunching
    if (tel.isAnalyzing) {
        const float pulse = 0.5f + 0.5f * std::sin(animPhaseSec * 6.0f);
        const auto bar = juce::Rectangle<float>(grid.getRight() - 150.0f, grid.getBottom() - 24.0f, 140.0f, 16.0f);
        g.setColour(juce::Colour(0xd90b1322u));
        g.fillRoundedRectangle(bar, 4.0f);
        g.setColour(accent.withAlpha(0.55f + 0.35f * pulse));
        g.fillRoundedRectangle(bar.withWidth(bar.getWidth() * std::clamp(tel.analysisProgress, 0.05f, 1.0f)), 4.0f);
        g.setFont(fSmall);
        g.setColour(juce::Colours::white);
        g.drawText("ANALYZING ARA2...", bar, juce::Justification::centred);
    }

    AraInspectorOverlay::paintFooterInspector(g, bounds, scene, processor, accent);

    g.restoreState();
}

AraTimelineHitResult AraTimelinePainter::hitTest(
    juce::Rectangle<float> bounds,
    juce::Point<float> scenePt,
    const PlugitAudioProcessor& processor)
{
    AraTimelineHitResult res;
    if (!bounds.contains(scenePt))
        return res;

    if (scenePt.y <= bounds.getY() + kHeaderH) {
        auto hdr = bounds.withHeight(kHeaderH).reduced(8.0f, 4.0f);
        const float pw = std::clamp((hdr.getWidth() - 48.0f) / 7.0f, 54.0f, 106.0f);
        if (hdr.removeFromLeft(pw).contains(scenePt)) { res.zone = AraTimelineHitResult::Zone::ToolbarModePitch; return res; }
        hdr.removeFromLeft(5.0f);
        if (hdr.removeFromLeft(pw).contains(scenePt)) { res.zone = AraTimelineHitResult::Zone::ToolbarModeWarp; return res; }
        hdr.removeFromLeft(8.0f);
        if (hdr.removeFromLeft(pw).contains(scenePt)) { res.zone = AraTimelineHitResult::Zone::ToolbarSnapScale; return res; }
        hdr.removeFromLeft(5.0f);
        if (hdr.removeFromLeft(pw).contains(scenePt)) { res.zone = AraTimelineHitResult::Zone::ToolbarQuantizeWarp; return res; }
        hdr.removeFromLeft(8.0f);
        if (hdr.removeFromLeft(pw).contains(scenePt)) { res.zone = AraTimelineHitResult::Zone::ToolbarPlayStop; return res; }
        hdr.removeFromLeft(5.0f);
        if (hdr.removeFromLeft(pw).contains(scenePt)) { res.zone = AraTimelineHitResult::Zone::ToolbarDemoClip; return res; }
        hdr.removeFromLeft(5.0f);
        if (hdr.removeFromLeft(pw).contains(scenePt)) { res.zone = AraTimelineHitResult::Zone::ToolbarLoadFile; return res; }
        return res;
    }

    if (scenePt.y <= bounds.getY() + kHeaderH + kToolStripH) {
        const auto toolHit = AraInspectorOverlay::hitTestToolStrip(bounds, scenePt);
        if (toolHit.zone != AraTimelineHitResult::Zone::None)
            return toolHit;
    }

    const auto grid = gridArea(bounds);
    const auto ruler = juce::Rectangle<float>(grid.getX(), bounds.getY() + kHeaderH + kToolStripH, grid.getWidth(), kRulerH);
    if (ruler.contains(scenePt)) {
        res.zone = AraTimelineHitResult::Zone::RulerScrub;
        return res;
    }

    core::ara::AraRenderedClip clip;
    if (!processor.araSession().clipStore().copySnapshotClip(clip) || clip.numSamples() <= 0)
        return res;

    const auto& ara = processor.araSession();
    const int64_t totalSmp = clip.numSamples();
    const float hZoom = ara.horizontalZoom();
    const float vZoom = ara.verticalZoom();
    const float scrollX = ara.scrollX();
    const float scrollY = ara.verticalScroll();

    const auto pianoR = juce::Rectangle<float>(bounds.getX() + 2.0f, grid.getY(), kPianoW - 4.0f, grid.getHeight());
    if (pianoR.contains(scenePt)) {
        res.zone = AraTimelineHitResult::Zone::PianoGutter;
        return res;
    }
    if (verticalScrollTrack(grid).expanded(4.0f, 0.0f).contains(scenePt)) {
        res.zone = AraTimelineHitResult::Zone::VScrollbar;
        return res;
    }
    if (horizontalScrollTrack(grid).expanded(0.0f, 4.0f).contains(scenePt)) {
        res.zone = AraTimelineHitResult::Zone::HScrollbar;
        return res;
    }

    // Check warp marker handles first (especially in Warp view)
    for (const auto& wm : clip.warpMarkers) {
        const float tx = sampleToGridX(wm.targetSample, totalSmp, grid, hZoom, scrollX);
        if (std::abs(scenePt.x - tx) <= 7.0f && (scenePt.y <= grid.getY() + 18.0f || !ara.pitchViewMode())) {
            res.zone = AraTimelineHitResult::Zone::WarpMarker;
            res.itemId = wm.id;
            return res;
        }
    }

    // Check note blobs
    const float spanSemis = std::clamp(kBaseVisibleSemis / std::clamp(vZoom, 0.5f, 4.0f), 8.0f, static_cast<float>(kMaxMidiPitch - kMinMidiPitch));
    const float blobH = std::max(12.0f, grid.getHeight() / spanSemis * 0.92f);
    for (const auto& n : clip.notes) {
        const float x0 = sampleToGridX(n.startSample + n.timeOffsetSamples, totalSmp, grid, hZoom, scrollX);
        const float x1 = sampleToGridX(n.endSample + n.timeOffsetSamples, totalSmp, grid, hZoom, scrollX);
        const float cy = midiToGridY(n.detectedMidiPitch + n.pitchOffsetSemitones, grid, vZoom, scrollY);
        const juce::Rectangle<float> blob(x0 - 2.0f, cy - blobH * 0.6f, std::max(14.0f, x1 - x0 + 4.0f), blobH * 1.2f);
        if (blob.contains(scenePt)) {
            res.zone = AraTimelineHitResult::Zone::NoteBlob;
            res.itemId = n.id;
            return res;
        }
    }

    return res;
}

} // namespace plugit::runtime
