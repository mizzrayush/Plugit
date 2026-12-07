#include "plugit/nodes/DatitLibraryNodes.h"
#include <array>

namespace plugit::nodes {

namespace {

constexpr std::array<DatitModuleSpec, 20> kBank1 = {{
    // 1..12: Multi-Stage Filters & EQs
    {"datit.diode_ladder", "Datit Diode Ladder LPF", "Datit Filters",
     R"(@name "Diode Ladder 4-Pole LPF";
@oversample 2;
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv;
out outL: audio; out outR: audio;
param p0(min=40.0, max=18000.0, default=1400.0, skew=0.35);
param p1(min=0.0, max=4.2, default=1.4);
param p2(min=0.5, max=6.0, default=1.3);
history s1L: float = 0.0; history s2L: float = 0.0; history s3L: float = 0.0; history s4L: float = 0.0;
history s1R: float = 0.0; history s2R: float = 0.0; history s3R: float = 0.0; history s4R: float = 0.0;
@inline fn diodeSat(v: float) -> float { return tanh(v * 0.85); }
sample {
    let fc = clamp(p0 * pow(2.0, cv1 * 2.0), 25.0, NYQUIST * 0.78);
    let g = clamp(tan(PI * fc * INV_SR), 0.001, 0.92);
    let k = clamp(p1 + cv2 * 1.2, 0.0, 4.15);
    let gNorm = g / (1.0 + g);
    let fbL = diodeSat(prev(s4L));
    let uL = diodeSat((inL * p2) - k * fbL) + 0.15 * k * inL * p2;
    let y1L = prev(s1L) + gNorm * (uL - prev(s1L));
    let y2L = prev(s2L) + gNorm * (diodeSat(y1L) - prev(s2L));
    let y3L = prev(s3L) + gNorm * (diodeSat(y2L) - prev(s3L));
    let y4L = prev(s4L) + gNorm * (diodeSat(y3L) - prev(s4L));
    s1L = y1L; s2L = y2L; s3L = y3L; s4L = y4L;
    let fbR = diodeSat(prev(s4R));
    let uR = diodeSat((inR * p2) - k * fbR) + 0.15 * k * inR * p2;
    let y1R = prev(s1R) + gNorm * (uR - prev(s1R));
    let y2R = prev(s2R) + gNorm * (diodeSat(y1R) - prev(s2R));
    let y3R = prev(s3R) + gNorm * (diodeSat(y2R) - prev(s3R));
    let y4R = prev(s4R) + gNorm * (diodeSat(y3R) - prev(s4R));
    s1R = y1R; s2R = y2R; s3R = y3R; s4R = y4R;
    outL = dcblock(y4L);
    outR = dcblock(y4R);
})"},

    {"datit.sallen_key_lpf", "Datit Sallen-Key LPF", "Datit Filters",
     R"(@name "Sallen-Key Resonant LPF";
@oversample 2;
in inL: audio; in inR: audio; in cv1: cv;
out outL: audio; out outR: audio;
param p0(min=40.0, max=16000.0, default=1800.0, skew=0.35);
param p1(min=0.5, max=9.0, default=1.8);
history z1L: float = 0.0; history z2L: float = 0.0;
history z1R: float = 0.0; history z2R: float = 0.0;
sample {
    let fc = clamp(p0 * pow(2.0, cv1 * 2.0), 30.0, NYQUIST * 0.8);
    let g = clamp(tan(PI * fc * INV_SR), 0.001, 0.9);
    let k = clamp((p1 - 0.5) * 0.23, 0.0, 1.92);
    let den = 1.0 + g * (g + (2.0 - k));
    let hpL = (inL - (2.0 + g - k) * prev(z1L) - prev(z2L)) / den;
    let bpL = tanh((g * hpL + prev(z1L)) * 1.15);
    let lpL = g * bpL + prev(z2L);
    z1L = 2.0 * bpL - prev(z1L); z2L = 2.0 * lpL - prev(z2L);
    let hpR = (inR - (2.0 + g - k) * prev(z1R) - prev(z2R)) / den;
    let bpR = tanh((g * hpR + prev(z1R)) * 1.15);
    let lpR = g * bpR + prev(z2R);
    z1R = 2.0 * bpR - prev(z1R); z2R = 2.0 * lpR - prev(z2R);
    outL = dcblock(lpL);
    outR = dcblock(lpR);
})"},

    {"datit.korg35_hpf", "Datit MS-Style Resonant HPF", "Datit Filters",
     R"(@name "MS-Style Dual Resonant HPF";
@oversample 2;
in inL: audio; in inR: audio; in cv1: cv;
out outL: audio; out outR: audio;
param p0(min=30.0, max=12000.0, default=420.0, skew=0.35);
param p1(min=0.5, max=10.0, default=2.2);
history hpL1: float = 0.0; history hpR1: float = 0.0;
sample {
    let fc = clamp(p0 + cv1 * 2400.0, 25.0, NYQUIST * 0.82);
    let hpA = svf(inL, fc, clamp(p1 * 0.7, 0.5, 8.0), 2);
    let satL = tanh(hpA * 1.35 + prev(hpL1) * 0.12);
    hpL1 = satL;
    outL = svf(satL, fc * 1.03, p1, 2);
    let hpB = svf(inR, fc, clamp(p1 * 0.7, 0.5, 8.0), 2);
    let satR = tanh(hpB * 1.35 + prev(hpR1) * 0.12);
    hpR1 = satR;
    outR = svf(satR, fc * 1.03, p1, 2);
})"},

    {"datit.allpass_disp", "Datit Phase Disperser", "Datit Filters",
     R"(@name "4-Stage Allpass Disperser";
in inL: audio; in inR: audio; in cv1: cv;
out outL: audio; out outR: audio;
param p0(min=80.0, max=6000.0, default=650.0, skew=0.35);
param p1(min=0.5, max=8.0, default=1.6);
param p2(min=-0.85, max=0.85, default=0.35);
history fbL: float = 0.0; history fbR: float = 0.0;
@inline fn apStep(sig: float, hz: float, q: float) -> float {
    return sig - 2.0 * svf(sig, hz, q, 1);
}
sample {
    let f1 = clamp(p0 * pow(2.0, cv1), 40.0, NYQUIST * 0.8);
    let s1L = apStep(inL + prev(fbL) * p2, f1, p1);
    let s2L = apStep(s1L, clamp(f1 * 1.37, 40.0, NYQUIST * 0.82), p1);
    let s3L = apStep(s2L, clamp(f1 * 1.89, 40.0, NYQUIST * 0.84), p1);
    let s4L = apStep(s3L, clamp(f1 * 2.41, 40.0, NYQUIST * 0.86), p1);
    fbL = tanh(s4L);
    let s1R = apStep(inR + prev(fbR) * p2, f1 * 1.04, p1);
    let s2R = apStep(s1R, clamp(f1 * 1.42, 40.0, NYQUIST * 0.82), p1);
    let s3R = apStep(s2R, clamp(f1 * 1.95, 40.0, NYQUIST * 0.84), p1);
    let s4R = apStep(s3R, clamp(f1 * 2.49, 40.0, NYQUIST * 0.86), p1);
    fbR = tanh(s4R);
    outL = 0.5 * (inL + s4L);
    outR = 0.5 * (inR + s4R);
})"},

    {"datit.dc_blocker", "Datit DC Blocker HP", "Datit Filters",
     R"(@name "Dual-Stage DC & Infrasonic Blocker";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=5.0, max=120.0, default=18.0);
history x1L: float = 0.0; history y1L: float = 0.0;
history x1R: float = 0.0; history y1R: float = 0.0;
state poleR: float = 0.996;
control {
    poleR = clamp(1.0 - (TAU * clamp(p0, 3.0, 200.0) * INV_SR), 0.96, 0.9995);
}
sample {
    let yL = inL - prev(x1L) + poleR * prev(y1L);
    x1L = inL; y1L = yL;
    let yR = inR - prev(x1R) + poleR * prev(y1R);
    x1R = inR; y1R = yR;
    outL = highpass(yL, clamp(p0, 3.0, 200.0));
    outR = highpass(yR, clamp(p0, 3.0, 200.0));
})"},

    {"datit.tilt_eq", "Datit Baxandall Tilt EQ", "Datit Filters",
     R"(@name "Baxandall Console Tilt EQ";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=-12.0, max=12.0, default=0.0);
param p1(min=220.0, max=2400.0, default=750.0, skew=0.45);
sample {
    let pivot = clamp(p1, 120.0, 4000.0);
    let tiltDb = p0 * 0.5;
    let l1 = biquad(inL, pivot * 0.45, 0.65, -tiltDb, 5);
    let h1 = biquad(l1, pivot * 1.9, 0.65, tiltDb, 6);
    let l2 = biquad(inR, pivot * 0.45, 0.65, -tiltDb, 5);
    let h2 = biquad(l2, pivot * 1.9, 0.65, tiltDb, 6);
    outL = tanh(h1 * 0.98) * 1.02;
    outR = tanh(h2 * 0.98) * 1.02;
})"},

    {"datit.resonant_notch", "Datit Sweeping Notch", "Datit Filters",
     R"(@name "Dual Cascaded Sweeping Notch";
in inL: audio; in inR: audio; in cv1: cv;
out outL: audio; out outR: audio;
param p0(min=60.0, max=12000.0, default=900.0, skew=0.35);
param p1(min=0.5, max=16.0, default=4.5);
param p2(min=0.0, max=4.0, default=0.35);
sample {
    let mod = sin(TAU * phasor(clamp(p2, 0.01, 10.0))) * (p2 > 0.01 ? 0.35 : 0.0);
    let fA = clamp(p0 * pow(2.0, cv1 + mod), 40.0, NYQUIST * 0.85);
    let fB = clamp(fA * 1.618, 40.0, NYQUIST * 0.88);
    let nL = svf(inL, fA, p1, 3);
    let nR = svf(inR, fA * 1.03, p1, 3);
    outL = svf(nL, fB, max(0.7, p1 * 0.75), 3);
    outR = svf(nR, fB * 0.97, max(0.7, p1 * 0.75), 3);
})"},

    {"datit.vowel_formant", "Datit Vowel Formant Filter", "Datit Filters",
     R"(@name "3-Formant A-E-I-O-U Morph";
in inL: audio; in inR: audio; in cv1: cv;
out outL: audio; out outR: audio;
param p0(min=0.0, max=1.0, default=0.3);
param p1(min=2.0, max=18.0, default=7.5);
@inline fn formantPair(sig: float, f1: float, f2: float, f3: float, q: float) -> float {
    return 0.55 * svf(sig, f1, q, 1) + 0.38 * svf(sig, f2, q * 1.15, 1) + 0.22 * svf(sig, f3, q * 1.3, 1);
}
sample {
    let m = clamp(p0 + cv1 * 0.5, 0.0, 1.0) * 4.0;
    let f1 = (m < 1.0) ? mix(730.0, 530.0, m)
           : ((m < 2.0) ? mix(530.0, 270.0, m - 1.0)
           : ((m < 3.0) ? mix(270.0, 500.0, m - 2.0) : mix(500.0, 300.0, m - 3.0)));
    let f2 = (m < 1.0) ? mix(1090.0, 1840.0, m)
           : ((m < 2.0) ? mix(1840.0, 2290.0, m - 1.0)
           : ((m < 3.0) ? mix(2290.0, 840.0, m - 2.0) : mix(840.0, 870.0, m - 3.0)));
    let f3 = (m < 2.0) ? mix(2440.0, 3010.0, m * 0.5) : mix(3010.0, 2240.0, (m - 2.0) * 0.5);
    outL = tanh(formantPair(inL, f1, f2, f3, p1) * 1.2);
    outR = tanh(formantPair(inR, f1 * 1.01, f2 * 0.99, f3, p1) * 1.2);
})"},

    {"datit.comb_fb", "Datit Feedback Comb", "Datit Filters",
     R"(@name "Damped Stereo Feedback Comb";
in inL: audio; in inR: audio; in cv1: cv;
out outL: audio; out outR: audio;
param p0(min=4.0, max=1000.0, default=120.0);
param p1(min=-0.95, max=0.95, default=0.72);
param p2(min=800.0, max=16000.0, default=6500.0);
buffer bL[2048]; buffer bR[2048];
sample {
    let dBase = clamp(p0 + cv1 * 40.0, 2.0, 2040.0);
    let rL = onepole(delay_read_cubic(bL, dBase), p2);
    let rR = onepole(delay_read_cubic(bR, clamp(dBase * 1.025, 2.0, 2040.0)), p2);
    let yL = tanh(inL + rL * p1);
    let yR = tanh(inR + rR * p1);
    delay_write(bL, dcblock(yL));
    delay_write(bR, dcblock(yR));
    outL = yL;
    outR = yR;
})"},

    {"datit.comb_ff", "Datit Feedforward Comb", "Datit Filters",
     R"(@name "Dual-Tap Feedforward Comb";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=2.0, max=800.0, default=64.0);
param p1(min=-1.0, max=1.0, default=0.65);
buffer bL[1024]; buffer bR[1024];
sample {
    delay_write(bL, inL);
    delay_write(bR, inR);
    let t1L = delay_read_cubic(bL, clamp(p0, 1.5, 1000.0));
    let t2L = onepole(delay_read_cubic(bL, clamp(p0 * 1.5, 1.5, 1000.0)), 4800.0);
    let t1R = delay_read_cubic(bR, clamp(p0 * 1.04, 1.5, 1000.0));
    let t2R = onepole(delay_read_cubic(bR, clamp(p0 * 1.54, 1.5, 1000.0)), 4800.0);
    outL = 0.55 * (inL + t1L * p1 - 0.35 * t2L * p1);
    outR = 0.55 * (inR + t1R * p1 - 0.35 * t2R * p1);
})"},

    {"datit.sub_bass_shelf", "Datit Warm Sub Shelf", "Datit Filters",
     R"(@name "Pultec-Style Sub Bass Shelf";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=40.0, max=320.0, default=110.0);
param p1(min=-12.0, max=12.0, default=4.5);
sample {
    let boostL = biquad(inL, p0, 0.65, p1, 5);
    let dipL = biquad(boostL, clamp(p0 * 2.1, 80.0, 900.0), 0.9, -abs(p1) * 0.25, 4);
    let boostR = biquad(inR, p0, 0.65, p1, 5);
    let dipR = biquad(boostR, clamp(p0 * 2.1, 80.0, 900.0), 0.9, -abs(p1) * 0.25, 4);
    let subL = onepole(dipL, p0);
    let subR = onepole(dipR, p0);
    outL = (dipL - subL) + tanh(subL * 1.15) * 0.92;
    outR = (dipR - subR) + tanh(subR * 1.15) * 0.92;
})"},

    {"datit.air_exciter", "Datit Air High Shelf", "Datit Filters",
     R"(@name "Air Shelf & Harmonic Exciter";
in inL: audio; in inR: audio;
out outL: audio; out outR: audio;
param p0(min=3500.0, max=16000.0, default=8500.0);
param p1(min=0.0, max=12.0, default=3.5);
sample {
    let shL = biquad(inL, p0, 0.707, p1, 6);
    let shR = biquad(inR, p0, 0.707, p1, 6);
    let hiL = highpass(inL, p0 * 0.85);
    let hiR = highpass(inR, p0 * 0.85);
    let drive = 1.0 + p1 * 0.25;
    let excL = dcblock(tanh(hiL * drive + 0.08) - tanh(0.08));
    let excR = dcblock(tanh(hiR * drive + 0.08) - tanh(0.08));
    outL = shL + excL * (p1 / 12.0) * 0.28;
    outR = shR + excR * (p1 / 12.0) * 0.28;
})"},

    // 13..20: Physical & Virtual Analog Synths
    {"datit.karplus_pluck", "Datit Karplus Pluck", "Datit Synth",
     R"(@name "Karplus-Strong Waveguide String";
in inL: audio; in cv1: cv;
out outL: audio; out outR: audio;
param p0(min=45.0, max=1500.0, default=196.0);
param p1(min=0.85, max=0.998, default=0.985);
param p2(min=1200.0, max=14000.0, default=4600.0);
buffer strL[4096]; buffer strR[4096];
history apL: float = 0.0; history apR: float = 0.0;
sample {
    let hz = clamp(p0 * pow(2.0, cv1), 30.0, 2400.0);
    let dL = clamp(SR / hz, 4.0, 4090.0);
    let dR = clamp(dL * 1.0025, 4.0, 4090.0);
    let tapL = delay_read_cubic(strL, dL);
    let tapR = delay_read_cubic(strR, dR);
    let lpL = onepole(tapL, p2);
    let lpR = onepole(tapR, p2);
    let dispL = lpL * 0.65 + prev(apL) * 0.35;
    let dispR = lpR * 0.65 + prev(apR) * 0.35;
    apL = lpL; apR = lpR;
    let yL = tanh((inL * 0.85 + dispL * p1) * 1.05);
    let yR = tanh((inL * 0.85 + dispR * p1) * 1.05);
    delay_write(strL, dcblock(yL));
    delay_write(strR, dcblock(yR));
    outL = yL;
    outR = yR;
})"},

    {"datit.pm_bell", "Datit 2-Op PM Bell", "Datit Synth",
     R"(@name "4-Op Inharmonic PM Bell";
in inL: audio; in cv1: cv;
out outL: audio; out outR: audio;
param p0(min=40.0, max=2000.0, default=330.0);
param p1(min=0.0, max=6.0, default=2.4);
param p2(min=0.0, max=1.0, default=0.35);
sample {
    let hz = clamp(p0 * pow(2.0, cv1), 20.0, 8000.0);
    let m1 = sin(TAU * phasor(hz * 3.5));
    let m2 = sin(TAU * phasor(hz * 5.41)) * p2;
    let carL = sin(TAU * phasor(hz) + (m1 + m2) * p1);
    let carR = sin(TAU * phasor(hz * 1.003) + (m1 - m2) * p1);
    let body = sin(TAU * phasor(hz * 2.0)) * 0.25;
    outL = (carL * 0.42 + body * 0.2) + inL;
    outR = (carR * 0.42 + body * 0.2) + inL;
})"},

    {"datit.phase_mod_bass", "Datit FM Deep Bass", "Datit Synth",
     R"(@name "Feedback FM Sub & Growl Bass";
in cv1: cv; in cv2: cv;
out outL: audio; out outR: audio;
param p0(min=30.0, max=400.0, default=65.0);
param p1(min=0.0, max=5.0, default=1.8);
history selfFb: float = 0.0;
sample {
    let hz = clamp(p0 * pow(2.0, cv1), 20.0, 2000.0);
    let modIdx = clamp(p1 + cv2 * 1.5, 0.0, 6.0);
    let mod = sin(TAU * phasor(hz) + prev(selfFb) * 0.45);
    selfFb = mod;
    let sub = sin(TAU * phasor(hz * 0.5));
    let fm = sin(TAU * phasor(hz) + mod * modIdx);
    let mono = tanh((fm * 0.7 + sub * 0.55) * 1.2) * 0.55;
    outL = mono;
    outR = mono;
})"},

    {"datit.wavefolder_osc", "Datit West-Coast Fold Osc", "Datit Synth",
     R"(@name "Buchla Multi-Stage Wavefolder Synth";
@oversample 2;
in cv1: cv; in cv2: cv;
out outL: audio; out outR: audio;
param p0(min=30.0, max=2000.0, default=110.0);
param p1(min=1.0, max=8.0, default=3.2);
param p2(min=-0.5, max=0.5, default=0.08);
sample {
    let f = clamp(p0 * pow(2.0, cv1), 20.0, 8000.0);
    let ph = phasor(f);
    let tri = 1.0 - 4.0 * abs(ph - 0.5);
    let sine = sin(TAU * ph);
    let core = mix(sine, tri, 0.35);
    let drive = clamp(p1 + cv2 * 2.0, 0.8, 10.0);
    let f1 = fold(core * drive + p2, -1.0, 1.0);
    let f2 = fold(f1 * 1.65 - p2 * 0.5, -1.0, 1.0);
    outL = dcblock(tanh(f2 * 0.9)) * 0.5;
    outR = dcblock(tanh(fold(f1 * 1.68 + p2 * 0.4, -1.0, 1.0) * 0.9)) * 0.5;
})"},

    {"datit.supersaw_core", "Datit Triple Detuned Saw", "Datit Synth",
     R"(@name "5-Voice Stereo Supersaw Core";
in cv1: cv;
out outL: audio; out outR: audio;
param p0(min=40.0, max=2000.0, default=146.8);
param p1(min=0.0, max=0.05, default=0.015);
@inline fn polySaw(freq: float) -> float {
    let p = phasor(freq);
    return 2.0 * p - 1.0;
}
sample {
    let f = clamp(p0 * pow(2.0, cv1), 20.0, 6000.0);
    let d = p1;
    let sC = polySaw(f);
    let s1 = polySaw(f * (1.0 + d * 0.45));
    let s2 = polySaw(f * (1.0 - d * 0.45));
    let s3 = polySaw(f * (1.0 + d));
    let s4 = polySaw(f * (1.0 - d));
    let mixL = 0.22 * (sC + 0.85 * s1 + 0.55 * s2 + 0.9 * s3 + 0.35 * s4);
    let mixR = 0.22 * (sC + 0.55 * s1 + 0.85 * s2 + 0.35 * s3 + 0.9 * s4);
    outL = highpass(mixL, 45.0);
    outR = highpass(mixR, 45.0);
})"},

    {"datit.hard_sync_lead", "Datit Hard-Sync Lead Osc", "Datit Synth",
     R"(@name "Hard-Sync Lead w/ Anti-Click";
@oversample 2;
in cv1: cv; in cv2: cv;
out outL: audio; out outR: audio;
param p0(min=40.0, max=1500.0, default=220.0);
param p1(min=1.0, max=7.0, default=2.45);
history lastM: float = 0.0;
sample {
    let f = clamp(p0 * pow(2.0, cv1), 20.0, 4000.0);
    let m = phasor(f);
    let trig = (m < prev(lastM));
    lastM = m;
    let ratio = clamp(p1 + cv2 * 1.5, 1.0, 9.0);
    let sl = 2.0 * phasor(f * ratio, trig) - 1.0;
    let window = smoothstep(0.0, 0.06, 1.0 - m);
    let sig = tanh(sl * window * 1.25) * 0.42;
    outL = dcblock(sig);
    outR = outL;
})"},

    {"datit.ring_drone", "Datit Harmonic Ring Drone", "Datit Synth",
     R"(@name "Dual Quadrature Ring Drone";
in cv1: cv;
out outL: audio; out outR: audio;
param p0(min=40.0, max=800.0, default=98.0);
param p1(min=1.0, max=7.0, default=2.718);
sample {
    let f = clamp(p0 * pow(2.0, cv1), 20.0, 2000.0);
    let c1 = sin(TAU * phasor(f));
    let c2 = sin(TAU * phasor(f * 0.5)) * 0.45;
    let mL = sin(TAU * phasor(f * p1));
    let mR = cos(TAU * phasor(f * p1 * 1.007));
    outL = tanh((c1 * mL + c2) * 0.75) * 0.48;
    outR = tanh((c1 * mR + c2) * 0.75) * 0.48;
})"},

    {"datit.sub_harmonics", "Datit Dual Sub Divider", "Datit Synth",
     R"(@name "Octave Sub & Fifth Generator";
in cv1: cv;
out outL: audio; out outR: audio;
param p0(min=40.0, max=1000.0, default=110.0);
param p1(min=0.0, max=1.0, default=0.5);
sample {
    let f = clamp(p0 * pow(2.0, cv1), 20.0, 2000.0);
    let o1 = sin(TAU * phasor(f * 0.5));
    let o2 = tanh(sin(TAU * phasor(f * 0.25)) * 1.35);
    let fifth = sin(TAU * phasor(f * 0.75)) * 0.22;
    let mono = 0.42 * (mix(o1, o2, p1) + fifth * p1);
    outL = mono;
    outR = mono;
})"},
}};

} // namespace

std::span<const DatitModuleSpec> getDatitLibraryBank1() noexcept
{
    return kBank1;
}

} // namespace plugit::nodes
