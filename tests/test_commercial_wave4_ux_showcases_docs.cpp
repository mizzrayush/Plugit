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

TEST_CASE("Wave4 Morph preserves plain parameter units (cutoffs/gains) and non-silent Lorenz audio", "[wave4][morph][audio]")
{
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);

    auto lowerStr = [](std::string s) {
        for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        return s;
    };

    const std::pair<float, float> morphCoords[] = {
        { 0.85f, 0.20f }, { 0.20f, 0.85f }, { 0.85f, 0.85f }
    };

    int presetsWithStates = 0;
    for (const auto& entry : model::PatchDocument::factoryPresets()) {
        model::PatchDocument doc;
        REQUIRE(doc.loadFactoryPreset(entry.id, reg));
        if (doc.scene().states.empty())
            continue;
        ++presetsWithStates;

        for (const auto& [mx, my] : morphCoords) {
            doc.morphStatesXY(mx, my, true);
            for (const auto& w : doc.scene().widgets) {
                if (w.binding.targetNodeId == 0 || w.binding.targetParamName.empty())
                    continue;
                const auto* nm = doc.findNodeRecursive(w.binding.targetNodeId);
                if (!nm) continue;
                const auto pit = nm->params.find(w.binding.targetParamName);
                if (pit == nm->params.end()) continue;
                const float val = pit->second;

                const float minV = w.binding.minValue;
                const float maxV = w.binding.maxValue;

                const auto lbl = lowerStr(w.label);
                const auto pid = lowerStr(w.binding.targetParamName);
                if ((pid.find("cutoff") != std::string::npos || lbl.find("cut") != std::string::npos)
                    && maxV >= 2000.0f && minV >= 10.0f) {
                    INFO("Preset " << entry.id << " widget " << w.label << " morph(" << mx << "," << my << ")");
                    CHECK(val >= 200.0f);
                }
                if ((pid == "master" || pid == "gain" || pid == "output"
                     || lbl == "master" || lbl == "output")
                    && minV >= 0.0f && maxV >= 0.99f && maxV <= 2.5f) {
                    INFO("Preset " << entry.id << " widget " << w.label << " morph(" << mx << "," << my << ")");
                    CHECK(val >= 0.35f);
                }
            }
        }
    }
    CHECK(presetsWithStates >= 50);

    // Render live audio across Pluja Storm & Lorenz Chaos Sub Drone after morphing
    for (const char* pid : { "lorenz_chaos_drone", "pluja_storm" }) {
        runtime::PlugitAudioProcessor proc;
        nodes::registerAllBuiltinNodes(proc.registry());
        REQUIRE(proc.patchDocument().loadFactoryPreset(pid, proc.registry()));
        proc.prepareToPlay(44100.0, 256);

        for (const auto& [mx, my] : morphCoords) {
            proc.patchDocument().morphStatesXY(mx, my, true);
            proc.recompileGraph();

            juce::AudioBuffer<float> buf(2, 256);
            juce::MidiBuffer midi;
            midi.addEvent(juce::MidiMessage::noteOn(1, 48, static_cast<juce::uint8>(100)), 0);

            float peak = 0.0f;
            bool allFinite = true;
            for (int blk = 0; blk < 16; ++blk) {
                buf.clear();
                if (blk > 0) midi.clear();
                proc.processBlock(buf, midi);
                for (int ch = 0; ch < buf.getNumChannels(); ++ch) {
                    const float* rd = buf.getReadPointer(ch);
                    for (int s = 0; s < buf.getNumSamples(); ++s) {
                        if (!std::isfinite(rd[s])) allFinite = false;
                        peak = std::max(peak, std::abs(rd[s]));
                    }
                }
            }
            INFO("Audio after morph(" << mx << "," << my << ") on " << pid);
            CHECK(allFinite);
            if (std::string(pid) == "lorenz_chaos_drone")
                CHECK(peak > 1.0e-4f);
        }
    }
}

TEST_CASE("Wave4 Perform PresetManager < / > / Center modal & passive Shape/Label pass-through", "[wave4][ui][perform][presetmgr]")
{
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());
    REQUIRE(proc.patchDocument().loadFactoryPreset("lorenz_chaos_drone", proc.registry()));

    runtime::ScenePerformComponent perform(proc);
    perform.setSize(960, 528);

    const model::SceneWidgetModel* pm = nullptr;
    for (const auto& w : proc.patchDocument().scene().widgets) {
        if (w.kind == model::SceneWidgetKind::PresetManager) { pm = &w; break; }
    }
    REQUIRE(pm != nullptr);

    auto clickScenePt = [&](float sxScene, float syScene) {
        const float sx = static_cast<float>(perform.getWidth()) / std::max(1.0f, proc.patchDocument().scene().width);
        const float sy = static_cast<float>(perform.getHeight()) / std::max(1.0f, proc.patchDocument().scene().height);
        const float scale = std::min(sx, sy);
        const float offX = (static_cast<float>(perform.getWidth()) - proc.patchDocument().scene().width * scale) * 0.5f;
        const float offY = (static_cast<float>(perform.getHeight()) - proc.patchDocument().scene().height * scale) * 0.5f;
        const juce::Point<float> pt(offX + sxScene * scale, offY + syScene * scale);
        juce::MouseEvent ev(juce::Desktop::getInstance().getMainMouseSource(), pt,
                            juce::ModifierKeys::leftButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                            &perform, &perform, juce::Time::getCurrentTime(), pt, juce::Time::getCurrentTime(), 1, false);
        perform.mouseDown(ev);
        perform.mouseUp(ev);
    };

    // Add a passive Label on top of PresetManager to ensure passive labels never steal clicks
    {
        model::SceneWidgetModel overlayLbl;
        overlayLbl.id = proc.patchDocument().allocateId();
        overlayLbl.kind = model::SceneWidgetKind::Label;
        overlayLbl.label = "";
        overlayLbl.x = pm->x; overlayLbl.y = pm->y; overlayLbl.w = pm->w; overlayLbl.h = pm->h;
        proc.patchDocument().addSceneWidget(std::move(overlayLbl), false);
    }

    const std::string startId = proc.patchDocument().meta().patchId;
    const float cy = pm->y + pm->h * 0.5f;
    // '>' Next button lies in [overStart - 40 - min(22,h), overStart - 40] = [pm->w - 86, pm->w - 64]
    clickScenePt(pm->x + pm->w - 75.0f, cy);
    const std::string nextId = proc.patchDocument().meta().patchId;
    CHECK(nextId != startId);

    // '<' Prev button lies in [0, min(24,h)]
    clickScenePt(pm->x + 12.0f, cy);
    CHECK(proc.patchDocument().meta().patchId == startId);

    // Center title opens DevicePresetBrowserOverlay cleanly & notifyPatchReloaded closes it
    clickScenePt(pm->x + pm->w * 0.40f, cy);
    REQUIRE(perform.hasOverlayModal());
    REQUIRE(perform.devicePresetOverlay() != nullptr);
    CHECK(perform.devicePresetOverlay()->isVisible());

    perform.notifyPatchReloaded();
    CHECK_FALSE(perform.hasOverlayModal());
}
