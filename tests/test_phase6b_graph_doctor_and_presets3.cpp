#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "AllocGuard.h"
#include "plugit/core/BusBank.h"
#include "plugit/core/dsp/AcousticModeling6B.h"
#include "plugit/core/dsp/ModulationKernels6B.h"
#include "plugit/model/GraphDoctor6B.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include <array>
#include <cmath>
#include <string>

using namespace plugit::core;
using namespace plugit::core::dsp;
using namespace plugit::model;
using namespace plugit::nodes;

TEST_CASE("Phase 6B Part 3: All 8 new showcase presets load, serialize deterministically, compile & run zero-alloc", "[phase6b][presets][part3]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    static constexpr const char* kPart3Ids[] = {
        "karplus_acoustic_harp",
        "dx4_fm_bell_chorus",
        "modal_marimba_fdn",
        "hilbert_barberpole_fx",
        "turing_poly_markov",
        "ms20_diode_acid303",
        "drawbar_organ_rotary",
        "solina_bbd_strings"
    };

    const auto allPresets = PatchDocument::factoryPresets();
    REQUIRE(allPresets.size() >= 31);

    BusBank bank;
    bank.reset();

    for (const char* pid : kPart3Ids) {
        PatchDocument doc;
        INFO("Preset=" << pid);
        REQUIRE(doc.loadFactoryPreset(pid, reg));
        REQUIRE_FALSE(doc.nodes().empty());
        REQUIRE_FALSE(doc.cables().empty());

        const auto doctorRep = GraphDoctor6B::analyze(doc, reg);
        REQUIRE(doctorRep.errorCount == 0);
        REQUIRE(doctorRep.healthy);

        const auto json1 = doc.toJson();
        PatchDocument reloaded;
        std::string err;
        REQUIRE(reloaded.fromJson(json1, reg, &err));
        REQUIRE(reloaded.toJson() == json1);

        auto res = reloaded.compile(48000.0, kSubBlockSize, reg);
        REQUIRE(res.success);
        REQUIRE(res.tape != nullptr);

        std::array<float, kSubBlockSize> inL{}, inR{}, outL{}, outR{};
        for (size_t i = 0; i < kSubBlockSize; ++i) {
            inL[i] = 0.25f * std::sin(static_cast<float>(i) * 0.14f);
            inR[i] = 0.25f * std::cos(static_cast<float>(i) * 0.14f);
        }
        const MidiEvent noteOn[] = {{0x90, 60, 110, 0}, {0x90, 67, 105, 8}};

        for (int blk = 0; blk < 16; ++blk) {
            bank.beginSubBlock();
            ProcessContext ctx{};
            ctx.sampleRate = 48000.0;
            ctx.numSamples = kSubBlockSize;
            ctx.isPlaying = true;
            ctx.bpm = 122.0;
            ctx.hostAudioInLeft = inL.data();
            ctx.hostAudioInRight = inR.data();
            ctx.hostAudioOutLeft = outL.data();
            ctx.hostAudioOutRight = outR.data();
            ctx.globalBusBank = &bank;
            ctx.localBusBank = &bank;
            if (blk == 0) ctx.hostMidiIn = noteOn;

            plugit::testing::ScopedNoAllocs guard;
            res.tape->executeSubBlock(ctx);
            REQUIRE(guard.count() == 0);

            for (size_t s = 0; s < kSubBlockSize; ++s) {
                REQUIRE(std::isfinite(outL[s]));
                REQUIRE(std::isfinite(outR[s]));
            }
        }
    }
}

TEST_CASE("Phase 6B GraphDoctor6B: detects errors, duplicate cables, unmatched buses, param bounds & auto-fixes", "[phase6b][doctor]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    PatchDocument doc;
    const uint64_t oscId = doc.addNode(reg, "osc.basic", 100.0f, 120.0f, true);
    const uint64_t polyId = doc.addNode(reg, "mod.poly_module", 280.0f, 120.0f, true);
    const uint64_t rcvId = doc.addNode(reg, "bus.recv_cv", 100.0f, 300.0f, true);
    const uint64_t fltId = doc.addNode(reg, "flt.diode_ladder", 460.0f, 120.0f, true);

    // Deliberate issues:
    // 1. Missing core.audio_out
    // 2. Duplicate cable osc -> flt
    doc.addCable(SignalType::Audio, oscId, 0, fltId, 0, true);
    doc.addCable(SignalType::Audio, oscId, 0, fltId, 0, true);
    // Force duplicate directly (if addCable dedupes, also test direct duplicate model cable)
    if (doc.cables().size() == 1) {
        auto j = doc.toJson();
        j["graph"]["cables"].push_back(j["graph"]["cables"][0]);
        j["graph"]["cables"].back()["id"] = 9999;
        REQUIRE(doc.fromJson(j, reg));
    }
    // 3. Out-of-range parameter (simulating corrupted/hand-edited .plugit JSON) & high CPU poly config
    if (auto* fltNode = doc.findNode(fltId))
        fltNode->params["cutoffHz"] = 99000.0f;
    doc.setNodeParam(polyId, "voices", 24.0f, false);
    doc.setNodeParam(polyId, "oversample", 2.0f, false); // 4x
    // 4. Unmatched bus.recv_cv on channel 5
    doc.setNodeParam(rcvId, "channel", 5.0f, false);

    const auto rep = GraphDoctor6B::analyze(doc, reg);
    REQUIRE_FALSE(rep.healthy);
    REQUIRE(rep.errorCount >= 1);
    REQUIRE(rep.warningCount >= 3);
    REQUIRE(rep.fixableCount >= 3);
    REQUIRE(rep.maxOversampleFactor == 4);
    REQUIRE(rep.busPairings.size() == 1);

    auto hasCode = [&](const std::string& code) {
        for (const auto& i : rep.issues) {
            if (i.code == code) return true;
        }
        return false;
    };
    REQUIRE(hasCode("MISSING_AUDIO_OUT"));
    REQUIRE(hasCode("DUPLICATE_CABLE"));
    REQUIRE(hasCode("PARAM_OUT_OF_RANGE"));
    REQUIRE(hasCode("HIGH_CONTAINER_CPU"));
    REQUIRE(hasCode("UNMATCHED_BUS_RECV"));

    const std::string text = rep.formatTextReport();
    REQUIRE(text.find("MISSING_AUDIO_OUT") != std::string::npos);

    // Apply Auto-Fix
    const auto fx = GraphDoctor6B::applyAutoFixes(doc, reg, true);
    REQUIRE(fx.modified);
    REQUIRE(fx.duplicateCablesRemoved == 1);
    REQUIRE(fx.paramsClamped >= 1);
    REQUIRE(fx.audioOutWired == 1);

    const auto repAfter = GraphDoctor6B::analyze(doc, reg);
    REQUIRE(repAfter.errorCount == 0);
    auto hasCodeAfter = [&](const std::string& code) {
        for (const auto& i : repAfter.issues) {
            if (i.code == code) return true;
        }
        return false;
    };
    REQUIRE_FALSE(hasCodeAfter("MISSING_AUDIO_OUT"));
    REQUIRE_FALSE(hasCodeAfter("DUPLICATE_CABLE"));
    REQUIRE_FALSE(hasCodeAfter("PARAM_OUT_OF_RANGE"));

    // Compile after auto-fix
    const auto cr = doc.compile(48000.0, kSubBlockSize, reg);
    REQUIRE(cr.success);

    // Additional GraphDoctor6B checks: UNUSED_BUS_SEND, FLOATING_NODE & FEEDBACK_DELAY_BREAK
    PatchDocument docCycle;
    const uint64_t g1 = docCycle.addNode(reg, "math.add", 100, 100, false);
    const uint64_t g2 = docCycle.addNode(reg, "math.mul", 260, 100, false);
    const uint64_t snd = docCycle.addNode(reg, "sub.send_data", 420, 100, false);
    const uint64_t fltFloat = docCycle.addNode(reg, "osc.basic", 420, 260, false);
    docCycle.addCable(SignalType::CV, g1, 0, g2, 0, false);
    docCycle.addCable(SignalType::CV, g2, 0, g1, 0, false);
    (void)snd;
    (void)fltFloat;
    const auto cycRep = GraphDoctor6B::analyze(docCycle, reg);
    REQUIRE(cycRep.feedbackCycleCount >= 1);
    auto hasCycCode = [&](const std::string& code) {
        for (const auto& i : cycRep.issues) {
            if (i.code == code) return true;
        }
        return false;
    };
    REQUIRE(hasCycCode("FEEDBACK_DELAY_BREAK"));
    REQUIRE(hasCycCode("UNUSED_BUS_SEND"));
    REQUIRE(hasCycCode("FLOATING_NODE"));
}

TEST_CASE("Phase 6B DSP Kernels: SolinaEnsemble3PhaseBbd, RotarySpeakerHornDrum, ThruZeroFmOperator4 & AcousticModeling6B", "[phase6b][dsp][kernels]")
{
    SolinaEnsemble3PhaseBbd solina;
    solina.prepare(48000.0);
    double solinaEnergy = 0.0;
    for (int i = 0; i < 1024; ++i) {
        const float x = 0.4f * std::sin(kTwoPi * 220.0f * static_cast<float>(i) / 48000.0f);
        float oL = 0.0f, oR = 0.0f;
        plugit::testing::ScopedNoAllocs guard;
        solina.processStereoSample(x, x, 0.85f, 1.0f, oL, oR);
        REQUIRE(guard.count() == 0);
        REQUIRE(std::isfinite(oL));
        REQUIRE(std::isfinite(oR));
        solinaEnergy += oL * oL + oR * oR;
    }
    REQUIRE(solinaEnergy > 1.0);

    RotarySpeakerHornDrum leslie;
    leslie.prepare(48000.0);
    double leslieEnergy = 0.0;
    for (int i = 0; i < 1024; ++i) {
        const float x = 0.4f * std::sin(kTwoPi * 660.0f * static_cast<float>(i) / 48000.0f);
        float oL = 0.0f, oR = 0.0f;
        plugit::testing::ScopedNoAllocs guard;
        leslie.processStereoSample(x, x, 0.85f, 0.7f, 0.6f, oL, oR);
        REQUIRE(guard.count() == 0);
        REQUIRE(std::isfinite(oL));
        REQUIRE(std::isfinite(oR));
        leslieEnergy += oL * oL + oR * oR;
    }
    REQUIRE(leslieEnergy > 1.0);

    ThruZeroFmOperator4 fm4;
    fm4.prepare(48000.0);
    for (int algo = 0; algo < 8; ++algo) {
        fm4.reset();
        double fmRms = 0.0;
        for (int i = 0; i < 256; ++i) {
            const float s = fm4.processSample(440.0f, algo, 3.0f, 0.4f, {1.0f, 2.0f, 3.0f, 4.0f}, {1.0f, 0.8f, 0.6f, 0.5f});
            REQUIRE(std::isfinite(s));
            fmRms += s * s;
        }
        REQUIRE(fmRms > 0.1);
    }

    AdaptiveJustIntonationTable ji;
    for (const auto temp : {
             AdaptiveJustIntonationTable::Temperament::Just5Limit,
             AdaptiveJustIntonationTable::Temperament::Pythagorean,
             AdaptiveJustIntonationTable::Temperament::QuarterCommaMeantone,
             AdaptiveJustIntonationTable::Temperament::Equal19Edo,
             AdaptiveJustIntonationTable::Temperament::BohlenPierce
         }) {
        ji.setTemperament(temp);
        const double hz = ji.midiToFrequencyHz(64, 0, 440.0);
        REQUIRE(std::isfinite(hz));
        REQUIRE(hz > 260.0);
        REQUIRE(std::isfinite(ji.snapPitchCv1VOct(0.5f, 0)));
    }
    ji.setTemperament(AdaptiveJustIntonationTable::Temperament::Just5Limit);
    const double c4 = ji.midiToFrequencyHz(60, 0, 440.0);
    const double g4 = ji.midiToFrequencyHz(67, 0, 440.0);
    REQUIRE(g4 / c4 == Catch::Approx(1.5).margin(1.0e-6));

    SympatheticStringBank6 symp;
    symp.prepare(48000.0);
    AcousticBodyResonator4 body;
    for (const auto wp : {
             AcousticBodyResonator4::WoodPreset::Harp,
             AcousticBodyResonator4::WoodPreset::Violin,
             AcousticBodyResonator4::WoodPreset::AcousticGuitar,
             AcousticBodyResonator4::WoodPreset::MarimbaBar
         }) {
        body.prepare(48000.0, wp);
        symp.reset();
        double acousticEnergy = 0.0;
        for (int i = 0; i < 512; ++i) {
            const float exc = (i == 0) ? 1.0f : 0.0f;
            const float s1 = symp.processSample(exc, 0.3f, 0.99f, 220.0f);
            const float s2 = body.processSample(s1 + exc * 0.5f, 0.75f);
            REQUIRE(std::isfinite(s2));
            acousticEnergy += s2 * s2;
        }
        REQUIRE(acousticEnergy > 1.0e-4);
    }
}
