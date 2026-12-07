#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "AllocGuard.h"
#include "plugit/editor/GraphDoctorDialog.h"
#include "plugit/editor/RackModulePresetSelector.h"
#include "plugit/model/GraphDoctor6B.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <juce_events/juce_events.h>
#include <array>
#include <cmath>
#include <vector>

using namespace plugit::core;
using namespace plugit::editor;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::runtime;

namespace {
struct RuntimeStressJuceGuard {
    std::unique_ptr<juce::ScopedJuceInitialiser_GUI> init;
    RuntimeStressJuceGuard()
    {
        if (juce::MessageManager::getInstanceWithoutCreating() == nullptr)
            init = std::make_unique<juce::ScopedJuceInitialiser_GUI>();
    }
};
} // namespace

TEST_CASE("Phase 6B Runtime Audio Stress: Showcase Presets across 44.1k/48k/96k & Jagged Block Sizes", "[phase6b][runtime][stress]")
{
    RuntimeStressJuceGuard juceGuard;
    static constexpr const char* kPresets[] = {
        "poly_convolver_studio",
        "parallel_shimmer_pad",
        "wireless_bus_dub_rack",
        "eurorack_19param_studio",
        "karplus_acoustic_harp",
        "drawbar_organ_rotary",
        "solina_bbd_strings"
    };
    static constexpr double kRates[] = {44100.0, 48000.0, 96000.0};
    static constexpr int kBlockSizes[] = {1, 3, 17, 63, 64, 127, 256};

    for (const char* pid : kPresets) {
        PlugitAudioProcessor proc;
        registerAllBuiltinNodes(proc.registry());
        REQUIRE(proc.patchDocument().loadFactoryPreset(pid, proc.registry()));
        proc.recompileGraph();

        for (double sr : kRates) {
            proc.prepareToPlay(sr, 256);

            // Modulate first few Studio 128-slot parameters
            const auto& params = proc.getParameters();
            if (!params.isEmpty())
                params[0]->setValueNotifyingHost(0.72f);

            for (int bs : kBlockSizes) {
                juce::AudioBuffer<float> audio(2, bs);
                audio.clear();
                for (int i = 0; i < bs; ++i) {
                    const float s = 0.2f * std::sin(static_cast<float>(i) * 0.11f);
                    audio.setSample(0, i, s);
                    audio.setSample(1, i, -s);
                }

                juce::MidiBuffer midi;
                if (bs >= 1) {
                    midi.addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<juce::uint8>(100)), 0);
                    if (bs >= 16)
                        midi.addEvent(juce::MidiMessage::noteOn(1, 64, static_cast<juce::uint8>(96)), 8);
                }

                proc.processBlock(audio, midi);
                for (int ch = 0; ch < 2; ++ch) {
                    const float* r = audio.getReadPointer(ch);
                    for (int i = 0; i < bs; ++i) {
                        INFO("Preset=" << pid << " sr=" << sr << " bs=" << bs);
                        REQUIRE(std::isfinite(r[i]));
                    }
                }
            }
        }

        // Binary state chunk save & reload round-trip
        juce::MemoryBlock stateBlock;
        proc.getStateInformation(stateBlock);
        REQUIRE(stateBlock.getSize() > 16);

        PlugitAudioProcessor restored;
        registerAllBuiltinNodes(restored.registry());
        restored.prepareToPlay(48000.0, 64);
        restored.setStateInformation(stateBlock.getData(), static_cast<int>(stateBlock.getSize()));
        REQUIRE(restored.patchDocument().meta().name == proc.patchDocument().meta().name);

        juce::AudioBuffer<float> buf(2, 64);
        buf.clear();
        juce::MidiBuffer emptyMidi;
        restored.processBlock(buf, emptyMidi);
        for (int i = 0; i < 64; ++i) {
            REQUIRE(std::isfinite(buf.getSample(0, i)));
            REQUIRE(std::isfinite(buf.getSample(1, i)));
        }
        restored.releaseResources();
        proc.releaseResources();
    }
}

TEST_CASE("Phase 6B Editor Dialog: GraphDoctorDialog renders diagnostics, filters, jumps & executes Auto-Fix", "[phase6b][editor][doctor]")
{
    RuntimeStressJuceGuard juceGuard;
    PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 64);

    uint64_t jumpedNode = 0;
    bool fixedCallbackFired = false;

    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        doc.clear(false);
        const uint64_t oscId = doc.addNode(proc.registry(), "osc.basic", 100, 100, false);
        doc.setNodeParam(oscId, "freqHz", 99999.0f, false); // Intentional out-of-range
    }
    proc.recompileGraph();

    GraphDoctorDialog dlg(proc);
    dlg.onJumpToNode = [&](uint64_t nid) { jumpedNode = nid; };
    dlg.onPatchFixed = [&]() { fixedCallbackFired = true; };
    dlg.setSize(720, 480);
    dlg.resized();
    REQUIRE_FALSE(dlg.report().healthy);
    REQUIRE(dlg.report().errorCount >= 1);

    // Exercise filter toggles & paint cleanly offscreen
    dlg.setShowInfoIssues(false);
    dlg.setShowWarnings(false);
    dlg.setShowWarnings(true);
    dlg.setShowInfoIssues(true);

    juce::Image img(juce::Image::ARGB, 720, 480, true);
    {
        juce::Graphics g(img);
        dlg.paint(g);
    }

    // Auto-fix all fixable issues inside UI dialog & re-paint clean healthy banner
    dlg.applyAutoFixesAndRefresh();
    REQUIRE(fixedCallbackFired);
    REQUIRE(dlg.report().errorCount == 0);
    {
        juce::Graphics g(img);
        dlg.paint(g);
    }
    proc.releaseResources();
}

TEST_CASE("Phase 6B Editor Panel: RackModulePresetSelector filters 30 specs & saves/loads .plugmprst presets", "[phase6b][editor][selector]")
{
    RuntimeStressJuceGuard juceGuard;
    PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 64);

    uint64_t modId = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        modId = proc.patchDocument().addNode(proc.registry(), "fx.fdn_reverb", 200, 200, false);
        proc.patchDocument().setNodeParam(modId, "mix", 0.44f, false);
    }
    REQUIRE(modId != 0);

    const auto tmpRoot = std::filesystem::temp_directory_path() / "plugit_selector_presets_qa";
    std::error_code ec;
    std::filesystem::remove_all(tmpRoot, ec);

    RackModulePresetSelector sel(proc, tmpRoot);
    sel.setSize(680, 440);
    sel.resized();
    REQUIRE(sel.filteredSpecs().size() >= 64);
    const size_t totalSpecs = sel.filteredSpecs().size();

    sel.setSearchText("convolver");
    REQUIRE_FALSE(sel.filteredSpecs().empty());
    REQUIRE(sel.filteredSpecs().size() < totalSpecs);

    sel.setSearchText("");
    sel.setCategoryFilter("Poly Synths");
    REQUIRE(sel.filteredSpecs().size() >= 3);
    sel.setCategoryFilter("All");
    REQUIRE(sel.filteredSpecs().size() == totalSpecs);

    std::string insertedSpec;
    sel.onInsertFactoryModule = [&](const std::string& sid) { insertedSpec = sid; };
    sel.mouseUp(juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(),
                                 juce::Point<float>(60.0f, 100.0f), juce::ModifierKeys(), 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                 &sel, &sel, juce::Time::getCurrentTime(),
                                 juce::Point<float>(60.0f, 100.0f), juce::Time::getCurrentTime(), 2, false));
    REQUIRE_FALSE(insertedSpec.empty());

    std::string err;
    REQUIRE(sel.saveActiveNodeAsModulePreset(modId, "LushHallQA", &err));

    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        proc.patchDocument().setNodeParam(modId, "mix", 0.12f, false);
    }

    const auto presetPath = ModulePackager::resolveModulePresetPath(tmpRoot, false, "FDN Concert Reverb", "LushHallQA");
    REQUIRE(std::filesystem::exists(presetPath));
    REQUIRE(sel.loadPresetPathToNode(modId, presetPath, &err));

    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        REQUIRE(proc.patchDocument().findNode(modId)->params.at("mix") == Catch::Approx(0.44f).margin(0.01f));
    }

    juce::Image img(juce::Image::ARGB, 680, 440, true);
    {
        juce::Graphics g(img);
        sel.paint(g);
    }

    std::filesystem::remove_all(tmpRoot, ec);
    proc.releaseResources();
}

TEST_CASE("Phase 6B Runtime Stress: PDC Latency, Visual Telemetry, Multi-Bus Routing & Dialog Jump-to-Node", "[phase6b][runtime][telemetry]")
{
    RuntimeStressJuceGuard juceGuard;
    PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());
    proc.prepareToPlay(48000.0, 64);

    // Build patch with zero-delay parallel paths + spectral/convolver latency + global/local buses
    uint64_t busSendId = 0, busRecvId = 0, convId = 0, outId = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        doc.clear(false);
        const uint64_t oscId = doc.addNode(proc.registry(), "osc.basic", 60, 120, false);
        busSendId = doc.addNode(proc.registry(), "bus.send_audio", 240, 120, false);
        busRecvId = doc.addNode(proc.registry(), "bus.recv_audio", 240, 260, false);
        convId = doc.addNode(proc.registry(), "fx.convolver", 440, 180, false);
        outId = doc.addNode(proc.registry(), "core.audio_out", 660, 180, false);

        doc.setNodeParam(busSendId, "channel", 3.0f, false);
        doc.setNodeParam(busRecvId, "channel", 3.0f, false);
        doc.addCable(SignalType::Audio, oscId, 0, busSendId, 0, false);
        doc.addCable(SignalType::Audio, busRecvId, 0, convId, 0, false);
        doc.addCable(SignalType::Audio, busRecvId, 0, convId, 1, false);
        doc.addCable(SignalType::Audio, convId, 0, outId, 0, false);
        doc.addCable(SignalType::Audio, convId, 1, outId, 1, false);
    }
    proc.recompileGraph();

    const auto docRep = GraphDoctor6B::analyze(proc.patchDocument(), proc.registry());
    REQUIRE(docRep.errorCount == 0);
    REQUIRE(docRep.busPairings.size() == 1);
    REQUIRE(docRep.busPairings[0].senderCount == 1);
    REQUIRE(docRep.busPairings[0].receiverCount == 1);

    juce::AudioBuffer<float> buf(2, 64);
    juce::MidiBuffer midi;
    for (int blk = 0; blk < 16; ++blk) {
        buf.clear();
        proc.processBlock(buf, midi);
        for (int s = 0; s < 64; ++s) {
            REQUIRE(std::isfinite(buf.getSample(0, s)));
            REQUIRE(std::isfinite(buf.getSample(1, s)));
        }
    }

    VisualTelemetryFrame frame{};
    proc.readVisualTelemetry(frame);
    REQUIRE(std::isfinite(frame.peakL));
    REQUIRE(std::isfinite(frame.peakR));
    REQUIRE(std::isfinite(proc.audioCpuPercent()));

    // Verify GraphDoctorDialog click-to-jump fires onJumpToNode for a diagnostic node row
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        if (auto* cn = proc.patchDocument().findNode(convId))
            cn->params["mix"] = 99.0f; // trigger PARAM_OUT_OF_RANGE on convId
    }
    GraphDoctorDialog dlg(proc);
    uint64_t clickedId = 0;
    dlg.onJumpToNode = [&](uint64_t nid) { clickedId = nid; };
    dlg.setSize(720, 480);
    dlg.resized();
    dlg.refreshReport();
    REQUIRE_FALSE(dlg.report().issues.empty());
    dlg.mouseUp(juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(),
                                 juce::Point<float>(80.0f, 100.0f), juce::ModifierKeys(), 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                 &dlg, &dlg, juce::Time::getCurrentTime(),
                                 juce::Point<float>(80.0f, 100.0f), juce::Time::getCurrentTime(), 1, false));
    REQUIRE(clickedId == convId);

    proc.releaseResources();
}
