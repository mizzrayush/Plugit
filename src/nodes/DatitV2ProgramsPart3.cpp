#include "plugit/nodes/DatitV2Programs.h"

namespace plugit::nodes::detail {

void appendDatitShowcaseProgramsPart3(std::vector<DatitShowcaseProgram>& out)
{
    // 1. 6-Stage Cascaded Hilbert I/Q SSB Frequency Shifter
    out.push_back(DatitShowcaseProgram{
        "v2.hilbert_freq_shifter",
        "Hilbert I/Q Frequency Shifter (v2)",
        "Modulation",
        "Dual-branch 3+3 pole IIR allpass Hilbert transformer generating 90-degree quadrature analytical signals for single-sideband frequency shifting.",
        R"(@name "Hilbert I/Q Frequency Shifter"
@category "Modulation"

param shiftHz = 45.0 (-400.0 .. 400.0)
param feedback = 0.25 (-0.75 .. 0.75)
param spread = 0.35 (0.0 .. 1.0)
param mixWet = 0.75 (0.0 .. 1.0)

function apSection(x: float, coeff: float) -> float {
    history x2 = 0.0
    history y2 = 0.0
    history x1 = 0.0
    history y1 = 0.0
    var y = coeff * (x - y2) + x2
    x2 = x1
    x1 = x
    y2 = y1
    y1 = y
    return y
}

function hilbertIQ(sig: float) -> (float, float) {
    // Classic Weaver/Olli 6-stage IIR Hilbert poles (approx 15Hz..18kHz at 48kHz)
    var i0 = z1(sig)
    var i1 = apSection(i0, 0.479400865)
    var i2 = apSection(i1, 0.876218493)
    var i3 = apSection(i2, 0.976597589)

    var q1 = apSection(sig, 0.161758498)
    var q2 = apSection(q1, 0.733028932)
    var q3 = apSection(q2, 0.945349700)
    var q4 = apSection(q3, 0.990599156)
    return i3, q4
}

history fbL = 0.0
history fbR = 0.0

var srcL = in1 + fbL * feedback
var srcR = in2 + fbR * feedback
var reL, imL = hilbertIQ(srcL)
var reR, imR = hilbertIQ(srcR)

var carPhL = phasor(abs(shiftHz))
var dir = (shiftHz >= 0.0) ? 1.0 : -1.0
var carCos = cos(twopi * carPhL)
var carSin = sin(twopi * carPhL) * dir

var upL = reL * carCos - imL * carSin
var downL = reL * carCos + imL * carSin
var upR = reR * carCos - imR * carSin
var downR = reR * carCos + imR * carSin

var shiftedL = mix(upL, downL, spread * 0.25)
var shiftedR = mix(upR, downR, spread * 0.85)
fbL = tanh(dcblock(shiftedL))
fbR = tanh(dcblock(shiftedR))

out1 = mix(in1, fbL, mixWet)
out2 = mix(in2, fbR, mixWet)
)"
    });

    // 2. 4-Mode Inharmonic Modal Resonator Bank
    out.push_back(DatitShowcaseProgram{
        "v2.modal_resonator_4mode",
        "4-Mode Modal Resonator Bank (v2)",
        "Synthesis",
        "Parallel bank of 4 tuned resonant modal filters using marimba/bell/plate partial ratios, damping skew, and mallet strike exciter.",
        R"(@name "4-Mode Modal Resonator Bank"
@category "Synthesis"

param pitchHz = 196.0 (45.0 .. 1200.0)
param material = 0.45 (0.0 .. 1.0)
param decayQ = 18.0 (2.0 .. 45.0)
param brightness = 0.65 (0.0 .. 1.0)
param strikeRate = 1.2 (0.0 .. 6.0)

history prevPh = 0.0

var ph = phasor(max(0.05, strikeRate))
var trig = (strikeRate > 0.05 && ph < prevPh) ? 1.0 : 0.0
prevPh = ph
var mallet = trig * 0.85 + lowpass((ph < 0.008 && strikeRate > 0.05) ? noise() * 0.45 : 0.0, 2800.0)
var excL = in1 * 0.8 + mallet
var excR = in2 * 0.8 + mallet

var r2 = mix(2.0, 2.756, material)
var r3 = mix(3.0, 5.404, material)
var r4 = mix(4.0, 8.933, material)

var f1 = clamp(pitchHz, 30.0, samplerate * 0.40)
var f2 = clamp(pitchHz * r2, 30.0, samplerate * 0.42)
var f3 = clamp(pitchHz * r3, 30.0, samplerate * 0.44)
var f4 = clamp(pitchHz * r4, 30.0, samplerate * 0.45)

var q2 = max(1.0, decayQ * (0.65 + 0.35 * brightness))
var q3 = max(1.0, decayQ * (0.40 + 0.45 * brightness))
var q4 = max(1.0, decayQ * (0.25 + 0.40 * brightness))

var m1L = svf(excL, f1, decayQ, 1) * 0.55
var m2L = svf(excL, f2, q2, 1) * (0.35 + 0.15 * brightness)
var m3L = svf(excL, f3, q3, 1) * (0.18 * brightness + 0.08)
var m4L = svf(excL, f4, q4, 1) * (0.12 * brightness + 0.04)

var m1R = svf(excR, f1 * 1.002, decayQ, 1) * 0.55
var m2R = svf(excR, f2 * 0.997, q2, 1) * (0.35 + 0.15 * brightness)
var m3R = svf(excR, f3 * 1.004, q3, 1) * (0.18 * brightness + 0.08)
var m4R = svf(excR, f4 * 0.996, q4, 1) * (0.12 * brightness + 0.04)

out1 = tanh(dcblock(m1L + m2L + m3L + m4L) * 0.85)
out2 = tanh(dcblock(m1R + m2R + m3R + m4R) * 0.85)
)"
    });

    // 3. Spectral Freeze & Shimmer Cloud Drone
    out.push_back(DatitShowcaseProgram{
        "v2.spectral_freeze_drone",
        "Spectral Bin Freezer & Smear (v2)",
        "Spectral",
        "STFT spectral processor holding and decaying bin magnitudes in a dedicated buffer with configurable high-frequency damping and shimmer.",
        R"(@name "Spectral Bin Freezer"
@category "Spectral"

param freeze = 0.72 (0.0 .. 1.0)
param decay = 0.94 (0.2 .. 0.995)
param damp = 0.45 (0.0 .. 1.0)
param smear = 0.35 (0.0 .. 1.0)
param mixWet = 0.85 (0.0 .. 1.0)

buffer binHoldL[1024]
buffer binHoldR[1024]

spectral specFreezeL(1024, 4) {
    var idx = clamp(bin, 0, 1023)
    var prevMag = binHoldL.read(idx)
    var nyq = max(1000.0, samplerate * 0.5)
    var normF = clamp(freq / nyq, 0.0, 1.0)
    var dampLoss = 1.0 - damp * normF * 0.18
    var held = max(mag, prevMag * clamp(decay * dampLoss, 0.1, 0.998))
    binHoldL.write(idx, held)
    mag = clamp(mix(mag, held, freeze), 0.0, 512.0)
    phase = phase + smear * sin(twopi * normF * 11.0 + bin * 0.37)
}

spectral specFreezeR(1024, 4) {
    var idx = clamp(bin, 0, 1023)
    var prevMag = binHoldR.read(idx)
    var nyq = max(1000.0, samplerate * 0.5)
    var normF = clamp(freq / nyq, 0.0, 1.0)
    var dampLoss = 1.0 - damp * normF * 0.18
    var held = max(mag, prevMag * clamp(decay * dampLoss, 0.1, 0.998))
    binHoldR.write(idx, held)
    mag = clamp(mix(mag, held, freeze), 0.0, 512.0)
    phase = phase - smear * cos(twopi * normF * 9.0 + bin * 0.41)
}

delay dryDlyL(2048)
delay dryDlyR(2048)
dryDlyL.write(in1)
dryDlyR.write(in2)

var wetL = specFreezeL(in1)
var wetR = specFreezeR(in2)
out1 = mix(dryDlyL.read(1024), wetL, mixWet)
out2 = mix(dryDlyR.read(1024), wetR, mixWet)
)"
    });

    // 4. Spectral Comb Tilt & Harmonic Isolator
    out.push_back(DatitShowcaseProgram{
        "v2.spectral_formant_tilt",
        "Spectral Harmonic Comb Tilt (v2)",
        "Spectral",
        "Frequency-domain periodic notch/comb filter with steep spectral tilt and noise floor sculpting.",
        R"(@name "Spectral Harmonic Comb Tilt"
@category "Spectral"

param combFreq = 260.0 (40.0 .. 1800.0)
param combDepth = 0.75 (0.0 .. 1.0)
param tilt = 0.25 (-1.0 .. 1.0)
param mixWet = 0.9 (0.0 .. 1.0)

spectral combTiltSpec(1024, 4) {
    var nyq = max(1000.0, samplerate * 0.5)
    var normF = clamp(freq / nyq, 0.002, 1.0)
    var combPhase = fract(freq / max(20.0, combFreq))
    var combGain = 1.0 - combDepth * (0.5 - 0.5 * cos(twopi * combPhase))
    var tiltScale = pow(normF * 5.0 + 0.1, tilt * 0.6)
    mag = clamp(mag * combGain * tiltScale, 0.0, 512.0)
}

delay dDryL(2048)
delay dDryR(2048)
dDryL.write(in1)
dDryR.write(in2)

out1 = mix(dDryL.read(1024), combTiltSpec(in1), mixWet)
out2 = mix(dDryR.read(1024), combTiltSpec(in2), mixWet)
)"
    });

    // 5. 6-Tap String-Machine BBD Ensemble Chorus
    out.push_back(DatitShowcaseProgram{
        "v2.bbd_ensemble_chorus",
        "Solina 6-Tap BBD Ensemble (v2)",
        "Modulation",
        "Three-phase 120-degree dual-LFO (slow + fast vibrato) 6-tap bucket-brigade ensemble chorus modeled after classic analog string machines.",
        R"(@name "6-Tap BBD Ensemble Chorus"
@category "Modulation"

param slowHz = 0.62 (0.1 .. 3.0)
param fastHz = 5.85 (2.0 .. 12.0)
param depthMs = 2.4 (0.2 .. 8.0)
param warmthHz = 5400.0 (1500.0 .. 16000.0)
param mixWet = 0.72 (0.0 .. 1.0)

delay tapL(4096)
delay tapR(4096)

var preL = tanh(lowpass(in1, warmthHz * 1.15) * 0.92)
var preR = tanh(lowpass(in2, warmthHz * 1.15) * 0.92)
tapL.write(preL)
tapR.write(preR)

var phS = phasor(slowHz)
var phF = phasor(fastHz)
var msSpl = samplerate * 0.001
var baseMs = 6.2

// Three 120-degree shifted phases modulated by slow + fast BBD clock oscillators
var m1 = baseMs + depthMs * (0.65 * sin(twopi * phS) + 0.35 * sin(twopi * phF))
var m2 = baseMs + depthMs * (0.65 * sin(twopi * (phS + 0.3333)) + 0.35 * sin(twopi * (phF + 0.3333)))
var m3 = baseMs + depthMs * (0.65 * sin(twopi * (phS + 0.6667)) + 0.35 * sin(twopi * (phF + 0.6667)))

var yL = (tapL.cubic(clamp(m1 * msSpl, 4.0, 4000.0))
        + tapL.cubic(clamp(m2 * msSpl, 4.0, 4000.0)) * 0.85
        + tapR.cubic(clamp(m3 * msSpl, 4.0, 4000.0)) * 0.45) * 0.44
var yR = (tapR.cubic(clamp(m2 * msSpl, 4.0, 4000.0))
        + tapR.cubic(clamp(m3 * msSpl, 4.0, 4000.0)) * 0.85
        + tapL.cubic(clamp(m1 * msSpl, 4.0, 4000.0)) * 0.45) * 0.44

out1 = mix(in1, dcblock(lowpass(yL, warmthHz)), mixWet)
out2 = mix(in2, dcblock(lowpass(yR, warmthHz)), mixWet)
)"
    });

    // 6. Dispersive Spring Reverb Tank
    out.push_back(DatitShowcaseProgram{
        "v2.spring_reverb_tank",
        "Dispersive Spring Reverb Tank (v2)",
        "Reverb",
        "Models mechanical spring dispersion chirp using cascaded allpass chains inside twin modulated tank delay loops.",
        R"(@name "Dispersive Spring Reverb"
@category "Reverb"

param decay = 0.72 (0.1 .. 0.94)
param tension = 0.55 (0.0 .. 1.0)
param toneHz = 4200.0 (600.0 .. 14000.0)
param mixWet = 0.42 (0.0 .. 1.0)

function springAp(x: float, g: float) -> float {
    history z = 0.0
    var w = x - g * z
    var y = g * w + z
    z = w
    return y
}

delay tankA(8192)
delay tankB(8192)
history fbA = 0.0
history fbB = 0.0

var chirpG = mix(0.32, 0.72, tension)
var inSum = 0.5 * (in1 + in2)
var drvA = tanh(inSum * 0.65 + fbB * decay)
var drvB = tanh(inSum * 0.65 + fbA * decay)

var dispA = springAp(springAp(springAp(springAp(drvA, chirpG), chirpG), chirpG), chirpG)
var dispB = springAp(springAp(springAp(springAp(drvB, -chirpG), -chirpG), -chirpG), -chirpG)

tankA.write(lowpass(dispA, toneHz))
tankB.write(lowpass(dispB, toneHz))

var wob = sin(twopi * phasor(0.9)) * 9.0
var srScale = samplerate / 48000.0
var outA = tankA.cubic(clamp(1693.0 * srScale + wob, 16.0, 8100.0))
var outB = tankB.cubic(clamp(2287.0 * srScale - wob, 16.0, 8100.0))

fbA = outA
fbB = outB

out1 = mix(in1, dcblock(highpass(outA + outB * 0.35, 110.0)), mixWet)
out2 = mix(in2, dcblock(highpass(outB + outA * 0.35, 110.0)), mixWet)
)"
    });

    // 7. Dual-Grain Pitch-Shifted Shimmer Delay
    out.push_back(DatitShowcaseProgram{
        "v2.shimmer_pitch_delay",
        "Octave Shimmer Pitch Delay (v2)",
        "FX",
        "Stereo delay feedback loop feeding a dual Hann-windowed fractional grain pitch shifter (+12st octave / +7st fifth).",
        R"(@name "Octave Shimmer Delay"
@category "FX"

param delaySec = 0.32 (0.04 .. 0.85)
param feedback = 0.58 (0.0 .. 0.90)
param shimmerAmt = 0.55 (0.0 .. 1.0)
param dampHz = 5600.0 (800.0 .. 16000.0)
param mixWet = 0.45 (0.0 .. 1.0)

delay echoL(48000)
delay echoR(48000)
delay grainL(8192)
delay grainR(8192)

var dSmp = clamp(delaySec * samplerate, 32.0, 46000.0)
var tapL = lowpass(echoL.cubic(dSmp), dampHz)
var tapR = lowpass(echoR.cubic(clamp(dSmp * 1.04, 32.0, 46000.0)), dampHz)

grainL.write(tapL)
grainR.write(tapR)

var phA = phasor(16.0)
var phB = wrap(phA + 0.5, 0.0, 1.0)
var wA = 0.5 - 0.5 * cos(twopi * phA)
var wB = 0.5 - 0.5 * cos(twopi * phB)

var gWin = 2200.0
var pitchL = grainL.cubic(32.0 + phA * gWin) * wA + grainL.cubic(32.0 + phB * gWin) * wB
var pitchR = grainR.cubic(32.0 + phA * gWin) * wA + grainR.cubic(32.0 + phB * gWin) * wB

var fbL = mix(tapL, pitchL, shimmerAmt) * feedback
var fbR = mix(tapR, pitchR, shimmerAmt) * feedback

echoL.write(dcblock(tanh(in1 + fbR)))
echoR.write(dcblock(tanh(in2 + fbL)))

out1 = mix(in1, tapL + pitchL * 0.35, mixWet)
out2 = mix(in2, tapR + pitchR * 0.35, mixWet)
)"
    });

    // 8. 3-Band Crossover Saturator
    out.push_back(DatitShowcaseProgram{
        "v2.multiband_saturator",
        "3-Band Crossover Saturator (v2)",
        "Distortion",
        "Phase-matched 3-band Linkwitz-Riley style crossover with independent drive/asymmetry per frequency band and DC removal.",
        R"(@name "3-Band Crossover Saturator"
@category "Distortion"

param lowXover = 180.0 (50.0 .. 600.0)
param hiXover = 3200.0 (1000.0 .. 10000.0)
param lowDrive = 1.6 (0.5 .. 6.0)
param midDrive = 2.4 (0.5 .. 8.0)
param hiDrive = 2.0 (0.5 .. 8.0)

function satBand(sig: float, drv: float, asym: float) -> float {
    return tanh(sig * drv + asym) - tanh(asym)
}

var loCut = clamp(lowXover, 40.0, 800.0)
var hiCut = clamp(hiXover, loCut + 200.0, 14000.0)

var loL = svf(svf(in1, loCut, 0.707, 0), loCut, 0.707, 0)
var loR = svf(svf(in2, loCut, 0.707, 0), loCut, 0.707, 0)
var remL = in1 - loL
var remR = in2 - loR
var midL = svf(svf(remL, hiCut, 0.707, 0), hiCut, 0.707, 0)
var midR = svf(svf(remR, hiCut, 0.707, 0), hiCut, 0.707, 0)
var hiL = remL - midL
var hiR = remR - midR

var sLoL = satBand(loL, lowDrive, 0.04)
var sLoR = satBand(loR, lowDrive, 0.04)
var sMidL = satBand(midL, midDrive, 0.14)
var sMidR = satBand(midR, midDrive, 0.14)
var sHiL = satBand(hiL, hiDrive, 0.08)
var sHiR = satBand(hiR, hiDrive, 0.08)

out1 = dcblock(sLoL + sMidL + sHiL) * 0.85
out2 = dcblock(sLoR + sMidR + sHiR) * 0.85
)"
    });

    // 9. Analog Stereo Buss Glue Compressor w/ Sidechain HPF
    out.push_back(DatitShowcaseProgram{
        "v2.buss_glue_comp",
        "Stereo Buss Glue Compressor (v2)",
        "Dynamics",
        "Sidechain high-passed stereo feed-forward VCA buss compressor with soft knee, harmonic transformer output, and wet/dry parallel blend.",
        R"(@name "Stereo Buss Glue Comp"
@category "Dynamics"

param threshDb = -14.0 (-36.0 .. 0.0)
param ratio = 4.0 (1.5 .. 10.0)
param attackSec = 0.010 (0.0005 .. 0.050)
param releaseSec = 0.12 (0.02 .. 0.60)
param parallelMix = 0.85 (0.0 .. 1.0)

var scL = highpass(in1, 95.0)
var scR = highpass(in2, 95.0)
var det = slew(max(abs(scL), abs(scR)), clamp(attackSec, 0.0002, 0.2), clamp(releaseSec, 0.005, 1.5))

var thrLin = dbtoa(threshDb)
var overDb = max(0.0, atodb(max(1.0e-6, det)) - threshDb)
var grDb = overDb * (1.0 - 1.0 / max(1.0, ratio))
var grLin = dbtoa(-grDb)

var compL = tanh(in1 * grLin * 1.12)
var compR = tanh(in2 * grLin * 1.12)

out1 = mix(in1, compL, parallelMix)
out2 = mix(in2, compR, parallelMix)
)"
    });

    // 10. Helmholtz Bowed-String Physical Model
    out.push_back(DatitShowcaseProgram{
        "v2.bowed_string_phys",
        "Helmholtz Bowed String PhysMod (v2)",
        "Synthesis",
        "Non-linear stick-slip Helmholtz bow-hair friction table driving a dual-segment waveguide string with body formant resonances.",
        R"(@name "Helmholtz Bowed String"
@category "Synthesis"

param pitchNote = 55.0 (28.0 .. 84.0)
param bowVel = 0.45 (0.05 .. 1.0)
param bowForce = 0.65 (0.1 .. 1.5)
param vibratoHz = 5.2 (0.5 .. 10.0)

delay nutBuf(4096)
delay bridgeBuf(4096)
history vNut = 0.0
history vBridge = 0.0

var vib = sin(twopi * phasor(vibratoHz)) * 0.12
var hz = clamp(mtof(pitchNote + vib), 35.0, 2200.0)
var totalDel = clamp(samplerate / hz, 8.0, 3800.0)

var refNut = -lowpass(nutBuf.cubic(totalDel * 0.27), 5500.0) * 0.985
var refBridge = -lowpass(bridgeBuf.cubic(totalDel * 0.73), 3800.0) * 0.992

var vString = refNut + refBridge
var relV = bowVel - vString
var friction = relV * exp(-bowForce * abs(relV) * 2.8)
var excit = clamp(friction * 0.75 + noise() * 0.004 * bowForce, -0.8, 0.8)

var toBridge = refNut + excit
var toNut = refBridge + excit

bridgeBuf.write(toBridge)
nutBuf.write(toNut)
vBridge = toBridge
vNut = toNut

// Violin/cello woody body formant filters
var bodyL = svf(vBridge, 285.0, 2.2, 1) * 0.45 + svf(vBridge, 530.0, 2.6, 1) * 0.35 + vBridge * 0.45
var bodyR = svf(vNut, 310.0, 2.0, 1) * 0.40 + svf(vBridge, 640.0, 2.2, 1) * 0.35 + vBridge * 0.45

out1 = tanh(dcblock(bodyL + in1 * 0.25) * 0.9)
out2 = tanh(dcblock(bodyR + in2 * 0.25) * 0.9)
)"
    });
}

} // namespace plugit::nodes::detail
