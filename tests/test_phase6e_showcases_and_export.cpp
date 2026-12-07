#include <catch2/catch_test_macros.hpp>
#include <juce_events/juce_events.h>
#include <juce_graphics/juce_graphics.h>
#include "AllocGuard.h"
#include "plugit/core/ExecutionTape.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/export/ManifestCodegen.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/model/PatchValidator.h"
#include "plugit/model/ShowcasePanelBuilder.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include "plugit/runtime/ScenePerformComponent.h"
#include "plugit/runtime/ShaderPresets.h"
#include "plugit/editor/StudioEditor.h"
#include "plugit/editor/WelcomeModalComponent.h"
#include "plugit/editor/ExportDialogComponent.h"
#include "plugit/editor/SceneEditComponent.h"
#include "plugit/editor/DatitIdeComponent.h"
#include "plugit/editor/StudioPreferences.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <string>
#include <vector>

using namespace plugit;
using namespace plugit::core;
using namespace plugit::exporter;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::runtime;

namespace {

struct Phase6EJuceGuard {
    std::unique_ptr<juce::ScopedJuceInitialiser_GUI> init;
    Phase6EJuceGuard()
    {
        if (juce::MessageManager::getInstanceWithoutCreating() == nullptr)
            init = std::make_unique<juce::ScopedJuceInitialiser_GUI>();
    }
};

bool isInteractiveWidget(SceneWidgetKind k)
{
    return k != SceneWidgetKind::Shape && k != SceneWidgetKind::Label;
}

bool rectsOverlapStrict(const SceneWidgetModel& a, const SceneWidgetModel& b)
{
    if (a.tabGroupIndex != b.tabGroupIndex) {
        if (a.tabGroupIndex >= 0 && b.tabGroupIndex >= 0) return false;
    } else if (a.tabGroupIndex >= 0 && a.tabPageIndex != b.tabPageIndex) {
        return false;
    }
    const float ax2 = a.x + a.w, ay2 = a.y + a.h;
    const float bx2 = b.x + b.w, by2 = b.y + b.h;
    return (a.x < bx2 - 0.5f) && (ax2 > b.x + 0.5f) && (a.y < by2 - 0.5f) && (ay2 > b.y + 0.5f);
}

} // namespace

TEST_CASE("Phase 6E: All 54 flagship showcases load, pass PatchValidator, non-overlapping layouts & real-time audio", "[phase6e][showcases]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    std::vector<FactoryPresetEntry> showcases;
    detail::appendPhase6EShowcasePresets(showcases);
    REQUIRE(showcases.size() == 54);

    std::set<std::string> uniqueIds;
    std::array<float, kSubBlockSize> inL{}, inR{}, outL{}, outR{};
    for (size_t i = 0; i < kSubBlockSize; ++i) {
        const float s = 0.25f * std::sin(2.0f * 3.14159265f * 440.0f * static_cast<float>(i) / 48000.0f);
        inL[i] = s;
        inR[i] = s;
    }
    const std::array<MidiEvent, 1> noteOn{{{0x90, 60, 110, 0}}};
    const std::span<const MidiEvent> emptyMidi{};

    for (const auto& entry : showcases) {
        INFO("Showcase ID: " << entry.id << " (" << entry.name << ")");
        REQUIRE(uniqueIds.insert(entry.id).second);

        PatchDocument doc;
        REQUIRE(doc.loadFactoryPreset(entry.id, reg));

        const auto rep = PatchValidator::inspectOnly(doc, reg);
        INFO(PatchValidator::formatCopyableReport(rep));
        REQUIRE(rep.errorCount == 0);

        const auto& sc = doc.scene();
        REQUIRE(sc.width >= 600.0f);
        REQUIRE(sc.height >= 400.0f);

        std::vector<const SceneWidgetModel*> interactive;
        for (const auto& w : sc.widgets) {
            if (!isInteractiveWidget(w.kind)) continue;
            INFO("Widget: " << w.label << " (" << w.x << "," << w.y << "," << w.w << "," << w.h << ")");
            REQUIRE(w.x >= 0.0f);
            REQUIRE(w.y >= 0.0f);
            REQUIRE(w.x + w.w <= sc.width + 0.5f);
            REQUIRE(w.y + w.h <= sc.height + 0.5f);
            interactive.push_back(&w);
        }
        for (size_t i = 0; i < interactive.size(); ++i) {
            for (size_t j = i + 1; j < interactive.size(); ++j) {
                INFO("Overlap check between '" << interactive[i]->label << "' and '" << interactive[j]->label << "'");
                REQUIRE_FALSE(rectsOverlapStrict(*interactive[i], *interactive[j]));
            }
        }

        auto compiled = doc.compile(48000.0, kSubBlockSize, reg);
        REQUIRE(compiled.success);
        REQUIRE(compiled.tape != nullptr);

        double energy = 0.0;
        size_t midiOutTotal = 0;
        std::array<MidiEvent, 64> midiOutBuf{};

        {
            plugit::testing::ScopedNoAllocs allocGuard;
            for (int b = 0; b < 64; ++b) {
                outL.fill(0.0f);
                outR.fill(0.0f);
                uint32_t midiOutCnt = 0;
                ProcessContext ctx{};
                ctx.sampleRate = 48000.0;
                ctx.numSamples = kSubBlockSize;
                ctx.bpm = 120.0;
                ctx.isPlaying = true;
                ctx.hostAudioInLeft = inL.data();
                ctx.hostAudioInRight = inR.data();
                ctx.hostAudioOutLeft = outL.data();
                ctx.hostAudioOutRight = outR.data();
                ctx.hostMidiIn = (b == 0) ? std::span<const MidiEvent>(noteOn) : emptyMidi;
                ctx.hostMidiOutBuffer = midiOutBuf.data();
                ctx.hostMidiOutCount = &midiOutCnt;
                ctx.hostMidiOutCapacity = static_cast<uint32_t>(midiOutBuf.size());

                compiled.tape->executeSubBlock(ctx);
                midiOutTotal += midiOutCnt;
                for (size_t s = 0; s < kSubBlockSize; ++s) {
                    REQUIRE(std::isfinite(outL[s]));
                    REQUIRE(std::isfinite(outR[s]));
                    energy += static_cast<double>(outL[s]) * outL[s] + static_cast<double>(outR[s]) * outR[s];
                }
            }
            REQUIRE(allocGuard.count() == 0);
        }

        if (doc.exportConfig().isMidiEffect)
            REQUIRE(midiOutTotal > 0);
        else
            REQUIRE(energy > 1.0e-6);
    }
}

TEST_CASE("Phase 6E: 32 Audio-Reactive GLSL Shaders + Solstice 3-look theme parity", "[phase6e][shaders][themes]")
{
    const auto& cat = ShaderPresets::catalog();
    REQUIRE(cat.size() == 32);

    std::set<std::string> ids;
    for (const auto& sp : cat) {
        INFO("Shader preset: " << sp.id);
        REQUIRE(ids.insert(sp.id).second);
        REQUIRE(sp.fragmentSource.find("#version 330") != std::string::npos);
        REQUIRE(sp.fragmentSource.find("fragColor") != std::string::npos);
        REQUIRE(ShaderPresets::validateFragmentSource(sp.fragmentSource).valid);
    }

    for (int v = 0; v < 3; ++v) {
        const auto jsonStr = ShowcasePanelBuilder::buildSolsticePluglookJson(v);
        REQUIRE(jsonStr.find("plugit.pluglook.v1") != std::string::npos);
    }
}

TEST_CASE("Phase 6E: Direct Export AU MIDI FX (aumi), PRODUCES_MIDI_OUT & Expose to DAW rules", "[phase6e][export]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument midiDoc;
    REQUIRE(midiDoc.loadFactoryPreset("midi_humanize_chord_fx", reg));
    const auto rep = ExportValidator::validate(midiDoc);
    REQUIRE(rep.valid);
    REQUIRE(rep.resolvedConfig.isMidiEffect);
    REQUIRE(rep.resolvedConfig.needsMidiOutput);
    REQUIRE_FALSE(rep.resolvedConfig.isSynth);

    const ExportValidationIssue* errCheck = nullptr;
    for (const auto& i : rep.issues)
        if (i.severity == ExportValidationIssue::Severity::Error) errCheck = &i;
    REQUIRE(errCheck == nullptr);

    ExportRequest req;
    req.formats = {ExportFormat::Standalone, ExportFormat::VST3, ExportFormat::CLAP, ExportFormat::AU};
    const auto cmake = ManifestCodegen::renderCMakeLists(rep, req, false);
    REQUIRE(cmake.find("IS_MIDI_EFFECT           TRUE") != std::string::npos);
    REQUIRE(cmake.find("PRODUCES_MIDI_OUT        TRUE") != std::string::npos);
    REQUIRE(cmake.find("AU_MAIN_TYPE             kAudioUnitType_MIDIProcessor") != std::string::npos);
    REQUIRE(cmake.find("CLAP_FEATURES note-effect utility") != std::string::npos);

    PatchDocument dawDoc;
    const uint64_t osc = dawDoc.addNode(reg, "osc.basic", 100.0f, 100.0f, false);
    const uint64_t flt = dawDoc.addNode(reg, "flt.svf", 300.0f, 100.0f, false);
    const uint64_t out = dawDoc.addNode(reg, "core.audio_out", 500.0f, 100.0f, false);
    dawDoc.addCable(SignalType::Audio, osc, 0, flt, 0, false);
    dawDoc.addCable(SignalType::Audio, flt, 0, out, 0, false);

    auto addBoundKnob = [&](const char* label, uint64_t nid, const char* pid, int32_t slot) {
        SceneWidgetModel w;
        w.id = dawDoc.allocateId();
        w.kind = SceneWidgetKind::RotaryKnob;
        w.label = label;
        w.binding.widgetId = w.id;
        w.binding.label = label;
        w.binding.targetNodeId = nid;
        w.binding.targetParamName = pid;
        w.binding.exposedParamId = label;
        w.binding.minValue = 0.0f;
        w.binding.maxValue = 1.0f;
        w.binding.defaultValue = 0.5f;
        w.binding.dawSlotIndex = slot;
        dawDoc.addSceneWidget(std::move(w), false);
    };
    addBoundKnob("unexposed_a", osc, "level", -1);
    addBoundKnob("slot_one", flt, "resonance", 1);
    addBoundKnob("unexposed_b", flt, "cutoffHz", -1);
    addBoundKnob("slot_zero", out, "gain", 0);

    const auto dawRep = ExportValidator::validate(dawDoc);
    REQUIRE(dawRep.valid);
    REQUIRE(dawRep.exposedParameters.size() == 2);
    REQUIRE(dawRep.exposedParameters[0].exposedParamId == "slot_zero");
    REQUIRE(dawRep.exposedParameters[1].exposedParamId == "slot_one");
}

TEST_CASE("Phase 6E: Offscreen boutique skin render verification across 5 hero skins", "[phase6e][ui][render]")
{
    Phase6EJuceGuard juceGuard;
    static constexpr const char* kHeroSkins[5] = {
        "rhythm_808", "nacre_reverb", "radio_ambient", "orbits_planetary", "solstice_warm"
    };

    for (const char* pid : kHeroSkins) {
        INFO("Offscreen rendering showcase skin: " << pid);
        PlugitAudioProcessor proc;
        if (proc.registry().count() == 0)
            registerAllBuiltinNodes(proc.registry());
        {
            std::lock_guard<std::mutex> lock(proc.modelMutex());
            REQUIRE(proc.patchDocument().loadFactoryPreset(pid, proc.registry()));
        }
        proc.prepareToPlay(48000.0, 256);
        proc.recompileGraph();
        ScenePerformComponent comp(proc);
        comp.setSize(980, 560);
        comp.resized();

        juce::Image img(juce::Image::ARGB, 980, 560, true);
        {
            juce::Graphics g(img);
            comp.paint(g);
        }
        proc.releaseResources();

        juce::Colour first = img.getPixelAt(20, 20);
        bool sawVariance = false;
        for (int y = 40; y < 520; y += 24) {
            for (int x = 40; x < 940; x += 24) {
                if (img.getPixelAt(x, y) != first) {
                    sawVariance = true;
                    break;
                }
            }
            if (sawVariance) break;
        }
        REQUIRE(sawVariance);
    }
}

TEST_CASE("Phase 6E UI Closure: Welcome Create safe dismissal, Scene tab sync, Export & Welcome zero-overflow", "[phase6e][ui][closure]")
{
    Phase6EJuceGuard juceGuard;
    PlugitAudioProcessor proc;
    if (proc.registry().count() == 0)
        registerAllBuiltinNodes(proc.registry());

    // 1. StudioEditor + WelcomeModal "OPEN CREATE" dismissal without UAF crash
    auto ed = std::make_unique<plugit::editor::StudioEditor>(proc);
    ed->setSize(1280, 720);
    ed->resized();
    ed->showWelcomeModal();

    plugit::editor::WelcomeModalComponent* welcome = nullptr;
    for (int i = 0; i < ed->getNumChildComponents(); ++i) {
        if (auto* w = dynamic_cast<plugit::editor::WelcomeModalComponent*>(ed->getChildComponent(i))) {
            welcome = w;
            break;
        }
    }
    REQUIRE(welcome != nullptr);
    bool clickedCreate = false;
    for (int i = 0; i < welcome->getNumChildComponents(); ++i) {
        if (auto* b = dynamic_cast<juce::TextButton*>(welcome->getChildComponent(i))) {
            if (b->getButtonText() == "OPEN CREATE") {
                if (b->onClick) b->onClick(); // Previously crashed synchronously via welcomeOverlay_.reset()
                clickedCreate = true;
                break;
            }
        }
    }
    REQUIRE(clickedCreate);
    REQUIRE_FALSE(ed->hasBlockingModalOverlay());

    // 2. LeftRail sticky workspace view when browsing side drawers + explicit Patch button (id=10)
    for (int i = 0; i < ed->getNumChildComponents(); ++i) {
        if (auto* rail = dynamic_cast<plugit::editor::LeftRailComponent*>(ed->getChildComponent(i))) {
            rail->activateItemById(6, false); // Scene (mode 1)
            REQUIRE(ed->activeLeftDrawer() == plugit::editor::LeftRailComponent::ToolTab::None);
            REQUIRE(ed->workspaceModeIndex() == 1);
            rail->activateItemById(2, false); // Modules drawer stays sticky on Scene
            REQUIRE(ed->activeLeftDrawer() == plugit::editor::LeftRailComponent::ToolTab::Modules);
            REQUIRE(ed->workspaceModeIndex() == 1);
            rail->activateItemById(10, false); // Patch button switches back to Patch (mode 0)
            REQUIRE(ed->workspaceModeIndex() == 0);
            break;
        }
    }

    // 3. Zero child overlap & zero boundary overflow across Welcome, Export, SceneEdit, DatitIde
    auto verifyChildrenFitNoOverlap = [](juce::Component& root, const char* tag) {
        INFO("Component bounds check: " << tag);
        std::vector<juce::Rectangle<int>> visibleBoxes;
        for (int i = 0; i < root.getNumChildComponents(); ++i) {
            auto* c = root.getChildComponent(i);
            if (!c || !c->isVisible() || c->getBounds().isEmpty()) continue;
            if (dynamic_cast<juce::ScrollBar*>(c) != nullptr) continue;
            const auto r = c->getBounds();
            INFO("Child: " << c->getName().toStdString() << " rect=(" << r.getX() << "," << r.getY() << "," << r.getWidth() << "," << r.getHeight() << ")");
            REQUIRE(r.getX() >= 0);
            REQUIRE(r.getY() >= 0);
            REQUIRE(r.getRight() <= root.getWidth());
            REQUIRE(r.getBottom() <= root.getHeight());
            for (const auto& prev : visibleBoxes)
                REQUIRE_FALSE(r.intersects(prev));
            visibleBoxes.push_back(r);
        }
    };

    plugit::editor::StudioPreferences prefs;
    plugit::editor::WelcomeModalComponent wm(proc, prefs);
    plugit::editor::ExportDialogComponent ex(proc, &prefs);
    plugit::editor::SceneEditComponent se(proc);
    plugit::editor::DatitIdeComponent di(proc);

    for (const auto [w, h] : std::array<std::pair<int, int>, 3>{{{1024, 640}, {1280, 720}, {1920, 1080}}}) {
        wm.setSize(w, h); wm.resized(); verifyChildrenFitNoOverlap(wm, "WelcomeModal");
        ex.setSize(w, h); ex.resized(); verifyChildrenFitNoOverlap(ex, "ExportDialog");
        se.setSize(w, h); se.resized(); verifyChildrenFitNoOverlap(se, "SceneEdit");
        di.setSize(w, h); di.resized(); verifyChildrenFitNoOverlap(di, "DatitIde");
    }

    // 4. SceneEdit Row-2 toolbar bottom padding inside 78px header
    se.setBounds(0, 0, 1280, 720);
    se.resized();
    int toolbarChildCount = 0;
    for (int i = 0; i < se.getNumChildComponents(); ++i) {
        auto* c = se.getChildComponent(i);
        if (!c || !c->isVisible()) continue;
        const auto r = c->getBounds();
        if (r.getY() < 78) {
            ++toolbarChildCount;
            REQUIRE(r.getBottom() <= 70);
        }
    }
    REQUIRE(toolbarChildCount >= 5);

    // 5. GlassLight Scene Edit & Perform backdrop polarity parity (bright frosted surface)
    REQUIRE(std::string(plugit::runtime::SceneGpuRenderer::defaultShaderIdForSkin(
                plugit::model::SceneSkinPreset::GlassLight)) == "frost_crystal_glass");
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& sc = proc.patchDocument().scene();
        sc.skin = plugit::model::SceneSkinPreset::GlassLight;
        sc.shaderPresetId = "frost_crystal_glass";
        sc.backgroundColor = 0xffd9e5e9u;
        sc.accentColor = 0xff0d9488u;
    }
    juce::Image editBg(juce::Image::ARGB, 320, 200, true);
    {
        juce::Graphics eg(editBg);
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        plugit::core::VisualTelemetryFrame tele{};
        plugit::runtime::SceneGpuRenderer::paintSoftwareShaderBackdrop(
            eg, juce::Rectangle<float>(0.0f, 0.0f, 320.0f, 200.0f),
            proc.patchDocument().scene(), tele, 0.0f);
    }
    plugit::runtime::ScenePerformComponent perf(proc);
    perf.setBounds(0, 0, 320, 200);
    juce::Image perfImg(juce::Image::ARGB, 320, 200, true);
    {
        juce::Graphics pg(perfImg);
        perf.paint(pg);
    }
    const auto editPx = editBg.getPixelAt(160, 140);
    const auto perfPx = perfImg.getPixelAt(160, 140);
    REQUIRE(editPx.getBrightness() > 0.70f);
    REQUIRE(perfPx.getBrightness() > 0.70f);

    // 6. Pure MIDI FX (isMidiEffect == true) negotiates 0-channel disabled audio bus layout cleanly for AU/VST3
    {
        plugit::runtime::RuntimeConfig mCfg{};
        mCfg.isSynth = false;
        mCfg.isMidiEffect = true;
        mCfg.acceptsMidi = true;
        mCfg.producesMidi = true;
        plugit::runtime::PlugitAudioProcessor midiProc(mCfg);
        juce::AudioProcessor::BusesLayout zeroLayout;
        zeroLayout.inputBuses.add(juce::AudioChannelSet::disabled());
        zeroLayout.outputBuses.add(juce::AudioChannelSet::disabled());
        REQUIRE(midiProc.isBusesLayoutSupported(zeroLayout));
    }
}
