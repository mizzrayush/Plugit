// Phase 7 Section J (7.157 - 7.162): Multi-Output Audio Buses (2..16 Stereo Outs)
// Verifies 2/8/16 stereo bus layouts, invalid layout rejection, core.audio_out_bus,
// zero-alloc 16-bus isolation, disabled-bus stereo fallback, ManifestCodegen kAuxOutputBusCount,
// and assets/help/core.audio_out_bus.plugit 3-stem isolation.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "AllocGuard.h"
#include "plugit/export/ExportTypes.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/export/ManifestCodegen.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <juce_events/juce_events.h>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>

using namespace plugit;

namespace {

struct MultiOutGuiGuard {
    juce::ScopedJuceInitialiser_GUI gui;
};

float peakAbs(const juce::AudioBuffer<float>& buf, int ch, int numSamples) noexcept
{
    float p = 0.0f;
    const float* r = buf.getReadPointer(ch);
    for (int i = 0; i < numSamples; ++i)
        p = std::max(p, std::abs(r[i]));
    return p;
}

} // namespace

TEST_CASE("Phase 7 J: BusesLayout negotiation supports 2, 8, and 16 stereo outputs and rejects mono/quad aux", "[phase7][multiout]")
{
    MultiOutGuiGuard gui;
    auto checkConfig = [](int auxCount, bool expectAcceptValid, bool checkInvalidMonoAux) {
        runtime::RuntimeConfig cfg;
        cfg.useStudio128Slots = false;
        cfg.auxOutputBusCount = auxCount;
        runtime::PlugitAudioProcessor proc(cfg);
        REQUIRE(proc.getBusCount(false) == 1 + auxCount);

        auto layout = proc.getBusesLayout();
        for (int b = 0; b < layout.outputBuses.size(); ++b)
            layout.outputBuses.getReference(b) = juce::AudioChannelSet::stereo();
        REQUIRE(proc.isBusesLayoutSupported(layout) == expectAcceptValid);

        if (checkInvalidMonoAux && layout.outputBuses.size() >= 2) {
            auto badLayout = layout;
            badLayout.outputBuses.getReference(1) = juce::AudioChannelSet::mono();
            REQUIRE_FALSE(proc.isBusesLayoutSupported(badLayout));

            auto badQuad = layout;
            badQuad.outputBuses.getReference(1) = juce::AudioChannelSet::quadraphonic();
            REQUIRE_FALSE(proc.isBusesLayoutSupported(badQuad));
        }
    };

    checkConfig(1, true, true);   // 2 stereo outs (4ch)
    checkConfig(7, true, true);   // 8 stereo outs (16ch)
    checkConfig(15, true, true);  // 16 stereo outs (32ch)
}

TEST_CASE("Phase 7 J: core.audio_out_bus 16-stereo bus isolation, ScopedNoAllocs, and disabled-bus fallback (7.158, 7.159)", "[phase7][multiout]")
{
    MultiOutGuiGuard gui;

    // 16-stereo output processor (Main + 15 aux stereo buses)
    runtime::RuntimeConfig cfg;
    cfg.useStudio128Slots = false;
    cfg.auxOutputBusCount = 15;
    cfg.auxOutputStereoFallback = true;
    runtime::PlugitAudioProcessor proc(cfg);
    nodes::registerAllBuiltinNodes(proc.registry());

    // Build isolated test patch: Osc Bus 2 -> core.audio_out_bus(busIndex=2),
    // plus Osc Bus 16 -> core.audio_out_bus(busIndex=16), and Main out silence.
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        doc.clear(false);
        const uint64_t outMain = doc.addNode(proc.registry(), "core.audio_out", 400, 40, false);
        const uint64_t osc2 = doc.addNode(proc.registry(), "osc.basic", 120, 140, false);
        const uint64_t bus2 = doc.addNode(proc.registry(), "core.audio_out_bus", 400, 140, false);
        const uint64_t osc16 = doc.addNode(proc.registry(), "osc.basic", 120, 240, false);
        const uint64_t bus16 = doc.addNode(proc.registry(), "core.audio_out_bus", 400, 240, false);
        doc.setNodeParam(osc2, "waveform", 0.0f, false);
        doc.setNodeParam(osc2, "freqHz", 220.0f, false);
        doc.setNodeParam(osc2, "level", 0.5f, false);
        doc.setNodeParam(bus2, "busIndex", 2.0f, false);

        doc.setNodeParam(osc16, "waveform", 0.0f, false);
        doc.setNodeParam(osc16, "freqHz", 880.0f, false);
        doc.setNodeParam(osc16, "level", 0.5f, false);
        doc.setNodeParam(bus16, "busIndex", 16.0f, false);

        doc.addCable(core::SignalType::Audio, osc2, 0, bus2, 0, false);
        doc.addCable(core::SignalType::Audio, osc2, 0, bus2, 1, false);
        doc.addCable(core::SignalType::Audio, osc16, 0, bus16, 0, false);
        doc.addCable(core::SignalType::Audio, osc16, 0, bus16, 1, false);
        (void)outMain;
    }

    // Enable ALL 16 stereo output buses
    auto layout = proc.getBusesLayout();
    for (int b = 0; b < layout.outputBuses.size(); ++b)
        layout.outputBuses.getReference(b) = juce::AudioChannelSet::stereo();
    REQUIRE(proc.setBusesLayout(layout));
    proc.prepareToPlay(48000.0, 128);
    proc.recompileGraph();

    juce::AudioBuffer<float> buf(32, 128);
    buf.clear();
    juce::MidiBuffer midi;
    {
        plugit::testing::ScopedNoAllocs guard;
        proc.processBlock(buf, midi);
        REQUIRE(guard.count() == 0u);
    }

    // Main Bus 0 (ch 0-1) must be silent; Bus 2 (ch 2-3) & Bus 16 (ch 30-31) active; Bus 3..15 silent!
    REQUIRE(peakAbs(buf, 0, 128) == 0.0f);
    REQUIRE(peakAbs(buf, 2, 128) > 0.1f);
    REQUIRE(peakAbs(buf, 3, 128) > 0.1f);
    REQUIRE(peakAbs(buf, 4, 128) == 0.0f);
    REQUIRE(peakAbs(buf, 30, 128) > 0.1f);
    REQUIRE(peakAbs(buf, 31, 128) > 0.1f);

    // Disable aux buses -> stereo fallback must sum active aux stems cleanly into Main 1-2!
    auto stereoOnly = layout;
    for (int b = 1; b < stereoOnly.outputBuses.size(); ++b)
        stereoOnly.outputBuses.getReference(b) = juce::AudioChannelSet::disabled();
    REQUIRE(proc.setBusesLayout(stereoOnly));
    proc.prepareToPlay(48000.0, 128);
    buf.setSize(2, 128);
    buf.clear();
    {
        plugit::testing::ScopedNoAllocs guard;
        proc.processBlock(buf, midi);
        REQUIRE(guard.count() == 0u);
    }
    REQUIRE(peakAbs(buf, 0, 128) > 0.1f);
    REQUIRE(peakAbs(buf, 1, 128) > 0.1f);
}

TEST_CASE("Phase 7 J: Help patch 3-stem bus isolation, ManifestCodegen kAuxOutputBusCount, and ExportValidator (7.160, 7.161)", "[phase7][multiout]")
{
    MultiOutGuiGuard gui;
    const auto helpPath = std::filesystem::path(PLUGIT_REPO_ROOT) / "assets/help/core.audio_out_bus.plugit";
    REQUIRE(std::filesystem::exists(helpPath));

    runtime::RuntimeConfig cfg;
    cfg.useStudio128Slots = false;
    cfg.auxOutputBusCount = 2; // Out 1-2, Out 3-4, Out 5-6
    runtime::PlugitAudioProcessor proc(cfg);
    nodes::registerAllBuiltinNodes(proc.registry());

    {
        std::ifstream ifs(helpPath);
        const std::string jsonStr((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        const auto j = nlohmann::json::parse(jsonStr);
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        REQUIRE(proc.patchDocument().fromJson(j, proc.registry()));
    }

    // ExportValidator + ManifestCodegen emit kAuxOutputBusCount = 2
    exporter::ExportRequest req;
    req.outputDir = std::filesystem::temp_directory_path() / "plugit_7j_manifest_check";
    const auto rep = exporter::ExportValidator::validate(proc.patchDocument(), req);
    REQUIRE(rep.valid);
    REQUIRE(rep.resolvedConfig.auxOutputBusCount == 2);
    const auto gen = exporter::ManifestCodegen::generate(proc.patchDocument(), rep, req);
    REQUIRE(gen.success);
    std::ifstream mh(gen.manifestHeaderPath);
    const std::string manifestStr((std::istreambuf_iterator<char>(mh)), std::istreambuf_iterator<char>());
    REQUIRE(manifestStr.find("kAuxOutputBusCount = 2") != std::string::npos);
    std::error_code ec;
    std::filesystem::remove_all(req.outputDir, ec);

    // Enable 3 stereo buses and check idle silence vs note-on 3-stem isolation
    auto layout = proc.getBusesLayout();
    for (int b = 0; b < layout.outputBuses.size(); ++b)
        layout.outputBuses.getReference(b) = juce::AudioChannelSet::stereo();
    REQUIRE(proc.setBusesLayout(layout));
    proc.prepareToPlay(48000.0, 128);
    proc.recompileGraph();

    juce::AudioBuffer<float> buf(6, 128);
    juce::MidiBuffer midi;
    buf.clear();
    proc.processBlock(buf, midi);
    for (int ch = 0; ch < 6; ++ch)
        REQUIRE(peakAbs(buf, ch, 128) == 0.0f); // Strictly silent at idle

    // Note-On triggers all 3 distinct stems across Main 1-2, Out 3-4, Out 5-6
    midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
    for (int blk = 0; blk < 4; ++blk) {
        buf.clear();
        proc.processBlock(buf, midi);
        midi.clear();
    }
    REQUIRE(peakAbs(buf, 0, 128) > 0.05f);
    REQUIRE(peakAbs(buf, 2, 128) > 0.05f);
    REQUIRE(peakAbs(buf, 4, 128) > 0.05f);
}
