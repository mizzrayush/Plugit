#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "AllocGuard.h"
#include "plugit/core/dsp/SpectralResynthesis6B.h"
#include "plugit/model/PatchDiffEngine6B.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include <array>
#include <cmath>

using namespace plugit::core;
using namespace plugit::core::dsp;
using namespace plugit::model;
using namespace plugit::nodes;

TEST_CASE("Phase 6B PatchDiffEngine6B: detects added/removed nodes, params, cables & identical self-diff", "[phase6b][diff]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument a, b;
    REQUIRE(a.loadFactoryPreset("poly_convolver_studio", reg));
    REQUIRE(b.loadFactoryPreset("poly_convolver_studio", reg));

    const auto selfDiff = PatchDiffEngine6B::diff(a, b);
    REQUIRE(selfDiff.identical);
    REQUIRE(selfDiff.addedNodes.empty());
    REQUIRE(selfDiff.removedNodes.empty());
    REQUIRE(selfDiff.paramChanges.empty());

    // Mutate B: modify a parameter, add a bus sender, add a cable
    const uint64_t busId = b.addNode(reg, "bus.send_audio", 900.0f, 300.0f, false);
    REQUIRE(busId != 0);
    if (!b.nodes().empty()) {
        b.setNodeParam(b.nodes().front().id, "gain", 0.42f, false);
    }

    const auto diffMod = PatchDiffEngine6B::diff(a, b);
    REQUIRE_FALSE(diffMod.identical);
    REQUIRE(diffMod.addedNodes.size() == 1);
    REQUIRE(diffMod.addedNodes[0].typeId == "bus.send_audio");
    REQUIRE(diffMod.busNodesDelta == 1);
    REQUIRE(diffMod.toJson().contains("addedNodes"));
    REQUIRE(diffMod.formatSummary().find("CHANGED") != std::string::npos);

    // Cross-preset diff
    PatchDocument harp;
    REQUIRE(harp.loadFactoryPreset("karplus_acoustic_harp", reg));
    const auto cross = PatchDiffEngine6B::diff(a, harp);
    REQUIRE_FALSE(cross.identical);
    REQUIRE_FALSE(cross.removedNodes.empty());
    REQUIRE_FALSE(cross.addedCables.empty());
    REQUIRE_FALSE(cross.removedCables.empty());

    const auto jsonCross = cross.toJson();
    REQUIRE(jsonCross["identical"] == false);
    REQUIRE(jsonCross["addedCables"].is_array());
    REQUIRE(jsonCross["removedCables"].is_array());

    // Scene widget delta & parameter removal diff
    PatchDocument c;
    REQUIRE(c.loadFactoryPreset("karplus_acoustic_harp", reg));
    const size_t baseWidgets = harp.scene().widgets.size();
    SceneWidgetModel extraW;
    extraW.id = c.allocateId();
    extraW.kind = SceneWidgetKind::ToggleButton;
    extraW.label = "Extra Switch";
    c.addSceneWidget(std::move(extraW), false);
    const auto widgetDiff = PatchDiffEngine6B::diff(harp, c);
    REQUIRE_FALSE(widgetDiff.identical);
    REQUIRE(widgetDiff.sceneWidgetsBefore == baseWidgets);
    REQUIRE(widgetDiff.sceneWidgetsAfter == baseWidgets + 1);

    // Cable addition diff on same patch
    PatchDocument d;
    const uint64_t o1 = d.addNode(reg, "osc.basic", 100, 100, false);
    const uint64_t out1 = d.addNode(reg, "core.audio_out", 300, 100, false);
    PatchDocument dAfter;
    REQUIRE(dAfter.fromJson(d.toJson(), reg));
    dAfter.addCable(SignalType::Audio, o1, 0, out1, 0, false);
    const auto cabDiff = PatchDiffEngine6B::diff(d, dAfter);
    REQUIRE_FALSE(cabDiff.identical);
    REQUIRE(cabDiff.addedCables.size() == 1);
    REQUIRE(cabDiff.removedCables.empty());
}

TEST_CASE("Phase 6B SpectralResynthesis6B: VocoderEnvelopeBank16, AdditiveHarmonicTable64 & PolyrhythmClockEngine8 zero-alloc", "[phase6b][dsp][resynthesis]")
{
    VocoderEnvelopeBank16 voc;
    voc.prepare(48000.0);
    double vocEnergy = 0.0;
    for (int i = 0; i < 1024; ++i) {
        const float mod = 0.5f * std::sin(kTwoPi * 440.0f * static_cast<float>(i) / 48000.0f);
        const float car = (i % 100 < 50) ? 0.5f : -0.5f;
        plugit::testing::ScopedNoAllocs guard;
        const float out = voc.processSample(mod, car, 4.0f, 35.0f, 1.5f, 0.25f);
        REQUIRE(guard.count() == 0);
        REQUIRE(std::isfinite(out));
        vocEnergy += out * out;
    }
    REQUIRE(vocEnergy > 0.1);
    // Mid-band around 440 Hz (band 4) should exceed extreme sub/air bands
    REQUIRE(voc.bandLevel(4) > voc.bandLevel(15));

    AdditiveHarmonicTable64 add;
    add.prepare(48000.0);
    double addBright = 0.0, addDark = 0.0;
    for (int i = 0; i < 1024; ++i) {
        plugit::testing::ScopedNoAllocs guard;
        const float out = add.processSample(220.0f, 0.0f, 0.35f, 0.002f, 0.0f);
        REQUIRE(guard.count() == 0);
        REQUIRE(std::isfinite(out));
        addBright += out * out;
    }
    add.reset();
    for (int i = 0; i < 1024; ++i) {
        const float out = add.processSample(220.0f, -12.0f, -0.5f, 0.0f, 2.0f);
        REQUIRE(std::isfinite(out));
        addDark += out * out;
    }
    REQUIRE(addBright > 1.0);
    REQUIRE(addDark > 0.2);

    // Nyquist ceiling check on ultra-high fundamental
    for (int i = 0; i < 64; ++i) {
        REQUIRE(std::isfinite(add.processSample(11000.0f, 3.0f, 0.0f, 0.01f, 0.0f)));
    }

    PolyrhythmClockEngine8 clk;
    clk.prepare(48000.0);
    clk.setTrack(0, {16, 4, 0, 0.0f, 1.0f});
    clk.setTrack(1, {7, 3, 1, 0.15f, 1.0f});
    clk.setTrack(2, {5, 2, 0, 0.25f, 1.0f});
    clk.setTrack(3, {8, 8, 0, 0.0f, 0.0f}); // 0 probability -> never triggers
    std::array<int, 8> hitCounts{};
    for (int i = 0; i < 48000; ++i) {
        plugit::testing::ScopedNoAllocs guard;
        const uint8_t mask = clk.stepSample(120.0);
        REQUIRE(guard.count() == 0);
        for (int t = 0; t < 8; ++t) {
            if (mask & (1u << t)) ++hitCounts[static_cast<size_t>(t)];
        }
    }
    REQUIRE(hitCounts[0] == 2); // 120 BPM = 8 16ths/s -> 4 pulses in 16 steps = 2 hits/sec
    REQUIRE(hitCounts[1] >= 3);
    REQUIRE(hitCounts[2] >= 2);
    REQUIRE(hitCounts[3] == 0);
}
