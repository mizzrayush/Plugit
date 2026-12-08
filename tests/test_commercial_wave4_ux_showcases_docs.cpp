#include <catch2/catch_test_macros.hpp>
#include "plugit/editor/NodePaletteComponent.h"
#include "plugit/model/FactoryModuleLibrary6B.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/model/PatchValidator.h"
#include "plugit/model/PatchVersioning.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/RackCanvasRuntime.h"
#include "plugit/runtime/ScenePerformComponent.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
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

    auto findPmCopy = [&]() {
        model::SceneWidgetModel found{};
        bool ok = false;
        for (const auto& w : proc.patchDocument().scene().widgets) {
            if (w.kind == model::SceneWidgetKind::PresetManager) { found = w; ok = true; break; }
        }
        REQUIRE(ok);
        return found;
    };
    const auto pm = findPmCopy();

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
        overlayLbl.x = pm.x; overlayLbl.y = pm.y; overlayLbl.w = pm.w; overlayLbl.h = pm.h;
        proc.patchDocument().addSceneWidget(std::move(overlayLbl), false);
    }

    const std::string startId = proc.patchDocument().meta().patchId;
    const float cy = pm.y + pm.h * 0.5f;
    // '>' Next button lies in [overStart - 40 - min(22,h), overStart - 40] = [pm.w - 86, pm.w - 64]
    clickScenePt(pm.x + pm.w - 75.0f, cy);
    const std::string nextId = proc.patchDocument().meta().patchId;
    CHECK(nextId != startId);

    // '<' Prev button lies in [0, min(24,h)] on the newly loaded patch's PresetManager
    const auto pm2 = findPmCopy();
    clickScenePt(pm2.x + 12.0f, pm2.y + pm2.h * 0.5f);
    CHECK(proc.patchDocument().meta().patchId == startId);

    // Center title opens DevicePresetBrowserOverlay cleanly & notifyPatchReloaded closes it
    const auto pm3 = findPmCopy();
    clickScenePt(pm3.x + pm3.w * 0.40f, pm3.y + pm3.h * 0.5f);
    REQUIRE(perform.hasOverlayModal());
    REQUIRE(perform.devicePresetOverlay() != nullptr);
    CHECK(perform.devicePresetOverlay()->isVisible());

    perform.notifyPatchReloaded();
    CHECK_FALSE(perform.hasOverlayModal());
}

TEST_CASE("Diagnostic sweep across all 85+ factory presets", "[.][diag85]")
{
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 256);

    runtime::ScenePerformComponent perform(proc);
    perform.setSize(960, 528);

    const auto presets = model::PatchDocument::factoryPresets();
    std::printf("Sweeping %zu factory presets...\n", presets.size());
    std::fflush(stdout);

    int badCount = 0;
    for (size_t idx = 0; idx < presets.size(); ++idx) {
        const auto& entry = presets[idx];
        std::printf("[%zu/%zu] %s ... ", idx + 1, presets.size(), entry.id.c_str());
        std::fflush(stdout);

        const auto t0 = std::chrono::steady_clock::now();
        {
            std::lock_guard<std::mutex> lk(proc.modelMutex());
            REQUIRE(proc.patchDocument().loadFactoryPreset(entry.id, proc.registry()));
        }
        proc.recompileGraph();
        perform.notifyPatchReloaded();
        const double loadMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();

        // 16 idle blocks (zero audio in, zero MIDI)
        juce::AudioBuffer<float> buf(2, 256);
        juce::MidiBuffer midi;
        float idlePeak = 0.0f;
        double idleSq = 0.0;
        double idleDc = 0.0;
        bool idleFinite = true;
        const auto ta0 = std::chrono::steady_clock::now();
        for (int b = 0; b < 24; ++b) {
            buf.clear();
            midi.clear();
            proc.processBlock(buf, midi);
            for (int c = 0; c < 2; ++c) {
                const float* p = buf.getReadPointer(c);
                for (int s = 0; s < 256; ++s) {
                    if (!std::isfinite(p[s])) idleFinite = false;
                    idlePeak = std::max(idlePeak, std::abs(p[s]));
                    idleSq += static_cast<double>(p[s]) * p[s];
                    idleDc += p[s];
                }
            }
        }
        const float idleRms = static_cast<float>(std::sqrt(idleSq / (24.0 * 512.0)));
        const double idleMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - ta0).count();

        // 24 active blocks (Note C3 + quiet impulse/sine input for FX)
        float actPeak = 0.0f;
        double actSq = 0.0;
        double actDc = 0.0;
        bool actFinite = true;
        const auto ta1 = std::chrono::steady_clock::now();
        for (int b = 0; b < 24; ++b) {
            for (int c = 0; c < 2; ++c) {
                float* wp = buf.getWritePointer(c);
                for (int s = 0; s < 256; ++s)
                    wp[s] = 0.25f * std::sin(0.05f * static_cast<float>(b * 256 + s));
            }
            midi.clear();
            if (b == 0)
                midi.addEvent(juce::MidiMessage::noteOn(1, 48, static_cast<juce::uint8>(100)), 0);
            proc.processBlock(buf, midi);
            for (int c = 0; c < 2; ++c) {
                const float* p = buf.getReadPointer(c);
                for (int s = 0; s < 256; ++s) {
                    if (!std::isfinite(p[s])) actFinite = false;
                    actPeak = std::max(actPeak, std::abs(p[s]));
                    actSq += static_cast<double>(p[s]) * p[s];
                    actDc += p[s];
                }
            }
        }
        const float actRms = static_cast<float>(std::sqrt(actSq / (24.0 * 512.0)));
        const double actMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - ta1).count();

        // Scene tick + paint
        const auto ts0 = std::chrono::steady_clock::now();
        core::VisualTelemetryFrame tele{};
        proc.readVisualTelemetry(tele);
        proc.liveSceneRuntime().tickAndRender(proc, tele, 960, 528, 1.0f / 30.0f, false);
        juce::Image testImg(juce::Image::ARGB, 960, 528, true);
        juce::Graphics g(testImg);
        perform.paint(g);
        const double uiMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - ts0).count();

        // Check default "Knob" labels on non-knob widgets
        int knobLabelJunk = 0;
        {
            std::lock_guard<std::mutex> lk(proc.modelMutex());
            for (const auto& w : proc.patchDocument().scene().widgets) {
                if (w.kind != model::SceneWidgetKind::RotaryKnob && w.label == "Knob")
                    ++knobLabelJunk;
            }
        }

        const bool warn = !idleFinite || !actFinite || idlePeak > 0.99f || actPeak > 1.05f
            || loadMs > 60.0 || idleMs > 40.0 || actMs > 40.0 || uiMs > 60.0 || knobLabelJunk > 0;
        if (warn) ++badCount;
        std::printf("load=%.1fms idle=(pk=%.3f rms=%.3f %.1fms) act=(pk=%.3f rms=%.3f %.1fms) ui=%.1fms junk=%d%s\n",
                    loadMs, idlePeak, idleRms, idleMs, actPeak, actRms, actMs, uiMs, knobLabelJunk,
                    warn ? " [FLAG]" : "");
        std::fflush(stdout);
    }
    std::printf("Sweep done. Flagged=%d / %zu\n", badCount, presets.size());
    std::fflush(stdout);
}

TEST_CASE("All 87 factory presets load safely, stay silent at idle, remain bounded, and render clean UI", "[wave4][stability87]")
{
    std::unique_ptr<juce::ScopedJuceInitialiser_GUI> guiInit;
    if (juce::MessageManager::getInstanceWithoutCreating() == nullptr)
        guiInit = std::make_unique<juce::ScopedJuceInitialiser_GUI>();
    auto presets = model::PatchDocument::factoryPresets();
    REQUIRE(presets.size() == 87);

    std::unordered_set<std::string> seenIds;
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());
    REQUIRE(proc.patchDocument().loadFactoryPreset(presets.front().id, proc.registry()));
    proc.prepareToPlay(48000.0, 512);
    runtime::ScenePerformComponent perform(proc);
    perform.setSize(960, 540);
    // Warm up JUCE software renderer / DirectWrite font caches once outside per-preset timing checks.
    {
        juce::Image warmImg(juce::Image::ARGB, 960, 540, true);
        juce::Graphics g(warmImg);
        perform.paint(g);
    }

    int transportSilentCount = 0;
    for (const auto& entry : presets) {
        INFO("Preset: " << entry.id);
        REQUIRE(seenIds.insert(entry.id).second);
        REQUIRE(proc.patchDocument().loadFactoryPreset(entry.id, proc.registry()));
        proc.setStandalonePlaying(false);
        proc.recompileGraph();
        perform.notifyPatchReloaded();

        // 1. Check UI chrome cleanliness + reasonable paint time
        int knobLabelJunk = 0;
        {
            std::lock_guard<std::mutex> lk(proc.modelMutex());
            for (const auto& w : proc.patchDocument().scene().widgets) {
                if (w.kind != model::SceneWidgetKind::RotaryKnob && w.label == "Knob")
                    ++knobLabelJunk;
            }
        }
        REQUIRE(knobLabelJunk == 0);

        // 2. Idle pass (transport OFF, no MIDI/audio): MUST stay strictly silent & finite
        juce::AudioBuffer<float> buf(2, 512);
        juce::MidiBuffer midi;
        float idlePeak = 0.0f;
        bool idleFinite = true;
        for (int b = 0; b < 4; ++b) {
            buf.clear();
            midi.clear();
            proc.processBlock(buf, midi);
            for (int ch = 0; ch < 2; ++ch) {
                const float* rp = buf.getReadPointer(ch);
                for (int i = 0; i < 512; ++i) {
                    if (!std::isfinite(rp[i])) idleFinite = false;
                    idlePeak = std::max(idlePeak, std::abs(rp[i]));
                }
            }
        }
        REQUIRE(idleFinite);
        REQUIRE(idlePeak < 0.005f);

        // 3. Active pass (MIDI NoteOn + 0.25 sin input, then also transport ON): must remain bounded <= 1.0 and finite
        float actPeak = 0.0f;
        bool actFinite = true;
        for (int b = 0; b < 12; ++b) {
            buf.clear();
            midi.clear();
            if (b == 0) midi.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<uint8_t>(110)), 0);
            for (int ch = 0; ch < 2; ++ch) {
                float* wp = buf.getWritePointer(ch);
                for (int i = 0; i < 512; ++i)
                    wp[i] = 0.25f * std::sin(2.0f * 3.14159265f * 220.0f * static_cast<float>(b * 512 + i) / 48000.0f);
            }
            proc.processBlock(buf, midi);
            for (int ch = 0; ch < 2; ++ch) {
                const float* rp = buf.getReadPointer(ch);
                for (int i = 0; i < 512; ++i) {
                    if (!std::isfinite(rp[i])) actFinite = false;
                    actPeak = std::max(actPeak, std::abs(rp[i]));
                }
            }
        }
        proc.setStandalonePlaying(true);
        for (int b = 0; b < 16; ++b) {
            buf.clear();
            midi.clear();
            for (int ch = 0; ch < 2; ++ch) {
                float* wp = buf.getWritePointer(ch);
                for (int i = 0; i < 512; ++i)
                    wp[i] = 0.25f * std::sin(2.0f * 3.14159265f * 220.0f * static_cast<float>(b * 512 + i) / 48000.0f);
            }
            proc.processBlock(buf, midi);
            for (int ch = 0; ch < 2; ++ch) {
                const float* rp = buf.getReadPointer(ch);
                for (int i = 0; i < 512; ++i) {
                    if (!std::isfinite(rp[i])) actFinite = false;
                    actPeak = std::max(actPeak, std::abs(rp[i]));
                }
            }
        }
        proc.setStandalonePlaying(false);
        REQUIRE(actFinite);
        REQUIRE(actPeak <= 1.0f);
        if (actPeak < 0.001f) {
            ++transportSilentCount;
            std::printf("[stability85 silent] %s (actPeak=%.5f)\n", entry.id.c_str(), static_cast<double>(actPeak));
            std::fflush(stdout);
        }

        // 4. UI frame paint timing check after warmup (warm frame <= 500ms, steady-state <= 150ms)
        double uiWarmMs = 0.0;
        double uiSteadyMs = 0.0;
        {
            juce::Image img(juce::Image::ARGB, 960, 540, true);
            {
                const auto t0 = std::chrono::steady_clock::now();
                juce::Graphics g(img);
                perform.paint(g);
                uiWarmMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            }
            img.clear(img.getBounds());
            {
                const auto t1 = std::chrono::steady_clock::now();
                juce::Graphics g(img);
                perform.paint(g);
                uiSteadyMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count();
            }
        }
        if (uiSteadyMs > 80.0) {
            std::printf("[stability85 slow-ui] %s (warm=%.1fms steady=%.1fms)\n",
                        entry.id.c_str(), uiWarmMs, uiSteadyMs);
            std::fflush(stdout);
        }
        REQUIRE(uiWarmMs < 500.0);
        REQUIRE(uiSteadyMs < 150.0);
    }
    // Only pure MIDI FX (`midi_humanize_chord_fx`) should emit zero audio even when played + transport ON
    INFO("Remaining silent presets count: " << transportSilentCount);
    REQUIRE(transportSilentCount <= 1);
}

TEST_CASE("Generative and sequencer presets play immediately on keypress and expose in-panel Play pill + Spacebar", "[wave4][seqkeys]")
{
    std::unique_ptr<juce::ScopedJuceInitialiser_GUI> guiInit;
    if (juce::MessageManager::getInstanceWithoutCreating() == nullptr)
        guiInit = std::make_unique<juce::ScopedJuceInitialiser_GUI>();

    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());
    REQUIRE(proc.patchDocument().loadFactoryPreset("euclidean_acid", proc.registry()));
    proc.prepareToPlay(48000.0, 512);

    runtime::ScenePerformComponent perform(proc);
    perform.setSize(960, 540);

    const std::vector<std::string> seqIds = {
        "euclidean_acid",
        "buchla_westcoast_lpg",
        "groove_circle_drums",
        "turing_poly_markov",
        "clip_track_live_rig",
        "rhythm_808",
        "euclidean_polyrhythm",
        "markov_melody_arp",
        "turing_machine_acid",
        "chord_lattice_composer",
        "groove_circle_seq",
    };

    juce::AudioBuffer<float> buf(2, 512);
    juce::MidiBuffer midi;

    for (const auto& id : seqIds) {
        INFO("Seq preset: " << id);
        REQUIRE(proc.patchDocument().loadFactoryPreset(id, proc.registry()));
        proc.setStandalonePlaying(false);
        proc.recompileGraph();
        perform.notifyPatchReloaded();

        // 1. Silent before pressing key or clicking Play
        float idlePk = 0.0f;
        for (int b = 0; b < 4; ++b) {
            buf.clear();
            midi.clear();
            proc.processBlock(buf, midi);
            idlePk = std::max(idlePk, buf.getMagnitude(0, 512));
        }
        REQUIRE(idlePk < 0.005f);

        // 2. Pressing & holding a piano key wakes transport + plays within 4 blocks (zero Play toggle needed!)
        float keyPk = 0.0f;
        for (int b = 0; b < 4; ++b) {
            buf.clear();
            midi.clear();
            if (b == 0) midi.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<uint8_t>(112)), 0);
            proc.processBlock(buf, midi);
            keyPk = std::max(keyPk, std::max(buf.getMagnitude(0, 0, 512), buf.getMagnitude(1, 0, 512)));
        }
        REQUIRE(keyPk > 0.01f);

        // 3. Releasing key cleans held state
        buf.clear();
        midi.clear();
        midi.addEvent(juce::MidiMessage::noteOff(1, 60), 0);
        proc.processBlock(buf, midi);

        // 4. Paint + click in-panel PLAY SEQ pill & Spacebar toggle standalonePlaying()
        {
            juce::Image img(juce::Image::ARGB, 960, 540, true);
            juce::Graphics g(img);
            perform.paint(g);
        }
        REQUIRE_FALSE(proc.standalonePlaying());
        const juce::Point<float> pillPt(900.0f, 20.0f);
        juce::MouseEvent ev(juce::Desktop::getInstance().getMainMouseSource(), pillPt,
                            juce::ModifierKeys::leftButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                            &perform, &perform, juce::Time::getCurrentTime(), pillPt, juce::Time::getCurrentTime(), 1, false);
        perform.mouseDown(ev);
        perform.mouseUp(ev);
        REQUIRE(proc.standalonePlaying());
        REQUIRE(perform.keyPressed(juce::KeyPress(juce::KeyPress::spaceKey)));
        REQUIRE_FALSE(proc.standalonePlaying());
    }
}

TEST_CASE("Multi-note retrigger regression: Karplus Harp, DX4, Modal Marimba, Organ, Solina & Westfold + Eurorack", "[wave4][regression][karplus][eurorack]")
{
    std::unique_ptr<juce::ScopedJuceInitialiser_GUI> guiInit;
    if (juce::MessageManager::getInstanceWithoutCreating() == nullptr)
        guiInit = std::make_unique<juce::ScopedJuceInitialiser_GUI>();

    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 512);

    juce::AudioBuffer<float> buf(2, 512);
    juce::MidiBuffer midi;

    // 1. Re-pluck & release regression across all 6 fixed presets (especially karplus_acoustic_harp)
    const std::vector<std::string> instrIds = {
        "karplus_acoustic_harp",
        "sympathetic_karplus_harp",
        "dx4_fm_bell_chorus",
        "modal_marimba_fdn",
        "drawbar_organ_rotary",
        "solina_bbd_strings",
        "westfold_vactrol_synth",
    };

    for (const auto& pid : instrIds) {
        INFO("Testing multi-note playback on: " << pid);
        REQUIRE(proc.patchDocument().loadFactoryPreset(pid, proc.registry()));
        proc.recompileGraph();

        // Trigger Note 1 (C4), release at block 4, then let tail decay across blocks 5..39
        float pk1 = 0.0f;
        float tailBeforeNote2 = 0.0f;
        for (int b = 0; b < 40; ++b) {
            buf.clear();
            midi.clear();
            if (b == 0) midi.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<uint8_t>(112)), 0);
            if (b == 4) midi.addEvent(juce::MidiMessage::noteOff(1, 60), 0);
            proc.processBlock(buf, midi);
            const float blockPk = std::max(buf.getMagnitude(0, 0, 512), buf.getMagnitude(1, 0, 512));
            if (b < 8) pk1 = std::max(pk1, blockPk);
            if (b >= 36) tailBeforeNote2 = std::max(tailBeforeNote2, blockPk);
        }
        REQUIRE(pk1 > 0.02f);

        // Trigger Note 2 (G4) AFTER releasing Note 1 — previously silent on karplus_acoustic_harp!
        float pk2 = 0.0f;
        for (int b = 0; b < 14; ++b) {
            buf.clear();
            midi.clear();
            if (b == 0) midi.addEvent(juce::MidiMessage::noteOn(1, 67, static_cast<uint8_t>(110)), 0);
            proc.processBlock(buf, midi);
            pk2 = std::max(pk2, std::max(buf.getMagnitude(0, 0, 512), buf.getMagnitude(1, 0, 512)));
        }
        REQUIRE(pk2 > 0.04f);
        REQUIRE(pk2 > tailBeforeNote2 * 1.25f);

        // Trigger Note 3 (E5) LEGATO while Note 2 is held (after FDN/ring tail settles)
        float tailBeforeNote3 = 0.0f;
        for (int b = 0; b < 110; ++b) {
            buf.clear();
            midi.clear();
            proc.processBlock(buf, midi);
            if (b >= 104)
                tailBeforeNote3 = std::max(tailBeforeNote3, std::max(buf.getMagnitude(0, 0, 512), buf.getMagnitude(1, 0, 512)));
        }
        float pk3 = 0.0f;
        for (int b = 0; b < 6; ++b) {
            buf.clear();
            midi.clear();
            if (b == 0) midi.addEvent(juce::MidiMessage::noteOn(1, 76, static_cast<uint8_t>(115)), 0);
            if (b == 5) {
                midi.addEvent(juce::MidiMessage::noteOff(1, 67), 0);
                midi.addEvent(juce::MidiMessage::noteOff(1, 76), 1);
            }
            proc.processBlock(buf, midi);
            pk3 = std::max(pk3, std::max(buf.getMagnitude(0, 0, 512), buf.getMagnitude(1, 0, 512)));
        }
        REQUIRE(pk3 > 0.03f);
        if (pid == "karplus_acoustic_harp" || pid == "modal_marimba_fdn")
            REQUIRE(pk3 > tailBeforeNote3 * 1.25f);
    }

    // 2. Eurorack 19-Param Studio full rack modules, non-colliding IDs, toolbar hits & audio output
    REQUIRE(proc.patchDocument().loadFactoryPreset("eurorack_19param_studio", proc.registry()));
    proc.recompileGraph();

    const auto& widgets = proc.patchDocument().scene().widgets;
    const model::SceneWidgetModel* rackW = nullptr;
    for (const auto& w : widgets) {
        if (w.kind == model::SceneWidgetKind::RackCanvas) { rackW = &w; break; }
    }
    REQUIRE(rackW != nullptr);
    REQUIRE(rackW->rackState.modules.size() == 8);
    REQUIRE(rackW->rackState.cables.size() == 10);
    REQUIRE(rackW->rackState.nextModuleId == 9);
    REQUIRE(rackW->rackState.nextCableId == 11);

    const juce::Rectangle<float> rb(rackW->x, rackW->y, rackW->w, rackW->h);
    REQUIRE(runtime::RackCanvasRuntime::hitTest(rb, rackW->rackState, {rackW->x + 30.0f, rackW->y + 10.0f}, true).kind
            == runtime::RackHitResult::Kind::ToolbarAddMod);
    REQUIRE(runtime::RackCanvasRuntime::hitTest(rb, rackW->rackState, {rackW->x + 100.0f, rackW->y + 10.0f}, true).kind
            == runtime::RackHitResult::Kind::ToolbarFit);

    float rackPeak = 0.0f;
    for (int b = 0; b < 6; ++b) {
        buf.clear();
        midi.clear();
        if (b == 0) midi.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<uint8_t>(112)), 0);
        if (b == 4) midi.addEvent(juce::MidiMessage::noteOff(1, 60), 0);
        proc.processBlock(buf, midi);
        rackPeak = std::max(rackPeak, std::max(buf.getMagnitude(0, 0, 512), buf.getMagnitude(1, 0, 512)));
    }
    REQUIRE(rackPeak > 0.01f);
}

TEST_CASE("Audio Engine Start/Stop, Mastering Limiter, Eurorack +Module Modal, Hilbert Decay, Solstice Tabs & MSE Graphs", "[wave4][regression][audio][ux]")
{
    std::unique_ptr<juce::ScopedJuceInitialiser_GUI> guiInit;
    if (juce::MessageManager::getInstanceWithoutCreating() == nullptr)
        guiInit = std::make_unique<juce::ScopedJuceInitialiser_GUI>();

    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 512);

    juce::AudioBuffer<float> buf(2, 512);
    juce::MidiBuffer midi;

    // 1. Audio Engine Start/Stop (Feedback Kill Switch)
    REQUIRE(proc.patchDocument().loadFactoryPreset("init_poly_sub", proc.registry()));
    proc.recompileGraph();
    REQUIRE(proc.audioProcessingEnabled());
    proc.setAudioProcessingEnabled(false);
    REQUIRE_FALSE(proc.audioProcessingEnabled());
    float mutedPeak = 0.0f;
    for (int b = 0; b < 4; ++b) {
        buf.clear();
        midi.clear();
        if (b == 0) midi.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<uint8_t>(115)), 0);
        proc.processBlock(buf, midi);
        mutedPeak = std::max(mutedPeak, std::max(buf.getMagnitude(0, 0, 512), buf.getMagnitude(1, 0, 512)));
    }
    REQUIRE(mutedPeak == 0.0f);

    proc.setAudioProcessingEnabled(true);
    float resumedPeak = 0.0f;
    for (int b = 0; b < 4; ++b) {
        buf.clear();
        midi.clear();
        if (b == 0) midi.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<uint8_t>(115)), 0);
        if (b == 3) midi.addEvent(juce::MidiMessage::noteOff(1, 60), 0);
        proc.processBlock(buf, midi);
        resumedPeak = std::max(resumedPeak, std::max(buf.getMagnitude(0, 0, 512), buf.getMagnitude(1, 0, 512)));
    }
    REQUIRE(resumedPeak > 0.05f);

    // 2. Mastering LR4 Console Limiter controls bind to valid fx.brickwall_limiter params & enforce ceiling
    REQUIRE(proc.patchDocument().loadFactoryPreset("mastering_lr4_console", proc.registry()));
    proc.recompileGraph();
    const model::ParameterBindingModel* driveBind = nullptr;
    const model::ParameterBindingModel* ceilBind = nullptr;
    const model::ParameterBindingModel* relBind = nullptr;
    for (const auto& w : proc.patchDocument().scene().widgets) {
        if (w.binding.targetParamName == "gainDb") driveBind = &w.binding;
        if (w.binding.targetParamName == "ceilingDb") ceilBind = &w.binding;
        if (w.binding.targetParamName == "releaseMs") relBind = &w.binding;
    }
    REQUIRE(driveBind != nullptr);
    REQUIRE(ceilBind != nullptr);
    REQUIRE(relBind != nullptr);
    proc.applyWidgetParamChange(*driveBind, 14.0f);
    proc.applyWidgetParamChange(*ceilBind, -4.0f);
    proc.applyWidgetParamChange(*relBind, 45.0f);
    float limPeak = 0.0f;
    for (int b = 0; b < 4; ++b) {
        for (int i = 0; i < 512; ++i) {
            const float s = 0.9f * std::sin(0.08f * static_cast<float>(i + b * 512));
            buf.setSample(0, i, s);
            buf.setSample(1, i, s);
        }
        midi.clear();
        proc.processBlock(buf, midi);
        limPeak = std::max(limPeak, std::max(buf.getMagnitude(0, 0, 512), buf.getMagnitude(1, 0, 512)));
    }
    // Ceiling -4 dB ~= 0.631 amplitude
    REQUIRE(limPeak > 0.25f);
    REQUIRE(limPeak <= 0.68f);

    // 3. Hilbert Barberpole FX: stable decay to near-silence after tiny mic-floor impulse (no shimmer blowup!)
    REQUIRE(proc.patchDocument().loadFactoryPreset("hilbert_barberpole_fx", proc.registry()));
    proc.recompileGraph();
    for (int b = 0; b < 120; ++b) {
        buf.clear();
        if (b < 2) {
            for (int i = 0; i < 512; ++i) {
                const float n = 0.002f * std::sin(0.13f * static_cast<float>(i));
                buf.setSample(0, i, n);
                buf.setSample(1, i, -n);
            }
        }
        midi.clear();
        proc.processBlock(buf, midi);
    }
    const float hilbertTail = std::max(buf.getMagnitude(0, 0, 512), buf.getMagnitude(1, 0, 512));
    REQUIRE(hilbertTail < 0.008f);

    // 4. Eurorack +Module browser opens cleanly inside ScenePerformComponent without crashing & closes via Esc
    REQUIRE(proc.patchDocument().loadFactoryPreset("eurorack_19param_studio", proc.registry()));
    proc.recompileGraph();
    runtime::ScenePerformComponent perform(proc);
    perform.setSize(960, 528);
    perform.notifyPatchReloaded();

    const model::SceneWidgetModel* rackW = nullptr;
    for (const auto& w : proc.patchDocument().scene().widgets) {
        if (w.kind == model::SceneWidgetKind::RackCanvas) { rackW = &w; break; }
    }
    REQUIRE(rackW != nullptr);
    const juce::Point<float> addModPt(rackW->x + 30.0f, rackW->y + 10.0f);
    juce::MouseEvent mdRack(juce::Desktop::getInstance().getMainMouseSource(), addModPt,
                            juce::ModifierKeys::leftButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                            &perform, &perform, juce::Time::getCurrentTime(), addModPt, juce::Time::getCurrentTime(), 1, false);
    perform.mouseDown(mdRack);
    perform.mouseUp(mdRack);
    REQUIRE(perform.hasOverlayModal());
    REQUIRE(perform.keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    REQUIRE_FALSE(perform.hasOverlayModal());

    // 5. Solstice Dark TabRack remains visible & clickable across all 3 pages (0 -> 1 -> 2 -> 0)
    REQUIRE(proc.patchDocument().loadFactoryPreset("solstice_dark", proc.registry()));
    proc.recompileGraph();
    perform.setSize(980, 580);
    perform.notifyPatchReloaded();
    const model::SceneWidgetModel* tabW = nullptr;
    for (const auto& w : proc.patchDocument().scene().widgets) {
        if (w.kind == model::SceneWidgetKind::TabRack) { tabW = &w; break; }
    }
    REQUIRE(tabW != nullptr);
    auto clickScene = [&](float sx, float sy) {
        const juce::Point<float> pt(sx, sy);
        juce::MouseEvent ev(juce::Desktop::getInstance().getMainMouseSource(), pt,
                            juce::ModifierKeys::leftButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                            &perform, &perform, juce::Time::getCurrentTime(), pt, juce::Time::getCurrentTime(), 1, false);
        perform.mouseDown(ev);
        perform.mouseUp(ev);
    };
    clickScene(tabW->x + tabW->w * 0.50f, tabW->y + tabW->h * 0.5f); // Page 1: MOD & ENVELOPES
    REQUIRE(proc.patchDocument().scene().activeTabByGroup[0] == 1);
    REQUIRE(proc.patchDocument().scene().isWidgetEffectivelyVisible(*tabW));
    clickScene(tabW->x + tabW->w * 0.85f, tabW->y + tabW->h * 0.5f); // Page 2: FX RACK
    REQUIRE(proc.patchDocument().scene().activeTabByGroup[0] == 2);
    REQUIRE(proc.patchDocument().scene().isWidgetEffectivelyVisible(*tabW));
    clickScene(tabW->x + tabW->w * 0.15f, tabW->y + tabW->h * 0.5f); // Back to Page 0: SYNTH ENGINES
    REQUIRE(proc.patchDocument().scene().activeTabByGroup[0] == 0);
    REQUIRE(proc.patchDocument().scene().isWidgetEffectivelyVisible(*tabW));

    // 6. Harmonic Partials Lab TIMBRE MSE interactive graph directly edits mod.mse parameters
    REQUIRE(proc.patchDocument().loadFactoryPreset("harmonic_partialslab", proc.registry()));
    proc.recompileGraph();
    perform.setSize(980, 560);
    perform.notifyPatchReloaded();
    const model::SceneWidgetModel* mseW = nullptr;
    for (const auto& w : proc.patchDocument().scene().widgets) {
        if (w.kind == model::SceneWidgetKind::MseEditor) { mseW = &w; break; }
    }
    REQUIRE(mseW != nullptr);
    const uint64_t envId = mseW->scopeNodeId;
    REQUIRE(envId != 0);
    const float initialP1 = proc.patchDocument().findNodeRecursive(envId)->params.at("p1");
    // Drag dot P1 down cleanly
    const auto grid = juce::Rectangle<float>(mseW->x, mseW->y, mseW->w, mseW->h).withTrimmedTop(24.0f).withTrimmedBottom(24.0f).reduced(8.0f, 4.0f);
    const juce::Point<float> p1Start(grid.getX() + 0.22f * grid.getWidth(), grid.getBottom() - initialP1 * (grid.getHeight() - 4.0f));
    const juce::Point<float> p1End(p1Start.x, grid.getBottom() - 2.0f);
    juce::MouseEvent evDown(juce::Desktop::getInstance().getMainMouseSource(), p1Start, juce::ModifierKeys::leftButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &perform, &perform, juce::Time::getCurrentTime(), p1Start, juce::Time::getCurrentTime(), 1, false);
    juce::MouseEvent evDrag(juce::Desktop::getInstance().getMainMouseSource(), p1End, juce::ModifierKeys::leftButtonModifier, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &perform, &perform, juce::Time::getCurrentTime(), p1Start, juce::Time::getCurrentTime(), 1, false);
    perform.mouseDown(evDown);
    perform.mouseDrag(evDrag);
    perform.mouseUp(evDrag);
    const float movedP1 = proc.patchDocument().findNodeRecursive(envId)->params.at("p1");
    REQUIRE(movedP1 < 0.25f);
    REQUIRE(movedP1 < initialP1 - 0.5f);
}
