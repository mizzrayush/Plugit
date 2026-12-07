#include "plugit/nodes/DatitLibraryNodes.h"
#include <array>

namespace plugit::nodes {

namespace {

constexpr std::array<DatitModuleSpec, 20> kBank3 = {{
    // 41..60: Delays, Diffusion, Stereo Space, Modulation & Core Dynamics
    {"datit.ping_pong_echo", "Datit Ping-Pong Echo", "Datit FX",
     R"(@name "Damped Stereo Ping-Pong Echo";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=0.05, max=0.95, default=0.35);
param p1(min=0.0, max=0.88, default=0.48);
param p2(min=0.0, max=1.0, default=0.38);
buffer dL[48000]; buffer dR[48000];
sample {
    let dSmp = clamp(p0 * SR, 64.0, 47000.0);
    let mod = sin(TAU * phasor(0.45)) * 4.5;
    let tapL = delay_read_cubic(dL, clamp(dSmp + mod, 16.0, 47500.0));
    let tapR = delay_read_cubic(dR, clamp(dSmp * 1.008 - mod, 16.0, 47500.0));
    let dampL = onepole(highpass(tapL, 90.0), 4600.0);
    let dampR = onepole(highpass(tapR, 90.0), 4600.0);
    let monoIn = 0.5 * (inL + inR);
    delay_write(dL, tanh(monoIn * 0.85 + dampR * p1));
    delay_write(dR, tanh(inR * 0.35 + dampL * p1));
    outL = mix(inL, tapL, p2);
    outR = mix(inR, tapR, p2);
})"},

    {"datit.tape_wobble_dly", "Datit Tape Flutter Delay", "Datit FX",
     R"(@name "Dual-LFO Wow & Flutter Tape Delay";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=0.04, max=0.75, default=0.25);
param p1(min=0.0, max=1.0, default=0.38);
param p2(min=0.0, max=0.85, default=0.45);
buffer dL[48000]; buffer dR[48000];
sample {
    let wow = sin(TAU * phasor(0.85)) * 16.0;
    let flutter = sin(TAU * phasor(5.7)) * 4.2;
    let dLPos = clamp(p0 * SR + wow + flutter, 16.0, 47500.0);
    let dRPos = clamp(p0 * SR * 1.015 - wow + flutter * 0.8, 16.0, 47500.0);
    let yL = onepole(delay_read_cubic(dL, dLPos), 3900.0);
    let yR = onepole(delay_read_cubic(dR, dRPos), 3900.0);
    delay_write(dL, dcblock(tanh((inL + yL * p2) * 1.15)));
    delay_write(dR, dcblock(tanh((inR + yR * p2) * 1.15)));
    outL = mix(inL, yL, p1);
    outR = mix(inR, yR, p1);
})"},

    {"datit.diffusion_tank", "Datit Schroeder Diffusion Cell", "Datit FX",
     R"(@name "4x4 Hadamard FDN Diffusion Reverb";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=0.1, max=0.88, default=0.68);
param p1(min=0.0, max=1.0, default=0.45);
buffer c1[4096]; buffer c2[4096]; buffer c3[4096]; buffer c4[4096];
sample {
    let lfo = sin(TAU * phasor(0.55)) * 6.0;
    let x1 = onepole(delay_read_cubic(c1, 1291.0 + lfo), 5200.0);
    let x2 = onepole(delay_read_cubic(c2, 1723.0 - lfo), 4900.0);
    let x3 = onepole(delay_read_cubic(c3, 2141.0 + lfo * 0.7), 4600.0);
    let x4 = onepole(delay_read_cubic(c4, 2677.0 - lfo * 0.7), 4300.0);
    let g = clamp(p0 * 0.5, 0.02, 0.47);
    let h1 = (x1 + x2 + x3 + x4) * g;
    let h2 = (x1 - x2 + x3 - x4) * g;
    let h3 = (x1 + x2 - x3 - x4) * g;
    let h4 = (x1 - x2 - x3 + x4) * g;
    delay_write(c1, tanh(inL * 0.5 + h1));
    delay_write(c2, tanh(inR * 0.5 + h2));
    delay_write(c3, tanh(inL * 0.4 + h3));
    delay_write(c4, tanh(inR * 0.4 + h4));
    let wetL = 0.5 * (x1 + x3);
    let wetR = 0.5 * (x2 + x4);
    outL = mix(inL, wetL, p1);
    outR = mix(inR, wetR, p1);
})"},

    {"datit.binaural_haas", "Datit Haas Stereo Delay", "Datit FX",
     R"(@name "Binaural Haas Precedence Shifter";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=0.0, max=25.0, default=9.0);
buffer dR[2048];
sample {
    delay_write(dR, inR);
    let dSmp = clamp(p0 * 0.001 * SR, 1.0, 2000.0);
    let delayedR = delay_read_cubic(dR, dSmp);
    let crossTone = onepole(delayedR, 7500.0);
    outL = inL + crossTone * 0.06;
    outR = crossTone * 0.96;
})"},

    {"datit.micro_chorus", "Datit Dual-LFO Chorus", "Datit FX",
     R"(@name "4-Voice Quadrature Stereo Chorus";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=0.2, max=5.0, default=1.1);
param p1(min=0.0, max=1.0, default=0.5);
buffer cL[2048]; buffer cR[2048];
sample {
    delay_write(cL, inL);
    delay_write(cR, inR);
    let ph1 = phasor(p0);
    let ph2 = phasor(p0 * 1.13);
    let l1 = delay_read_cubic(cL, 280.0 + sin(TAU * ph1) * 115.0);
    let l2 = delay_read_cubic(cL, 420.0 + cos(TAU * ph2) * 95.0);
    let r1 = delay_read_cubic(cR, 280.0 + cos(TAU * ph1) * 115.0);
    let r2 = delay_read_cubic(cR, 420.0 - sin(TAU * ph2) * 95.0);
    let wetL = onepole(0.5 * (l1 + l2), 9500.0);
    let wetR = onepole(0.5 * (r1 + r2), 9500.0);
    outL = mix(inL, wetL, p1);
    outR = mix(inR, wetR, p1);
})"},

    {"datit.barberpole_phaser", "Datit Optical Dual Phaser", "Datit FX",
     R"(@name "6-Stage Cascaded Allpass Phaser";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=0.1, max=6.0, default=0.65);
param p1(min=0.0, max=0.9, default=0.55);
history fbL: float = 0.0; history fbR: float = 0.0;
@inline fn apNotch(s: float, f: float) -> float { return s - 2.0 * svf(s, f, 1.4, 1); }
sample {
    let ph = phasor(p0);
    let sweepL = 260.0 + pow(0.5 + 0.5 * sin(TAU * ph), 1.6) * 3200.0;
    let sweepR = 260.0 + pow(0.5 + 0.5 * cos(TAU * ph), 1.6) * 3200.0;
    let sL0 = inL + prev(fbL) * p1 * 0.65;
    let sL1 = apNotch(apNotch(apNotch(sL0, sweepL), sweepL * 1.3), sweepL * 1.7);
    let sL2 = apNotch(apNotch(apNotch(sL1, sweepL * 2.1), sweepL * 2.6), sweepL * 3.1);
    fbL = tanh(sL2);
    let sR0 = inR + prev(fbR) * p1 * 0.65;
    let sR1 = apNotch(apNotch(apNotch(sR0, sweepR), sweepR * 1.3), sweepR * 1.7);
    let sR2 = apNotch(apNotch(apNotch(sR1, sweepR * 2.1), sweepR * 2.6), sweepR * 3.1);
    fbR = tanh(sR2);
    outL = mix(inL, 0.5 * (inL + sL2), p1);
    outR = mix(inR, 0.5 * (inR + sR2), p1);
})"},

    {"datit.auto_pan", "Datit Smooth Stereo AutoPan", "Datit FX",
     R"(@name "Equal-Power True Stereo AutoPan";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=0.1, max=12.0, default=1.5);
param p1(min=0.0, max=1.0, default=0.8);
sample {
    let pan = 0.5 + 0.5 * sin(TAU * phasor(p0)) * p1;
    let gainL = sqrt(clamp(1.0 - pan, 0.0, 1.0));
    let gainR = sqrt(clamp(pan, 0.0, 1.0));
    let m = 0.5 * (inL + inR);
    let widthMix = mix(inL, m, p1 * 0.7);
    let widthMixR = mix(inR, m, p1 * 0.7);
    outL = widthMix * gainL * 1.414;
    outR = widthMixR * gainR * 1.414;
})"},

    {"datit.tremolo_bias", "Datit Harmonic Bias Tremolo", "Datit FX",
     R"(@name "Tube Harmonic Bias-Shift Tremolo";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=0.5, max=16.0, default=4.5);
param p1(min=0.0, max=1.0, default=0.7);
sample {
    let lfo = 0.5 + 0.5 * sin(TAU * phasor(p0));
    let amp = 1.0 - p1 * lfo;
    let shift = p1 * (lfo - 0.5) * 0.12;
    outL = dcblock(tanh(inL * amp * 1.1 + shift) - tanh(shift));
    outR = dcblock(tanh(inR * amp * 1.1 + shift) - tanh(shift));
})"},

    {"datit.vibrato_wow", "Datit Pitch Vibrato", "Datit FX",
     R"(@name "Dual-Sine Tape Vibrato & Drift";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=1.0, max=10.0, default=5.2);
param p1(min=0.0, max=120.0, default=35.0);
buffer dL[1024]; buffer dR[1024];
sample {
    delay_write(dL, inL);
    delay_write(dR, inR);
    let lfo1 = sin(TAU * phasor(p0));
    let lfo2 = sin(TAU * phasor(p0 * 0.37)) * 0.25;
    let modL = clamp(160.0 + (lfo1 + lfo2) * p1, 4.0, 900.0);
    let modR = clamp(160.0 + (lfo1 * 0.96 - lfo2) * p1, 4.0, 900.0);
    outL = delay_read_cubic(dL, modL);
    outR = delay_read_cubic(dR, modR);
})"},

    {"datit.comb_flanger", "Datit Jet Through-Zero Flanger", "Datit FX",
     R"(@name "Through-Zero BBD Jet Flanger";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=0.05, max=4.0, default=0.45);
param p1(min=0.0, max=0.85, default=0.6);
buffer fL[1024]; buffer fR[1024];
buffer refL[256]; buffer refR[256];
sample {
    delay_write(refL, inL);
    delay_write(refR, inR);
    let dryL = delay_read_cubic(refL, 96.0);
    let dryR = delay_read_cubic(refR, 96.0);
    let dL = clamp(18.0 + (0.5 + 0.5 * sin(TAU * phasor(p0))) * 185.0, 4.0, 900.0);
    let dR = clamp(18.0 + (0.5 + 0.5 * cos(TAU * phasor(p0 * 0.99))) * 185.0, 4.0, 900.0);
    let tapL = onepole(delay_read_cubic(fL, dL), 8500.0);
    let tapR = onepole(delay_read_cubic(fR, dR), 8500.0);
    delay_write(fL, tanh(inL + tapL * p1));
    delay_write(fR, tanh(inR + tapR * p1));
    outL = 0.65 * (dryL - tapL * 0.9);
    outR = 0.65 * (dryR - tapR * 0.9);
})"},

    {"datit.slapback_dly", "Datit Vintage 90ms Slapback", "Datit FX",
     R"(@name "Sun-Style Dual-Head Tape Slapback";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=0.02, max=0.22, default=0.09);
param p1(min=0.0, max=1.0, default=0.45);
sample {
    let delSmp = clamp(p0 * SR, 64.0, 11800.0);
    let yL = delay_tap(inL, 12000.0, delSmp);
    let yR = delay_tap(inR, 12000.0, clamp(delSmp * 1.07, 64.0, 11800.0));
    let toneL = onepole(highpass(tanh(yL * 1.25), 110.0), 3600.0);
    let toneR = onepole(highpass(tanh(yR * 1.25), 110.0), 3600.0);
    outL = mix(inL, toneL, p1);
    outR = mix(inR, toneR, p1);
})"},

    {"datit.stereo_widener", "Datit Mid-Side Stereo Widener", "Datit FX",
     R"(@name "M/S Stereo Widener + Sub Anchor";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=0.0, max=2.0, default=1.35);
sample {
    let m = 0.5 * (inL + inR);
    let sRaw = 0.5 * (inL - inR);
    let sLow = onepole(sRaw, 110.0);
    let sHi = (sRaw - sLow) * p0 + sLow * min(1.0, p0);
    let comp = 1.0 / (1.0 + max(0.0, p0 - 1.0) * 0.25);
    outL = (m + sHi) * comp;
    outR = (m - sHi) * comp;
})"},

    {"datit.mid_side_encode", "Datit M/S Encoder", "Datit Utility",
     R"(@name "Calibrated Mid/Side Encoder [-3dB]";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
sample {
    let mid = 0.70710678 * (inL + inR);
    let side = 0.70710678 * (inL - inR);
    outL = dcblock(mid);
    outR = dcblock(side);
})"},

    {"datit.mid_side_decode", "Datit M/S Decoder", "Datit Utility",
     R"(@name "Calibrated Mid/Side Decoder";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
sample {
    let l = 0.70710678 * (inL + inR);
    let r = 0.70710678 * (inL - inR);
    outL = l;
    outR = r;
})"},

    {"datit.ring_mod_fx", "Datit Balanced Ring Modulator", "Datit FX",
     R"(@name "Quadrature Diode Ring Modulator";
in inL: audio; in inR: audio; in cv1: cv;
out outL: audio; out outR: audio;
param p0(min=20.0, max=2500.0, default=240.0);
param p1(min=0.0, max=1.0, default=0.75);
sample {
    let hz = clamp(p0 * pow(2.0, cv1), 5.0, 8000.0);
    let carL = sin(TAU * phasor(hz));
    let carR = cos(TAU * phasor(hz * 1.003));
    let modL = tanh(inL * carL * 1.25);
    let modR = tanh(inR * carR * 1.25);
    outL = mix(inL, modL, p1);
    outR = mix(inR, modR, p1);
})"},

    {"datit.sr_divider", "Datit Clock Sample-Hold Divider", "Datit FX",
     R"(@name "Anti-Aliased Sample-Rate Crusher";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=500.0, max=24000.0, default=6000.0);
history prevPh: float = 0.0;
sample {
    let ph = phasor(clamp(p0, 100.0, NYQUIST));
    let trig = (ph < prev(prevPh));
    prevPh = ph;
    let hL = sah(inL, trig);
    let hR = sah(inR, trig);
    outL = onepole(hL, clamp(p0 * 0.48, 250.0, 16000.0));
    outR = onepole(hR, clamp(p0 * 0.48, 250.0, 16000.0));
})"},

    {"datit.lofi_vinyl", "Datit Vinyl Dust & Lo-Fi", "Datit FX",
     R"(@name "Vinyl Wow, Dust, Crackle & RIAA Tone";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=1200.0, max=12000.0, default=4200.0);
param p1(min=0.0, max=0.05, default=0.008);
buffer wL[1024]; buffer wR[1024];
sample {
    delay_write(wL, inL);
    delay_write(wR, inR);
    let warp = 32.0 + sin(TAU * phasor(0.55)) * 18.0 + sin(TAU * phasor(1.8)) * 4.0;
    let dL = delay_read_cubic(wL, warp);
    let dR = delay_read_cubic(wR, warp * 1.03);
    let r = noise();
    let pop = (abs(r) > 0.996) ? (r * p1 * 6.0) : (r * p1 * 0.45);
    let warmL = tanh((dL + pop) * 1.25);
    let warmR = tanh((dR + pop * 0.8) * 1.25);
    outL = highpass(svf(warmL, p0, 0.85, 0), 75.0);
    outR = highpass(svf(warmR, p0, 0.85, 0), 75.0);
})"},

    {"datit.amp_cab_sim", "Datit Cabinet Speaker EQ", "Datit FX",
     R"(@name "2x12 Guitar Cab Speaker Curve & Sat";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
sample {
    let xL = tanh(inL * 1.45);
    let xR = tanh(inR * 1.45);
    let thumpL = biquad(highpass(xL, 85.0), 135.0, 1.3, 4.0, 4);
    let thumpR = biquad(highpass(xR, 85.0), 135.0, 1.3, 4.0, 4);
    let dipL = biquad(thumpL, 520.0, 1.1, -3.5, 4);
    let dipR = biquad(thumpR, 520.0, 1.1, -3.5, 4);
    outL = svf(biquad(dipL, 2400.0, 1.2, 2.5, 4), 4100.0, 1.1, 0);
    outR = svf(biquad(dipR, 2400.0, 1.2, 2.5, 4), 4100.0, 1.1, 0);
})"},

    {"datit.soft_compressor", "Datit Smooth VCA Comp", "Datit Dynamics",
     R"(@name "Soft-Knee RMS/Peak VCA Compressor";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=0.05, max=0.95, default=0.4);
param p1(min=0.0, max=1.0, default=0.6);
param p2(min=0.5, max=2.5, default=1.1);
sample {
    let peak = max(abs(inL), abs(inR));
    let rmsSq = onepole(0.5 * (inL * inL + inR * inR), 18.0);
    let det = slew(mix(peak, sqrt(max(0.0, rmsSq)), 0.45), 0.004, 0.085);
    let thr = max(0.02, p0);
    let over = max(0.0, det - thr);
    let ratio = 1.0 + p1 * 7.0;
    let gr = 1.0 / (1.0 + over * (ratio - 1.0) / thr);
    let smoothGr = slew(gr, 0.015, 0.002);
    outL = tanh(inL * smoothGr * p2);
    outR = tanh(inR * smoothGr * p2);
})"},

    {"datit.upward_expander", "Datit Noise Gate / Expander", "Datit Dynamics",
     R"(@name "Hysteresis Smooth Gate / Expander";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=0.001, max=0.35, default=0.04);
history gateOpen: float = 0.0;
sample {
    let peak = max(abs(inL), abs(inR));
    let det = slew(peak, 0.002, 0.065);
    let thrOpen = max(0.001, p0);
    let thrClose = thrOpen * 0.72;
    let isOpen = (prev(gateOpen) > 0.5) ? (det > thrClose ? 1.0 : 0.0) : (det >= thrOpen ? 1.0 : 0.0);
    gateOpen = isOpen;
    let expGain = clamp(pow(det / thrOpen, 1.5), 0.0, 1.0);
    let g = slew(max(isOpen, expGain), 0.002, 0.09);
    outL = inL * g;
    outR = inR * g;
})"},
}};

} // namespace

std::span<const DatitModuleSpec> getDatitLibraryBank3() noexcept
{
    return kBank3;
}

} // namespace plugit::nodes
