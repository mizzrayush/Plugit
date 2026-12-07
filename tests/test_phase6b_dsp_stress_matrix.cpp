#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "AllocGuard.h"
#include "plugit/core/BusBank.h"
#include "plugit/core/GraphCompiler.h"
#include "plugit/core/dsp/AcousticModeling6B.h"
#include "plugit/core/dsp/FilterTopologies6B.h"
#include "plugit/core/dsp/ModulationKernels6B.h"
#include "plugit/core/dsp/PartitionedConvolver.h"
#include "plugit/core/dsp/ReverbTopologies6B.h"
#include "plugit/core/dsp/SpectralAndSpatialKernels6B.h"
#include "plugit/core/dsp/SpectralResynthesis6B.h"
#include "plugit/model/FactoryModuleLibrary6B.h"
#include "plugit/model/GraphDoctor6B.h"
#include "plugit/model/PatchDiffEngine6B.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include <array>
#include <cmath>
#include <filesystem>
#include <memory>

using namespace plugit::core;
using namespace plugit::core::dsp;
using namespace plugit::model;
using namespace plugit::nodes;

TEST_CASE("Phase 6B DSP Stress: PartitionedStereoConvolver IRs 0..3 across 44.1k..96k zero-alloc", "[phase6b][dsp][stress][convolver]")
{
    auto conv = std::make_unique<PartitionedStereoConvolver>();
    for (double sr : {44100.0, 48000.0, 96000.0}) {
        for (int ir = 0; ir < 4; ++ir) {
            conv->loadSyntheticIr(ir, 1.2f, 0.9f, sr);
            conv->reset();

            std::array<float, kSubBlockSize> inL{}, inR{}, outL{}, outR{};
            inL.fill(0.25f);
            inR.fill(-0.25f);
            double tailEnergy = 0.0;
            for (int blk = 0; blk < 24; ++blk) {
                plugit::testing::ScopedNoAllocs guard;
                conv->processStereoSubBlock(kSubBlockSize, inL.data(), inR.data(), outL.data(), outR.data(), ir, 0.6f, 1.0f, 0.0f);
                REQUIRE(guard.count() == 0);
                if (blk == 0) { inL.fill(0.0f); inR.fill(0.0f); }
                for (size_t i = 0; i < kSubBlockSize; ++i) {
                    REQUIRE(std::isfinite(outL[i]));
                    REQUIRE(std::isfinite(outR[i]));
                    tailEnergy += outL[i] * outL[i] + outR[i] * outR[i];
                }
            }
            INFO("sr=" << sr << " ir=" << ir);
            REQUIRE(tailEnergy > 1.0e-3);
        }
    }
}

TEST_CASE("Phase 6B DSP Stress: HadamardFdn8Tank freeze/unfreeze, PaulStretch freeze, TapeDamage & AdaptiveState", "[phase6b][dsp][stress][kernels]")
{
    auto fdn = std::make_unique<HadamardFdn8Tank>();
    fdn->prepare(48000.0);

    // Feed impulse & burst then engage freeze after delay lines fill
    double activeEnergy = 0.0, frozenEnergy = 0.0;
    for (int i = 0; i < 6144; ++i) {
        const float in = (i < 1536) ? 0.35f * std::sin(static_cast<float>(i) * 0.13f) : 0.0f;
        const bool freeze = (i >= 4096);
        float wL = 0.0f, wR = 0.0f;
        plugit::testing::ScopedNoAllocs guard;
        fdn->processSample(in, in, 0.78f, 0.88f, 0.25f, 0.3f, 0.45f, freeze, wL, wR);
        REQUIRE(guard.count() == 0);
        REQUIRE(std::isfinite(wL));
        REQUIRE(std::isfinite(wR));
        if (i < 4096) activeEnergy += wL * wL + wR * wR;
        else if (i >= 5120) frozenEnergy += wL * wL + wR * wR;
    }
    REQUIRE(activeEnergy > 0.1);
    REQUIRE(frozenEnergy > 0.01); // Freeze sustains acoustic tank energy

    auto ps = std::make_unique<PaulStretchEngine>();
    ps->reset();
    double psFrozen = 0.0;
    for (int i = 0; i < 4096; ++i) {
        const float s = (i < 1024) ? std::sin(static_cast<float>(i) * 0.09f) : 0.0f;
        float oL = 0.0f, oR = 0.0f;
        plugit::testing::ScopedNoAllocs guard;
        ps->processSample(s, s, 16.0f, i >= 1024, oL, oR);
        REQUIRE(guard.count() == 0);
        REQUIRE(std::isfinite(oL));
        REQUIRE(std::isfinite(oR));
        if (i >= 2048) psFrozen += oL * oL;
    }
    REQUIRE(psFrozen > 1.0e-3);

    TapeDamageEngine tape;
    tape.prepare(48000.0);
    double tapeE = 0.0;
    for (int i = 0; i < 2048; ++i) {
        const float s = 0.4f * std::sin(static_cast<float>(i) * 0.12f);
        float oL = 0.0f, oR = 0.0f;
        tape.processSample(s, s, 0.75f, 0.4f, 0.6f, oL, oR);
        REQUIRE(std::isfinite(oL));
        REQUIRE(std::isfinite(oR));
        tapeE += oL * oL + oR * oR;
    }
    REQUIRE(tapeE > 1.0);

    AdaptiveMusicStateMachine8 am;
    am.reset();
    int st = 0;
    float xfade = 0.0f, stinger = 0.0f;
    for (int bar = 0; bar < 8; ++bar) {
        for (int s = 0; s < 128; ++s) {
            am.stepSample(s == 0, 5, (bar == 2 && s == 0), 0.02f, st, xfade, stinger);
        }
    }
    REQUIRE(st == 5);
    REQUIRE(xfade == Catch::Approx(5.0f / 7.0f).margin(0.01f));
    REQUIRE(am.stateWeight(5) > 0.8f);

    // Tonnetz L/R cycle preserves valid octave notes
    TonnetzChordLattice lat;
    lat.reset();
    for (int step = 0; step < 8; ++step) {
        lat.applyTransform(1 + (step % 3));
        std::array<uint8_t, 4> triad{};
        lat.buildTriadNotes(4, triad);
        for (uint8_t note : triad) {
            REQUIRE((note >= 24 && note <= 114));
        }
    }
}

TEST_CASE("Phase 6B Factory Library Stress: All FactoryModuleSpecs pack, verify hash, instantiate & run zero-alloc", "[phase6b][factory][stress]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);

    const auto& specs = FactoryModuleLibrary6B::allSpecs();
    REQUIRE(specs.size() >= 64);

    const auto tmpDir = std::filesystem::temp_directory_path() / "plugit_factory_stress_qa";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir, ec);

    for (const auto& sp : specs) {
        INFO("Spec=" << sp.id);
        const auto* found = FactoryModuleLibrary6B::findSpec(sp.id);
        REQUIRE(found != nullptr);

        auto entry = FactoryModuleLibrary6B::buildModuleEntry(sp.id, reg);
        REQUIRE(entry.meta.id == sp.id);
        REQUIRE(entry.meta.integrityHash != 0);

        const auto modFile = tmpDir / (sp.id + ".plugmod");
        std::string err;
        REQUIRE(ModulePackager::saveSingleModule(entry, modFile, &err));
        PackagedModuleEntry reloaded;
        REQUIRE(ModulePackager::loadSingleModule(modFile, reloaded, &err));
        REQUIRE(reloaded.meta.id == sp.id);

        // Compile primary + optional secondary node in a live PatchDocument & process zero-alloc
        PatchDocument doc;
        const uint64_t n1 = doc.addNode(reg, sp.primaryNodeTypeId, 100.0f, 120.0f, false);
        REQUIRE(n1 != 0);
        if (!sp.secondaryNodeTypeId.empty()) {
            const uint64_t n2 = doc.addNode(reg, sp.secondaryNodeTypeId, 320.0f, 120.0f, false);
            REQUIRE(n2 != 0);
        }
        auto cr = doc.compile(48000.0, kSubBlockSize, reg);
        REQUIRE(cr.success);
        REQUIRE(cr.tape != nullptr);

        BusBank bank;
        bank.reset();
        ProcessContext ctx{};
        ctx.sampleRate = 48000.0;
        ctx.numSamples = kSubBlockSize;
        ctx.globalBusBank = &bank;
        ctx.localBusBank = &bank;

        plugit::testing::ScopedNoAllocs guard;
        cr.tape->executeSubBlock(ctx);
        REQUIRE(guard.count() == 0);
    }

    std::filesystem::remove_all(tmpDir, ec);
}

TEST_CASE("Phase 6B Multi-Rate Spectral, Modulation & Acoustic Matrix (44.1k / 48k / 96k / 192k Hz zero-alloc)", "[phase6b][dsp][multirate]")
{
    for (double sr : {44100.0, 48000.0, 96000.0, 192000.0}) {
        SolinaEnsemble3PhaseBbd solina;
        solina.prepare(sr);

        RotarySpeakerHornDrum leslie;
        leslie.prepare(sr);

        VocoderEnvelopeBank16 voc;
        voc.prepare(sr);

        AdditiveHarmonicTable64 add;
        add.prepare(sr);

        SympatheticStringBank6 symp;
        symp.prepare(sr);

        AcousticBodyResonator4 body;
        body.prepare(sr, AcousticBodyResonator4::WoodPreset::AcousticGuitar);

        ThruZeroFmOperator4 fm4;
        fm4.prepare(sr);

        PolyrhythmClockEngine8 clk;
        clk.prepare(sr);
        clk.setTrack(0, {16, 4, 0, 0.1f, 1.0f});
        clk.setTrack(1, {12, 5, 2, 0.2f, 1.0f});

        double sumEnergy = 0.0;
        for (int i = 0; i < 512; ++i) {
            plugit::testing::ScopedNoAllocs guard;
            const uint8_t trigMask = clk.stepSample(128.0);
            const float exc = (i == 0 || (trigMask & 1u)) ? 0.65f : 0.0f;
            const float fmSig = fm4.processSample(220.0f, i % 8, 2.5f, 0.35f, {1.0f, 2.0f, 3.0f, 4.0f}, {1.0f, 0.7f, 0.5f, 0.4f});
            const float addSig = add.processSample(110.0f, -3.0f, 0.2f, 0.001f, 0.5f);
            const float vocSig = voc.processSample(fmSig, addSig, 5.0f, 40.0f, 0.0f, 0.2f);
            const float sympSig = symp.processSample(exc + vocSig * 0.2f, 0.25f, 0.992f, 110.0f);
            const float bodySig = body.processSample(sympSig + fmSig * 0.3f, 0.6f);

            float sL = 0.0f, sR = 0.0f;
            solina.processStereoSample(bodySig, bodySig, 0.8f, 1.0f, sL, sR);

            float rL = 0.0f, rR = 0.0f;
            leslie.processStereoSample(sL, sR, 0.75f, 0.65f, 0.6f, rL, rR);
            REQUIRE(guard.count() == 0);

            REQUIRE(std::isfinite(rL));
            REQUIRE(std::isfinite(rR));
            sumEnergy += static_cast<double>(rL) * rL + static_cast<double>(rR) * rR;
        }
        INFO("sr=" << sr);
        REQUIRE(sumEnergy > 0.01);
    }

    // Verify all 20 Phase 6B showcase presets load cleanly and pass GraphDoctor6B with zero errors
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    static constexpr const char* kAll20Showcases[] = {
        "poly_convolver_studio", "parallel_shimmer_pad", "wireless_bus_dub_rack", "spectral_freeze_ambient",
        "microtonal_19edo_harp", "tonnetz_adaptive_score", "groove_circle_drums", "buchla_westcoast_lpg",
        "mastering_lr4_console", "clip_track_live_rig", "vocoder_16_choir", "eurorack_19param_studio",
        "karplus_acoustic_harp", "dx4_fm_bell_chorus", "modal_marimba_fdn", "hilbert_barberpole_fx",
        "turing_poly_markov", "ms20_diode_acid303", "drawbar_organ_rotary", "solina_bbd_strings"
    };
    for (const char* pid : kAll20Showcases) {
        PatchDocument doc;
        INFO("Showcase=" << pid);
        REQUIRE(doc.loadFactoryPreset(pid, reg));
        const auto docRep = GraphDoctor6B::analyze(doc, reg);
        REQUIRE(docRep.errorCount == 0);
        const auto res = doc.compile(48000.0, kSubBlockSize, reg);
        REQUIRE(res.success);
        REQUIRE(res.tape != nullptr);

        // Self-diff identity & roundtrip serialization check on every 6B showcase
        PatchDocument reloaded;
        REQUIRE(reloaded.fromJson(doc.toJson(), reg));
        const auto selfDiff = PatchDiffEngine6B::diff(doc, reloaded);
        REQUIRE(selfDiff.identical);
    }

    // Verify all 11 pre-6B presets + 20 6B showcases = 31+ total presets in PatchDocument::factoryPresets()
    const auto allPresets = PatchDocument::factoryPresets();
    REQUIRE(allPresets.size() >= 31);
    for (const auto& fp : allPresets) {
        PatchDocument pdoc;
        INFO("FactoryPreset=" << fp.id);
        REQUIRE(pdoc.loadFactoryPreset(fp.id, reg));
        const auto drep = GraphDoctor6B::analyze(pdoc, reg);
        REQUIRE(drep.errorCount == 0);
        const auto cres = pdoc.compile(48000.0, kSubBlockSize, reg);
        REQUIRE(cres.success);
        REQUIRE(cres.tape != nullptr);

        // Execute 4 sub-blocks zero-alloc on every factory preset
        BusBank bbank;
        bbank.reset();
        std::array<float, kSubBlockSize> inL{}, inR{}, outL{}, outR{};
        const MidiEvent noteOn[] = {{0x90, 60, 100, 0}};
        for (int blk = 0; blk < 4; ++blk) {
            bbank.beginSubBlock();
            ProcessContext ctx{};
            ctx.sampleRate = 48000.0;
            ctx.numSamples = kSubBlockSize;
            ctx.isPlaying = true;
            ctx.bpm = 120.0;
            ctx.hostAudioInLeft = inL.data();
            ctx.hostAudioInRight = inR.data();
            ctx.hostAudioOutLeft = outL.data();
            ctx.hostAudioOutRight = outR.data();
            ctx.globalBusBank = &bbank;
            ctx.localBusBank = &bbank;
            if (blk == 0) ctx.hostMidiIn = noteOn;

            plugit::testing::ScopedNoAllocs guard;
            cres.tape->executeSubBlock(ctx);
            REQUIRE(guard.count() == 0);
            for (size_t s = 0; s < kSubBlockSize; ++s) {
                REQUIRE(std::isfinite(outL[s]));
                REQUIRE(std::isfinite(outR[s]));
            }
        }
    }

    // Verify master factory .plugmodpack builds cleanly in memory with all specs
    const auto masterPack = FactoryModuleLibrary6B::buildMasterFactoryPack(reg);
    REQUIRE(masterPack.modules.size() == FactoryModuleLibrary6B::allSpecs().size());
    REQUIRE(ModulePackager::validatePackThreshold(masterPack));
}
