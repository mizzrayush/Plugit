#include "plugit/runtime/AraTimelinePainter.h"
#include <algorithm>
#include <cmath>
#include <memory>

namespace plugit::runtime {

namespace {

int64_t sceneXToSample(const PlugitAudioProcessor& processor, juce::Rectangle<float> bounds, float sceneX, int64_t totalSamples)
{
    const auto grid = AraInspectorOverlay::computeGridArea(bounds);
    const float norm = std::clamp((sceneX - grid.getX()) / std::max(1.0f, grid.getWidth()), 0.0f, 1.0f);
    const float hz = processor.araSession().horizontalZoom();
    const double winLen = static_cast<double>(totalSamples) / static_cast<double>(hz);
    const double start = static_cast<double>(processor.araSession().scrollX()) * std::max(0.0, static_cast<double>(totalSamples) - winLen);
    return std::clamp<int64_t>(static_cast<int64_t>(std::llround(start + norm * winLen)), 0, std::max<int64_t>(0, totalSamples - 1));
}

void launchAudioFilePicker(juce::Component& owner, PlugitAudioProcessor& processor)
{
    auto chooser = std::make_shared<juce::FileChooser>(
        "Select Audio File for ARA2 Analysis",
        juce::File::getSpecialLocation(juce::File::userDocumentsDirectory),
        "*.wav;*.aiff;*.aif;*.flac;*.ogg;*.mp3");
    juce::Component::SafePointer<juce::Component> safeOwner(&owner);
    auto* procPtr = &processor;
    chooser->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [safeOwner, procPtr, chooser](const juce::FileChooser& c) {
            if (!safeOwner) return;
            const auto f = c.getResult();
            if (f.existsAsFile()) {
                (void)procPtr->araSession().loadAudioFile(f, nullptr);
                procPtr->araSession().clipStore().setPlayheadSample(0);
            }
        });
}

void launchMidiExportPicker(juce::Component& owner, PlugitAudioProcessor& processor)
{
    auto chooser = std::make_shared<juce::FileChooser>(
        "Export ARA2 Notes to Standard MIDI (.mid)",
        juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("melodya_ara2.mid"),
        "*.mid");
    juce::Component::SafePointer<juce::Component> safeOwner(&owner);
    auto* procPtr = &processor;
    chooser->launchAsync(
        juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
        [safeOwner, procPtr, chooser](const juce::FileChooser& c) {
            if (!safeOwner) return;
            auto f = c.getResult();
            if (f != juce::File{}) {
                if (!f.hasFileExtension(".mid"))
                    f = f.withFileExtension("mid");
                (void)procPtr->araSession().exportNotesToMidiFile(f, false);
            }
        });
}

void launchWavExportPicker(juce::Component& owner, PlugitAudioProcessor& processor)
{
    auto chooser = std::make_shared<juce::FileChooser>(
        "Export Tuned & Harmonized Clip (.wav)",
        juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("melodya_render.wav"),
        "*.wav");
    juce::Component::SafePointer<juce::Component> safeOwner(&owner);
    auto* procPtr = &processor;
    chooser->launchAsync(
        juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
        [safeOwner, procPtr, chooser](const juce::FileChooser& c) {
            if (!safeOwner) return;
            auto f = c.getResult();
            if (f != juce::File{}) {
                if (!f.hasFileExtension(".wav"))
                    f = f.withFileExtension("wav");
                (void)procPtr->araSession().exportRenderedClipToWav(f, true);
            }
        });
}

void scrubAtSceneX(PlugitAudioProcessor& processor, juce::Rectangle<float> bounds, float sceneX)
{
    core::ara::AraRenderedClip clip;
    if (!processor.araSession().clipStore().copySnapshotClip(clip) || clip.numSamples() <= 0)
        return;
    processor.araSession().clipStore().setPlayheadSample(sceneXToSample(processor, bounds, sceneX, clip.numSamples()));
}

void openTimelineContextMenu(juce::Component& owner, PlugitAudioProcessor& processor, juce::Rectangle<float> bounds, juce::Point<float> sp, juce::Point<int> screenPt)
{
    juce::Component::SafePointer<juce::Component> safeOwner(&owner);
    auto* procPtr = &processor;
    auto& ara = procPtr->araSession();
    const uint64_t selId = ara.selectedNoteId();
    core::ara::AraRenderedClip clip;
    const bool hasClip = ara.clipStore().copySnapshotClip(clip);
    const int64_t clickSample = hasClip ? sceneXToSample(processor, bounds, sp.x, clip.numSamples()) : 0;

    juce::PopupMenu m;
    m.addItem(1, "Load Audio File (.wav/.aiff/.flac/.mp3)...");
    m.addItem(2, "Generate Demo Vocal Clip");
    m.addSeparator();
    m.addItem(3, "Snap All Notes to Scale");
    m.addItem(4, "Flatten Pitch Drift");
    m.addItem(5, "Normalize Note Gains (-16 dBFS)");
    m.addItem(6, "Quantize Transients to 1/16 Grid");
    m.addItem(7, "Cycle Vocal Harmony Preset");
    m.addSeparator();
    m.addItem(8, "Split Selected Note Here", selId != 0);
    m.addItem(9, "Join Selected Note with Next", selId != 0);
    m.addItem(10, "Mute / Unmute Selected Note", selId != 0);
    m.addItem(11, "Reset Selected Note", selId != 0);
    m.addItem(12, "Add Warp Marker Here", hasClip);
    m.addSeparator();
    m.addItem(13, "Undo (" + juce::String(ara.undoLabel()) + ")", ara.canUndo());
    m.addItem(14, "Redo (" + juce::String(ara.redoLabel()) + ")", ara.canRedo());
    m.addItem(15, "Export Notes as Standard MIDI (.mid)...");
    m.addItem(16, "Export Rendered Audio (.wav)...");
    m.addSeparator();
    m.addItem(17, "Reset All Pitch & Time Edits");
    m.addItem(18, ara.pitchViewMode() ? "Switch to Warp Marker View" : "Switch to Pitch Blob View");
    m.addItem(19, ara.clipStore().isAuditionPlaying() ? "Stop Clip Audition" : "Play Clip Audition");

    m.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea({screenPt.x, screenPt.y, 1, 1}),
        [safeOwner, procPtr, selId, clickSample](int choice) {
            if (!safeOwner) return;
            auto& s = procPtr->araSession();
            if (choice == 1) launchAudioFilePicker(*safeOwner, *procPtr);
            else if (choice == 2) s.loadDemoVocalClip(48000.0);
            else if (choice == 3) s.snapAllNotesToScale();
            else if (choice == 4) s.flattenPitchDrift();
            else if (choice == 5) s.normalizeAllNoteGains(-16.0f);
            else if (choice == 6) s.quantizeTransientsToGrid(4, 0.85f);
            else if (choice == 7) s.cycleHarmonyVoicingPreset();
            else if (choice == 8 && selId != 0) (void)s.splitNoteAtSample(selId, clickSample);
            else if (choice == 9 && selId != 0) (void)s.joinSelectedWithNextNote(selId);
            else if (choice == 10 && selId != 0) (void)s.toggleNoteMute(selId, true);
            else if (choice == 11 && selId != 0) (void)s.resetSingleNote(selId);
            else if (choice == 12) (void)s.addWarpMarkerAtSample(clickSample);
            else if (choice == 13) (void)s.undo();
            else if (choice == 14) (void)s.redo();
            else if (choice == 15) launchMidiExportPicker(*safeOwner, *procPtr);
            else if (choice == 16) launchWavExportPicker(*safeOwner, *procPtr);
            else if (choice == 17) s.resetAllEdits();
            else if (choice == 18) s.setPitchViewMode(!s.pitchViewMode());
            else if (choice == 19) s.clipStore().setAuditionPlaying(!s.clipStore().isAuditionPlaying());
        });
}

} // namespace

bool AraTimelinePainter::handleMouseDown(
    juce::Component& owner,
    PlugitAudioProcessor& processor,
    const model::SceneWidgetModel&,
    juce::Rectangle<float> bounds,
    const juce::MouseEvent& e,
    juce::Point<float> sp)
{
    if (e.mods.isRightButtonDown()) {
        openTimelineContextMenu(owner, processor, bounds, sp, e.getScreenPosition());
        return true;
    }

    const auto hit = hitTest(bounds, sp, processor);
    auto& ara = processor.araSession();
    switch (hit.zone) {
    case AraTimelineHitResult::Zone::ToolbarModePitch: ara.setPitchViewMode(true); return true;
    case AraTimelineHitResult::Zone::ToolbarModeWarp:  ara.setPitchViewMode(false); return true;
    case AraTimelineHitResult::Zone::ToolbarSnapScale: ara.snapAllNotesToScale(); return true;
    case AraTimelineHitResult::Zone::ToolbarQuantizeWarp: ara.quantizeTransientsToGrid(4, 0.85f); return true;
    case AraTimelineHitResult::Zone::ToolbarPlayStop:
        ara.ensureDemoLoadedIfEmpty(48000.0);
        ara.clipStore().setAuditionPlaying(!ara.clipStore().isAuditionPlaying());
        return true;
    case AraTimelineHitResult::Zone::ToolbarDemoClip: ara.loadDemoVocalClip(48000.0); return true;
    case AraTimelineHitResult::Zone::ToolbarLoadFile: launchAudioFilePicker(owner, processor); return true;
    case AraTimelineHitResult::Zone::ToolSelectPitch:   ara.setActiveTool(core::ara::AraTimelineTool::Pitch); return true;
    case AraTimelineHitResult::Zone::ToolSelectVibrato: ara.setActiveTool(core::ara::AraTimelineTool::DriftVibrato); return true;
    case AraTimelineHitResult::Zone::ToolSelectFormant: ara.setActiveTool(core::ara::AraTimelineTool::Formant); return true;
    case AraTimelineHitResult::Zone::ToolSelectGain:    ara.setActiveTool(core::ara::AraTimelineTool::GainSibilance); return true;
    case AraTimelineHitResult::Zone::ToolSelectSplit:   ara.setActiveTool(core::ara::AraTimelineTool::SplitJoin); return true;
    case AraTimelineHitResult::Zone::ToolSelectWarp:    ara.setActiveTool(core::ara::AraTimelineTool::Warp); ara.setPitchViewMode(false); return true;
    case AraTimelineHitResult::Zone::ToolUndo:          return ara.undo();
    case AraTimelineHitResult::Zone::ToolRedo:          return ara.redo();
    case AraTimelineHitResult::Zone::ToolHarmonyPreset: ara.cycleHarmonyVoicingPreset(); return true;
    case AraTimelineHitResult::Zone::ToolExportMidi:    launchMidiExportPicker(owner, processor); return true;
    case AraTimelineHitResult::Zone::ToolExportWav:     launchWavExportPicker(owner, processor); return true;
    case AraTimelineHitResult::Zone::PianoGutter:
        ara.selectNote(0);
        ara.selectWarpMarker(0);
        return true;
    case AraTimelineHitResult::Zone::VScrollbar: {
        const auto grid = AraInspectorOverlay::computeGridArea(bounds);
        const float ny = std::clamp((sp.y - grid.getY()) / std::max(20.0f, grid.getHeight() - 12.0f), 0.0f, 1.0f);
        ara.setScrollY(ny);
        ara.selectNote(0);
        ara.selectWarpMarker(0);
        return true;
    }
    case AraTimelineHitResult::Zone::HScrollbar: {
        const auto grid = AraInspectorOverlay::computeGridArea(bounds);
        const float nx = std::clamp((sp.x - grid.getX()) / std::max(20.0f, grid.getWidth() - 12.0f), 0.0f, 1.0f);
        ara.setScrollX(nx);
        ara.selectNote(0);
        ara.selectWarpMarker(0);
        return true;
    }
    case AraTimelineHitResult::Zone::RulerScrub:        scrubAtSceneX(processor, bounds, sp.x); return true;
    case AraTimelineHitResult::Zone::NoteBlob:
        ara.selectNote(hit.itemId);
        ara.selectWarpMarker(0);
        if (e.mods.isAltDown())
            return ara.resetSingleNote(hit.itemId);
        if (ara.activeTool() == core::ara::AraTimelineTool::SplitJoin) {
            core::ara::AraRenderedClip clip;
            if (ara.clipStore().copySnapshotClip(clip) && clip.numSamples() > 0)
                return ara.splitNoteAtSample(hit.itemId, sceneXToSample(processor, bounds, sp.x, clip.numSamples())) != 0;
        }
        return true;
    case AraTimelineHitResult::Zone::WarpMarker:
        ara.selectWarpMarker(hit.itemId);
        ara.selectNote(0);
        if (e.mods.isAltDown())
            return ara.deleteWarpMarker(hit.itemId);
        return true;
    default:
        if (ara.activeTool() == core::ara::AraTimelineTool::Warp) {
            core::ara::AraRenderedClip clip;
            if (ara.clipStore().copySnapshotClip(clip) && clip.numSamples() > 0)
                return ara.addWarpMarkerAtSample(sceneXToSample(processor, bounds, sp.x, clip.numSamples())) != 0;
        }
        scrubAtSceneX(processor, bounds, sp.x);
        return true;
    }
}

bool AraTimelinePainter::handleMouseDrag(
    PlugitAudioProcessor& processor,
    const model::SceneWidgetModel&,
    juce::Rectangle<float> bounds,
    const juce::MouseEvent& e,
    juce::Point<float> sp,
    juce::Point<float> dragStartScene,
    float)
{
    auto& ara = processor.araSession();
    const auto grid = AraInspectorOverlay::computeGridArea(bounds);

    if (e.mods.isMiddleButtonDown()
        || (sp.x < grid.getX() && ara.selectedNoteId() == 0 && ara.selectedWarpMarkerId() == 0))
    {
        const float normY = std::clamp((sp.y - grid.getY()) / std::max(20.0f, grid.getHeight()), 0.0f, 1.0f);
        ara.setScrollY(normY);
        if (e.mods.isMiddleButtonDown()) {
            const float dxNorm = (dragStartScene.x - sp.x) / std::max(60.0f, grid.getWidth());
            ara.setScrollX(ara.scrollX() + dxNorm * 0.1f);
        }
        return true;
    }

    const auto hitDown = hitTest(bounds, dragStartScene, processor);
    if (hitDown.zone == AraTimelineHitResult::Zone::VScrollbar) {
        ara.setScrollY(std::clamp((sp.y - grid.getY()) / std::max(20.0f, grid.getHeight() - 12.0f), 0.0f, 1.0f));
        return true;
    }
    if (hitDown.zone == AraTimelineHitResult::Zone::HScrollbar) {
        ara.setScrollX(std::clamp((sp.x - grid.getX()) / std::max(20.0f, grid.getWidth() - 12.0f), 0.0f, 1.0f));
        return true;
    }

    if (sp.y <= grid.getY() && ara.selectedNoteId() == 0 && ara.selectedWarpMarkerId() == 0) {
        scrubAtSceneX(processor, bounds, sp.x);
        return true;
    }

    if (const uint64_t nid = ara.selectedNoteId(); nid != 0) {
        const float dyNorm = (dragStartScene.y - sp.y) / std::max(40.0f, grid.getHeight());
        const float dySemis = dyNorm * (48.0f / ara.verticalZoom());
        const auto tool = ara.activeTool();

        if (e.mods.isAltDown() || tool == core::ara::AraTimelineTool::Formant)
            return ara.editNoteFormant(nid, std::clamp(dySemis * 0.6f, -12.0f, 12.0f), false);

        if (tool == core::ara::AraTimelineTool::DriftVibrato) {
            const float dxNorm = (sp.x - dragStartScene.x) / std::max(60.0f, grid.getWidth());
            ara.editNotePitchDrift(nid, std::clamp(1.0f - dyNorm * 2.2f, 0.0f, 1.5f), false, true);
            return ara.editNoteVibrato(nid, std::clamp(1.0f + dxNorm * 3.0f, 0.0f, 2.0f), false, true);
        }

        if (tool == core::ara::AraTimelineTool::GainSibilance) {
            if (e.mods.isShiftDown())
                return ara.editNoteSibilance(nid, std::clamp(dyNorm * 30.0f, -24.0f, 12.0f), false, true);
            return ara.editNoteGain(nid, std::clamp(dyNorm * 24.0f, -24.0f, 12.0f), false, true);
        }

        if (e.mods.isShiftDown())
            return ara.editNotePitch(nid, 0.0f, std::clamp(dySemis * 20.0f, -100.0f, 100.0f), false);

        const float dxFrac = (sp.x - dragStartScene.x) / std::max(40.0f, grid.getWidth());
        const int64_t dtSamples = static_cast<int64_t>(std::llround(dxFrac * 24000.0f));
        ara.editNoteTime(nid, dtSamples, 1.0f, false);
        return ara.editNotePitch(nid, std::round(dySemis), 0.0f, false);
    }

    if (const uint64_t mid = ara.selectedWarpMarkerId(); mid != 0) {
        core::ara::AraRenderedClip clip;
        if (ara.clipStore().copySnapshotClip(clip) && clip.numSamples() > 0)
            return ara.moveWarpMarker(mid, sceneXToSample(processor, bounds, sp.x, clip.numSamples()), false);
    }
    return false;
}

bool AraTimelinePainter::handleMouseUp(
    PlugitAudioProcessor& processor,
    const model::SceneWidgetModel&)
{
    auto& ara = processor.araSession();
    if (ara.selectedNoteId() != 0 || ara.selectedWarpMarkerId() != 0) {
        ara.requestReRender();
        return true;
    }
    return false;
}

bool AraTimelinePainter::handleDoubleClick(
    PlugitAudioProcessor& processor,
    juce::Rectangle<float> bounds,
    juce::Point<float> sp)
{
    const auto hit = hitTest(bounds, sp, processor);
    if (hit.zone == AraTimelineHitResult::Zone::NoteBlob && hit.itemId != 0) {
        processor.araSession().selectNote(hit.itemId);
        return processor.araSession().snapNoteToScale(hit.itemId);
    }
    return false;
}

bool AraTimelinePainter::handleWheel(
    PlugitAudioProcessor& processor,
    const juce::MouseEvent& e,
    const juce::MouseWheelDetails& wheel)
{
    auto& ara = processor.araSession();
    const float dy = wheel.deltaY;
    const float dx = wheel.deltaX;

    if ((e.mods.isCommandDown() || e.mods.isCtrlDown()) && e.mods.isShiftDown()) {
        const float nextVz = ara.verticalZoom() * (dy > 0.0f ? 1.15f : 0.87f);
        ara.setZoom(ara.horizontalZoom(), nextVz);
        return true;
    }
    if (e.mods.isCommandDown() || e.mods.isCtrlDown()) {
        const float nextHz = ara.horizontalZoom() * (dy > 0.0f ? 1.18f : 0.85f);
        ara.setZoom(nextHz, ara.verticalZoom());
        return true;
    }
    if (e.mods.isAltDown()) {
        const float nextVz = ara.verticalZoom() * (dy > 0.0f ? 1.15f : 0.87f);
        ara.setZoom(ara.horizontalZoom(), nextVz);
        return true;
    }

    bool changed = false;
    if (e.mods.isShiftDown() || std::abs(dx) > 1.0e-4f) {
        const float horiz = e.mods.isShiftDown() ? dy : dx;
        ara.setScrollX(ara.scrollX() - horiz * 0.14f);
        changed = true;
    }
    if (!e.mods.isShiftDown() && std::abs(dy) > 1.0e-4f) {
        ara.setScrollY(ara.verticalScroll() - dy * 0.10f);
        changed = true;
    }
    return changed;
}

} // namespace plugit::runtime
