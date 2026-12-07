#include "plugit/nodes/DatitLibraryNodes.h"
#include <array>

namespace plugit::nodes {

namespace {

constexpr std::array<DatitModuleSpec, 20> kBank2 = {{
    // 21..26: Chaos & Drum Synthesis
    {"datit.chaotic_attractor", "Datit Nonlinear Chaos Synth", "Datit Synth",
     R"(@name "Lorenz-Inspired 3D Chaotic Oscillator";
out outL: audio; out outR: audio;
param p0(min=0.001, max=0.22, default=0.045);
param p1(min=0.8, max=3.8, default=2.15);
state cx: float = 0.12; state cy: float = 0.24; state cz: float = -0.18;
sample {
    let dt = clamp(p0, 0.0005, 0.25);
    let k = clamp(p1, 0.5, 4.5);
    let dx = -cy - 0.18 * cx + sin(cz * k) * 0.85;
    let dy = cx + 0.22 * cy - cz * 0.35;
    let dz = 0.15 + cz * (cx - 0.8) + 0.1 * sin(cy * 2.0);
    cx = clamp(cx + dt * dx, -2.0, 2.0);
    cy = clamp(cy + dt * dy, -2.0, 2.0);
    cz = clamp(cz + dt * dz, -2.0, 2.0);
    outL = dcblock(tanh(cx * 0.8)) * 0.45;
    outR = dcblock(tanh(cy * 0.8)) * 0.45;
})"},

    {"datit.logistic_noise", "Datit Logistic Chaos Noise", "Datit Synth",
     R"(@name "Logistic Map Bifurcation Noise";
out outL: audio; out outR: audio;
param p0(min=3.45, max=3.99, default=3.89);
state lxL: float = 0.42; state lxR: float = 0.71;
sample {
    lxL = clamp(p0 * lxL * (1.0 - lxL), 0.001, 0.999);
    lxR = clamp(p0 * lxR * (1.0 - lxR), 0.001, 0.999);
    let aL = onepole(lxL * 2.0 - 1.0, 9500.0);
    let aR = onepole(lxR * 2.0 - 1.0, 9500.0);
    outL = dcblock(aL) * 0.48;
    outR = dcblock(aR) * 0.48;
})"},

    {"datit.crackle_gen", "Datit Analog Crackle Gen", "Datit Synth",
     R"(@name "Vinyl & Electrostatic Crackle Generator";
out outL: audio; out outR: audio;
param p0(min=0.9, max=0.999, default=0.992);
history envL: float = 0.0; history envR: float = 0.0;
sample {
    let rL = noise();
    let rR = noise();
    let impL = (abs(rL) > p0) ? (rL * 1.4) : 0.0;
    let impR = (abs(rR) > p0) ? (rR * 1.4) : 0.0;
    let eL = impL + prev(envL) * 0.82;
    let eR = impR + prev(envR) * 0.82;
    envL = eL; envR = eR;
    outL = svf(eL, 4200.0, 1.4, 2) * 0.65;
    outR = svf(eR, 4600.0, 1.4, 2) * 0.65;
})"},

    {"datit.kick_resonator", "Datit Self-Osc Kick Ping", "Datit Synth",
     R"(@name "Bridged-T Resonator + Click Transient";
in inL: audio;
out outL: audio; out outR: audio;
param p0(min=35.0, max=120.0, default=52.0);
param p1(min=0.5, max=25.0, default=16.0);
sample {
    let body = tanh(svf(inL, p0, p1, 1) * 1.85);
    let sub = svf(body, p0 * 1.02, 1.8, 0);
    let click = highpass(inL, 1800.0) * 0.35;
    let mono = tanh((sub + click) * 1.15);
    outL = dcblock(mono);
    outR = outL;
})"},

    {"datit.snare_fizz", "Datit Snare Noise Shaper", "Datit Synth",
     R"(@name "Resonant Snare Shell & Wire Fizz";
in inL: audio;
out outL: audio; out outR: audio;
param p0(min=800.0, max=8000.0, default=2600.0);
param p1(min=0.0, max=1.0, default=0.5);
sample {
    let env = slew(abs(inL), 0.0005, 0.065);
    let shell = svf(inL, 195.0, 4.5, 1) * 0.9;
    let wireL = svf(noise() * (0.25 + env * 2.4), p0, 1.4, 2);
    let wireR = svf(noise() * (0.25 + env * 2.4), p0 * 1.08, 1.4, 2);
    outL = mix(inL + shell * 0.35, wireL, p1);
    outR = mix(inL + shell * 0.35, wireR, p1);
})"},

    {"datit.metallic_fm", "Datit 808 Cymbal Ratio Matrix", "Datit Synth",
     R"(@name "6-Oscillator 808 Metallic Ratio Network";
out outL: audio; out outR: audio;
param p0(min=180.0, max=1200.0, default=400.0);
@inline fn sq(hz: float) -> float { return phasor(hz) > 0.5 ? 1.0 : -1.0; }
sample {
    let a = sq(p0) * sq(p0 * 1.442) * sq(p0 * 2.137);
    let b = sq(p0 * 1.681) * sq(p0 * 2.615) * sq(p0 * 3.192);
    let rawL = 0.25 * (a + 0.85 * b);
    let rawR = 0.25 * (a * 0.85 + b);
    let bpL = svf(rawL, 6800.0, 2.2, 2);
    let bpR = svf(rawR, 7350.0, 2.2, 2);
    outL = svf(bpL, 9800.0, 1.1, 1) + bpL * 0.35;
    outR = svf(bpR, 10200.0, 1.1, 1) + bpR * 0.35;
})"},

    // 27..40: Multi-Stage Saturation, Waveshaping & Distortion
    {"datit.tube_triode", "Datit Warm Tube Triode", "Datit Distortion",
     R"(@name "12AX7 Asymmetrical Triode Stage";
@oversample 2;
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=1.0, max=12.0, default=2.8);
param p1(min=0.0, max=0.5, default=0.18);
history sagL: float = 0.0; history sagR: float = 0.0;
sample {
    let envL = slew(abs(inL), 0.002, 0.04);
    let envR = slew(abs(inR), 0.002, 0.04);
    let biasL = p1 + envL * 0.14;
    let biasR = p1 + envR * 0.14;
    let drvL = onepole(inL, 12500.0) * p0;
    let drvR = onepole(inR, 12500.0) * p0;
    let yL = tanh(drvL + biasL) - tanh(biasL);
    let yR = tanh(drvR + biasR) - tanh(biasR);
    sagL = yL; sagR = yR;
    outL = dcblock(yL + 0.06 * prev(sagL));
    outR = dcblock(yR + 0.06 * prev(sagR));
})"},

    {"datit.tape_saturation", "Datit Hysteresis Tape Sat", "Datit Distortion",
     R"(@name "Pre/De-Emphasis Hysteresis Tape Sat";
@oversample 2;
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=1.0, max=8.0, default=2.0);
history hL: float = 0.0; history hR: float = 0.0;
sample {
    let preL = biquad(inL, 3200.0, 0.7, 3.0, 6);
    let preR = biquad(inR, 3200.0, 0.7, 3.0, 6);
    let satL = tanh((preL + prev(hL) * 0.18) * p0);
    let satR = tanh((preR + prev(hR) * 0.18) * p0);
    hL = satL; hR = satR;
    outL = onepole(biquad(satL, 3200.0, 0.7, -3.0, 6), 11500.0);
    outR = onepole(biquad(satR, 3200.0, 0.7, -3.0, 6), 11500.0);
})"},

    {"datit.asym_diode", "Datit Asymmetric Diode Clip", "Datit Distortion",
     R"(@name "Germanium / Silicon Diode Pair";
@oversample 2;
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=1.0, max=15.0, default=3.5);
@inline fn diodePair(x: float, g: float) -> float {
    let d = x * g;
    return (d > 0.0) ? (d / (1.0 + d * 1.15)) : tanh(d * 0.68);
}
sample {
    outL = dcblock(onepole(diodePair(inL, p0), 9500.0));
    outR = dcblock(onepole(diodePair(inR, p0), 9500.0));
})"},

    {"datit.west_coast_fold", "Datit Lockhart Wavefolder", "Datit Distortion",
     R"(@name "Dual-Stage Lockhart Wavefolder";
@oversample 2;
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=1.0, max=10.0, default=2.5);
param p1(min=0.0, max=1.0, default=1.0);
@inline fn lockhart(v: float) -> float {
    let f1 = fold(v, -1.0, 1.0);
    return tanh(f1 * 1.35 + sin(PI * f1) * 0.25);
}
sample {
    let wL = dcblock(lockhart(inL * p0));
    let wR = dcblock(lockhart(inR * p0));
    outL = mix(inL, wL, p1);
    outR = mix(inR, wR, p1);
})"},

    {"datit.chebyshev_3", "Datit Chebyshev 3rd Harmonic", "Datit Distortion",
     R"(@name "Chebyshev T3 Odd Harmonic Shaper";
@oversample 2;
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=0.0, max=1.0, default=0.45);
@inline fn cheb3(s: float) -> float {
    let x = clamp(s, -1.0, 1.0);
    return tanh(4.0 * x * x * x - 3.0 * x);
}
sample {
    outL = dcblock(mix(inL, cheb3(inL), p0));
    outR = dcblock(mix(inR, cheb3(inR), p0));
})"},

    {"datit.chebyshev_5", "Datit Chebyshev 5th Harmonic", "Datit Distortion",
     R"(@name "Chebyshev T5 Odd/Brittle Shaper";
@oversample 2;
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=0.0, max=1.0, default=0.35);
@inline fn cheb5(s: float) -> float {
    let x = clamp(s, -1.0, 1.0);
    let x2 = x * x;
    return tanh(x * (16.0 * x2 * x2 - 20.0 * x2 + 5.0));
}
sample {
    outL = dcblock(mix(inL, cheb5(inL), p0));
    outR = dcblock(mix(inR, cheb5(inR), p0));
})"},

    {"datit.sine_shaper", "Datit Sine Saturator", "Datit Distortion",
     R"(@name "Dual-Stage Sine Fold Saturator";
@oversample 2;
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=1.0, max=6.0, default=2.0);
sample {
    let yL = sin(clamp(inL * p0, -PI, PI)) * 0.8 + tanh(inL * p0 * 0.5) * 0.2;
    let yR = sin(clamp(inR * p0, -PI, PI)) * 0.8 + tanh(inR * p0 * 0.5) * 0.2;
    outL = onepole(yL, 12000.0);
    outR = onepole(yR, 12000.0);
})"},

    {"datit.bit_quantize", "Datit Bit Depth Quantizer", "Datit Distortion",
     R"(@name "Tpdf-Dithered Bit Depth Quantizer";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=2.0, max=16.0, default=6.0);
sample {
    let steps = exp2(clamp(p0, 1.5, 16.0));
    let dither = (noise() - noise()) * (0.35 / steps);
    let qL = clamp(round((inL + dither) * steps) / steps, -1.5, 1.5);
    let qR = clamp(round((inR + dither) * steps) / steps, -1.5, 1.5);
    outL = onepole(qL, 14500.0);
    outR = onepole(qR, 14500.0);
})"},

    {"datit.slew_limiter_fx", "Datit Slew Crusher / Softener", "Datit Distortion",
     R"(@name "Asymmetric Slew Rate Softener";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=0.00002, max=0.01, default=0.0005);
sample {
    let sL = slew(inL, p0, p0 * 1.4);
    let sR = slew(inR, p0, p0 * 1.4);
    outL = dcblock(sL);
    outR = dcblock(sR);
})"},

    {"datit.rectifier_full", "Datit Full-Wave Rectifier", "Datit Distortion",
     R"(@name "DC-Blocked Full-Wave Octaver";
@oversample 2;
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=0.0, max=1.0, default=1.0);
sample {
    let recL = dcblock(tanh(abs(inL) * 2.1 - 0.4));
    let recR = dcblock(tanh(abs(inR) * 2.1 - 0.4));
    outL = mix(inL, recL, p0);
    outR = mix(inR, recR, p0);
})"},

    {"datit.rectifier_half", "Datit Half-Wave Rectifier", "Datit Distortion",
     R"(@name "DC-Blocked Half-Wave Shaper";
@oversample 2;
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=0.0, max=1.0, default=1.0);
sample {
    let recL = dcblock(tanh(max(0.0, inL) * 1.8));
    let recR = dcblock(tanh(max(0.0, inR) * 1.8));
    outL = mix(inL, recL, p0);
    outR = mix(inR, recR, p0);
})"},

    {"datit.fuzz_octave", "Datit Octave Fuzz Box", "Datit Distortion",
     R"(@name "Vintage Octave Fuzz + Tone Stack";
@oversample 2;
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=1.0, max=18.0, default=6.0);
sample {
    let fzL = tanh(abs(inL) * p0 - 0.28);
    let fzR = tanh(abs(inR) * p0 - 0.28);
    let eqL = biquad(dcblock(fzL), 1400.0, 0.9, 3.5, 4);
    let eqR = biquad(dcblock(fzR), 1400.0, 0.9, 3.5, 4);
    outL = onepole(eqL, 6200.0);
    outR = onepole(eqR, 6200.0);
})"},

    {"datit.hard_clip_aa", "Datit Hard Clipper + Filter", "Datit Distortion",
     R"(@name "2x Oversampled Soft-Knee Clipper";
@oversample 2;
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=1.0, max=10.0, default=2.5);
param p1(min=0.1, max=1.0, default=0.8);
@inline fn softHardClip(v: float, ceilV: float) -> float {
    let c = max(0.05, ceilV);
    let n = clamp(v / c, -1.5, 1.5);
    return clamp((abs(n) < 0.85) ? n : (sign(n) * (0.85 + 0.15 * tanh((abs(n) - 0.85) * 4.0))), -1.0, 1.0) * c;
}
sample {
    outL = onepole(softHardClip(inL * p0, p1), 16000.0);
    outR = onepole(softHardClip(inR * p0, p1), 16000.0);
})"},

    {"datit.crossover_clip", "Datit Crossover Distortion", "Datit Distortion",
     R"(@name "Class-B Push-Pull Crossover Distortion";
@oversample 2;
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=0.0, max=0.4, default=0.12);
@inline fn xover(v: float, dz: float) -> float {
    return (abs(v) < dz) ? (v * 0.08) : (v - sign(v) * dz * 0.92);
}
sample {
    outL = dcblock(tanh(xover(inL, p0) * 1.1));
    outR = dcblock(tanh(xover(inR, p0) * 1.1));
})"},
}};

} // namespace

std::span<const DatitModuleSpec> getDatitLibraryBank2() noexcept
{
    return kBank2;
}

} // namespace plugit::nodes
