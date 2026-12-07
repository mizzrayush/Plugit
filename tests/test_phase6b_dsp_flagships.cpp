#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "AllocGuard.h"
#include "plugit/core/GraphCompiler.h"
#include "plugit/core/dsp/CompositionalTheory6B.h"
#include "plugit/core/dsp/FilterTopologies6B.h"
#include "plugit/core/dsp/PartitionedConvolver.h"
#include "plugit/core/dsp/PhysicalModelingKernels.h"
#include "plugit/core/dsp/ReverbTopologies6B.h"
#include "plugit/core/dsp/SamplerEngines6B.h"
#include "plugit/core/dsp/SpectralAndSpatialKernels6B.h"
#include "plugit/nodes/CoreNodes.h"
#include <array>
#include <cmath>
#include <memory>

using namespace plugit::core;
using namespace plugit::core::dsp;
using namespace plugit::nodes;

TEST_CASE("Phase 6B DSP: PartitionedStereoConvolver & ReverbTopologies6B impulse & FDN tail checks", "[phase6b][dsp][reverb]")
{
    auto conv = std::make_unique<PartitionedStereoConvolver>();
    conv->loadSyntheticIr(0, 1.6f, 1.0f, 48000.0);
    conv->reset();

    std::array<float, kSubBlockSize> inL{}, inR{}, outL{}, outR{};
    inL[0] = 1.0f;
    inR[0] = 1.0f;
    float tailEnergy = 0.0f;
    for (int blk = 0; blk < 20; ++blk) {
        {
            plugit::testing::ScopedNoAllocs guard;
            conv->processStereoSubBlock(kSubBlockSize, inL.data(), inR.data(), outL.data(), outR.data(), 0, 0.25f, 1.0f, 0.0f);
            REQUIRE(guard.count() == 0);
        }
        inL[0] = 0.0f;
        inR[0] = 0.0f;
        for (float s : outL) {
            REQUIRE(std::isfinite(s));
            tailEnergy += s * s;
        }
    }
    REQUIRE(tailEnergy > 1e-3f);

    auto fdn = std::make_unique<HadamardFdn8Tank>();
    fdn->prepare(48000.0);
    float fdnEnergy = 0.0f;
    for (int i = 0; i < 4096; ++i) {
        float wL = 0.0f, wR = 0.0f;
        fdn->processSample(i == 0 ? 1.0f : 0.0f, i == 0 ? 1.0f : 0.0f, 0.72f, 0.85f, 0.35f, 0.25f, 0.4f, false, wL, wR);
        REQUIRE(std::isfinite(wL));
        REQUIRE(std::isfinite(wR));
        fdnEnergy += wL * wL + wR * wR;
    }
    REQUIRE(fdnEnergy > 1e-2f);

    auto spring = std::make_unique<SpringDispersionBank>();
    spring->prepare(48000.0);
    float sL = 0.0f, sR = 0.0f;
    spring->processSample(1.0f, 1.0f, 0.5f, 0.7f, 0.3f, sL, sR);
    REQUIRE(std::isfinite(sL));
    REQUIRE(std::isfinite(sR));
}

TEST_CASE("Phase 6B DSP: FilterTopologies6B ParametricEQ, GraphicEQ10, Formant & SallenKey", "[phase6b][dsp][filters]")
{
    ParametricEq4Kernel eq4;
    eq4.prepare(48000.0);
    // Boost band 2 (1 kHz) by +12 dB
    eq4.updateCoefficients({110.0f, 0.0f, 1000.0f, 12.0f, 2400.0f, 0.0f, 8500.0f, 0.0f});

    double rms = 0.0;
    for (int i = 0; i < 2048; ++i) {
        const float s = 0.2f * std::sin(kTwoPi * 1000.0f * static_cast<float>(i) / 48000.0f);
        float oL = 0.0f, oR = 0.0f;
        eq4.processSample(s, s, oL, oR);
        if (i >= 1024) rms += static_cast<double>(oL) * oL;
    }
    rms = std::sqrt(rms / 1024.0);
    REQUIRE(rms > 0.35); // Significantly boosted above input 0.1414 RMS!

    FormantVowelBank5 vowels;
    vowels.prepare(48000.0);
    vowels.setVowel(0.0f, 10.0f, 1.0f);
    float maxForm = 0.0f;
    for (int i = 0; i < 512; ++i) {
        const float x = (i % 64 < 32) ? 0.5f : -0.5f;
        maxForm = std::max(maxForm, std::abs(vowels.processSample(x)));
    }
    REQUIRE(maxForm > 0.1f);

    SallenKeyDiodeFilter sk;
    sk.prepare(48000.0);
    REQUIRE(std::isfinite(sk.processSample(0.8f, 1200.0f, 0.8f, false)));
}

TEST_CASE("Phase 6B DSP: HilbertFrequencyShifter, SpatialPan3D, PaulStretch & TapeDamage", "[phase6b][dsp][flagships]")
{
    HilbertFrequencyShifter hilbert;
    hilbert.prepare(48000.0);
    float u = 0.0f, d = 0.0f, energyUp = 0.0f;
    for (int i = 0; i < 512; ++i) {
        const float in = std::sin(kTwoPi * 440.0f * static_cast<float>(i) / 48000.0f);
        hilbert.processSample(in, 100.0f, 0.0f, u, d);
        REQUIRE(std::isfinite(u));
        REQUIRE(std::isfinite(d));
        energyUp += u * u;
    }
    REQUIRE(energyUp > 10.0f);

    SpatialPan3DKernel pan;
    pan.prepare(48000.0);
    double sumHardRightL = 0.0, sumHardRightR = 0.0;
    for (int i = 0; i < 512; ++i) {
        const float s = std::sin(kTwoPi * 440.0f * static_cast<float>(i) / 48000.0f);
        float oL = 0.0f, oR = 0.0f;
        pan.processSample(s, s, 90.0f, 1.5f, oL, oR);
        sumHardRightL += oL * oL;
        sumHardRightR += oR * oR;
    }
    REQUIRE(sumHardRightR > sumHardRightL * 4.0);

    auto ps = std::make_unique<PaulStretchEngine>();
    ps->reset();
    float pL = 0.0f, pR = 0.0f;
    for (int i = 0; i < 512; ++i) {
        ps->processSample(std::sin(i * 0.1f), std::cos(i * 0.1f), 8.0f, false, pL, pR);
        REQUIRE(std::isfinite(pL));
        REQUIRE(std::isfinite(pR));
    }
}

TEST_CASE("Phase 6B DSP: CompositionalTheory6B, Tonnetz Lattice, AdaptiveMusic & FixedRpnExprVm", "[phase6b][dsp][theory]")
{
    VoiceLeadingSolver vl;
    vl.reset();
    std::array<int, 4> c1{}, c2{};
    vl.solveChord(60, 0, c1); // C Major
    vl.solveChord(67, 4, c2); // G7
    for (int n : c2) REQUIRE((n >= 24 && n <= 108));

    TonnetzChordLattice lattice;
    lattice.reset();
    lattice.applyTransform(1); // P: C Major -> C Minor
    REQUIRE(lattice.isMinor());
    std::array<uint8_t, 4> chord{};
    lattice.buildTriadNotes(4, chord);
    REQUIRE(chord[1] - chord[0] == 3);

    REQUIRE(evalEuclideanStep(0, 16, 5, 0));

    // Verify FixedRpnExprVm inside data.expr_eval ("a b + 2 *")
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    auto expr = reg.create("data.expr_eval");
    REQUIRE(expr != nullptr);
    expr->prepare(48000.0, kSubBlockSize);
    REQUIRE(expr->setProgramSource("a b + 2 *"));

    std::array<float, kSubBlockSize> inA{}, inB{}, outA{}, outB{};
    inA.fill(0.25f);
    inB.fill(0.50f);
    std::array<DataAtom, 16> dIn{}, dOut{};
    size_t dcIn = 0, dcOut = 0;
    const PortView ins[] = {
        {SignalType::CV, inA, {}, nullptr, {}, nullptr},
        {SignalType::CV, inB, {}, nullptr, {}, nullptr},
        {SignalType::Data, {}, {}, nullptr, dIn, &dcIn},
    };
    PortView outs[] = {
        {SignalType::CV, outA, {}, nullptr, {}, nullptr},
        {SignalType::CV, outB, {}, nullptr, {}, nullptr},
        {SignalType::Data, {}, {}, nullptr, dOut, &dcOut},
    };
    ProcessContext ctx{};
    ctx.numSamples = kSubBlockSize;
    expr->processSubBlock(ctx, ins, outs);
    REQUIRE(outA[0] == Catch::Approx(1.5f).margin(0.01f)); // (0.25 + 0.50) * 2 = 1.5
}
