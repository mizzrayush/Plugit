#include "plugit/model/McpDocsIndex.h"

namespace plugit::model::detail {

std::vector<McpDatitRunnableProgram> buildDatit73ProgramsPart2()
{
    return {
        // 37. Comb Filter
        {37, "comb_filter", "Comb Filter", "Filters", true, false,
         {"Pitch MIDI", "Feedback", "Damp Hz", "Wet"},
         R"(@name "Comb Filter";
@category "Filters";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param pitch(min=24.0, max=84.0, default=48.0);
param fb(min=-0.92, max=0.92, default=0.72);
param damp(min=600.0, max=16000.0, default=5500.0, skew=0.35);
param wet(min=0.0, max=1.0, default=0.58);
buffer cbL[4096]; buffer cbR[4096];
sample {
    let smp = clamp(SR / mtof(clamp(pitch + cv1 * 12.0, 24.0, 96.0)), 4.0, 4000.0);
    let yL = lowpass(delay_read_cubic(cbL, smp), damp);
    let yR = lowpass(delay_read_cubic(cbR, smp), damp);
    delay_write(cbL, tanh(inL * 0.5 + yL * fb));
    delay_write(cbR, tanh(inR * 0.5 + yR * fb));
    outL = lerp(inL, yL, wet);
    outR = lerp(inR, yR, wet);
})"},
        // 38. DJ Filter
        {38, "dj_filter", "DJ Filter", "Filters", true, false,
         {"Tilt", "Resonance", "Drive"},
         R"(@name "DJ Filter";
@category "Filters";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param filter(min=-1.0, max=1.0, default=0.0);
param res(min=0.5, max=6.0, default=1.4);
param drive(min=0.8, max=3.0, default=1.05);
sample {
    let lpFc = clamp(18000.0 * exp2(min(0.0, filter) * 7.5), 40.0, NYQUIST * 0.88);
    let hpFc = clamp(25.0 * exp2(max(0.0, filter) * 7.5), 20.0, NYQUIST * 0.85);
    let lLp = svf(tanh(inL * drive), lpFc, res, 0);
    let rLp = svf(tanh(inR * drive), lpFc, res, 0);
    let lHp = svf(lLp, hpFc, res, 2);
    let rHp = svf(rLp, hpFc, res, 2);
    let bypassAmt = 0.0;
    if (abs(filter) < 0.03) { bypassAmt = 1.0; }
    outL = lerp(lHp, inL, bypassAmt);
    outR = lerp(rHp, inR, bypassAmt);
})"},
        // 39. State Variable Filter
        {39, "state_variable_filter", "State Variable Filter", "Filters", true, false,
         {"Cutoff Hz", "Resonance", "Mode"},
         R"(@name "State Variable Filter";
@category "Filters";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param cutoff(min=40.0, max=18000.0, default=1800.0, skew=0.35);
param res(min=0.5, max=12.0, default=1.8);
param drive(min=0.5, max=4.0, default=1.2);
sample {
    let fc = clamp(cutoff * pow(2.0, cv1 * 2.0), 35.0, NYQUIST * 0.88);
    outL = svf(tanh(inL * drive), fc, res, 0);
    outR = svf(tanh(inR * drive), fc, res, 0);
})"},
        // 40. Three-Band EQ
        {40, "three_band_eq", "Three-Band EQ", "Filters", true, false,
         {"Low dB", "Mid dB", "High dB"},
         R"(@name "Three-Band EQ";
@category "Filters";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param lowDb(min=-12.0, max=12.0, default=0.0);
param midDb(min=-12.0, max=12.0, default=0.0);
param highDb(min=-12.0, max=12.0, default=0.0);
sample {
    let l1 = biquad(inL, 220.0, 0.707, lowDb, 5);
    let l2 = biquad(l1, 1100.0, 0.8, midDb, 4);
    let l3 = biquad(l2, 4800.0, 0.707, highDb, 6);
    let r1 = biquad(inR, 220.0, 0.707, lowDb, 5);
    let r2 = biquad(r1, 1100.0, 0.8, midDb, 4);
    let r3 = biquad(r2, 4800.0, 0.707, highDb, 6);
    outL = l3; outR = r3;
})"},
        // 41. Tilt EQ
        {41, "tilt_eq", "Tilt EQ", "Filters", true, false,
         {"Tilt dB", "Pivot Hz"},
         R"(@name "Tilt EQ";
@category "Filters";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param tilt(min=-12.0, max=12.0, default=0.0);
param pivot(min=200.0, max=2500.0, default=780.0, skew=0.45);
sample {
    let hz = clamp(pivot, 120.0, 4000.0);
    let t = tilt * 0.5;
    outL = biquad(biquad(inL, hz * 0.5, 0.65, -t, 5), hz * 2.0, 0.65, t, 6);
    outR = biquad(biquad(inR, hz * 0.5, 0.65, -t, 5), hz * 2.0, 0.65, t, 6);
})"},
        // 42. Exciter
        {42, "exciter", "Exciter", "Distortion", true, false,
         {"Freq Hz", "Drive", "Amount"},
         R"(@name "Exciter";
@category "Distortion";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param freq(min=1200.0, max=9000.0, default=3200.0, skew=0.4);
param drive(min=1.0, max=8.0, default=3.2);
param amount(min=0.0, max=1.0, default=0.35);
sample {
    let hL = highpass(inL, clamp(freq, 800.0, 12000.0));
    let hR = highpass(inR, clamp(freq, 800.0, 12000.0));
    let excL = dcblock(tanh((hL + 0.12) * drive) - tanh(0.12 * drive));
    let excR = dcblock(tanh((hR + 0.12) * drive) - tanh(0.12 * drive));
    outL = inL + excL * amount;
    outR = inR + excR * amount;
})"},
        // 43. Fuzz
        {43, "fuzz", "Fuzz", "Distortion", true, false,
         {"Fuzz", "Tone Hz", "Level"},
         R"(@name "Fuzz";
@category "Distortion";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param fuzz(min=1.0, max=18.0, default=7.5);
param tone(min=600.0, max=9000.0, default=3200.0, skew=0.4);
param level(min=0.0, max=1.0, default=0.75);
sample {
    let fL = clamp(inL * fuzz + 0.18, -1.0, 0.85);
    let fR = clamp(inR * fuzz + 0.18, -1.0, 0.85);
    outL = lowpass(dcblock(tanh(fL * 1.8)), tone) * level;
    outR = lowpass(dcblock(tanh(fR * 1.8)), tone) * level;
})"},
        // 44. Harmonic Saturator
        {44, "harmonic_saturator", "Harmonic Saturator", "Distortion", true, false,
         {"2nd Harm", "3rd Harm", "4th Harm", "Drive"},
         R"(@name "Harmonic Saturator";
@category "Distortion";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param h2(min=0.0, max=1.0, default=0.45);
param h3(min=0.0, max=1.0, default=0.35);
param h4(min=0.0, max=1.0, default=0.15);
param drive(min=0.5, max=3.5, default=1.4);
@inline fn cheb(x: float, a2: float, a3: float, a4: float) -> float {
    let s = clamp(x, -1.2, 1.2);
    let t2 = 2.0 * s * s - 1.0;
    let t3 = 4.0 * s * s * s - 3.0 * s;
    let t4 = 8.0 * s * s * s * s - 8.0 * s * s + 1.0;
    return s + 0.25 * a2 * t2 + 0.22 * a3 * t3 + 0.15 * a4 * t4;
}
sample {
    outL = dcblock(tanh(cheb(inL * drive, h2, h3, h4)));
    outR = dcblock(tanh(cheb(inR * drive, h2, h3, h4)));
})"},
        // 45. Octave Up
        {45, "octave_up", "Octave Up", "Distortion", true, false,
         {"Octave", "Tone Hz"},
         R"(@name "Octave Up";
@category "Distortion";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param octave(min=0.0, max=1.0, default=0.72);
param tone(min=800.0, max=12000.0, default=4200.0, skew=0.35);
sample {
    let oL = lowpass(dcblock(abs(inL) * 1.4), tone);
    let oR = lowpass(dcblock(abs(inR) * 1.4), tone);
    outL = lerp(inL, oL, octave);
    outR = lerp(inR, oR, octave);
})"},
        // 46. Overdrive
        {46, "overdrive", "Overdrive", "Distortion", true, false,
         {"Drive", "Tone Hz", "Level"},
         R"(@name "Overdrive";
@category "Distortion";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param drive(min=1.0, max=14.0, default=4.5);
param tone(min=700.0, max=9000.0, default=3100.0, skew=0.4);
param level(min=0.0, max=1.0, default=0.80);
sample {
    let mL = biquad(inL, 720.0, 1.1, 6.0, 4);
    let mR = biquad(inR, 720.0, 1.1, 6.0, 4);
    outL = lowpass(tanh((mL + 0.08 * mL * mL) * drive), tone) * level;
    outR = lowpass(tanh((mR + 0.08 * mR * mR) * drive), tone) * level;
})"},
        // 47. Sample Rate Reducer
        {47, "sample_rate_reducer", "Sample Rate Reducer", "Distortion", true, false,
         {"SR Scale", "Bits", "Wet"},
         R"(@name "Sample Rate Reducer";
@category "Distortion";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param srScale(min=0.02, max=1.0, default=0.22);
param bits(min=2.0, max=16.0, default=8.0);
param wet(min=0.0, max=1.0, default=0.75);
history ph: float = 0.0; history holdL: float = 0.0; history holdR: float = 0.0;
sample {
    let np = ph + clamp(srScale, 0.01, 1.0);
    let trig = 0.0;
    if (np >= 1.0) { trig = 1.0; }
    ph = np - floor(np);
    let q = exp2(clamp(bits, 2.0, 16.0));
    let sL = prev(holdL);
    let sR = prev(holdR);
    if (trig > 0.5) { sL = round(inL * q) / q; sR = round(inR * q) / q; }
    holdL = sL; holdR = sR;
    outL = lerp(inL, sL, wet);
    outR = lerp(inR, sR, wet);
})"},
        // 48. Tube Saturation
        {48, "tube_saturation", "Tube Saturation", "Distortion", true, false,
         {"Drive", "Bias", "Tone", "Level"},
         R"(@name "Tube Saturation";
@category "Distortion";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param drive(min=0.8, max=10.0, default=2.8);
param bias(min=-0.4, max=0.4, default=0.14);
param tone(min=1200.0, max=16000.0, default=7500.0, skew=0.35);
param level(min=0.1, max=1.0, default=0.82);
sample {
    let tL = dcblock(tanh((inL + bias) * drive) - tanh(bias * drive));
    let tR = dcblock(tanh((inR + bias) * drive) - tanh(bias * drive));
    outL = lowpass(tL, tone) * level;
    outR = lowpass(tR, tone) * level;
})"},
        // 49. Vinyl
        {49, "vinyl", "Vinyl", "Distortion", true, false,
         {"Age", "Crackle", "Hiss", "Wet"},
         R"(@name "Vinyl";
@category "Distortion";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param age(min=0.0, max=1.0, default=0.50);
param crackle(min=0.0, max=1.0, default=0.25);
param hiss(min=0.0, max=0.2, default=0.03);
param wet(min=0.0, max=1.0, default=0.75);
buffer vyL[2048]; buffer vyR[2048];
sample {
    let wow = cycle(0.55) * 14.0 * age;
    delay_write(vyL, lowpass(highpass(inL, 70.0 + age * 140.0), 11000.0 - age * 5500.0));
    delay_write(vyR, lowpass(highpass(inR, 70.0 + age * 140.0), 11000.0 - age * 5500.0));
    let n1 = noise();
    let pop = 0.0;
    if (abs(n1) > 0.996) { pop = n1 * crackle * 0.25; }
    let dust = lowpass(noise(), 3500.0) * hiss * 0.2;
    outL = lerp(inL, tanh(delay_read_cubic(vyL, 32.0 + wow)) + pop + dust, wet);
    outR = lerp(inR, tanh(delay_read_cubic(vyR, 32.0 + wow)) - pop + dust, wet);
})"},
        // 50. Wavefolder
        {50, "wavefolder", "Wavefolder", "Distortion", true, false,
         {"Drive", "Symmetry", "Tone", "Wet"},
         R"(@name "Wavefolder";
@category "Distortion";
@oversample 2;
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param drive(min=1.0, max=10.0, default=3.2);
param asym(min=-0.4, max=0.4, default=0.06);
param tone(min=800.0, max=16000.0, default=6500.0, skew=0.35);
param wet(min=0.0, max=1.0, default=0.80);
sample {
    let fL = fold((inL + asym) * (drive + max(0.0, cv1) * 2.0), -1.0, 1.0);
    let fR = fold((inR + asym) * (drive + max(0.0, cv1) * 2.0), -1.0, 1.0);
    outL = lerp(inL, lowpass(tanh(fL * 1.25), tone), wet);
    outR = lerp(inR, lowpass(tanh(fR * 1.25), tone), wet);
})"},
        // 51. Compressor
        {51, "compressor", "Compressor", "Dynamics", true, false,
         {"Thresh dB", "Ratio", "Attack", "Makeup dB"},
         R"(@name "Compressor";
@category "Dynamics";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param thresh(min=-36.0, max=0.0, default=-16.0);
param ratio(min=1.0, max=12.0, default=4.0);
param atk(min=0.001, max=0.1, default=0.012);
param makeup(min=0.0, max=18.0, default=3.0);
sample {
    let env = slew(max(abs(inL), abs(inR)), atk, 0.14);
    let db = atodb(max(1.0e-5, env));
    let over = max(0.0, db - thresh);
    let grDb = over * (1.0 - 1.0 / max(1.0, ratio));
    let g = dbtoa(makeup - grDb);
    outL = tanh(inL * g);
    outR = tanh(inR * g);
})"},
        // 52. De-esser
        {52, "deesser", "De-esser", "Dynamics", true, false,
         {"Freq Hz", "Thresh dB", "Amount"},
         R"(@name "De-esser";
@category "Dynamics";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param freq(min=3500.0, max=11000.0, default=6500.0);
param thresh(min=-36.0, max=-4.0, default=-18.0);
param amount(min=0.0, max=1.0, default=0.65);
sample {
    let sL = svf(inL, clamp(freq, 2000.0, 14000.0), 3.0, 1);
    let sR = svf(inR, clamp(freq, 2000.0, 14000.0), 3.0, 1);
    let env = slew(max(abs(sL), abs(sR)), 0.002, 0.045);
    let over = max(0.0, atodb(max(1.0e-5, env)) - thresh);
    let duck = dbtoa(-over * amount);
    outL = (inL - sL) + sL * duck;
    outR = (inR - sR) + sR * duck;
})"},
        // 53. Ducker
        {53, "ducker", "Ducker", "Dynamics", true, false,
         {"Amount", "Thresh dB", "Release"},
         R"(@name "Ducker";
@category "Dynamics";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param amount(min=0.0, max=1.0, default=0.75);
param thresh(min=-36.0, max=0.0, default=-18.0);
param rel(min=0.03, max=0.6, default=0.18);
sample {
    let side = max(abs(cv1), 0.5 * (abs(inL) + abs(inR)) * 0.4);
    let env = slew(side, 0.003, rel);
    let over = max(0.0, atodb(max(1.0e-5, env)) - thresh);
    let g = lerp(1.0, dbtoa(-over * 0.8), amount);
    outL = inL * g;
    outR = inR * g;
})"},
        // 54. Multiband OTT
        {54, "multiband_ott", "Multiband OTT", "Dynamics", true, false,
         {"Depth", "Speed", "Out Gain"},
         R"(@name "Multiband OTT";
@category "Dynamics";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param depth(min=0.0, max=1.0, default=0.65);
param speed(min=0.005, max=0.15, default=0.035);
param outGain(min=0.3, max=1.8, default=0.95);
@inline fn ottBand(x: float, sp: float) -> float {
    let e = max(1.0e-4, slew(abs(x), sp * 0.3, sp));
    let up = clamp(0.18 / e, 0.4, 2.2);
    return tanh(x * up * 0.72);
}
sample {
    let loL = lowpass(inL, 280.0); let hiL = highpass(inL, 2800.0); let midL = inL - loL - hiL;
    let loR = lowpass(inR, 280.0); let hiR = highpass(inR, 2800.0); let midR = inR - loR - hiR;
    let wL = ottBand(loL, speed) + ottBand(midL, speed) + ottBand(hiL, speed);
    let wR = ottBand(loR, speed) + ottBand(midR, speed) + ottBand(hiR, speed);
    outL = lerp(inL, wL * 0.6, depth) * outGain;
    outR = lerp(inR, wR * 0.6, depth) * outGain;
})"},
        // 55. Noise Gate
        {55, "noise_gate", "Noise Gate", "Dynamics", true, false,
         {"Thresh dB", "Attack", "Release", "Range dB"},
         R"(@name "Noise Gate";
@category "Dynamics";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param thresh(min=-60.0, max=-6.0, default=-36.0);
param atk(min=0.001, max=0.05, default=0.004);
param rel(min=0.02, max=0.5, default=0.12);
param range(min=-60.0, max=0.0, default=-40.0);
sample {
    let env = slew(max(abs(inL), abs(inR)), atk, rel);
    let db = atodb(max(1.0e-5, env));
    let open = smoothstep(thresh - 6.0, thresh + 2.0, db);
    let g = lerp(dbtoa(range), 1.0, open);
    outL = inL * g;
    outR = inR * g;
})"},
        // 56. Pump
        {56, "pump", "Pump", "Dynamics", true, false,
         {"BPM", "Depth", "Shape"},
         R"(@name "Pump";
@category "Dynamics";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param bpm(min=60.0, max=200.0, default=124.0);
param depth(min=0.0, max=1.0, default=0.72);
param shape(min=0.5, max=3.0, default=1.4);
sample {
    let ph = phasor(bpm / 60.0);
    let curve = pow(clamp(ph, 0.0, 1.0), shape);
    let g = lerp(1.0, curve, depth);
    outL = inL * g;
    outR = inR * g;
})"},
        // 57. Trance Gate
        {57, "trance_gate", "Trance Gate", "Dynamics", true, false,
         {"BPM", "Depth", "Smooth"},
         R"(@name "Trance Gate";
@category "Dynamics";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param bpm(min=80.0, max=180.0, default=134.0);
param depth(min=0.0, max=1.0, default=0.80);
param smooth(min=0.002, max=0.05, default=0.012);
sample {
    let st = floor(phasor((bpm / 60.0) * 4.0) * 8.0);
    let gate = 0.9;
    if (st < 0.5) { gate = 1.0; } else if (st < 1.5) { gate = 0.25; } else if (st < 2.5) { gate = 1.0; } else if (st < 3.5) { gate = 0.85; } else if (st < 4.5) { gate = 0.15; } else if (st < 5.5) { gate = 1.0; } else if (st < 6.5) { gate = 0.3; }
    let env = lerp(1.0, slew(gate, smooth, smooth * 2.0), depth);
    outL = inL * env;
    outR = inR * env;
})"},
        // 58. Transient Shaper
        {58, "transient_shaper", "Transient Shaper", "Dynamics", true, false,
         {"Attack", "Sustain"},
         R"(@name "Transient Shaper";
@category "Dynamics";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param attack(min=-0.8, max=1.2, default=0.45);
param sustain(min=-0.8, max=1.2, default=0.10);
sample {
    let pk = max(abs(inL), abs(inR));
    let fast = slew(pk, 0.002, 0.025);
    let slow = slew(pk, 0.025, 0.16);
    let diff = fast - slow;
    let g = clamp(1.0 + max(0.0, diff) * attack * 5.0 + slow * sustain * 2.0, 0.1, 3.0);
    outL = tanh(inL * g);
    outR = tanh(inR * g);
})"},
        // 59. Stereo Width
        {59, "stereo_width", "Stereo Width", "Utility", true, false,
         {"Width", "Mono Bass Hz"},
         R"(@name "Stereo Width";
@category "Utility";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param width(min=0.0, max=2.0, default=1.35);
param bassHz(min=40.0, max=400.0, default=120.0);
sample {
    let mid = 0.5 * (inL + inR);
    let side = 0.5 * (inL - inR);
    let sideHi = highpass(side, clamp(bassHz, 30.0, 600.0)) * width;
    outL = mid + sideHi;
    outR = mid - sideHi;
})"},
        // 60. Noise Colours
        {60, "noise_colours", "Noise Colours", "Oscillators", false, false,
         {"Colour", "Level", "Stereo"},
         R"(@name "Noise Colours";
@category "Oscillators";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param colour(min=0.0, max=1.0, default=0.45);
param level(min=0.0, max=1.0, default=0.35);
param stereo(min=0.0, max=1.0, default=0.85);
history p1L: float = 0.0; history p2L: float = 0.0; history p1R: float = 0.0; history br: float = 0.0;
sample {
    let wL = noise();
    let wR = lerp(wL, noise(), stereo);
    let pkL = lowpass(wL, 1400.0) * 1.45;
    let pkR = lowpass(wR, 1400.0) * 1.45;
    let bNext = clamp(prev(br) * 0.992 + wL * 0.08, -1.0, 1.0);
    br = bNext; p1L = pkL; p2L = bNext; p1R = pkR;
    let sL = lerp(pkL, bNext * 1.5, (colour - 0.5) * 2.0);
    let sR = lerp(pkR, bNext * 1.5, (colour - 0.5) * 2.0);
    if (colour < 0.5) {
        sL = lerp(wL, pkL, colour * 2.0);
        sR = lerp(wR, pkR, colour * 2.0);
    }
    outL = (sL * level) + inL;
    outR = (sR * level) + inR;
})"},
        // 61. PWM Square
        {61, "pwm_square", "PWM Square", "Oscillators", false, false,
         {"Freq Hz", "Width", "PWM Depth", "Level"},
         R"(@name "PWM Square";
@category "Oscillators";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param freq(min=32.0, max=1200.0, default=110.0, skew=0.35);
param width(min=0.1, max=0.9, default=0.5);
param pwm(min=0.0, max=0.4, default=0.25);
param level(min=0.0, max=1.0, default=0.42);
@inline fn polyBlep(t: float, dt: float) -> float {
    let a = t / max(1.0e-5, dt);
    let b = (t - 1.0) / max(1.0e-5, dt);
    if (t < dt) { return a + a - a * a - 1.0; }
    if (t > 1.0 - dt) { return b * b + b + b + 1.0; }
    return 0.0;
}
sample {
    let hz = clamp(freq * pow(2.0, cv2), 20.0, NYQUIST * 0.4);
    let dt = hz * INV_SR;
    let p1 = phasor(hz);
    let pw = clamp(width + cycle(1.8) * pwm, 0.08, 0.92);
    let p2 = fract(p1 + pw);
    let sq = ((2.0 * p1 - 1.0) - polyBlep(p1, dt)) - ((2.0 * p2 - 1.0) - polyBlep(p2, dt));
    let filt = svf(sq * level * 0.45, 4200.0, 0.85, 0);
    outL = filt + inL;
    outR = filt + inR;
})"},
        // 62. Supersaw
        {62, "supersaw", "Supersaw", "Oscillators", false, false,
         {"Freq Hz", "Detune", "Width", "Level"},
         R"(@name "Supersaw";
@category "Oscillators";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param freq(min=36.0, max=1200.0, default=130.81, skew=0.35);
param detune(min=0.0, max=0.06, default=0.018);
param width(min=0.0, max=1.0, default=0.80);
param level(min=0.0, max=1.0, default=0.40);
sample {
    let hz = clamp(freq * pow(2.0, cv2), 20.0, 3500.0);
    let c = (2.0 * phasor(hz) - 1.0);
    let u1 = (2.0 * phasor(hz * (1.0 - detune * 1.4)) - 1.0);
    let u2 = (2.0 * phasor(hz * (1.0 + detune * 1.4)) - 1.0);
    let u3 = (2.0 * phasor(hz * (1.0 - detune * 0.65)) - 1.0);
    let u4 = (2.0 * phasor(hz * (1.0 + detune * 0.65)) - 1.0);
    let sL = lowpass((c * 0.4 + u1 * 0.35 + u3 * 0.25 + (1.0 - width) * (u2 + u4) * 0.2) * level, 9500.0);
    let sR = lowpass((c * 0.4 + u2 * 0.35 + u4 * 0.25 + (1.0 - width) * (u1 + u3) * 0.2) * level, 9500.0);
    outL = tanh(sL) + inL;
    outR = tanh(sR) + inR;
})"},
        // 63. Ambient Drone
        {63, "ambient_drone", "Ambient Drone", "Generators", false, false,
         {"Root MIDI", "Drift", "Bright Hz", "Level"},
         R"(@name "Ambient Drone";
@category "Generators";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param root(min=36.0, max=72.0, default=48.0);
param drift(min=0.0, max=1.0, default=0.45);
param bright(min=350.0, max=6000.0, default=1650.0, skew=0.35);
param level(min=0.0, max=1.0, default=0.42);
sample {
    let d1 = cycle(0.11) * drift * 0.15;
    let f1 = mtof(root); let f2 = mtof(root + 7.0);
    let f3 = mtof(root + 12.0 + d1); let f4 = mtof(root + 15.0 - d1);
    let rawL = 0.35 * (2.0 * phasor(f1) - 1.0) + 0.28 * cycle(f2) + 0.22 * (2.0 * phasor(f3) - 1.0);
    let rawR = 0.35 * (2.0 * phasor(f1 * 1.003) - 1.0) + 0.28 * cycle(f4) + 0.22 * (2.0 * phasor(f2 * 0.997) - 1.0);
    let fc = clamp(bright * (0.65 + 0.35 * (0.5 + 0.5 * cycle(0.17))), 120.0, 9000.0);
    outL = svf(rawL * level, fc, 1.2, 0) + inL;
    outR = svf(rawR * level, fc * 1.05, 1.2, 0) + inR;
})"},
        // 64. Arpeggiator
        {64, "arpeggiator", "Arpeggiator", "Generators", false, false,
         {"BPM", "Root MIDI", "Cutoff Hz", "Level"},
         R"(@name "Arpeggiator";
@category "Generators";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param bpm(min=60.0, max=200.0, default=122.0);
param root(min=36.0, max=76.0, default=48.0);
param cutoff(min=300.0, max=9000.0, default=2600.0, skew=0.35);
param level(min=0.0, max=1.0, default=0.45);
sample {
    let clk = phasor((bpm / 60.0) * 4.0);
    let stIdx = floor(phasor((bpm / 60.0) * 0.5) * 8.0);
    let semi = 7.0;
    if (stIdx < 0.5) { semi = 0.0; } else if (stIdx < 1.5) { semi = 4.0; } else if (stIdx < 2.5) { semi = 7.0; } else if (stIdx < 3.5) { semi = 12.0; } else if (stIdx < 4.5) { semi = 7.0; } else if (stIdx < 5.5) { semi = 4.0; } else if (stIdx < 6.5) { semi = 11.0; }
    let env = exp(-clk * 5.2);
    let osc = (2.0 * phasor(mtof(root + semi)) - 1.0) * 0.65 + cycle(mtof(root - 12.0)) * 0.45;
    let sig = svf(osc * env * level, clamp(cutoff * (0.2 + 0.9 * env), 80.0, 12000.0), 1.8, 0);
    outL = sig + inL;
    outR = sig + inR;
})"},
        // 65. Bubbles
        {65, "bubbles", "Bubbles", "Generators", false, false,
         {"Rate Hz", "Size Hz", "Rise", "Level"},
         R"(@name "Bubbles";
@category "Generators";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param rate(min=1.0, max=18.0, default=6.5);
param baseHz(min=120.0, max=1400.0, default=380.0);
param rise(min=0.2, max=2.5, default=1.35);
param level(min=0.0, max=1.0, default=0.45);
sample {
    let ph = phasor(rate);
    let trig = 0.0;
    if (ph < 0.02) { trig = 1.0; }
    let seed = sah(0.5 + 0.5 * noise(), trig);
    let chirpHz = clamp(baseHz * (0.5 + seed) * (1.0 + ph * rise), 80.0, 5000.0);
    let env = sin(PI * ph) * exp(-ph * 2.5);
    let b = cycle(chirpHz) * env * level;
    outL = b * (0.3 + 0.7 * seed) + inL;
    outR = b * (1.0 - 0.7 * seed) + inR;
})"},
        // 66. Drum Machine
        {66, "drum_machine", "Drum Machine", "Generators", false, false,
         {"BPM", "Kick", "Snare", "Hats"},
         R"(@name "Drum Machine";
@category "Generators";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param bpm(min=60.0, max=180.0, default=122.0);
param kickLvl(min=0.0, max=1.2, default=0.80);
param snareLvl(min=0.0, max=1.2, default=0.60);
param hatLvl(min=0.0, max=1.0, default=0.45);
sample {
    let p16 = phasor((bpm / 60.0) * 4.0);
    let st = floor(phasor((bpm / 60.0) * 0.25) * 16.0);
    let isKick = 0.0;
    if (st < 0.5 || (st > 3.5 && st < 4.5) || (st > 7.5 && st < 8.5) || (st > 11.5 && st < 12.5)) { isKick = 1.0; }
    let isSnare = 0.0;
    if ((st > 3.5 && st < 4.5) || (st > 11.5 && st < 12.5)) { isSnare = 1.0; }
    let kEnv = exp(-p16 * 8.0) * isKick;
    let kOsc = cycle(48.0 + 180.0 * exp(-p16 * 22.0)) * kEnv * kickLvl;
    let sOsc = (noise() * 0.65 + cycle(185.0) * 0.4) * exp(-p16 * 11.0) * isSnare * snareLvl;
    let hOsc = highpass(noise(), 6500.0) * exp(-p16 * 24.0) * hatLvl * 0.65;
    let m = tanh(kOsc + sOsc + hOsc);
    outL = m + inL;
    outR = m + inR;
})"},
        // 67. Music Box
        {67, "music_box", "Music Box", "Generators", false, false,
         {"BPM", "Root MIDI", "Decay", "Level"},
         R"(@name "Music Box";
@category "Generators";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param bpm(min=50.0, max=160.0, default=96.0);
param root(min=54.0, max=84.0, default=69.0);
param decay(min=2.0, max=12.0, default=5.5);
param level(min=0.0, max=1.0, default=0.45);
sample {
    let clk = phasor((bpm / 60.0) * 2.0);
    let st = floor(phasor((bpm / 60.0) * 0.25) * 8.0);
    let n = 2.0;
    if (st < 0.5) { n = 0.0; } else if (st < 1.5) { n = 7.0; } else if (st < 2.5) { n = 4.0; } else if (st < 3.5) { n = 12.0; } else if (st < 4.5) { n = 9.0; } else if (st < 5.5) { n = 7.0; } else if (st < 6.5) { n = 4.0; }
    let f = mtof(root + n);
    let env = exp(-clk * decay);
    let tine = (cycle(f) + 0.35 * cycle(f * 2.0) * exp(-clk * 14.0)) * env * level;
    outL = tine * 0.85 + inL;
    outR = tine * 0.78 + inR;
})"},
        // 68. Bass Synth
        {68, "bass_synth", "Bass Synth", "Instruments", false, true,
         {"Note", "Cutoff Hz", "Resonance", "Level"},
         R"(@name "Bass Synth";
@category "Instruments";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param note(min=24.0, max=60.0, default=36.0);
param cutoff(min=80.0, max=6000.0, default=850.0, skew=0.35);
param res(min=0.6, max=9.0, default=3.2);
param level(min=0.0, max=1.0, default=0.62);
sample {
    let f = clamp(mtof(clamp(note + cv2 * 12.0, 20.0, 84.0)), 24.0, 4000.0);
    let saw = (2.0 * phasor(f) - 1.0);
    let sub = -0.8;
    if (phasor(f * 0.5) < 0.5) { sub = 0.8; }
    let env = max(0.35, clamp(cv1, 0.0, 1.0));
    let sig = svf((saw * 0.65 + sub * 0.45) * env * level, clamp(cutoff * (0.4 + env), 40.0, 12000.0), res, 0);
    outL = tanh(sig) + inL * 0.35;
    outR = tanh(sig) + inR * 0.35;
})"},
        // 69. FM Keys
        {69, "fm_keys", "FM Keys", "Instruments", false, true,
         {"Note", "Bright", "Tine", "Level"},
         R"(@name "FM Keys";
@category "Instruments";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param note(min=36.0, max=84.0, default=60.0);
param bright(min=0.1, max=4.5, default=1.8);
param tine(min=0.0, max=1.0, default=0.45);
param level(min=0.0, max=1.0, default=0.55);
sample {
    let f = clamp(mtof(clamp(note + cv2 * 12.0, 24.0, 96.0)), 32.0, 5000.0);
    let env = max(0.45, clamp(cv1, 0.0, 1.0));
    let mod1 = cycle(f * 14.0) * tine * 0.65 * env;
    let body = sin(TAU * phasor(f) + bright * env * cycle(f * 2.0) + mod1);
    let sig = lowpass(body * env * level, 6800.0);
    outL = sig + inL * 0.35;
    outR = sig + inR * 0.35;
})"},
        // 70. Marimba
        {70, "marimba", "Marimba", "Instruments", false, true,
         {"Note", "Mallet", "Bright", "Level"},
         R"(@name "Marimba";
@category "Instruments";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param note(min=36.0, max=88.0, default=60.0);
param mallet(min=0.0, max=1.0, default=0.40);
param bright(min=0.0, max=1.0, default=0.50);
param level(min=0.0, max=1.0, default=0.58);
sample {
    let f = clamp(mtof(clamp(note + cv2 * 12.0, 28.0, 96.0)), 40.0, 5000.0);
    let env = max(0.40, clamp(cv1, 0.0, 1.0));
    let mode1 = cycle(f);
    let mode2 = cycle(f * 3.98) * bright * 0.35;
    let mode3 = cycle(f * 9.20) * mallet * 0.16;
    let sig = (mode1 + mode2 + mode3) * env * level;
    outL = sig + inL * 0.35;
    outR = sig + inR * 0.35;
})"},
        // 71. Organ
        {71, "organ", "Organ", "Instruments", false, true,
         {"Note", "Sub", "Fifth", "Chorus"},
         R"(@name "Organ";
@category "Instruments";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param note(min=36.0, max=84.0, default=60.0);
param sub(min=0.0, max=1.0, default=0.70);
param fifth(min=0.0, max=1.0, default=0.55);
param chorus(min=0.0, max=1.0, default=0.45);
sample {
    let f = clamp(mtof(clamp(note + cv2 * 12.0, 24.0, 96.0)), 32.0, 4500.0);
    let vib = 1.0 + cycle(6.2) * chorus * 0.006;
    let env = max(0.45, clamp(cv1, 0.0, 1.0));
    let draw = cycle(f * 0.5 * vib) * sub * 0.5 + cycle(f * vib) * 0.65 + cycle(f * 1.5 * vib) * fifth * 0.4 + cycle(f * 2.0 * vib) * 0.35;
    outL = tanh(draw * env * 0.42) + inL * 0.35;
    outR = tanh(draw * env * 0.42 * (1.0 + cycle(0.8) * chorus * 0.12)) + inR * 0.35;
})"},
        // 72. Pluck Synth
        {72, "pluck_synth", "Pluck Synth", "Instruments", false, true,
         {"Note", "Cutoff Hz", "Resonance", "Level"},
         R"(@name "Pluck Synth";
@category "Instruments";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param note(min=36.0, max=84.0, default=57.0);
param cutoff(min=300.0, max=9000.0, default=3200.0, skew=0.35);
param res(min=0.6, max=6.0, default=1.9);
param level(min=0.0, max=1.0, default=0.58);
sample {
    let f = clamp(mtof(clamp(note + cv2 * 12.0, 24.0, 96.0)), 32.0, 5000.0);
    let env = max(0.38, clamp(cv1, 0.0, 1.0));
    let saw = (2.0 * phasor(f) - 1.0) * 0.6 + (2.0 * phasor(f * 1.004) - 1.0) * 0.4;
    let sig = svf(saw * env * level, clamp(cutoff * (0.25 + 0.95 * env), 80.0, 12000.0), res, 0);
    outL = sig + inL * 0.35;
    outR = sig + inR * 0.35;
})"},
        // 73. Soft Pad
        {73, "soft_pad", "Soft Pad", "Instruments", false, true,
         {"Note", "Cutoff Hz", "Detune", "Level"},
         R"(@name "Soft Pad";
@category "Instruments";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param note(min=36.0, max=76.0, default=52.0);
param cutoff(min=250.0, max=6000.0, default=1500.0, skew=0.35);
param detune(min=0.0, max=0.04, default=0.014);
param level(min=0.0, max=1.0, default=0.50);
sample {
    let f = clamp(mtof(clamp(note + cv2 * 12.0, 24.0, 88.0)), 28.0, 3500.0);
    let env = max(0.45, clamp(cv1, 0.0, 1.0));
    let s1 = (2.0 * phasor(f * (1.0 - detune)) - 1.0);
    let s2 = (2.0 * phasor(f) - 1.0);
    let s3 = (2.0 * phasor(f * (1.0 + detune)) - 1.0);
    let lRaw = svf((s1 * 0.4 + s2 * 0.4 + cycle(f * 0.5) * 0.3) * env * level, clamp(cutoff, 80.0, 9000.0), 0.9, 0);
    let rRaw = svf((s3 * 0.4 + s2 * 0.4 + cycle(f * 0.5) * 0.3) * env * level, clamp(cutoff * 1.08, 80.0, 9000.0), 0.9, 0);
    outL = lRaw + inL * 0.35;
    outR = rRaw + inR * 0.35;
})"}
    };
}

} // namespace plugit::model::detail
