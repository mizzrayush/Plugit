// ARA2 Model Persistence, Direct Export Codegen, Showcase Graph, Session & Timeline UI Tests
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "plugit/editor/AraTimelineDialog.h"
#include "plugit/editor/ExportDialogComponent.h"
#include "plugit/editor/InlineAraNodeView.h"
#include "plugit/editor/NodeCanvasComponent.h"
#include "plugit/editor/WelcomeModalComponent.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/export/ManifestCodegen.h"
#include "plugit/model/AraDocumentState.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/NodeRegistry.h"
#include "plugit/runtime/AraTimelinePainter.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <juce_events/juce_events.h>
#include <filesystem>
#include <fstream>

using namespace plugit::core;
using namespace plugit::core::ara;
using namespace plugit::editor;
using namespace plugit::exporter;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::runtime;

namespace {

struct AraGuiInitGuard {
    juce::ScopedJuceInitialiser_GUI init;
};

std::string readWholeFileStr(const std::filesystem::path& p)
{
    std::ifstream ifs(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(ifs), std::istreambuf_iterator<char>()};
}

} // namespace

TEST_CASE("ARA2 Model: AraDocumentState & PatchDocument JSON serialization roundtrip", "[ara2][model]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    REQUIRE(doc.loadFactoryPreset("ara2_vocal_studio", reg));
    REQUIRE(doc.exportConfig().enableAra2 == true);
    REQUIRE(doc.exportConfig().araFactoryId == "com.plugit.melodya.ara2.factory");

    auto& rec = doc.araState().findOrCreateClip("lead_vox");
    rec.clipName = "Lead Chorus";
    rec.renderSettings.globalPitchSnap = 0.85f;
    rec.renderSettings.globalFormantShift = -2.5f;

    AraNoteSegment seg;
    seg.id = 7;
    seg.startSample = 1000;
    seg.endSample = 12000;
    seg.detectedMidiPitch = 64.0f;
    seg.pitchOffsetSemitones = 2.0f;
    seg.fineTuneCents = -12.0f;
    rec.editedNotes.push_back(seg);

    AraWarpMarker wm{3, 4000, 3600, 0.9f, true};
    rec.editedWarpMarkers.push_back(wm);

    const auto j = doc.toJson();
    REQUIRE(j.contains("exportConfig"));
    REQUIRE(j["exportConfig"].value("enableAra2", false) == true);
    REQUIRE(j.contains("araState"));

    PatchDocument reloaded;
    std::string err;
    REQUIRE(reloaded.fromJson(j, reg, &err));
    REQUIRE(reloaded.exportConfig().enableAra2 == true);
    const auto* rClip = reloaded.araState().findClip("lead_vox");
    REQUIRE(rClip != nullptr);
    REQUIRE(rClip->clipName == "Lead Chorus");
    REQUIRE(rClip->renderSettings.globalPitchSnap == Catch::Approx(0.85f));
    REQUIRE(rClip->editedNotes.size() == 1);
    REQUIRE(rClip->editedNotes[0].pitchOffsetSemitones == Catch::Approx(2.0f));
    REQUIRE(rClip->editedWarpMarkers.size() == 1);
    REQUIRE(rClip->editedWarpMarkers[0].targetSample == 3600);
}

TEST_CASE("ARA2 Showcase & Direct Export: MELODYA compiles cleanly and emits IS_ARA_EFFECT", "[ara2][export]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    REQUIRE(doc.loadFactoryPreset("ara2_vocal_studio", reg));

    const auto comp = doc.compile(48000.0, kSubBlockSize, reg, false);
    REQUIRE(comp.success);
    REQUIRE(comp.tape != nullptr);

    // Silence when idle (no host input & audition off)
    std::array<float, kSubBlockSize> zL{};
    std::array<float, kSubBlockSize> zR{};
    std::array<float, kSubBlockSize> outL{};
    std::array<float, kSubBlockSize> outR{};
    ProcessContext ctx;
    ctx.sampleRate = 48000.0;
    ctx.numSamples = kSubBlockSize;
    ctx.hostAudioInLeft = zL.data();
    ctx.hostAudioInRight = zR.data();
    ctx.hostAudioOutLeft = outL.data();
    ctx.hostAudioOutRight = outR.data();
    comp.tape->executeSubBlock(ctx);
    float peak = 0.0f;
    for (size_t i = 0; i < kSubBlockSize; ++i)
        peak = std::max(peak, std::max(std::abs(outL[i]), std::abs(outR[i])));
    REQUIRE(peak < 1.0e-5f);

    const auto tmpDir = std::filesystem::temp_directory_path() / "plugit_ara2_export_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);

    ExportRequest req;
    req.outputDir = tmpDir;
    req.formats = {ExportFormat::Standalone, ExportFormat::VST3};
    const auto report = ExportValidator::validate(doc, req);
    REQUIRE(report.valid);
    REQUIRE(report.enableAra2 == true);
    REQUIRE(!report.araFactoryId.empty());

    const auto gen = ManifestCodegen::generate(doc, report, req);
    REQUIRE(gen.success);

    const std::string cmakeStr = readWholeFileStr(gen.cmakeListsPath);
    REQUIRE(cmakeStr.find("IS_ARA_EFFECT            TRUE") != std::string::npos);
    REQUIRE(cmakeStr.find("ARA_FACTORY_ID") != std::string::npos);
    REQUIRE(cmakeStr.find("PLUGIT_ENABLE_ARA2 ON") != std::string::npos);

    const std::string entryStr = readWholeFileStr(gen.entryCppPath);
    REQUIRE(entryStr.find("createARAFactory") != std::string::npos);
    REQUIRE(entryStr.find("PlugitAraExportedProcessor") != std::string::npos);

    const std::string hdrStr = readWholeFileStr(gen.manifestHeaderPath);
    REQUIRE(hdrStr.find("kEnableAra2 = true") != std::string::npos);

    std::filesystem::remove_all(tmpDir, ec);
}

TEST_CASE("ARA2 Runtime & UI: PlugitAraSession, AraTimelinePainter & InlineAraNodeView", "[ara2][ui]")
{
    AraGuiInitGuard gui;

    RuntimeConfig cfg;
    cfg.useStudio128Slots = true;
    PlugitAudioProcessor proc(cfg);
    registerAllBuiltinNodes(proc.registry());
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        REQUIRE(proc.patchDocument().loadFactoryPreset("ara2_vocal_studio", proc.registry()));
    }
    proc.prepareToPlay(48000.0, 512);
    proc.recompileGraph();

    auto& ara = proc.araSession();
    ara.ensureDemoLoadedIfEmpty(48000.0);
    for (int i = 0; i < 120 && (!ara.hasLoadedAudio() || ara.clipStore().publishedVersion() == 0); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    REQUIRE(ara.clipStore().publishedVersion() >= 1);

    AraRenderedClip snap;
    REQUIRE(ara.clipStore().copySnapshotClip(snap));
    REQUIRE(!snap.notes.empty());
    const uint64_t nid = snap.notes[0].id;
    REQUIRE(ara.editNotePitch(nid, 2.0f, 15.0f, true));
    REQUIRE(ara.snapNoteToScale(nid));

    // Render AraTimelinePainter headlessly into an image and hit-test toolbar
    juce::Image img(juce::Image::ARGB, 760, 320, true);
    juce::Graphics g(img);
    SceneWidgetModel tlWidget;
    tlWidget.id = 9001;
    tlWidget.kind = SceneWidgetKind::AraTimelineEditor;
    tlWidget.x = 0.0f; tlWidget.y = 0.0f; tlWidget.w = 760.0f; tlWidget.h = 320.0f;
    AraTimelinePainter::paintTimeline(
        g, {0.0f, 0.0f, 760.0f, 320.0f}, tlWidget, proc.patchDocument().scene(), proc, 0.25f);

    const auto hitPitchBtn = AraTimelinePainter::hitTest({0.0f, 0.0f, 760.0f, 320.0f}, {32.0f, 14.0f}, proc);
    REQUIRE(hitPitchBtn.zone == AraTimelineHitResult::Zone::ToolbarModePitch);

    // Inline node view & ExportDialog zero-overlap check
    InlineAraNodeView inlineView(proc, 1);
    inlineView.setSize(168, 68);
    inlineView.resized();
    REQUIRE_FALSE(inlineView.hasAnyChildOverlap());

    ExportDialogComponent dlg(proc);
    dlg.setSize(900, 660);
    dlg.resized();
}

TEST_CASE("ARA2 Commercial Session & Editor Panel: split/join/undo, MIDI & WAV export, tool-strip hitTest & panel paint", "[ara2][ui][commercial]")
{
    AraGuiInitGuard gui;

    RuntimeConfig cfg;
    cfg.useStudio128Slots = true;
    PlugitAudioProcessor proc(cfg);
    registerAllBuiltinNodes(proc.registry());
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        REQUIRE(proc.patchDocument().loadFactoryPreset("ara2_vocal_studio", proc.registry()));
    }
    proc.prepareToPlay(48000.0, 512);
    proc.recompileGraph();

    auto& ara = proc.araSession();
    REQUIRE(ara.loadDemoVocalClip(48000.0));
    for (int i = 0; i < 140 && (ara.worker().isBusy() || ara.clipStore().publishedVersion() == 0); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    REQUIRE(ara.clipStore().publishedVersion() >= 1);

    AraRenderedClip snap;
    REQUIRE(ara.clipStore().copySnapshotClip(snap));
    REQUIRE(snap.notes.size() >= 2);
    const size_t initialNotes = snap.notes.size();
    const uint64_t nid = snap.notes[0].id;
    const int64_t midSample = (snap.notes[0].startSample + snap.notes[0].endSample) / 2;

    REQUIRE(ara.editNotePitchDrift(nid, 0.25f, false, true));
    REQUIRE(ara.editNoteVibrato(nid, 1.35f, false, true));
    REQUIRE(ara.editNoteGain(nid, -2.5f, false, true));
    REQUIRE(ara.editNoteSibilance(nid, -6.0f, false, true));
    REQUIRE(ara.canUndo());

    const uint64_t splitId = ara.splitNoteAtSample(nid, midSample);
    REQUIRE(splitId != 0);
    {
        AraSourceAudio s0;
        AraAnalysisResult a0;
        AraRenderSettings rs0;
        AraMusicalContext mc0;
        REQUIRE(ara.copySourceAndAnalysis(s0, a0, rs0, mc0));
        REQUIRE(a0.notes.size() == initialNotes + 1);
    }

    REQUIRE(ara.undo()); // reverts split
    {
        AraSourceAudio s0;
        AraAnalysisResult a0;
        AraRenderSettings rs0;
        AraMusicalContext mc0;
        REQUIRE(ara.copySourceAndAnalysis(s0, a0, rs0, mc0));
        REQUIRE(a0.notes.size() == initialNotes);
    }
    REQUIRE(ara.redo());
    REQUIRE(ara.undo());
    REQUIRE(ara.resetSingleNote(nid));

    const uint64_t wmId = ara.addWarpMarkerAtSample(12000);
    REQUIRE(wmId != 0);
    REQUIRE(ara.deleteWarpMarker(wmId));

    ara.cycleHarmonyVoicingPreset();
    REQUIRE(ara.harmonyConfig().mode != AraHarmonyVoicingMode::Off);

    const auto outDir = std::filesystem::temp_directory_path() / "plugit_ara2_media_export_test";
    std::error_code ec;
    std::filesystem::remove_all(outDir, ec);
    std::filesystem::create_directories(outDir, ec);

    const juce::File midFile(juce::String((outDir / "melodya_test.mid").string()));
    REQUIRE(ara.exportNotesToMidiFile(midFile, false));
    REQUIRE(midFile.existsAsFile());
    juce::MemoryBlock mb;
    REQUIRE(midFile.loadFileAsData(mb));
    REQUIRE(mb.getSize() > 24);
    const auto* rawBytes = static_cast<const unsigned char*>(mb.getData());
    REQUIRE(rawBytes[0] == 'M');
    REQUIRE(rawBytes[1] == 'T');
    REQUIRE(rawBytes[2] == 'h');
    REQUIRE(rawBytes[3] == 'd');

    const juce::File wavFile(juce::String((outDir / "melodya_render.wav").string()));
    REQUIRE(ara.exportRenderedClipToWav(wavFile, true));
    REQUIRE(wavFile.existsAsFile());
    REQUIRE(wavFile.getSize() > 1024);

    // Hit-test both primary row, secondary tool strip, piano gutter & vertical/horizontal wheel scrolling
    const juce::Rectangle<float> tlBounds(0.0f, 0.0f, 760.0f, 340.0f);
    const auto toolHit = AraTimelinePainter::hitTest(tlBounds, {24.0f, 37.0f}, proc);
    REQUIRE(toolHit.zone == AraTimelineHitResult::Zone::ToolSelectPitch);
    REQUIRE(AraTimelinePainter::hitTest(tlBounds, {18.0f, 160.0f}, proc).zone == AraTimelineHitResult::Zone::PianoGutter);

    const float vScroll0 = ara.verticalScroll();
    juce::MouseWheelDetails wd{};
    wd.deltaY = 1.0f;
    juce::MouseEvent evPlain(juce::Desktop::getInstance().getMainMouseSource(), {200.0f, 160.0f},
        juce::ModifierKeys(), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, nullptr, nullptr,
        juce::Time::getCurrentTime(), {200.0f, 160.0f}, juce::Time::getCurrentTime(), 1, false);
    REQUIRE(AraTimelinePainter::handleWheel(proc, evPlain, wd));
    REQUIRE(ara.verticalScroll() < vScroll0);

    juce::MouseEvent evShift(juce::Desktop::getInstance().getMainMouseSource(), {200.0f, 160.0f},
        juce::ModifierKeys::shiftModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, nullptr, nullptr,
        juce::Time::getCurrentTime(), {200.0f, 160.0f}, juce::Time::getCurrentTime(), 1, false);
    wd.deltaY = -1.0f;
    REQUIRE(AraTimelinePainter::handleWheel(proc, evShift, wd));
    REQUIRE(ara.scrollX() > 0.0f);

    // Audition playhead wraps cleanly across multiple loops (>4s @ 48kHz)
    ara.clipStore().setAuditionPlaying(true);
    ara.clipStore().setPlayheadSample(0);
    juce::AudioBuffer<float> playBuf(2, 512);
    juce::MidiBuffer playMidi;
    for (int b = 0; b < 450; ++b) {
        playBuf.clear();
        proc.processBlock(playBuf, playMidi);
    }
    const int64_t endPh = ara.clipStore().playheadSample();
    REQUIRE(endPh >= 0);
    REQUIRE(endPh < ara.clipStore().clipNumSamples());
    ara.clipStore().setAuditionPlaying(false);

    // Editor Panel layout + overlap + paint smoke test
    AraTimelineEditorPanel panel(proc);
    panel.setSize(980, 560);
    panel.resized();
    REQUIRE_FALSE(panel.hasAnyChildOverlap());
    juce::Image panelImg(juce::Image::ARGB, 980, 560, true);
    juce::Graphics pg(panelImg);
    panel.paintEntireComponent(pg, true);

    std::filesystem::remove_all(outDir, ec);
}

TEST_CASE("ARA2 Patch Canvas: drop and drag ARA2 nodes without mutex crash & clean Welcome header", "[ara2][canvas][drag]")
{
    AraGuiInitGuard gui;

    RuntimeConfig cfg;
    cfg.useStudio128Slots = true;
    PlugitAudioProcessor proc(cfg);
    registerAllBuiltinNodes(proc.registry());
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        REQUIRE(proc.patchDocument().loadFactoryPreset("ara2_vocal_studio", proc.registry()));
    }
    proc.prepareToPlay(48000.0, 512);
    proc.recompileGraph();

    NodeCanvasComponent canvas(proc);
    canvas.setSize(1200, 720);
    canvas.snapCameraImmediate();
    canvas.syncInlineNodeComponents();

    // Drop an extra ARA2 node onto the canvas
    juce::DragAndDropTarget::SourceDetails dropDet(
        juce::var(juce::String("plugit-node:ara.harmony_gen")),
        &canvas,
        juce::Point<int>(360, 260));
    REQUIRE(canvas.isInterestedInDragSource(dropDet));
    canvas.itemDropped(dropDet);

    // Find an ara.clip_reader node header in world coords -> convert to screen coords via fit/center or known camera (pan=24, zoom=0.85)
    uint64_t readerId = 0;
    float startX = 0.0f;
    float startY = 0.0f;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        for (const auto& n : proc.patchDocument().nodes()) {
            if (n.typeId == "ara.clip_reader") {
                readerId = n.id;
                startX = n.x;
                startY = n.y;
                break;
            }
        }
    }
    REQUIRE(readerId != 0);

    // Move camera so readerId is near screen center, snap immediate, then mouseDown->mouseDrag->mouseUp on header bar
    canvas.centerViewOnWorld(startX + 80.0f, startY + 12.0f);
    canvas.snapCameraImmediate();
    const juce::Point<float> downPt(600.0f, 360.0f);
    const juce::Point<float> dragPt(680.0f, 410.0f);
    auto makeMouse = [&](juce::Point<float> p) {
        return juce::MouseEvent(
            juce::Desktop::getInstance().getMainMouseSource(),
            p, juce::ModifierKeys::leftButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
            &canvas, &canvas, juce::Time::getCurrentTime(), downPt, juce::Time::getCurrentTime(), 1, false);
    };
    canvas.mouseDown(makeMouse(downPt));
    canvas.mouseDrag(makeMouse(dragPt));
    canvas.mouseUp(makeMouse(dragPt));

    float endX = 0.0f;
    float endY = 0.0f;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        const auto* nm = proc.patchDocument().findNode(readerId);
        REQUIRE(nm != nullptr);
        endX = nm->x;
        endY = nm->y;
    }
    REQUIRE(std::abs(endX - startX) > 20.0f);
    REQUIRE(std::abs(endY - startY) > 20.0f);

    // Paint WelcomeModalComponent smoke check
    StudioPreferences prefs;
    WelcomeModalComponent welcome(proc, prefs);
    welcome.setSize(1024, 680);
    welcome.resized();
    juce::Image wImg(juce::Image::ARGB, 1024, 680, true);
    juce::Graphics wg(wImg);
    welcome.paintEntireComponent(wg, true);
}
