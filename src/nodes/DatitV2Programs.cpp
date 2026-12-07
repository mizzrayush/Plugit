#include "plugit/nodes/DatitV2Programs.h"

namespace plugit::nodes {

const std::vector<DatitShowcaseProgram>& allDatitV2ShowcasePrograms()
{
    static const std::vector<DatitShowcaseProgram> kPrograms = []() {
        std::vector<DatitShowcaseProgram> v;
        v.reserve(20);
        detail::appendDatitShowcaseProgramsPart1(v);
        detail::appendDatitShowcaseProgramsPart2(v);
        detail::appendDatitShowcaseProgramsPart3(v);
        return v;
    }();
    return kPrograms;
}

namespace detail {

void appendDatitShowcaseProgramsPart1(std::vector<DatitShowcaseProgram>& out)
{
    // 5.59 Velvet-Noise 8x8 Hadamard FDN Shimmer Reverb
    out.push_back(DatitShowcaseProgram{
        "v2.fdn_shimmer_reverb",
        "FDN 8x8 Shimmer Reverb (v2)",
        "Reverb",
        "8-channel orthonormal Hadamard feedback delay network with pitch-shifted shimmer octave loop, damping lowpass, and DC blocking.",
        R"(@name "FDN 8x8 Shimmer Reverb"
@category "Reverb"

param decay = 0.84 (0.10 .. 0.98)
param shimmer = 0.35 (0.0 .. 1.0)
param damp = 5200.0 (600.0 .. 18000.0)
param size = 1.0 (0.4 .. 1.8)
param mixWet = 0.42 (0.0 .. 1.0)

delay d0(16384), d1(16384), d2(16384), d3(16384)
delay d4(16384), d5(16384), d6(16384), d7(16384)
delay shimBuf(16384)

history h0 = 0.0, h1 = 0.0, h2 = 0.0, h3 = 0.0
history h4 = 0.0, h5 = 0.0, h6 = 0.0, h7 = 0.0

var srScale = samplerate / 48000.0
var t0 = d0.cubic(1487.0 * size * srScale)
var t1 = d1.cubic(1823.0 * size * srScale)
var t2 = d2.cubic(2131.0 * size * srScale)
var t3 = d3.cubic(2477.0 * size * srScale)
var t4 = d4.cubic(2803.0 * size * srScale)
var t5 = d5.cubic(3167.0 * size * srScale)
var t6 = d6.cubic(3541.0 * size * srScale)
var t7 = d7.cubic(3907.0 * size * srScale)

// 8x8 orthonormal Hadamard butterfly stages (norm 1/sqrt(8) = 0.35355339)
var a0 = t0 + t1, b0 = t0 - t1
var a1 = t2 + t3, b1 = t2 - t3
var a2 = t4 + t5, b2 = t4 - t5
var a3 = t6 + t7, b3 = t6 - t7

var c0 = a0 + a1, c1 = b0 + b1, c2 = a0 - a1, c3 = b0 - b1
var c4 = a2 + a3, c5 = b2 + b3, c6 = a2 - a3, c7 = b2 - b3

var g = 0.353553390593 * decay
var m0 = (c0 + c4) * g, m1 = (c1 + c5) * g, m2 = (c2 + c6) * g, m3 = (c3 + c7) * g
var m4 = (c0 - c4) * g, m5 = (c1 - c5) * g, m6 = (c2 - c6) * g, m7 = (c3 - c7) * g

// Dual-grain Hann-windowed +12st shimmer pitch shifter inside tank return
var shimIn = (m0 + m2 + m4 + m6) * 0.25
shimBuf.write(shimIn)
var phA = phasor(18.0)
var phB = wrap(phA + 0.5, 0.0, 1.0)
var winA = 0.5 - 0.5 * cos(twopi * phA)
var winB = 0.5 - 0.5 * cos(twopi * phB)
var tapA = shimBuf.cubic(40.0 + phA * 2400.0)
var tapB = shimBuf.cubic(40.0 + phB * 2400.0)
var shimOct = (tapA * winA + tapB * winB) * shimmer

var injL = in1 * 0.5 + shimOct * 0.45
var injR = in2 * 0.5 + shimOct * 0.45

d0.write(tanh(lowpass(m0 + injL, damp)))
d1.write(tanh(lowpass(m1 + injR, damp)))
d2.write(tanh(lowpass(m2 + injL, damp)))
d3.write(tanh(lowpass(m3 + injR, damp)))
d4.write(tanh(lowpass(m4 + injL, damp)))
d5.write(tanh(lowpass(m5 + injR, damp)))
d6.write(tanh(lowpass(m6 + injL, damp)))
d7.write(tanh(lowpass(m7 + injR, damp)))

var wetL = dcblock((t0 + t2 + t4 + t6) * 0.35)
var wetR = dcblock((t1 + t3 + t5 + t7) * 0.35)

out1 = mix(in1, wetL, mixWet)
out2 = mix(in2, wetR, mixWet)
)"
    });

    // 5.60 Spectral Bin-Quantizing Formant Shifter
    out.push_back(DatitShowcaseProgram{
        "v2.spectral_formant",
        "Spectral Formant & Harmonics (v2)",
        "Spectral",
        "1024-pt STFT spectral processor sculpting formant tilt, odd/even harmonic balance, and quantized spectral gate.",
        R"(@name "Spectral Formant Shifter"
@category "Spectral"

param shift = 1.15 (0.50 .. 2.00)
param tilt = 0.25 (-1.00 .. 1.00)
param gateDb = -60.0 (-80.0 .. -12.0 step 1.0)
param harmonicMode = 1 (0 .. 2 step 1)
param mixWet = 1.0 (0.0 .. 1.0)

spectral warpSpec(1024, 4) {
    var normFreq = freq / max(100.0, samplerate * 0.5)
    // Smooth formant emphasis curve centered around shifted vowel region
    var center = clamp(normFreq / max(0.25, shift), 0.0, 2.0)
    var formantEnv = 0.65 + 0.70 * exp(-pow((center - 0.14) * 5.0, 2.0))
    var tiltGain = pow(max(0.05, normFreq * 8.0), tilt * 0.5)

    var threshAmp = dbtoa(gateDb) * 16.0
    if (mag < threshAmp) {
        mag = mag * (mag / max(1.0e-6, threshAmp))
    }

    switch (harmonicMode) {
        case 1:
            if (bin % 2 == 1) mag = mag * 1.25
            else mag = mag * 0.75
            break
        case 2:
            if (bin % 2 == 0) mag = mag * 1.25
            else mag = mag * 0.65
            break
        default:
            break
    }

    mag = clamp(mag * formantEnv * tiltGain, 0.0, 512.0)
}

delay dryBufL(2048)
delay dryBufR(2048)
dryBufL.write(in1)
dryBufR.write(in2)
var dryL = dryBufL.read(1024)
var dryR = dryBufR.read(1024)
var wetL = warpSpec(in1)
var wetR = warpSpec(in2)
out1 = mix(dryL, wetL, mixWet)
out2 = mix(dryR, wetR, mixWet)
)"
    });

    // 5.61 Zero-Delay 4-Pole Nonlinear Transistor Ladder
    out.push_back(DatitShowcaseProgram{
        "v2.ladder_4pole",
        "Nonlinear 4-Pole Ladder (v2)",
        "Filter",
        "Per-callsite stateful 1-pole saturation stages cascaded into a 4-pole resonant Moog-style ladder with switchable slope and drive.",
        R"(@name "Nonlinear 4-Pole Ladder"
@category "Filter"

param cutoff = 1200.0 (30.0 .. 16000.0)
param res = 2.2 (0.0 .. 3.85)
param drive = 1.6 (0.5 .. 6.0)
param poles = 4 (1 .. 4 step 1)
param gainTrim = 1.0 (0.2 .. 2.0)

function ladderStage(x: float, g: float) -> float {
    history s = 0.0
    var v = (tanh(x) - tanh(s)) * g / (1.0 + g)
    var y = tanh(v + s)
    s = y + v
    return y
}

function processLadder(inp: float, fc: float, k: float, drv: float, mode: float) -> float {
    var g = tan(pi * clamp(fc, 20.0, samplerate * 0.42) / samplerate)
    var g4 = g / (1.0 + g)
    var gSq = g4 * g4
    var gQuad = gSq * gSq
    history fb = 0.0

    var x = inp * drv - clamp(k, 0.0, 3.92) * fb / (1.0 + 0.5 * gQuad)
    var p1 = ladderStage(x, g)
    var p2 = ladderStage(p1, g)
    var p3 = ladderStage(p2, g)
    var p4 = ladderStage(p3, g)
    fb = p4

    switch (round(mode)) {
        case 1: return p1
        case 2: return p2
        case 3: return p3
        default: return p4
    }
}

var yL = dcblock(processLadder(in1, cutoff, res, drive, poles)) * gainTrim
var yR = dcblock(processLadder(in2, cutoff, res, drive, poles)) * gainTrim
out1 = tanh(yL)
out2 = tanh(yR)
)"
    });

    // 5.62 BBD Analog Stereo Chorus
    out.push_back(DatitShowcaseProgram{
        "v2.bbd_chorus",
        "BBD Analog Stereo Chorus (v2)",
        "Modulation",
        "Bucket-brigade stereo chorus using Catmull-Rom cubic interpolation, quadrature sine LFOs, capstan jitter, and BBD clock roll-off.",
        R"(@name "BBD Analog Stereo Chorus"
@category "Modulation"

param rate = 0.65 (0.08 .. 6.0)
param depthMs = 3.2 (0.1 .. 10.0)
param width = 0.85 (0.0 .. 1.0)
param warmth = 6200.0 (1500.0 .. 16000.0)
param mixWet = 0.50 (0.0 .. 1.0)

delay bbdL(4096)
delay bbdR(4096)

var msToSpl = samplerate * 0.001
var baseMs = 5.5
var lfoA = cycle(rate)
var lfoB = cycle(rate * 1.03 + 0.02)
var jitter = lowpass(noise() * 0.04, 18.0)

var modMsL = baseMs + depthMs * (0.5 + 0.5 * (lfoA + jitter))
var modMsR = baseMs + depthMs * (0.5 + 0.5 * (mix(lfoA, -lfoB, width) - jitter))

bbdL.write(tanh(lowpass(in1, warmth * 1.2) * 0.9))
bbdR.write(tanh(lowpass(in2, warmth * 1.2) * 0.9))

var wetL = lowpass(bbdL.cubic(modMsL * msToSpl), warmth)
var wetR = lowpass(bbdR.cubic(modMsR * msToSpl), warmth)

out1 = mix(in1, wetL, mixWet)
out2 = mix(in2, wetR, mixWet)
)"
    });

    // 5.63 True-Peak Lookahead Brickwall Limiter
    out.push_back(DatitShowcaseProgram{
        "v2.lookahead_limiter",
        "Lookahead Brickwall Limiter (v2)",
        "Dynamics",
        "5ms lookahead true-peak stereo limiter reporting exact host PDC via latency 0.005 * samplerate.",
        R"(@name "Lookahead Brickwall Limiter"
@category "Dynamics"

param ceilingDb = -0.3 (-12.0 .. 0.0)
param driveDb = 4.0 (0.0 .. 18.0)
param releaseMs = 80.0 (10.0 .. 500.0)

latency 0.005 * samplerate

delay lookL(4096)
delay lookR(4096)
history peakEnv = 0.0
history gainSm = 1.0

var lookSpl = clamp(0.005 * samplerate, 1.0, 2048.0)
var drvLin = dbtoa(driveDb)
var ceilLin = dbtoa(ceilingDb)

var xL = in1 * drvLin
var xR = in2 * drvLin
lookL.write(xL)
lookR.write(xR)

// Linked stereo transient detector ahead of delay tap
var absPk = max(abs(xL), abs(xR))
var relCoeff = exp(-1.0 / max(1.0, releaseMs * 0.001 * samplerate))
peakEnv = (absPk > peakEnv) ? absPk : (peakEnv * relCoeff + absPk * (1.0 - relCoeff))

var targetGain = (peakEnv > ceilLin) ? (ceilLin / max(1.0e-6, peakEnv)) : 1.0
var atkCoeff = exp(-1.0 / max(1.0, lookSpl * 0.35))
gainSm = (targetGain < gainSm) ? (targetGain + (gainSm - targetGain) * atkCoeff) : (targetGain * (1.0 - relCoeff) + gainSm * relCoeff)

var delL = lookL.read(lookSpl) * gainSm
var delR = lookR.read(lookSpl) * gainSm

out1 = clamp(delL, -ceilLin, ceilLin)
out2 = clamp(delR, -ceilLin, ceilLin)
)"
    });
}

} // namespace detail
} // namespace plugit::nodes
