#include "plugit/nodes/DatitLibraryNodes.h"
#include <array>

namespace plugit::nodes {

namespace {

constexpr std::array<DatitModuleSpec, 20> kBank4 = {{
    // 61..80: Mastering, Split-Band Dynamics, Analysis & Precision Modulators
    {"datit.brickwall_clip", "Datit Zero-Latency Safety Clipper", "Datit Dynamics",
     R"(@name "Soft-Knee Mastering Brickwall Clipper";
@oversample 2;
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=0.1, max=1.0, default=0.95);
param p1(min=1.0, max=4.0, default=1.0);
@inline fn kneeClip(x: float, ceilV: float) -> float {
    let c = max(0.05, ceilV);
    let a = abs(x);
    let knee = c * 0.82;
    return (a <= knee) ? x : (sign(x) * min(c, knee + (c - knee) * tanh((a - knee) / max(0.02, c - knee))));
}
sample {
    outL = kneeClip(inL * p1, p0);
    outR = kneeClip(inR * p1, p0);
})"},

    {"datit.transient_boost", "Datit Attack Transient Designer", "Datit Dynamics",
     R"(@name "Differential-Envelope Transient Shaper";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=-1.0, max=2.0, default=0.8);
sample {
    let rect = 0.5 * (abs(inL) + abs(inR));
    let envFast = slew(rect, 0.0008, 0.022);
    let envSlow = slew(rect, 0.028, 0.11);
    let diff = clamp((envFast - envSlow) * 6.5, -0.5, 1.5);
    let punch = clamp(1.0 + diff * p0, 0.25, 3.2);
    outL = tanh(inL * punch * 0.95);
    outR = tanh(inR * punch * 0.95);
})"},

    {"datit.de_esser_hp", "Datit Split-Band De-Esser", "Datit Dynamics",
     R"(@name "Stereo Split-Band Sibilance De-Esser";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=3500.0, max=11000.0, default=6200.0);
param p1(min=0.0, max=1.0, default=0.5);
sample {
    let sibL = svf(inL, p0, 1.2, 2);
    let sibR = svf(inR, p0, 1.2, 2);
    let lowL = inL - sibL;
    let lowR = inR - sibR;
    let env = slew(max(abs(sibL), abs(sibR)), 0.0008, 0.032);
    let atten = 1.0 - clamp(env * 3.5 * p1, 0.0, 0.88);
    let smoothAtten = slew(atten, 0.001, 0.04);
    outL = lowL + sibL * smoothAtten;
    outR = lowR + sibR * smoothAtten;
})"},

    {"datit.env_follow_fast", "Datit Fast Envelope Follower", "Datit Analysis",
     R"(@name "Stereo Precision Envelope Follower";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=0.001, max=0.25, default=0.015);
sample {
    let eL = slew(abs(inL), 0.0008, p0);
    let eR = slew(abs(inR), 0.0008, p0);
    outL = onepole(eL, 280.0);
    outR = onepole(eR, 280.0);
})"},

    {"datit.rms_detector", "Datit Smooth RMS Meter", "Datit Analysis",
     R"(@name "True Stereo RMS Power Envelope";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
sample {
    let pwrL = onepole(inL * inL, 14.0);
    let pwrR = onepole(inR * inR, 14.0);
    outL = sqrt(max(0.0, pwrL));
    outR = sqrt(max(0.0, pwrR));
})"},

    {"datit.peak_hold", "Datit Peak Hold Envelope", "Datit Analysis",
     R"(@name "Stereo Peak Hold Envelope Follower";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
sample {
    outL = slew(abs(inL), 0.00015, 0.35);
    outR = slew(abs(inR), 0.00015, 0.35);
})"},

    {"datit.auto_gain", "Datit Adaptive RMS Leveler", "Datit Dynamics",
     R"(@name "Program-Adaptive RMS AGC Leveler";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=0.05, max=0.6, default=0.22);
sample {
    let sumSq = 0.5 * (inL * inL + inR * inR);
    let rms = sqrt(max(1.0e-5, onepole(sumSq, 4.5)));
    let rawG = clamp(p0 / rms, 0.2, 4.0);
    let g = slew(rawG, 0.08, 0.04);
    outL = tanh(inL * g);
    outR = tanh(inR * g);
})"},

    {"datit.sub_mono_maker", "Datit Mono Low-End Maker", "Datit Mastering",
     R"(@name "Linkwitz-Riley 4th-Order Sub Monoizer";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=40.0, max=280.0, default=120.0);
sample {
    let fc = clamp(p0, 35.0, 350.0);
    let loL = svf(svf(inL, fc, 0.707, 0), fc, 0.707, 0);
    let loR = svf(svf(inR, fc, 0.707, 0), fc, 0.707, 0);
    let hiL = inL - loL;
    let hiR = inR - loR;
    let loMono = 0.5 * (loL + loR);
    outL = loMono + hiL;
    outR = loMono + hiR;
})"},

    // 69..80: Precision CV Modulators, Utility & Math Kernels
    {"datit.lfo_sine_skew", "Datit Skewed Sine LFO", "Datit Modulation",
     R"(@name "Phase-Skewed Morphing Sine LFO";
out outL: audio; out outR: audio;
param p0(min=0.05, max=20.0, default=1.5);
param p1(min=0.1, max=0.9, default=0.5);
sample {
    let sk = clamp(p1, 0.05, 0.95);
    let ph = phasor(p0);
    let wL = (ph < sk) ? (0.5 * ph / sk) : (0.5 + 0.5 * (ph - sk) / (1.0 - sk));
    let phR = fract(ph + 0.25);
    let wR = (phR < sk) ? (0.5 * phR / sk) : (0.5 + 0.5 * (phR - sk) / (1.0 - sk));
    outL = sin(TAU * wL);
    outR = sin(TAU * wR);
})"},

    {"datit.lfo_drift", "Datit Analog Dual Drift LFO", "Datit Modulation",
     R"(@name "3-Harmonic Incommensurate Analog Drift";
out outL: audio; out outR: audio;
param p0(min=0.05, max=8.0, default=0.35);
sample {
    let a = 0.55 * sin(TAU * phasor(p0));
    let b = 0.30 * sin(TAU * phasor(p0 * 1.61803));
    let c = 0.15 * cos(TAU * phasor(p0 * 2.23606));
    outL = a + b + c;
    outR = 0.55 * cos(TAU * phasor(p0 * 0.93)) + 0.30 * cos(TAU * phasor(p0 * 1.41421)) - 0.15 * sin(TAU * phasor(p0 * 1.73205));
})"},

    {"datit.decay_trig_env", "Datit Audio Trig Exponential Env", "Datit Modulation",
     R"(@name "Zero-Crossing Retriggering AD Envelope";
in inL: audio;
out outL: audio; out outR: audio;
param p0(min=0.005, max=2.0, default=0.22);
param p1(min=0.0005, max=0.25, default=0.003);
history prevTrig: float = 0.0; history env: float = 0.0; history atkStage: float = 0.0;
sample {
    let rising = (inL > 0.45 && prev(prevTrig) <= 0.45);
    prevTrig = inL;
    let inAtk = rising ? 1.0 : ((prev(env) >= 0.985) ? 0.0 : prev(atkStage));
    atkStage = inAtk;
    let atkCoef = exp(-INV_SR / max(0.0003, p1));
    let decCoef = exp(-INV_SR / max(0.002, p0));
    let cur = (inAtk > 0.5) ? (1.0 - (1.0 - prev(env)) * atkCoef) : (prev(env) * decCoef);
    env = clamp(cur, 0.0, 1.0);
    outL = env;
    outR = env;
})"},

    {"datit.quad_curve", "Datit Power Shaper Curve", "Datit Math",
     R"(@name "Symmetrical Power Response Curve";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=0.25, max=4.0, default=2.0);
sample {
    outL = sign(inL) * pow(clamp(abs(inL), 0.0, 4.0), p0);
    outR = sign(inR) * pow(clamp(abs(inR), 0.0, 4.0), p0);
})"},

    {"datit.step_quantizer", "Datit Stepped Staircase Quantizer", "Datit Math",
     R"(@name "Soft-Edge Stepped Staircase Quantizer";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=2.0, max=24.0, default=8.0);
sample {
    let steps = clamp(round(p0), 2.0, 32.0);
    let qL = round(inL * steps) / steps;
    let qR = round(inR * steps) / steps;
    outL = slew(qL, 0.0004, 0.0004);
    outR = slew(qR, 0.0004, 0.0004);
})"},

    {"datit.cv_inertia", "Datit Portamento Glide Slew", "Datit Modulation",
     R"(@name "Stereo Exponential Portamento Glide";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=0.001, max=1.0, default=0.06);
sample {
    outL = slew(inL, p0, p0);
    outR = slew(inR, p0, p0);
})"},

    {"datit.polar_invert", "Datit Polarity Inverter", "Datit Utility",
     R"(@name "Calibrated Phase Inverter";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
sample {
    outL = -inL;
    outR = -inR;
})"},

    {"datit.soft_rectify", "Datit Smooth Rectifier", "Datit Math",
     R"(@name "Hyperbolic Smooth Full-Wave Rectifier";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
sample {
    let rL = sqrt(inL * inL + 0.001) - 0.03162278;
    let rR = sqrt(inR * inR + 0.001) - 0.03162278;
    outL = dcblock(rL);
    outR = dcblock(rR);
})"},

    {"datit.db_attenuator", "Datit Precise dB Trim", "Datit Utility",
     R"(@name "Smoothed Stereo dB Trim Attenuator";
in inL: audio; in inR: audio; in cv1: cv;
out outL: audio; out outR: audio;
param p0(min=-48.0, max=12.0, default=0.0);
sample {
    let targetGain = dbtoa(clamp(p0 + cv1 * 12.0, -60.0, 18.0));
    let smoothGain = slew(targetGain, 0.005, 0.005);
    outL = inL * smoothGain;
    outR = inR * smoothGain;
})"},

    {"datit.z1_diff", "Datit 1-Sample Differentiator", "Datit Math",
     R"(@name "Matched Stereo 1-Sample Differentiator";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
sample {
    outL = clamp((inL - z1(inL)) * 1.414, -2.0, 2.0);
    outR = clamp((inR - z1(inR)) * 1.414, -2.0, 2.0);
})"},

    {"datit.z1_integrator", "Datit Leaky z^-1 Integrator", "Datit Math",
     R"(@name "Gain-Normalized Leaky Integrator";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=0.8, max=0.999, default=0.99);
history sL: float = 0.0; history sR: float = 0.0;
sample {
    let k = clamp(p0, 0.5, 0.9995);
    let norm = 1.0 - k;
    let yL = tanh(inL * norm * 4.0 + prev(sL) * k);
    let yR = tanh(inR * norm * 4.0 + prev(sR) * k);
    sL = yL; sR = yR;
    outL = yL;
    outR = yR;
})"},

    {"datit.random_walk_lfo", "Datit Sample-Hold Smooth Random", "Datit Modulation",
     R"(@name "Interpolated Random-Walk Smooth LFO";
out outL: audio; out outR: audio;
param p0(min=0.2, max=12.0, default=2.0);
param p1(min=0.01, max=0.5, default=0.12);
history prevPh: float = 0.0;
sample {
    let ph = phasor(p0);
    let trig = (ph < prev(prevPh));
    prevPh = ph;
    let targetL = sah(noise(), trig);
    let targetR = sah(noise(), trig);
    outL = slew(targetL, p1, p1);
    outR = slew(targetR, p1, p1);
})"},
}};

} // namespace

std::span<const DatitModuleSpec> getDatitLibraryBank4() noexcept
{
    return kBank4;
}

} // namespace plugit::nodes
