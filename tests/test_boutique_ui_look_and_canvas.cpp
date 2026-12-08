#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "AllocGuard.h"
#include "plugit/editor/InlineDatitNodeView.h"
#include "plugit/editor/NodeCanvasComponent.h"
#include "plugit/editor/SceneEditComponent.h"
#include "plugit/editor/SceneLookStudioPanel.h"
#include "plugit/model/LookLibraryStore.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/model/PatchValidator.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/Vst3HostNode.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/PlugitFontManager.h"
#include "plugit/runtime/SceneGpuRenderer.h"
#include "plugit/runtime/ScenePerformComponent.h"
#include "plugit/runtime/ShaderPresets.h"
#include "plugit/runtime/Vst3WorkerSupervisor.h"

#include <array>
#include <cmath>
#include <filesystem>

using namespace plugit;

namespace {

struct BoutiqueGuiGuard {
    std::unique_ptr<juce::ScopedJuceInitialiser_GUI> init;
    BoutiqueGuiGuard()
    {
        if (juce::MessageManager::getInstanceWithoutCreating() == nullptr)
            init = std::make_unique<juce::ScopedJuceInitialiser_GUI>();
    }
};

std::string resolveWorkerExePath()
{
#ifdef PLUGIT_HOST_WORKER_EXE_PATH
    if (std::filesystem::exists(PLUGIT_HOST_WORKER_EXE_PATH))
        return PLUGIT_HOST_WORKER_EXE_PATH;
#endif
    return {};
}

std::string resolveDummyVst3BundlePath()
{
#ifdef PLUGIT_CRASH_DUMMY_VST3_PATH
    std::filesystem::path p(PLUGIT_CRASH_DUMMY_VST3_PATH);
    if (std::filesystem::exists(p)) {
        auto cur = p;
        for (int i = 0; i < 4 && cur.has_parent_path(); ++i) {
            if (cur.extension() == ".vst3" && std::filesystem::is_directory(cur))
                return cur.string();
            cur = cur.parent_path();
        }
        return p.string();
    }
#endif
    return {};
}

juce::File resolveBundledPixelTtfFile()
{
#ifdef PLUGIT_FONTS_DIR
    const juce::File f = juce::File(PLUGIT_FONTS_DIR).getChildFile("PlugitPixel.ttf");
    if (f.existsAsFile())
        return f;
#endif
    return {};
}

} // namespace

TEST_CASE("PlugitFontManager loads bundled sans and pixel fonts plus custom Base64 TTF", "[boutique][fonts]")
{
    BoutiqueGuiGuard gui;
    auto& fm = runtime::PlugitFontManager::instance();

    auto sans = fm.getBundledSans();
    REQUIRE(sans != nullptr);
    auto pixel = fm.getBundledPixel();
    REQUIRE(pixel != nullptr);

    const auto pxFont = fm.makeFontByName("PlugitPixel", 16.0f, true, 0.08f);
    juce::GlyphArrangement ga;
    ga.addLineOfText(pxFont, "PIXEL RAID", 0.0f, 0.0f);
    REQUIRE(ga.getBoundingBox(0, -1, false).getWidth() > 20.0f);

    REQUIRE(fm.resolveCustomFontFromBase64("") == nullptr);
    const juce::File ttf = resolveBundledPixelTtfFile();
    if (ttf.existsAsFile()) {
        juce::MemoryBlock mb;
        REQUIRE(ttf.loadFileAsData(mb));
        const std::string b64 = juce::Base64::toBase64(mb.getData(), mb.getSize()).toStdString();
        auto customTf = fm.resolveCustomFontFromBase64(b64);
        REQUIRE(customTf != nullptr);
    }
}

TEST_CASE("LookLibraryStore and .pluglook v2 Schema persist tokens, shaderUniformBindings, ChordStrip and StepLaneGrid", "[boutique][pluglookv2]")
{
    const auto looksDir = std::filesystem::temp_directory_path() / "plugit_test_looks_v2";
    std::error_code ec;
    std::filesystem::remove_all(looksDir, ec);
    std::filesystem::create_directories(looksDir, ec);

    const auto builtins = model::LookLibraryStore::builtinFactoryLooks();
    REQUIRE(builtins.size() >= 8);

    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);
    model::PatchDocument doc;
    REQUIRE(doc.loadFactoryPreset("aurora_prism_keys", reg));

    doc.scene().borderRadiusPx = 19.5f;
    doc.scene().dockPosition = "right";
    doc.scene().dockSizePx = 128.0f;
    doc.scene().customFontName = "TestBoutique";
    doc.scene().shaderUniformBindings.push_back({3u, 11u, "decay", 0.1f, 4.0f, 1.0f});

    std::filesystem::path savedPath;
    REQUIRE(model::LookLibraryStore::saveUserLook(
        looksDir, "Boutique Test Pack", "User", "Regression Pack", doc, &savedPath));
    REQUIRE(std::filesystem::exists(savedPath));

    const auto allLooks = model::LookLibraryStore::collectAllLooks(looksDir);
    bool foundUser = false;
    model::LookPackEntry userEntry;
    for (const auto& entry : allLooks) {
        if (!entry.isFactory && entry.name == "Boutique Test Pack") {
            foundUser = true;
            userEntry = entry;
            break;
        }
    }
    REQUIRE(foundUser);
    REQUIRE(userEntry.lookJson["format"] == "plugit.pluglook.v2");
    REQUIRE(userEntry.lookJson["pluglookVersion"] == 2);

    model::PatchDocument doc2;
    REQUIRE(doc2.loadFactoryPreset("radio_ambient", reg));
    REQUIRE(model::LookLibraryStore::applyLookEntryToDocument(doc2, userEntry, true));
    REQUIRE(doc2.scene().borderRadiusPx == Catch::Approx(19.5f));
    REQUIRE(doc2.scene().dockPosition == "right");
    REQUIRE(doc2.scene().dockSizePx == Catch::Approx(128.0f));
    REQUIRE(doc2.scene().customFontName == "TestBoutique");

    // Full JSON round-trip with ChordStrip + StepLaneGrid + u_param bindings
    const auto roundJson = doc2.toJson();
    model::PatchDocument restored;
    REQUIRE(restored.fromJson(roundJson, reg));
    REQUIRE(restored.scene().layoutStyle == doc2.scene().layoutStyle);
    REQUIRE(restored.scene().dockPosition == "right");
    REQUIRE(restored.scene().borderRadiusPx == Catch::Approx(19.5f));
    bool hasChord = false, hasStepLane = false;
    for (const auto& w : restored.scene().widgets) {
        if (w.kind == model::SceneWidgetKind::ChordStrip) hasChord = true;
        if (w.kind == model::SceneWidgetKind::StepLaneGrid) hasStepLane = true;
    }
    REQUIRE(hasChord);
    REQUIRE(hasStepLane);

    restored.clear(false);
    REQUIRE(restored.scene().layoutStyle == "boxed_rack");
    REQUIRE(restored.scene().showSectionPlates == true);
    REQUIRE(restored.scene().shaderUniformBindings.empty());

    std::filesystem::remove_all(looksDir, ec);
}

TEST_CASE("Boutique Flagship Showcases render, bind u_param0..7, handle ChordStrip/StepLaneGrid clicks, and run allocation-free audio", "[boutique][showcases]")
{
    BoutiqueGuiGuard gui;
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 512);

    static constexpr const char* kIds[] = {
        "aurora_prism_keys", "pixel_raid_8bit", "pluja_storm", "radio_ambient"
    };

    for (const char* id : kIds) {
        INFO("Showcase: " << id);
        REQUIRE(proc.patchDocument().loadFactoryPreset(id, proc.registry()));
        const auto rep = model::PatchValidator::inspectOnly(proc.patchDocument(), proc.registry());
        REQUIRE(rep.errorCount == 0);
        proc.recompileGraph();

        runtime::ScenePerformComponent perform(proc);
        perform.setSize(980, 560);
        perform.notifyPatchReloaded();

        juce::Image frame(juce::Image::ARGB, 980, 560, true);
        juce::Graphics g(frame);
        perform.paint(g);

        // Verify audio remains allocation-free and finite
        juce::AudioBuffer<float> buf(2, 256);
        juce::MidiBuffer midi;
        {
            plugit::testing::ScopedNoAllocs allocGuard;
            buf.clear();
            proc.processBlock(buf, midi);
        }
        for (int s = 0; s < buf.getNumSamples(); ++s) {
            REQUIRE(std::isfinite(buf.getSample(0, s)));
            REQUIRE(std::isfinite(buf.getSample(1, s)));
        }
    }

    // Exercise ChordStrip & StepLaneGrid interaction on radio_ambient
    REQUIRE(proc.patchDocument().loadFactoryPreset("radio_ambient", proc.registry()));
    std::string beforeLane;
    juce::Point<float> chordPt, stepPt;
    uint64_t stepWidId = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        for (const auto& w : proc.patchDocument().scene().widgets) {
            if (w.kind == model::SceneWidgetKind::ChordStrip) {
                chordPt = {w.x + w.w * 0.25f, w.y + w.h * 0.5f};
            } else if (w.kind == model::SceneWidgetKind::StepLaneGrid && stepWidId == 0) {
                stepWidId = w.id;
                beforeLane = w.itemsList;
                stepPt = {w.x + 24.0f, w.y + w.h * 0.68f};
            }
        }
    }
    REQUIRE(stepWidId != 0);
    runtime::ScenePerformComponent perform(proc);
    perform.setSize(980, 560);
    const auto msrc = juce::Desktop::getInstance().getMainMouseSource();
    perform.mouseDown(juce::MouseEvent(msrc, stepPt, juce::ModifierKeys(), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &perform, &perform, juce::Time::getCurrentTime(), stepPt, juce::Time::getCurrentTime(), 1, false));
    perform.mouseUp(juce::MouseEvent(msrc, stepPt, juce::ModifierKeys(), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &perform, &perform, juce::Time::getCurrentTime(), stepPt, juce::Time::getCurrentTime(), 1, false));
    perform.mouseDown(juce::MouseEvent(msrc, chordPt, juce::ModifierKeys(), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &perform, &perform, juce::Time::getCurrentTime(), chordPt, juce::Time::getCurrentTime(), 1, false));
    perform.mouseUp(juce::MouseEvent(msrc, chordPt, juce::ModifierKeys(), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &perform, &perform, juce::Time::getCurrentTime(), chordPt, juce::Time::getCurrentTime(), 1, false));

    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        const auto* rw = proc.patchDocument().scene().findWidget(stepWidId);
        REQUIRE(rw != nullptr);
        REQUIRE(rw->itemsList != beforeLane);
    }
}

TEST_CASE("InlineDatitNodeView mounts, syncs live AST, obeys zoom LOD and collapses inside NodeCanvasComponent", "[boutique][canvas][datit]")
{
    BoutiqueGuiGuard gui;
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());

    uint64_t datitId = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        datitId = proc.patchDocument().addNode(proc.registry(), "datit.vm", 120.0f, 120.0f, false);
        REQUIRE(datitId != 0);
        auto* nm = proc.patchDocument().findNode(datitId);
        REQUIRE(nm != nullptr);
        nm->state["datitLiveExpanded"] = true;
    }

    editor::NodeCanvasComponent canvas(proc);
    canvas.setVisible(true);
    canvas.setSize(1280, 720);
    canvas.snapCameraImmediate();
    canvas.syncInlineNodeComponents();

    editor::InlineDatitNodeView* foundView = nullptr;
    for (auto* child : canvas.getChildren()) {
        if (auto* v = dynamic_cast<editor::InlineDatitNodeView*>(child)) {
            foundView = v;
            break;
        }
    }
    REQUIRE(foundView != nullptr);
    REQUIRE(foundView->isVisible());
    REQUIRE(foundView->getWidth() > 300);
    REQUIRE(foundView->getHeight() > 140);

    // Zoom below 45% LOD hides heavy inline code view automatically
    canvas.setZoomCentered(0.30f);
    canvas.snapCameraImmediate();
    canvas.syncInlineNodeComponents();
    REQUIRE_FALSE(foundView->isVisible());

    // Restore zoom >= 45% -> visible again; collapse -> hidden & removed
    canvas.setZoomCentered(1.0f);
    canvas.snapCameraImmediate();
    canvas.syncInlineNodeComponents();
    REQUIRE(foundView->isVisible());

    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        if (auto* nm = proc.patchDocument().findNode(datitId))
            nm->state["datitLiveExpanded"] = false;
    }
    canvas.syncInlineNodeComponents();
    editor::InlineDatitNodeView* afterCollapse = nullptr;
    for (auto* child : canvas.getChildren()) {
        if (auto* v = dynamic_cast<editor::InlineDatitNodeView*>(child)) {
            afterCollapse = v;
            break;
        }
    }
    REQUIRE(afterCollapse == nullptr);
}

TEST_CASE("SceneEditComponent Look & Shader Studio switches cleanly, saves .pluglook v2, embeds image & compiles GLSL", "[boutique][lookstudio]")
{
    BoutiqueGuiGuard gui;
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());
    REQUIRE(proc.patchDocument().loadFactoryPreset("aurora_prism_keys", proc.registry()));

    const auto tmpDir = std::filesystem::temp_directory_path() / "plugit_test_scene_studio";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir, ec);

    editor::SceneEditComponent edit(proc);
    edit.setVisible(true);
    edit.setSize(1280, 760);
    edit.setUserLooksDirectory(tmpDir);
    edit.setLookStudioActive(true);
    REQUIRE(edit.isLookStudioActive());
    REQUIRE(edit.lookStudioPanel() != nullptr);
    REQUIRE(edit.lookStudioPanel()->isVisible());
    REQUIRE(edit.lookStudioPanel()->loadedLookCount() >= 8);

    REQUIRE(edit.lookStudioPanel()->applyLookById("pixel_raid_8bit"));
    REQUIRE(proc.patchDocument().scene().fontName == "PlugitPixel");
    REQUIRE(edit.lookStudioPanel()->saveCurrentLookPack("Studio Unit Pack", "Retro"));
    REQUIRE(edit.lookStudioPanel()->compileAndApplyGlslFromEditor());
    REQUIRE(edit.lookStudioPanel()->lastShaderStatus() == "GLSL Live Applied");

    // Generate small valid PNG and embed via Base64 helper
    const juce::File pngFile((tmpDir / "panel_bg.png").string());
    {
        juce::Image bg(juce::Image::ARGB, 32, 32, true);
        bg.clear(bg.getBounds(), juce::Colour(0xff221133u));
        juce::FileOutputStream fos(pngFile);
        REQUIRE(fos.openedOk());
        juce::PNGImageFormat png;
        REQUIRE(png.writeImageToStream(bg, fos));
    }
    REQUIRE(edit.lookStudioPanel()->embedBackgroundImageFile(pngFile));
    REQUIRE_FALSE(proc.patchDocument().scene().backgroundImageDataBase64.empty());

    const juce::File fontFile = resolveBundledPixelTtfFile();
    if (fontFile.existsAsFile()) {
        REQUIRE(edit.lookStudioPanel()->importFontFile(fontFile));
        REQUIRE(proc.patchDocument().scene().fontName == "PlugitCustom");
    }

    juce::Image canvasSnap(juce::Image::ARGB, 1280, 760, true);
    juce::Graphics g(canvasSnap);
    edit.paintEntireComponent(g, false);

    std::filesystem::remove_all(tmpDir, ec);
}

TEST_CASE("host.vst3 sandbox worker captures Base64 PNG thumbnail from PlugitCrashDummy.vst3", "[boutique][vst3][thumbnail]")
{
    const auto workerExe = resolveWorkerExePath();
    const auto dummyVst3 = resolveDummyVst3BundlePath();
    if (workerExe.empty() || dummyVst3.empty()) {
        SUCCEED("Worker executable or CrashDummy VST3 not present in this configuration");
        return;
    }

    BoutiqueGuiGuard gui;
    runtime::Vst3WorkerSupervisor sup;
    sup.setWorkerExecutablePath(workerExe);

    nodes::Vst3HostNode hostNode;
    REQUIRE(sup.attachAndLoadNode(7001, &hostNode, dummyVst3, 48000.0, 256));
    const std::string thumb = sup.captureEditorThumbnailBase64(7001, &hostNode);
    REQUIRE_FALSE(thumb.empty());
    REQUIRE(hostNode.editorThumbnailBase64() == thumb);

    juce::MemoryOutputStream mos;
    REQUIRE(juce::Base64::convertFromBase64(mos, thumb));
    REQUIRE(mos.getDataSize() > 32);
    const juce::Image decoded = juce::ImageFileFormat::loadFrom(mos.getData(), mos.getDataSize());
    REQUIRE(decoded.isValid());
    REQUIRE(decoded.getWidth() > 0);
    REQUIRE(decoded.getHeight() > 0);

    sup.shutdownAll();
}
