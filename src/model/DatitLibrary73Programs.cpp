#include "plugit/model/McpDocsIndex.h"
#include <algorithm>
#include <cctype>

namespace plugit::model {

namespace detail {
std::vector<McpDatitRunnableProgram> buildDatit73ProgramsPart2();
}

namespace {

std::string toLower73(std::string_view s)
{
    std::string out;
    out.reserve(s.size());
    for (char c : s)
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

std::vector<McpDatitRunnableProgram> buildDatit73ProgramsPart1()
{
    return {
        // 1. Chord Resonators
        {1, "chord_resonators", "Chord Resonators", "Resonators", true, false,
         {"Root MIDI", "Decay", "Beats", "Wet"},
         R"(@name "Chord Resonators";
@category "Resonators";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param root(min=36.0, max=72.0, default=48.0);
param decay(min=0.4, max=0.985, default=0.91);
param rateHz(min=0.2, max=8.0, default=1.0);
param wet(min=0.0, max=1.0, default=0.55);
buffer c1[4096]; buffer c2[4096]; buffer c3[4096]; buffer c4[4096];
history barPh: float = 0.0;
sample {
    let p = barPh + rateHz * INV_SR; barPh = p - floor(p);
    let q = floor(barPh * 4.0);
    let shift = 0.0;
    if (q < 0.5) { shift = 0.0; } else if (q < 1.5) { shift = 9.0; } else if (q < 2.5) { shift = 5.0; } else { shift = 7.0; }
    let f1 = clamp(mtof(root + shift), 40.0, 2000.0);
    let f2 = clamp(mtof(root + shift + 4.0), 40.0, 2500.0);
    let f3 = clamp(mtof(root + shift + 7.0), 40.0, 3000.0);
    let f4 = clamp(mtof(root + shift + 12.0), 40.0, 4000.0);
    let r1 = delay_read_cubic(c1, clamp(SR / f1, 8.0, 4000.0));
    let r2 = delay_read_cubic(c2, clamp(SR / f2, 8.0, 4000.0));
    let r3 = delay_read_cubic(c3, clamp(SR / f3, 8.0, 4000.0));
    let r4 = delay_read_cubic(c4, clamp(SR / f4, 8.0, 4000.0));
    let exc = 0.28 * (inL + inR);
    delay_write(c1, tanh(exc + lowpass(r1, 5500.0) * decay));
    delay_write(c2, tanh(exc + lowpass(r2, 6200.0) * decay));
    delay_write(c3, tanh(exc + lowpass(r3, 6800.0) * decay));
    delay_write(c4, tanh(exc + lowpass(r4, 7200.0) * decay));
    let wL = 0.35 * (r1 + r3) + 0.18 * (r2 + r4);
    let wR = 0.35 * (r2 + r4) + 0.18 * (r1 + r3);
    outL = lerp(inL, wL, wet);
    outR = lerp(inR, wR, wet);
})"},
        // 2. Resonator Bank
        {2, "resonator_bank", "Resonator Bank", "Resonators", true, false,
         {"Note MIDI", "Decay", "Bright", "Wet"},
         R"(@name "Resonator Bank";
@category "Resonators";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param note(min=28.0, max=84.0, default=45.0);
param decay(min=0.4, max=0.985, default=0.92);
param bright(min=800.0, max=14000.0, default=4800.0, skew=0.35);
param wet(min=0.0, max=1.0, default=0.52);
buffer h1[4096]; buffer h2[4096]; buffer h3[4096]; buffer h4[4096];
sample {
    let f0 = clamp(mtof(note + cv1 * 12.0), 36.0, 1800.0);
    let d1 = clamp(SR / f0, 8.0, 4000.0);
    let d2 = clamp(SR / (f0 * 2.0), 8.0, 4000.0);
    let d3 = clamp(SR / (f0 * 3.0), 8.0, 4000.0);
    let d4 = clamp(SR / (f0 * 4.0), 8.0, 4000.0);
    let y1 = delay_read_cubic(h1, d1);
    let y2 = delay_read_cubic(h2, d2);
    let y3 = delay_read_cubic(h3, d3);
    let y4 = delay_read_cubic(h4, d4);
    delay_write(h1, tanh(inL * 0.35 + lowpass(y1, bright) * decay));
    delay_write(h2, tanh(inR * 0.30 + lowpass(y2, bright * 1.1) * decay * 0.96));
    delay_write(h3, tanh(inL * 0.25 + lowpass(y3, bright * 1.2) * decay * 0.92));
    delay_write(h4, tanh(inR * 0.22 + lowpass(y4, bright * 1.3) * decay * 0.88));
    let sumL = 0.40 * y1 + 0.28 * y3 + 0.16 * y2;
    let sumR = 0.40 * y2 + 0.28 * y4 + 0.16 * y1;
    outL = lerp(inL, sumL, wet);
    outR = lerp(inR, sumR, wet);
})"},
        // 3. Scale Resonators
        {3, "scale_resonators", "Scale Resonators", "Resonators", true, false,
         {"Root MIDI", "Decay", "Bright", "Wet"},
         R"(@name "Scale Resonators";
@category "Resonators";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param root(min=36.0, max=76.0, default=55.0);
param decay(min=0.45, max=0.985, default=0.90);
param bright(min=900.0, max=12000.0, default=4200.0, skew=0.35);
param wet(min=0.0, max=1.0, default=0.50);
buffer s1[4096]; buffer s2[4096]; buffer s3[4096]; buffer s4[4096];
sample {
    let f1 = clamp(mtof(root), 40.0, 2200.0);
    let f2 = clamp(mtof(root + 2.0), 40.0, 2400.0);
    let f3 = clamp(mtof(root + 7.0), 40.0, 3200.0);
    let f4 = clamp(mtof(root + 11.0), 40.0, 4200.0);
    let y1 = delay_read_cubic(s1, clamp(SR / f1, 8.0, 4000.0));
    let y2 = delay_read_cubic(s2, clamp(SR / f2, 8.0, 4000.0));
    let y3 = delay_read_cubic(s3, clamp(SR / f3, 8.0, 4000.0));
    let y4 = delay_read_cubic(s4, clamp(SR / f4, 8.0, 4000.0));
    let ex = 0.25 * (inL + inR);
    delay_write(s1, tanh(ex + lowpass(y1, bright) * decay));
    delay_write(s2, tanh(ex + lowpass(y2, bright) * decay));
    delay_write(s3, tanh(ex + lowpass(y3, bright) * decay));
    delay_write(s4, tanh(ex + lowpass(y4, bright) * decay));
    outL = lerp(inL, 0.42 * (y1 + y3), wet);
    outR = lerp(inR, 0.42 * (y2 + y4), wet);
})"},
        // 4. Granular Cloud
        {4, "granular_cloud", "Granular Cloud", "Textures", true, false,
         {"Grain Size", "Pitch St", "Spread", "Wet"},
         R"(@name "Granular Cloud";
@category "Textures";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param sizeMs(min=25.0, max=280.0, default=110.0);
param pitchSt(min=-12.0, max=12.0, default=12.0);
param spread(min=0.0, max=1.0, default=0.65);
param wet(min=0.0, max=1.0, default=0.48);
buffer gL[16384]; buffer gR[16384];
history ph: float = 0.0;
sample {
    delay_write(gL, inL); delay_write(gR, inR);
    let ratio = exp2(pitchSt / 12.0);
    let gSamp = clamp(sizeMs * 0.001 * SR, 256.0, 14000.0);
    let rate = abs(1.0 - ratio) * SR / gSamp;
    let pA = ph + rate * INV_SR; ph = pA - floor(pA);
    let pB = fract(ph + 0.5);
    let wA = sin(PI * ph); let wB = sin(PI * pB);
    let dA = clamp(24.0 + ph * gSamp, 4.0, 15500.0);
    let dB = clamp(24.0 + pB * gSamp * (1.0 + 0.12 * spread), 4.0, 15500.0);
    let grL = wA * delay_read_cubic(gL, dA) + wB * delay_read_cubic(gL, dB);
    let grR = wA * delay_read_cubic(gR, dA * (1.0 + 0.06 * spread)) + wB * delay_read_cubic(gR, dB);
    outL = lerp(inL, grL * 0.85, wet);
    outR = lerp(inR, grR * 0.85, wet);
})"},
        // 5. Spectral Blur (Real 1024-pt STFT v2 spectral temporal blur & phase diffusion)
        {5, "spectral_blur", "Spectral Blur", "Textures", true, false,
         {"Blur", "Diffusion", "Tone", "Wet"},
         R"(@name "Spectral Blur";
@category "Textures";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param blur(min=0.1, max=0.96, default=0.72);
param diff(min=0.0, max=0.85, default=0.52);
param tone(min=500.0, max=12000.0, default=4400.0, skew=0.35);
param wet(min=0.0, max=1.0, default=0.55);
buffer magMemL[513]; buffer magMemR[513]; buffer dryL[2048]; buffer dryR[2048];
spectral blurSpecL(1024, 4) {
    let idx = clamp(bin, 0, 512);
    let prevM = magMemL[idx];
    let b = clamp(blur, 0.05, 0.96);
    let nextM = lerp(mag, prevM, b);
    magMemL[idx] = nextM;
    let damp = clamp(tone / max(freq, tone), 0.12, 1.0);
    mag = nextM * damp;
    phase = phase + diff * sin(float(idx) * 0.73) * 0.65;
}
spectral blurSpecR(1024, 4) {
    let idx = clamp(bin, 0, 512);
    let prevM = magMemR[idx];
    let b = clamp(blur, 0.05, 0.96);
    let nextM = lerp(mag, prevM, b);
    magMemR[idx] = nextM;
    let damp = clamp(tone / max(freq, tone), 0.12, 1.0);
    mag = nextM * damp;
    phase = phase + diff * cos(float(idx) * 0.73) * 0.65;
}
sample {
    delay_write(dryL, inL);
    delay_write(dryR, inR);
    let dL = delay_read_cubic(dryL, 1024.0);
    let dR = delay_read_cubic(dryR, 1024.0);
    let wL = blurSpecL(inL);
    let wR = blurSpecR(inR);
    outL = lerp(dL, wL, wet);
    outR = lerp(dR, wR, wet);
})"},
        // 6. Superstretch
        {6, "superstretch", "Superstretch", "Textures", true, false,
         {"Size", "Smear", "Hold", "Wet"},
         R"(@name "Superstretch";
@category "Textures";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param sizeMs(min=80.0, max=550.0, default=260.0);
param smear(min=0.1, max=0.95, default=0.68);
param hold(min=0.0, max=1.0, default=0.0);
param wet(min=0.0, max=1.0, default=0.58);
buffer stL[32768]; buffer stR[32768];
history ph: float = 0.0;
sample {
    let freeze = 1.0;
    if (hold > 0.5) { freeze = 0.0; }
    let s1 = delay_read_cubic(stL, clamp(sizeMs * 0.001 * SR * (0.3 + 0.7 * ph), 16.0, 30000.0));
    let s2 = delay_read_cubic(stR, clamp(sizeMs * 0.001 * SR * (0.3 + 0.7 * fract(ph + 0.25)), 16.0, 30000.0));
    let s3 = delay_read_cubic(stL, clamp(sizeMs * 0.001 * SR * (0.3 + 0.7 * fract(ph + 0.50)), 16.0, 30000.0));
    let s4 = delay_read_cubic(stR, clamp(sizeMs * 0.001 * SR * (0.3 + 0.7 * fract(ph + 0.75)), 16.0, 30000.0));
    delay_write(stL, tanh(inL * freeze + (s2 + s4) * 0.46 * max(smear, hold * 0.97)));
    delay_write(stR, tanh(inR * freeze + (s1 + s3) * 0.46 * max(smear, hold * 0.97)));
    let np = ph + 1.8 * INV_SR; ph = np - floor(np);
    outL = lerp(inL, 0.45 * (s1 + s3), wet);
    outR = lerp(inR, 0.45 * (s2 + s4), wet);
})"},
        // 7. Freeze Reverb
        {7, "freeze_reverb", "Freeze Reverb", "Reverbs", true, false,
         {"Hold", "Time", "Damp", "Wet"},
         R"(@name "Freeze Reverb";
@category "Reverbs";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param hold(min=0.0, max=1.0, default=0.0);
param time(min=0.4, max=0.985, default=0.86);
param damp(min=900.0, max=14000.0, default=6500.0, skew=0.35);
param wet(min=0.0, max=1.0, default=0.55);
buffer f1[4096]; buffer f2[4096]; buffer f3[4096]; buffer f4[4096];
sample {
    let latched = time;
    let inject = 0.45;
    if (hold > 0.5) { latched = 0.999; inject = 0.05; }
    let d1 = lowpass(delay_read_cubic(f1, 1487.0), damp);
    let d2 = lowpass(delay_read_cubic(f2, 1993.0), damp);
    let d3 = lowpass(delay_read_cubic(f3, 2719.0), damp);
    let d4 = lowpass(delay_read_cubic(f4, 3491.0), damp);
    let g = 0.5 * latched;
    delay_write(f1, tanh(inL * inject + g * (d1 + d2 + d3 + d4)));
    delay_write(f2, tanh(inR * inject + g * (d1 - d2 + d3 - d4)));
    delay_write(f3, tanh(inL * inject + g * (d1 + d2 - d3 - d4)));
    delay_write(f4, tanh(inR * inject + g * (d1 - d2 - d3 + d4)));
    outL = lerp(inL, 0.55 * (d1 + d3), wet);
    outR = lerp(inR, 0.55 * (d2 + d4), wet);
})"},
        // 8. Hall Reverb
        {8, "hall_reverb", "Hall Reverb", "Reverbs", true, false,
         {"Size", "Decay", "Damp", "Wet"},
         R"(@name "Hall Reverb";
@category "Reverbs";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param size(min=0.4, max=1.5, default=1.0);
param decay(min=0.35, max=0.96, default=0.84);
param damp(min=1000.0, max=14000.0, default=5200.0, skew=0.35);
param wet(min=0.0, max=1.0, default=0.42);
buffer h1[8192]; buffer h2[8192]; buffer h3[8192]; buffer h4[8192];
history ph: float = 0.0;
sample {
    let np = ph + 0.65 * INV_SR; ph = np - floor(np);
    let mod = sin(ph * TAU) * 14.0;
    let d1 = lowpass(delay_read_cubic(h1, clamp(2311.0 * size + mod, 32.0, 8000.0)), damp);
    let d2 = lowpass(delay_read_cubic(h2, clamp(2971.0 * size - mod, 32.0, 8000.0)), damp);
    let d3 = lowpass(delay_read_cubic(h3, clamp(3793.0 * size + mod * 0.7, 32.0, 8000.0)), damp);
    let d4 = lowpass(delay_read_cubic(h4, clamp(4639.0 * size - mod * 0.7, 32.0, 8000.0)), damp);
    let g = 0.5 * decay;
    delay_write(h1, tanh(inL * 0.4 + g * (d1 + d2 + d3 + d4)));
    delay_write(h2, tanh(inR * 0.4 + g * (d1 - d2 + d3 - d4)));
    delay_write(h3, tanh(inL * 0.35 + g * (d1 + d2 - d3 - d4)));
    delay_write(h4, tanh(inR * 0.35 + g * (d1 - d2 - d3 + d4)));
    outL = lerp(inL, 0.52 * (d1 + d3), wet);
    outR = lerp(inR, 0.52 * (d2 + d4), wet);
})"},
        // 9. Plate Reverb
        {9, "plate_reverb", "Plate Reverb", "Reverbs", true, false,
         {"Decay", "Damp", "Size", "Wet"},
         R"(@name "Plate Reverb";
@category "Reverbs";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param decay(min=0.3, max=0.95, default=0.80);
param damp(min=1200.0, max=16000.0, default=7200.0, skew=0.35);
param size(min=0.45, max=1.4, default=0.95);
param wet(min=0.0, max=1.0, default=0.40);
buffer p1[4096]; buffer p2[4096]; buffer p3[4096]; buffer p4[4096];
sample {
    let diffL = inL - 2.0 * svf(inL, 1400.0, 0.7, 1);
    let diffR = inR - 2.0 * svf(inR, 1650.0, 0.7, 1);
    let t1 = lowpass(delay_read_cubic(p1, clamp(1187.0 * size, 32.0, 4000.0)), damp);
    let t2 = lowpass(delay_read_cubic(p2, clamp(1543.0 * size, 32.0, 4000.0)), damp);
    let t3 = lowpass(delay_read_cubic(p3, clamp(1999.0 * size, 32.0, 4000.0)), damp);
    let t4 = lowpass(delay_read_cubic(p4, clamp(2447.0 * size, 32.0, 4000.0)), damp);
    delay_write(p1, tanh(diffL * 0.45 + t4 * decay));
    delay_write(p2, tanh(t1 * decay + diffR * 0.25));
    delay_write(p3, tanh(diffR * 0.45 + t2 * decay));
    delay_write(p4, tanh(t3 * decay + diffL * 0.25));
    outL = lerp(inL, 0.55 * (t1 + t4), wet);
    outR = lerp(inR, 0.55 * (t2 + t3), wet);
})"},
        // 10. Shimmer Reverb
        {10, "shimmer_reverb", "Shimmer Reverb", "Reverbs", true, false,
         {"Decay", "Shimmer", "Damp", "Wet"},
         R"(@name "Shimmer Reverb";
@category "Reverbs";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param decay(min=0.35, max=0.95, default=0.84);
param shimmer(min=0.0, max=0.85, default=0.45);
param damp(min=1000.0, max=14000.0, default=6400.0, skew=0.35);
param wet(min=0.0, max=1.0, default=0.48);
buffer tL[8192]; buffer tR[8192]; buffer shBuf[4096];
history gp: float = 0.0;
sample {
    let np = gp + 18.0 * INV_SR; gp = np - floor(np);
    let p2 = fract(gp + 0.5);
    let up = sin(PI * gp) * delay_read_cubic(shBuf, clamp(48.0 + gp * 1800.0, 8.0, 4000.0))
           + sin(PI * p2) * delay_read_cubic(shBuf, clamp(48.0 + p2 * 1800.0, 8.0, 4000.0));
    let wL = lowpass(delay_read_cubic(tL, 3517.0), damp);
    let wR = lowpass(delay_read_cubic(tR, 4129.0), damp);
    delay_write(shBuf, 0.5 * (wL + wR));
    delay_write(tL, tanh(inL * 0.42 + wR * decay + up * shimmer * 0.45));
    delay_write(tR, tanh(inR * 0.42 + wL * decay + up * shimmer * 0.45));
    outL = lerp(inL, wL, wet);
    outR = lerp(inR, wR, wet);
})"},
        // 11. Small Room
        {11, "small_room", "Small Room", "Reverbs", true, false,
         {"Time", "Size", "Damp", "Wet"},
         R"(@name "Small Room";
@category "Reverbs";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param time(min=0.25, max=0.88, default=0.62);
param size(min=0.4, max=1.5, default=0.85);
param damp(min=1200.0, max=14000.0, default=5600.0, skew=0.35);
param wet(min=0.0, max=1.0, default=0.32);
buffer r1[2048]; buffer r2[2048]; buffer r3[2048]; buffer r4[2048];
sample {
    let d1 = lowpass(delay_read_cubic(r1, clamp(389.0 * size, 16.0, 2000.0)), damp);
    let d2 = lowpass(delay_read_cubic(r2, clamp(521.0 * size, 16.0, 2000.0)), damp);
    let d3 = lowpass(delay_read_cubic(r3, clamp(683.0 * size, 16.0, 2000.0)), damp);
    let d4 = lowpass(delay_read_cubic(r4, clamp(829.0 * size, 16.0, 2000.0)), damp);
    let g = 0.5 * time;
    delay_write(r1, tanh(inL * 0.48 + g * (d1 + d2 + d3 + d4)));
    delay_write(r2, tanh(inR * 0.48 + g * (d1 - d2 + d3 - d4)));
    delay_write(r3, tanh(inL * 0.40 + g * (d1 + d2 - d3 - d4)));
    delay_write(r4, tanh(inR * 0.40 + g * (d1 - d2 - d3 + d4)));
    outL = lerp(inL, 0.55 * (d1 + d3), wet);
    outR = lerp(inR, 0.55 * (d2 + d4), wet);
})"},
        // 12. Spring Reverb
        {12, "spring_reverb", "Spring Reverb", "Reverbs", true, false,
         {"Decay", "Drip", "Tone", "Wet"},
         R"(@name "Spring Reverb";
@category "Reverbs";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param decay(min=0.3, max=0.92, default=0.72);
param drip(min=0.2, max=4.5, default=2.2);
param tone(min=800.0, max=9000.0, default=3800.0, skew=0.35);
param wet(min=0.0, max=1.0, default=0.42);
buffer sp1[4096]; buffer sp2[4096];
sample {
    let chirpL = inL - 2.0 * svf(inL, 950.0, drip, 1);
    let chirpR = inR - 2.0 * svf(inR, 1180.0, drip, 1);
    let wL = lowpass(delay_read_cubic(sp1, 1693.0), tone);
    let wR = lowpass(delay_read_cubic(sp2, 1847.0), tone);
    delay_write(sp1, tanh(chirpL * 0.55 + wR * decay));
    delay_write(sp2, tanh(chirpR * 0.55 + wL * decay));
    outL = lerp(inL, wL, wet);
    outR = lerp(inR, wR, wet);
})"},
        // 13. Beat Repeat
        {13, "beat_repeat", "Beat Repeat", "Delays", true, false,
         {"BPM", "Div", "Repeat", "Decay"},
         R"(@name "Beat Repeat";
@category "Delays";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param bpm(min=60.0, max=200.0, default=120.0);
param div(min=1.0, max=8.0, default=4.0);
param repeat(min=0.0, max=1.0, default=0.65);
param decay(min=0.3, max=0.98, default=0.88);
buffer brL[32768]; buffer brR[32768];
sample {
    let samp = clamp((60.0 / max(40.0, bpm * div)) * SR, 128.0, 30000.0);
    let tapL = delay_read_cubic(brL, samp);
    let tapR = delay_read_cubic(brR, samp);
    let fb = 0.0;
    if (repeat > 0.25) { fb = decay; }
    delay_write(brL, inL * (1.0 - repeat * 0.4) + tanh(tapL * fb));
    delay_write(brR, inR * (1.0 - repeat * 0.4) + tanh(tapR * fb));
    outL = lerp(inL, tapL, repeat);
    outR = lerp(inR, tapR, repeat);
})"},
        // 14. Ducking Delay
        {14, "ducking_delay", "Ducking Delay", "Delays", true, false,
         {"Time ms", "Feedback", "Duck", "Wet"},
         R"(@name "Ducking Delay";
@category "Delays";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param timeMs(min=40.0, max=600.0, default=260.0);
param fb(min=0.0, max=0.88, default=0.52);
param duck(min=0.0, max=1.0, default=0.65);
param wet(min=0.0, max=1.0, default=0.45);
buffer dkL[32768]; buffer dkR[32768];
history env: float = 0.0;
sample {
    let pk = max(abs(inL), abs(inR));
    let nextE = slew(pk, 0.004, 0.14);
    env = nextE;
    let duckGain = 1.0 / (1.0 + nextE * duck * 8.0);
    let smp = clamp(timeMs * 0.001 * SR, 16.0, 30000.0);
    let dL = lowpass(delay_read_cubic(dkL, smp), 5400.0);
    let dR = lowpass(delay_read_cubic(dkR, smp * 1.04), 5400.0);
    delay_write(dkL, inL + tanh(dL * fb));
    delay_write(dkR, inR + tanh(dR * fb));
    outL = inL + dL * wet * duckGain;
    outR = inR + dR * wet * duckGain;
})"},
        // 15. Multi-Tap Delay
        {15, "multi_tap_delay", "Multi-Tap Delay", "Delays", true, false,
         {"Time ms", "Feedback", "Spread", "Wet"},
         R"(@name "Multi-Tap Delay";
@category "Delays";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param timeMs(min=40.0, max=450.0, default=190.0);
param fb(min=0.0, max=0.82, default=0.42);
param spread(min=0.0, max=1.0, default=0.75);
param wet(min=0.0, max=1.0, default=0.46);
buffer mtL[32768]; buffer mtR[32768];
sample {
    let base = clamp(timeMs * 0.001 * SR, 16.0, 12000.0);
    let a1 = delay_read_cubic(mtL, base * 0.618);
    let a2 = delay_read_cubic(mtR, base);
    let a3 = delay_read_cubic(mtL, base * 1.618);
    let a4 = delay_read_cubic(mtR, base * 2.236);
    delay_write(mtL, inL + tanh(a4 * fb));
    delay_write(mtR, inR + tanh(a3 * fb));
    let mixL = 0.4 * (a1 + a3) + 0.25 * (1.0 - spread) * (a2 + a4);
    let mixR = 0.4 * (a2 + a4) + 0.25 * (1.0 - spread) * (a1 + a3);
    outL = lerp(inL, mixL, wet);
    outR = lerp(inR, mixR, wet);
})"},
        // 16. Reverse Delay
        {16, "reverse_delay", "Reverse Delay", "Delays", true, false,
         {"Time ms", "Feedback", "Tone", "Wet"},
         R"(@name "Reverse Delay";
@category "Delays";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param timeMs(min=60.0, max=550.0, default=240.0);
param fb(min=0.0, max=0.78, default=0.38);
param tone(min=800.0, max=14000.0, default=6500.0, skew=0.35);
param wet(min=0.0, max=1.0, default=0.48);
buffer rvL[32768]; buffer rvR[32768];
history ph: float = 0.0;
sample {
    let len = clamp(timeMs * 0.001 * SR, 128.0, 28000.0);
    let stepPh = ph + (2.0 * INV_SR) / max(0.05, timeMs * 0.001);
    ph = stepPh - floor(stepPh);
    let p2 = fract(ph + 0.5);
    let rL = sin(PI * ph) * delay_read_cubic(rvL, 16.0 + ph * len) + sin(PI * p2) * delay_read_cubic(rvL, 16.0 + p2 * len);
    let rR = sin(PI * ph) * delay_read_cubic(rvR, 16.0 + ph * len) + sin(PI * p2) * delay_read_cubic(rvR, 16.0 + p2 * len);
    let fL = lowpass(rL, tone); let fR = lowpass(rR, tone);
    delay_write(rvL, inL + tanh(fR * fb));
    delay_write(rvR, inR + tanh(fL * fb));
    outL = lerp(inL, fL, wet);
    outR = lerp(inR, fR, wet);
})"},
        // 17. Slapback
        {17, "slapback", "Slapback", "Delays", true, false,
         {"Time ms", "Tone", "Level"},
         R"(@name "Slapback";
@category "Delays";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param timeMs(min=35.0, max=180.0, default=95.0);
param tone(min=800.0, max=11000.0, default=3800.0, skew=0.35);
param level(min=0.0, max=1.0, default=0.45);
buffer slL[16384]; buffer slR[16384];
sample {
    let smp = clamp(timeMs * 0.001 * SR, 32.0, 14000.0);
    delay_write(slL, tanh(inL));
    delay_write(slR, tanh(inR));
    outL = inL + lowpass(delay_read_cubic(slL, smp), tone) * level;
    outR = inR + lowpass(delay_read_cubic(slR, smp * 1.07), tone) * level;
})"},
        // 18. Tape Echo
        {18, "tape_echo", "Tape Echo", "Delays", true, false,
         {"Time ms", "Feedback", "Wow", "Wet"},
         R"(@name "Tape Echo";
@category "Delays";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param timeMs(min=40.0, max=580.0, default=220.0);
param fb(min=0.0, max=0.88, default=0.50);
param wow(min=0.0, max=1.0, default=0.32);
param wet(min=0.0, max=1.0, default=0.48);
buffer teL[32768]; buffer teR[32768];
history lfo: float = 0.0;
sample {
    let np = lfo + 1.45 * INV_SR; lfo = np - floor(np);
    let mod = sin(lfo * TAU) * 18.0 * wow;
    let smp = clamp(timeMs * 0.001 * SR, 32.0, 30000.0);
    let wL = lowpass(delay_read_cubic(teL, smp + mod), 4200.0);
    let wR = lowpass(delay_read_cubic(teR, smp * 1.08 - mod), 4200.0);
    delay_write(teL, tanh(inL + wL * fb));
    delay_write(teR, tanh(inR + wR * fb));
    outL = lerp(inL, wL, wet);
    outR = lerp(inR, wR, wet);
})"},
        // 19. Tape Stop
        {19, "tape_stop", "Tape Stop", "Delays", true, false,
         {"Stop", "Slowdown", "Drive"},
         R"(@name "Tape Stop";
@category "Delays";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param stop(min=0.0, max=1.0, default=0.35);
param timeSec(min=0.05, max=2.0, default=0.45);
param drive(min=0.5, max=3.0, default=1.15);
buffer tsL[32768]; buffer tsR[32768];
history pos: float = 1.0;
sample {
    delay_write(tsL, inL); delay_write(tsR, inR);
    let spd = 1.0 - slew(stop, max(0.02, timeSec), max(0.02, timeSec));
    let np = clamp(pos + (1.0 - spd), 1.0, 28000.0);
    if (stop > 0.1) { pos = np; } else { pos = pos * 0.995 + 0.005; }
    let yL = tanh(delay_read_cubic(tsL, pos) * drive);
    let yR = tanh(delay_read_cubic(tsR, pos) * drive);
    outL = lerp(inL, yL * clamp(spd + 0.15, 0.0, 1.0), clamp(stop + 0.25, 0.0, 1.0));
    outR = lerp(inR, yR * clamp(spd + 0.15, 0.0, 1.0), clamp(stop + 0.25, 0.0, 1.0));
})"},
        // 20. Tempo Echo
        {20, "tempo_echo", "Tempo Echo", "Delays", true, false,
         {"BPM", "Feedback", "PingPong", "Wet"},
         R"(@name "Tempo Echo";
@category "Delays";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param bpm(min=60.0, max=200.0, default=120.0);
param fb(min=0.0, max=0.88, default=0.46);
param pingpong(min=0.0, max=1.0, default=0.75);
param wet(min=0.0, max=1.0, default=0.44);
buffer peL[32768]; buffer peR[32768];
sample {
    let beatSamp = clamp((30.0 / max(40.0, bpm)) * SR, 64.0, 30000.0);
    let dL = lowpass(delay_read_cubic(peL, beatSamp), 5200.0);
    let dR = lowpass(delay_read_cubic(peR, beatSamp), 5200.0);
    let fbL = lerp(dL, dR, pingpong);
    let fbR = lerp(dR, dL, pingpong);
    delay_write(peL, inL + tanh(fbL * fb));
    delay_write(peR, inR + tanh(fbR * fb));
    outL = lerp(inL, dL, wet);
    outR = lerp(inR, dR, wet);
})"},
        // 21. Harmonizer
        {21, "harmonizer", "Harmonizer", "Pitch", true, false,
         {"Voice1 St", "Voice2 St", "Width", "Wet"},
         R"(@name "Harmonizer";
@category "Pitch";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param v1St(min=-12.0, max=12.0, default=7.0);
param v2St(min=-12.0, max=12.0, default=12.0);
param width(min=0.0, max=1.0, default=0.75);
param wet(min=0.0, max=1.0, default=0.45);
buffer hz1[8192]; buffer hz2[8192];
history p1: float = 0.0; history p2: float = 0.0;
sample {
    delay_write(hz1, inL); delay_write(hz2, inR);
    let win = 2400.0;
    let np1 = p1 + (abs(1.0 - exp2(v1St / 12.0)) * SR / win) * INV_SR; p1 = np1 - floor(np1);
    let np2 = p2 + (abs(1.0 - exp2(v2St / 12.0)) * SR / win) * INV_SR; p2 = np2 - floor(np2);
    let hL = sin(PI * p1) * delay_read_cubic(hz1, 16.0 + p1 * win) + sin(PI * fract(p1 + 0.5)) * delay_read_cubic(hz1, 16.0 + fract(p1 + 0.5) * win);
    let hR = sin(PI * p2) * delay_read_cubic(hz2, 16.0 + p2 * win) + sin(PI * fract(p2 + 0.5)) * delay_read_cubic(hz2, 16.0 + fract(p2 + 0.5) * win);
    outL = lerp(inL, lerp(0.5 * (hL + hR), hL, width), wet);
    outR = lerp(inR, lerp(0.5 * (hL + hR), hR, width), wet);
})"},
        // 22. Micro Shift
        {22, "micro_shift", "Micro Shift", "Pitch", true, false,
         {"Detune Ct", "Haas ms", "Wet"},
         R"(@name "Micro Shift";
@category "Pitch";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param detune(min=1.0, max=35.0, default=11.0);
param gapMs(min=2.0, max=25.0, default=11.0);
param wet(min=0.0, max=1.0, default=0.48);
buffer msL[4096]; buffer msR[4096];
history ph: float = 0.0;
sample {
    delay_write(msL, inL); delay_write(msR, inR);
    let np = ph + (0.3 + detune * 0.04) * INV_SR; ph = np - floor(np);
    let base = clamp(gapMs * 0.001 * SR, 32.0, 3500.0);
    let dL = delay_read_cubic(msL, base + sin(ph * TAU) * detune * 1.4);
    let dR = delay_read_cubic(msR, base * 1.25 - sin(ph * TAU) * detune * 1.4);
    outL = lerp(inL, dL, wet);
    outR = lerp(inR, dR, wet);
})"},
        // 23. Pitch Shifter
        {23, "pitch_shifter", "Pitch Shifter", "Pitch", true, false,
         {"Semitones", "Window ms", "Wet"},
         R"(@name "Pitch Shifter";
@category "Pitch";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param semitones(min=-24.0, max=24.0, default=7.0);
param winMs(min=15.0, max=120.0, default=45.0);
param wet(min=0.0, max=1.0, default=0.65);
buffer psL[8192]; buffer psR[8192];
history ph: float = 0.0;
sample {
    delay_write(psL, inL); delay_write(psR, inR);
    let win = clamp(winMs * 0.001 * SR, 256.0, 7200.0);
    let r = exp2(semitones / 12.0);
    let np = ph + ((1.0 - r) * SR / win) * INV_SR; ph = np - floor(np);
    let p2 = fract(ph + 0.5);
    let sL = sin(PI * ph) * delay_read_cubic(psL, 16.0 + ph * win) + sin(PI * p2) * delay_read_cubic(psL, 16.0 + p2 * win);
    let sR = sin(PI * ph) * delay_read_cubic(psR, 16.0 + ph * win) + sin(PI * p2) * delay_read_cubic(psR, 16.0 + p2 * win);
    outL = lerp(inL, sL, wet);
    outR = lerp(inR, sR, wet);
})"},
        // 24. Sub Octave
        {24, "sub_octave", "Sub Octave", "Pitch", true, false,
         {"Sub", "Tone Hz", "Dry"},
         R"(@name "Sub Octave";
@category "Pitch";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param sub(min=0.0, max=1.0, default=0.65);
param tone(min=80.0, max=900.0, default=260.0, skew=0.4);
param dry(min=0.0, max=1.0, default=0.80);
history prevIn: float = 0.0; history ff: float = 1.0; history env: float = 0.0;
sample {
    let mono = 0.5 * (inL + inR);
    let nextFf = prev(ff);
    if (prev(prevIn) <= 0.0 && mono > 0.0) { nextFf = -prev(ff); }
    ff = nextFf; prevIn = mono;
    let nextEnv = slew(abs(mono), 0.003, 0.08);
    env = nextEnv;
    let subSig = lowpass(nextFf * nextEnv * 1.4, tone);
    outL = inL * dry + subSig * sub;
    outR = inR * dry + subSig * sub;
})"},
        // 25. Auto-Pan
        {25, "auto_pan", "Auto-Pan", "Modulation", true, false,
         {"Rate Hz", "Depth", "Shape"},
         R"(@name "Auto-Pan";
@category "Modulation";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param rate(min=0.05, max=12.0, default=1.4);
param depth(min=0.0, max=1.0, default=0.80);
param shape(min=0.0, max=1.0, default=0.25);
sample {
    let s = cycle(rate);
    let sq = tanh(s * (1.0 + shape * 10.0));
    let pan = 0.5 + 0.5 * sq * depth;
    let gL = cos(pan * PI * 0.5);
    let gR = sin(pan * PI * 0.5);
    outL = inL * gL * 1.35;
    outR = inR * gR * 1.35;
})"},
        // 26. Chorus Ensemble
        {26, "chorus_ensemble", "Chorus Ensemble", "Modulation", true, false,
         {"Rate Hz", "Depth", "Shimmer", "Wet"},
         R"(@name "Chorus Ensemble";
@category "Modulation";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param rate(min=0.1, max=6.0, default=0.85);
param depth(min=0.0, max=1.0, default=0.60);
param shimmer(min=0.0, max=1.0, default=0.35);
param wet(min=0.0, max=1.0, default=0.52);
buffer cL[4096]; buffer cR[4096];
history ph: float = 0.0;
sample {
    delay_write(cL, inL); delay_write(cR, inR);
    let np = ph + rate * INV_SR; ph = np - floor(np);
    let a = ph * TAU;
    let m1 = 220.0 + sin(a) * 140.0 * depth;
    let m2 = 240.0 + sin(a + 2.09439) * 140.0 * depth;
    let m3 = 260.0 + sin(a + 4.18879) * 140.0 * depth;
    let chL = 0.4 * (delay_read_cubic(cL, m1) + delay_read_cubic(cL, m2));
    let chR = 0.4 * (delay_read_cubic(cR, m2) + delay_read_cubic(cR, m3));
    outL = lerp(inL, chL + inR * 0.15 * shimmer, wet);
    outR = lerp(inR, chR + inL * 0.15 * shimmer, wet);
})"},
        // 27. Flanger
        {27, "flanger", "Flanger", "Modulation", true, false,
         {"Rate Hz", "Depth", "Feedback", "Wet"},
         R"(@name "Flanger";
@category "Modulation";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param rate(min=0.05, max=8.0, default=0.45);
param depth(min=0.0, max=1.0, default=0.72);
param fb(min=-0.85, max=0.85, default=0.58);
param wet(min=0.0, max=1.0, default=0.52);
buffer flL[2048]; buffer flR[2048];
history ph: float = 0.0; history fbL: float = 0.0; history fbR: float = 0.0;
sample {
    let np = ph + rate * INV_SR; ph = np - floor(np);
    let sweep = 0.5 + 0.5 * sin(ph * TAU);
    let smp = 18.0 + sweep * 190.0 * depth;
    let dL = delay_read_cubic(flL, smp);
    let dR = delay_read_cubic(flR, smp * 1.05);
    delay_write(flL, inL + tanh(dL * fb));
    delay_write(flR, inR + tanh(dR * fb));
    fbL = dL; fbR = dR;
    outL = lerp(inL, 0.5 * (inL + dL), wet);
    outR = lerp(inR, 0.5 * (inR + dR), wet);
})"},
        // 28. Frequency Shifter
        {28, "frequency_shifter", "Frequency Shifter", "Modulation", true, false,
         {"Shift Hz", "Feedback", "Wet"},
         R"(@name "Frequency Shifter";
@category "Modulation";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param shiftHz(min=-240.0, max=240.0, default=18.0);
param fb(min=0.0, max=0.65, default=0.18);
param wet(min=0.0, max=1.0, default=0.65);
history ph: float = 0.0; history fbL: float = 0.0; history fbR: float = 0.0;
sample {
    let np = ph + shiftHz * INV_SR; ph = np - floor(np);
    let c = cos(ph * TAU); let s = sin(ph * TAU);
    let xL = inL + prev(fbL) * fb;
    let xR = inR + prev(fbR) * fb;
    let qL = xL - 2.0 * svf(xL, 900.0, 0.6, 1);
    let qR = xR - 2.0 * svf(xR, 900.0, 0.6, 1);
    let ssbL = xL * c - qL * s;
    let ssbR = xR * c + qR * s;
    fbL = tanh(ssbL); fbR = tanh(ssbR);
    outL = lerp(inL, ssbL, wet);
    outR = lerp(inR, ssbR, wet);
})"},
        // 29. Harmonic Tremolo
        {29, "harmonic_tremolo", "Harmonic Tremolo", "Modulation", true, false,
         {"Rate Hz", "Depth", "Split Hz"},
         R"(@name "Harmonic Tremolo";
@category "Modulation";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param rate(min=0.3, max=16.0, default=4.2);
param depth(min=0.0, max=1.0, default=0.80);
param split(min=180.0, max=2400.0, default=650.0, skew=0.4);
sample {
    let m = 0.5 + 0.5 * cycle(rate);
    let gLo = 1.0 - depth * m;
    let gHi = 1.0 - depth * (1.0 - m);
    let hz = clamp(split, 100.0, 4000.0);
    outL = lowpass(inL, hz) * gLo + highpass(inL, hz) * gHi;
    outR = lowpass(inR, hz) * gLo + highpass(inR, hz) * gHi;
})"},
        // 30. Phaser
        {30, "phaser", "Phaser", "Modulation", true, false,
         {"Rate Hz", "Depth", "Feedback", "Wet"},
         R"(@name "Phaser";
@category "Modulation";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param rate(min=0.05, max=6.0, default=0.55);
param depth(min=0.0, max=1.0, default=0.78);
param fb(min=0.0, max=0.85, default=0.52);
param wet(min=0.0, max=1.0, default=0.55);
history fbL: float = 0.0; history fbR: float = 0.0;
sample {
    let fc = clamp(240.0 + (0.5 + 0.5 * cycle(rate)) * 2800.0 * depth, 60.0, 9000.0);
    let xL = inL + prev(fbL) * fb;
    let a1L = xL - 2.0 * svf(xL, fc, 1.4, 1);
    let a2L = a1L - 2.0 * svf(a1L, clamp(fc * 1.4, 60.0, 12000.0), 1.4, 1);
    let a3L = a2L - 2.0 * svf(a2L, clamp(fc * 2.1, 60.0, 14000.0), 1.4, 1);
    fbL = tanh(a3L);
    let xR = inR + prev(fbR) * fb;
    let a1R = xR - 2.0 * svf(xR, fc * 1.06, 1.4, 1);
    let a2R = a1R - 2.0 * svf(a1R, clamp(fc * 1.48, 60.0, 12000.0), 1.4, 1);
    let a3R = a2R - 2.0 * svf(a2R, clamp(fc * 2.2, 60.0, 14000.0), 1.4, 1);
    fbR = tanh(a3R);
    outL = lerp(inL, 0.5 * (inL + a3L), wet);
    outR = lerp(inR, 0.5 * (inR + a3R), wet);
})"},
        // 31. Ring Modulator
        {31, "ring_modulator", "Ring Modulator", "Modulation", true, false,
         {"Freq Hz", "Drift", "Wet"},
         R"(@name "Ring Modulator";
@category "Modulation";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param freq(min=12.0, max=2200.0, default=145.0, skew=0.35);
param drift(min=0.0, max=0.5, default=0.12);
param wet(min=0.0, max=1.0, default=0.55);
sample {
    let modF = clamp(freq * (1.0 + cycle(0.27) * drift * 0.15) * pow(2.0, cv1), 5.0, 8000.0);
    let c = cycle(modF);
    outL = lerp(inL, inL * c, wet);
    outR = lerp(inR, inR * cycle(modF * 1.015), wet);
})"},
        // 32. Rotary Speaker
        {32, "rotary_speaker", "Rotary Speaker", "Modulation", true, false,
         {"Speed", "Drive", "Wet"},
         R"(@name "Rotary Speaker";
@category "Modulation";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param speed(min=0.6, max=9.0, default=5.8);
param drive(min=0.8, max=4.0, default=1.45);
param wet(min=0.0, max=1.0, default=0.85);
buffer rlL[2048]; buffer rlR[2048];
history ph: float = 0.0;
sample {
    let np = ph + slew(speed, 0.8, 1.4) * INV_SR; ph = np - floor(np);
    let c = cos(ph * TAU); let s = sin(ph * TAU);
    let satL = tanh(inL * drive); let satR = tanh(inR * drive);
    delay_write(rlL, satL); delay_write(rlR, satR);
    let dL = delay_read_cubic(rlL, 48.0 + s * 22.0) * (0.72 + 0.28 * c);
    let dR = delay_read_cubic(rlR, 48.0 - s * 22.0) * (0.72 - 0.28 * c);
    outL = lerp(inL, dL, wet);
    outR = lerp(inR, dR, wet);
})"},
        // 33. Vibrato
        {33, "vibrato", "Vibrato", "Modulation", true, false,
         {"Rate Hz", "Depth"},
         R"(@name "Vibrato";
@category "Modulation";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param rate(min=0.2, max=14.0, default=5.2);
param depth(min=0.0, max=1.0, default=0.45);
buffer vL[2048]; buffer vR[2048];
sample {
    delay_write(vL, inL); delay_write(vR, inR);
    let mod = cycle(rate);
    outL = delay_read_cubic(vL, 96.0 + mod * 64.0 * depth);
    outR = delay_read_cubic(vR, 96.0 - mod * 32.0 * depth);
})"},
        // 34. Wobble Filter
        {34, "wobble_filter", "Wobble Filter", "Modulation", true, false,
         {"BPM", "Low Hz", "High Hz", "Res"},
         R"(@name "Wobble Filter";
@category "Modulation";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param bpm(min=60.0, max=200.0, default=140.0);
param lowHz(min=50.0, max=800.0, default=120.0);
param highHz(min=400.0, max=12000.0, default=5200.0);
param res(min=0.6, max=8.0, default=2.6);
sample {
    let rate = max(0.5, (bpm / 60.0) * 2.0);
    let m = 0.5 + 0.5 * cycle(rate);
    let fc = clamp(lerp(lowHz, highHz, m * m), 40.0, NYQUIST * 0.85);
    outL = svf(inL, fc, res, 0);
    outR = svf(inR, fc, res, 0);
})"},
        // 35. Auto-Wah
        {35, "auto_wah", "Auto-Wah", "Filters", true, false,
         {"Sens", "Low Hz", "High Hz", "Wet"},
         R"(@name "Auto-Wah";
@category "Filters";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param sens(min=0.5, max=12.0, default=5.0);
param lowHz(min=120.0, max=900.0, default=240.0);
param highHz(min=800.0, max=7500.0, default=3400.0);
param wet(min=0.0, max=1.0, default=0.85);
sample {
    let env = clamp(slew(max(abs(inL), abs(inR)), 0.005, 0.08) * sens, 0.0, 1.0);
    let fc = clamp(lerp(lowHz, highHz, env), 60.0, NYQUIST * 0.85);
    outL = lerp(inL, svf(inL, fc, 3.2, 1) * 1.4, wet);
    outR = lerp(inR, svf(inR, fc, 3.2, 1) * 1.4, wet);
})"},
        // 36. Cabinet
        {36, "cabinet", "Cabinet", "Filters", true, false,
         {"Size", "Bright Hz", "Drive"},
         R"(@name "Cabinet";
@category "Filters";
in inL: audio; in inR: audio; in cv1: cv; in cv2: cv; out outL: audio; out outR: audio;
param size(min=0.6, max=1.6, default=1.0);
param bright(min=1800.0, max=7500.0, default=3800.0, skew=0.4);
param drive(min=0.5, max=3.0, default=1.15);
sample {
    let l1 = biquad(highpass(inL * drive, 95.0 / size), 220.0 / size, 1.1, 3.5, 4);
    let l2 = biquad(l1, 780.0 / size, 1.8, -4.5, 4);
    let r1 = biquad(highpass(inR * drive, 95.0 / size), 220.0 / size, 1.1, 3.5, 4);
    let r2 = biquad(r1, 780.0 / size, 1.8, -4.5, 4);
    outL = tanh(lowpass(l2, clamp(bright, 900.0, 9000.0)));
    outR = tanh(lowpass(r2, clamp(bright, 900.0, 9000.0)));
})"}
    };
}

} // namespace

const std::vector<McpDatitRunnableProgram>& McpDocsIndex::datit73Programs()
{
    static const std::vector<McpDatitRunnableProgram> kAll = []() {
        auto p1 = buildDatit73ProgramsPart1();
        auto p2 = detail::buildDatit73ProgramsPart2();
        p1.insert(p1.end(), std::make_move_iterator(p2.begin()), std::make_move_iterator(p2.end()));
        return p1;
    }();
    return kAll;
}

const McpDatitRunnableProgram* McpDocsIndex::findDatit73Program(std::string_view queryOrId)
{
    const std::string ql = toLower73(queryOrId);
    if (ql.empty())
        return nullptr;
    const auto& all = datit73Programs();
    for (const auto& p : all) {
        if (toLower73(p.id) == ql || toLower73(p.name) == ql)
            return &p;
    }
    for (const auto& p : all) {
        const std::string idL = toLower73(p.id);
        const std::string nmL = toLower73(p.name);
        if (ql.find(idL) != std::string::npos || ql.find(nmL) != std::string::npos || nmL.find(ql) != std::string::npos)
            return &p;
    }
    return nullptr;
}

} // namespace plugit::model
