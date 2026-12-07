#include <catch2/catch_test_macros.hpp>
#include "plugit/editor/NodePaletteComponent.h"
#include "plugit/model/FactoryModuleLibrary6B.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/model/PatchValidator.h"
#include "plugit/model/PatchVersioning.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/ScenePerformComponent.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <unordered_set>

using namespace plugit;

namespace {

bool statesDiffer(const model::StatesSnapshot& a, const model::StatesSnapshot& b)
{
    if (a.widgetValues.size() != b.widgetValues.size()) return true;
    for (const auto& [wid, val] : a.widgetValues) {
        const auto it = b.widgetValues.find(wid);
        if (it == b.widgetValues.end()) return true;
        if (std::abs(val - it->second) > 1.0e-3f) return true;
    }
    return false;
}

bool modulePresetsDiffer(const model::ModulePresetArchive& a, const model::ModulePresetArchive& b)
{
    if (a.params.size() != b.params.size()) return true;
    for (const auto& [k, v] : a.params) {
        const auto it = b.params.find(k);
        if (it == b.params.end() || std::abs(v - it->second) > 1.0e-4f) return true;
    }
    if (a.childParams.size() != b.childParams.size()) return true;
    for (const auto& [nid, mp] : a.childParams) {
        const auto cit = b.childParams.find(nid);
        if (cit == b.childParams.end()) return true;
        if (mp.size() != cit->second.size()) return true;
        for (const auto& [k, v] : mp) {
            const auto pit = cit->second.find(k);
            if (pit == cit->second.end() || std::abs(v - pit->second) > 1.0e-4f) return true;
        }
    }
    return false;
}

} // namespace

TEST_CASE("Wave4 PatchVersioning refuses root/home/Desktop and scopes safely to subfolder", "[wave4][versioning][git]")
{
    std::string logMsg;
    CHECK_FALSE(model::PatchVersioning::connectProjectFolderToGit({}, "EmptyTest", &logMsg));
    CHECK_FALSE(logMsg.empty());

    logMsg.clear();
    const auto rootPath = std::filesystem::current_path().root_path();
    CHECK_FALSE(model::PatchVersioning::connectProjectFolderToGit(rootPath, "RootGuardTest", &logMsg));
    CHECK_FALSE(logMsg.empty());

    const auto homeDir = juce::File::getSpecialLocation(juce::File::userHomeDirectory).getFullPathName().toStdString();
    if (!homeDir.empty()) {
        logMsg.clear();
        CHECK_FALSE(model::PatchVersioning::connectProjectFolderToGit(std::filesystem::path(homeDir), "HomeGuardTest", &logMsg));
        CHECK_FALSE(logMsg.empty());
    }

    const auto desktopDir = juce::File::getSpecialLocation(juce::File::userDesktopDirectory).getFullPathName().toStdString();
    if (!desktopDir.empty()) {
        logMsg.clear();
        CHECK_FALSE(model::PatchVersioning::connectProjectFolderToGit(std::filesystem::path(desktopDir), "DesktopGuardTest", &logMsg));
        CHECK_FALSE(logMsg.empty());
    }

    const auto scopedDir = std::filesystem::temp_directory_path() / "plugit_wave4_git_scoped_test";
    std::error_code ec;
    std::filesystem::remove_all(scopedDir, ec);
    std::filesystem::create_directories(scopedDir, ec);

    logMsg.clear();
    const bool ok = model::PatchVersioning::connectProjectFolderToGit(scopedDir, "Wave4ScopedProject", &logMsg);
    INFO("Git connect log: " << logMsg);
    CHECK(ok);
    CHECK(std::filesystem::exists(scopedDir / ".gitignore"));
    CHECK(model::PatchVersioning::isGitRepo(scopedDir));

    std::filesystem::remove_all(scopedDir, ec);
}

TEST_CASE("Wave4 NodePalette Modules tab exposes populated module catalog and filters cleanly", "[wave4][editor][palette]")
{
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);

    editor::NodePaletteComponent palette(reg);
    std::vector<editor::NodePaletteComponent::PaletteModuleEntry> entries;
    for (const auto& sp : model::FactoryModuleLibrary6B::allSpecs()) {
        editor::NodePaletteComponent::PaletteModuleEntry e;
        e.id = sp.id;
        e.name = sp.name;
        e.category = sp.category;
        e.isFactory = true;
        for (const auto& t : sp.tags) { e.tags += t; e.tags.push_back(' '); }
        entries.push_back(std::move(e));
    }
    REQUIRE(entries.size() >= 50);

    palette.setModuleCatalog(std::move(entries));
    palette.setSourceMode(editor::NodePaletteComponent::SourceMode::Modules);
    const size_t totalModules = palette.filteredCount();
    CHECK(totalModules >= 50);

    palette.setSearchText("Reverb");
    const size_t filteredReverbs = palette.filteredCount();
    CHECK(filteredReverbs >= 1);
    CHECK(filteredReverbs < totalModules);
}

TEST_CASE("Wave4 Repaired 7 Showcases have zero orphaned nodes, distinct 4 states & sane audio", "[wave4][showcases]")
{
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);

    const std::vector<std::string> repairedIds = {
        "rhythm_808",
        "orbits_planetary",
        "matrix_dx_8op",
        "westfold_buchla",
        "harmonic_partialslab",
        "tape_lab_stereo",
        "paint_synth",
    };

    for (const auto& id : repairedIds) {
        DYNAMIC_SECTION("Showcase: " << id) {
            model::PatchDocument doc;
            REQUIRE(doc.loadFactoryPreset(id, reg));

            const auto report = model::PatchValidator::inspectOnly(doc, reg);
            INFO("Validation report: " << report.toCopyableString());
            CHECK(report.errorCount == 0);

            std::unordered_set<uint64_t> connectedNodes;
            for (const auto& c : doc.cables()) {
                connectedNodes.insert(c.srcNodeId);
                connectedNodes.insert(c.dstNodeId);
            }
            for (const auto& n : doc.nodes()) {
                INFO("Checking node " << n.id << " (" << n.typeId << ") in " << id);
                CHECK(connectedNodes.contains(n.id));
            }

            const auto& states = doc.scene().states;
            REQUIRE(states.size() >= 4);
            for (size_t i = 0; i < 4; ++i) {
                for (size_t j = i + 1; j < 4; ++j) {
                    INFO("Comparing state " << i << " vs " << j << " in " << id);
                    CHECK(statesDiffer(states[i], states[j]));
                }
            }

            const auto sanity = model::PatchValidator::runAudioSanityCheck(doc, reg, 48000.0, 256);
            INFO("Sanity error: " << sanity.compileError);
            CHECK(sanity.compiledOk);
            CHECK(sanity.finiteOutput);
            CHECK(sanity.withinBounds);
        }
    }
}

TEST_CASE("Wave4 FactoryModuleLibrary6B generates distinct 4 presets for single and composite specs", "[wave4][modules][presets]")
{
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);

    int checkedWithParams = 0;

    for (const auto& sp : model::FactoryModuleLibrary6B::allSpecs()) {
        const auto presets = model::FactoryModuleLibrary6B::factoryPresetsForSpec(sp.id, reg);
        REQUIRE(presets.size() == 4);

        const auto* primaryMeta = reg.find(sp.primaryNodeTypeId);
        const bool hasContinuousParams = primaryMeta && !primaryMeta->parameters.empty();
        if (!hasContinuousParams) continue;

        bool anyDiff = false;
        for (size_t i = 1; i < presets.size(); ++i) {
            if (modulePresetsDiffer(presets[0], presets[i])) {
                anyDiff = true;
                break;
            }
        }
        INFO("Module spec: " << sp.id << " primary=" << sp.primaryNodeTypeId << " secondary=" << sp.secondaryNodeTypeId);
        CHECK(anyDiff);
        ++checkedWithParams;
    }

    CHECK(checkedWithParams >= 50);
}

TEST_CASE("Wave4 All factory presets have zero overlapping non-plate widgets and Lock Pos toggles safely", "[wave4][ui][lockpos]")
{
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);

    for (const auto& entry : model::PatchDocument::factoryPresets()) {
        model::PatchDocument doc;
        REQUIRE(doc.loadFactoryPreset(entry.id, reg));
        const auto& ws = doc.scene().widgets;
        for (size_t i = 0; i < ws.size(); ++i) {
            if (ws[i].kind == model::SceneWidgetKind::Shape || ws[i].kind == model::SceneWidgetKind::Label)
                continue;
            for (size_t j = i + 1; j < ws.size(); ++j) {
                if (ws[j].kind == model::SceneWidgetKind::Shape || ws[j].kind == model::SceneWidgetKind::Label)
                    continue;
                if (ws[i].tabGroupIndex >= 0 && ws[j].tabGroupIndex >= 0
                    && ws[i].tabGroupIndex == ws[j].tabGroupIndex
                    && ws[i].tabPageIndex != ws[j].tabPageIndex)
                    continue;
                const float ox = std::min(ws[i].x + ws[i].w, ws[j].x + ws[j].w) - std::max(ws[i].x, ws[j].x);
                const float oy = std::min(ws[i].y + ws[i].h, ws[j].y + ws[j].h) - std::max(ws[i].y, ws[j].y);
                INFO("Overlap in preset " << entry.id << ": " << ws[i].label << " vs " << ws[j].label);
                CHECK((ox <= 1.0f || oy <= 1.0f));
            }
        }
    }

    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());
    REQUIRE(proc.patchDocument().loadFactoryPreset("transient_drum_glue", proc.registry()));
    runtime::ScenePerformComponent perform(proc);
    perform.setSize(980, 560);

    const model::SceneWidgetModel* morpher = nullptr;
    for (const auto& w : proc.patchDocument().scene().widgets) {
        if (w.kind == model::SceneWidgetKind::StateMorpher) { morpher = &w; break; }
    }
    REQUIRE(morpher != nullptr);
    const bool beforeLock = proc.patchDocument().scene().morphLockPositions;

    // Click inside Lock pill of compact strip StateMorpher (mapped from scene coords to component coords)
    const float sx = static_cast<float>(perform.getWidth()) / std::max(1.0f, proc.patchDocument().scene().width);
    const float sy = static_cast<float>(perform.getHeight()) / std::max(1.0f, proc.patchDocument().scene().height);
    const float scale = std::min(sx, sy);
    const float offX = (static_cast<float>(perform.getWidth()) - proc.patchDocument().scene().width * scale) * 0.5f;
    const float offY = (static_cast<float>(perform.getHeight()) - proc.patchDocument().scene().height * scale) * 0.5f;
    const juce::Point<float> clickComp(
        offX + (morpher->x + 18.0f) * scale,
        offY + (morpher->y + morpher->h - 9.0f) * scale);

    juce::MouseEvent ev(juce::Desktop::getInstance().getMainMouseSource(), clickComp,
                        juce::ModifierKeys::leftButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                        &perform, &perform, juce::Time::getCurrentTime(), clickComp, juce::Time::getCurrentTime(), 1, false);
    perform.mouseDown(ev);
    CHECK(proc.patchDocument().scene().morphLockPositions == !beforeLock);
}
