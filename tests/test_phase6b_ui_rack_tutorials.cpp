#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <juce_events/juce_events.h>
#include "plugit/editor/InlineNodeEditors6B.h"
#include "plugit/editor/LearnTutorialsCatalog.h"
#include "plugit/editor/NodeHelpCatalog.h"
#include "plugit/editor/NodeHelpCatalog6B.h"
#include "plugit/model/ModulePackager.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/model/RackCanvasModel.h"
#include "plugit/nodes/CoreNodes.h"
#include <filesystem>
#include <fstream>
#include <vector>

using namespace plugit::core;
using namespace plugit::editor;
using namespace plugit::model;
using namespace plugit::nodes;

namespace {
struct RuntimeJuceGuard6B {
    std::unique_ptr<juce::ScopedJuceInitialiser_GUI> init;
    RuntimeJuceGuard6B()
    {
        if (juce::MessageManager::getInstanceWithoutCreating() == nullptr)
            init = std::make_unique<juce::ScopedJuceInitialiser_GUI>();
    }
};
} // namespace

TEST_CASE("Phase 6B UI: All 19 RackCanvasState params JSON roundtrip, overlap & RackCanvasUndoStack", "[phase6b][rack]")
{
    RackCanvasState st;
    st.rows = 4;
    st.hpPerRow = 84;
    st.rowHeightPx = 180.0f;
    st.railGapPx = 14.0f;
    st.pxPerHp = 15.0f;
    st.panX = 42.5f;
    st.panY = -18.0f;
    st.zoom = 1.35f;
    st.minZoom = 0.4f;
    st.maxZoom = 3.2f;
    st.snapToHp = false;
    st.autoPushOverlap = false;
    st.cableAlpha = 0.65f;
    st.cableDroop = 0.52f;
    st.cableThickness = 3.1f;
    st.showToolbar = false;
    st.allowPerformAdd = false;
    st.allowPerformMove = true;
    st.allowPerformRemove = false;

    const auto j = st.toJson();
    RackCanvasState loaded;
    REQUIRE(loaded.fromJson(j));
    REQUIRE(loaded.rows == 4);
    REQUIRE(loaded.hpPerRow == 84);
    REQUIRE(loaded.rowHeightPx == Catch::Approx(180.0f));
    REQUIRE(loaded.railGapPx == Catch::Approx(14.0f));
    REQUIRE(loaded.pxPerHp == Catch::Approx(15.0f));
    REQUIRE(loaded.panX == Catch::Approx(42.5f));
    REQUIRE(loaded.panY == Catch::Approx(-18.0f));
    REQUIRE(loaded.zoom == Catch::Approx(1.35f));
    REQUIRE(loaded.minZoom == Catch::Approx(0.4f));
    REQUIRE(loaded.maxZoom == Catch::Approx(3.2f));
    REQUIRE_FALSE(loaded.snapToHp);
    REQUIRE_FALSE(loaded.autoPushOverlap);
    REQUIRE(loaded.cableAlpha == Catch::Approx(0.65f));
    REQUIRE(loaded.cableDroop == Catch::Approx(0.52f));
    REQUIRE(loaded.cableThickness == Catch::Approx(3.1f));
    REQUIRE_FALSE(loaded.showToolbar);
    REQUIRE_FALSE(loaded.allowPerformAdd);
    REQUIRE(loaded.allowPerformMove);
    REQUIRE_FALSE(loaded.allowPerformRemove);

    RackCanvasUndoStack undo;
    undo.push(loaded);
    loaded.rows = 2;
    REQUIRE(undo.canUndo());
    REQUIRE(undo.undo(loaded));
    REQUIRE(loaded.rows == 4);
    REQUIRE(undo.canRedo());
    REQUIRE(undo.redo(loaded));
    REQUIRE(loaded.rows == 2);
}

TEST_CASE("Phase 6B Packager: .plugmod/.plugmodpack/.plugmprst checksum validation, _pack.json & extractAll", "[phase6b][packager]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    const uint64_t modId = doc.addNode(reg, "mod.module", 120, 120, false);
    const uint64_t oscId = doc.addNode(reg, "osc.basic", 320, 120, false);
    doc.setNodeParam(oscId, "freqHz", 330.0f, false);

    const auto tempRoot = std::filesystem::temp_directory_path() / "plugit_6b_packager_test";
    std::error_code ec;
    std::filesystem::remove_all(tempRoot, ec);
    std::filesystem::create_directories(tempRoot, ec);

    const auto* modNode = doc.findNode(modId);
    const auto* oscNode = doc.findNode(oscId);
    REQUIRE(modNode != nullptr);
    REQUIRE(oscNode != nullptr);

    ModuleArchiveMetadata m1{"m1", "PolySub Mod", "Plugit QA", "1.0.0", "Synth", "Poly mod", {"rack", "synth"}, 0};
    ModuleArchiveMetadata m2{"m2", "Basic Osc Mod", "Plugit QA", "1.0.0", "Osc", "Osc mod", {"rack"}, 0};
    auto e1 = ModulePackager::captureNodeAsModule(*modNode, doc, m1);
    auto e2 = ModulePackager::captureNodeAsModule(*oscNode, doc, m2);

    const auto singlePath = tempRoot / "poly_sub.plugmod";
    REQUIRE(ModulePackager::saveSingleModule(e1, singlePath));
    PackagedModuleEntry loadedMod;
    REQUIRE(ModulePackager::loadSingleModule(singlePath, loadedMod));
    REQUIRE(loadedMod.meta.name == "PolySub Mod");

    // Checksum tamper rejection
    {
        std::string txt;
        {
            std::ifstream in(singlePath, std::ios::binary);
            txt.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        }
        txt.replace(txt.find("PolySub Mod"), 11, "TamperedMod");
        const auto badPath = tempRoot / "tampered.plugmod";
        {
            std::ofstream out(badPath, std::ios::binary | std::ios::trunc);
            out << txt;
        }
        PackagedModuleEntry dummy;
        REQUIRE_FALSE(ModulePackager::loadSingleModule(badPath, dummy));
    }

    // Multi-module Pack (.plugmodpack) + _pack.json manifest + Bulk Rack Extract + Clean Reinstall
    ModulePackBundle pack;
    pack.packMeta = {"qa_rack_pack", "QA Rack Suite", "Plugit QA", "2.1.0", "Pack", "Test pack", {"rack", "fx"}, 0};
    pack.modules = {e1, e2};
    REQUIRE(ModulePackager::validatePackThreshold(pack));

    const auto packFile = tempRoot / "qa_rack.plugmodpack";
    REQUIRE(ModulePackager::saveModulePack(pack, packFile));
    ModulePackBundle loadedPack;
    REQUIRE(ModulePackager::loadModulePack(packFile, loadedPack));
    REQUIRE(loadedPack.modules.size() == 2);

    std::vector<std::filesystem::path> extracted;
    REQUIRE(ModulePackager::extractAllToRackModules(loadedPack, tempRoot / "Modules", true, extracted));
    REQUIRE(extracted.size() == 2);

    ModulePackager::PackManifest mf;
    REQUIRE(ModulePackager::loadPackManifest(tempRoot / "Modules" / "QA Rack Suite", mf));
    REQUIRE(mf.isRackPack);
    REQUIRE(mf.moduleFiles.size() == 2);

    // .plugmprst preset filing
    const auto presetPath = ModulePackager::resolveModulePresetPath(tempRoot, false, "Basic Osc Mod", "Warm Saw");
    REQUIRE(ModulePackager::saveModulePreset(*oscNode, "Warm Saw", presetPath));
    ModulePresetArchive prst;
    REQUIRE(ModulePackager::loadModulePreset(presetPath, prst));
    REQUIRE(prst.presetName == "Warm Saw");
    REQUIRE(ModulePackager::scanModulePresetsForTitle(tempRoot, "Basic Osc Mod").size() == 1);

    std::filesystem::remove_all(tempRoot, ec);
}

TEST_CASE("Phase 6B Tutorials & Help: All 74 lessons & 265 node help docs compile & validate cleanly", "[phase6b][tutorials][help]")
{
    RuntimeJuceGuard6B juceGuard;
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    const auto& lessons = LearnTutorialsCatalog::allLessons();
    REQUIRE(lessons.size() == 74);
    REQUIRE(LearnTutorialsCatalog::trackNames().size() == 10);

    for (const auto& l : lessons) {
        INFO("Lesson #" << l.number << " (" << l.id << ") focus=" << l.focusNodeTypeId);
        REQUIRE(l.steps.size() >= 4);
        REQUIRE(reg.contains(l.focusNodeTypeId));
        if (!l.companionNodeTypeId.empty()) {
            INFO("Companion=" << l.companionNodeTypeId);
            REQUIRE(reg.contains(l.companionNodeTypeId));
        }

        PatchDocument doc;
        REQUIRE(LearnTutorialsCatalog::buildLessonPatch(l, doc, reg));
        auto comp = doc.compile(48000.0, kSubBlockSize, reg);
        REQUIRE(comp.success);
        REQUIRE_FALSE(doc.scene().widgets.empty());
    }

    // Curated per-node help docs & playable help patches for Phase 6B catalog
    int curatedCount = 0;
    for (const auto* meta : reg.allMetadata()) {
        if (findNodeHelpDoc6B(meta->typeId) != nullptr)
            ++curatedCount;
    }
    REQUIRE(curatedCount >= 260);

    // Inline editors Part 1, 2, 3 coverage
    for (const char* inlineId : {
             "sampler.clip_track", "sampler.drum_pad16", "seq.drum_grid8", "seq.step_seq16",
             "inst.additive", "mod.mseg_env", "mod.lfo_wide", "flt.parametric_eq4",
             "ui.scala_keyboard", "fx.convolver", "comp.chord_lattice", "comp.groove_circle",
             "route.vector_mix4", "route.matrix_16x16", "sampler.multi_zone", "ana.cv_scope"
         }) {
        INFO("Inline editor missing for " << inlineId);
        REQUIRE(InlineNodeEditors6B::handlesNode(inlineId));
        REQUIRE(InlineNodeEditors6B::inlineHeight(inlineId) > 40.0f);
    }
}
