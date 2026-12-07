#include "plugit/nodes/DatitV2Programs.h"

namespace plugit::nodes::detail {

void appendDatitShowcaseProgramsPart2(std::vector<DatitShowcaseProgram>& out)
{
    // 5.64 Polyphonic Bowed/Plucked Karplus-Strong String w/ Dispersion Allpass
    out.push_back(DatitShowcaseProgram{
        "v2.karplus_string",
        "Karplus-Strong String Waveguide (v2)",
        "Synthesis",
        "Physical-modeled plucked/bowed waveguide using cubic fractional delay, dispersion allpass, noise pluck impulse, and string damping.",
        R"(@name "Karplus-Strong String"
@category "Synthesis"

param pitchNote = 57.0 (24.0 .. 96.0)
param pluckRate = 1.5 (0.2 .. 8.0)
param dampHz = 4800.0 (500.0 .. 18000.0)
param dispersion = 0.35 (-0.75 .. 0.75)
param feedback = 0.994 (0.85 .. 0.999)

delay stringBuf(8192)
history apX1 = 0.0
history apY1 = 0.0
history tankOut = 0.0

var f0 = clamp(mtof(pitchNote), 27.5, 4200.0)
var delaySpl = clamp(samplerate / f0 - 0.5, 4.0, 4096.0)

var trigPh = phasor(pluckRate)
var trigDelta = delta(trigPh)
// Emit short noise burst right when phasor wraps negative
var exciter = (trigDelta < -0.5) ? noise() * 0.85 : lowpass((trigPh < 0.02) ? noise() * 0.35 : 0.0, 3200.0)

var tap = stringBuf.cubic(delaySpl)
var damped = lowpass(tap, dampHz)
// 1-pole Stiffness Dispersion Allpass
var apOut = dispersion * (damped - apY1) + apX1
apX1 = damped
apY1 = apOut

var loopSig = clamp(exciter + in1 * 0.25 + apOut * feedback, -1.5, 1.5)
stringBuf.write(loopSig)
tankOut = dcblock(loopSig)

out1 = tanh(tankOut * 0.8)
out2 = tanh((tankOut + apOut * 0.5) * 0.65)
)"
    });

    // 5.65 Polyphonic shared data + init Harmonic Additive Wavetable Baker
    out.push_back(DatitShowcaseProgram{
        "v2.shared_wavetable",
        "Shared Harmonic Wavetable (v2)",
        "Synthesis",
        "Bakes an 8-harmonic additive waveform into a polyphony-shared table during init and reads via phase-interpolated wave.lookup.",
        R"(@name "Shared Harmonic Wavetable"
@category "Synthesis"

param pitchNote = 48.0 (24.0 .. 96.0)
param bright = 0.75 (0.05 .. 1.0)
param subMix = 0.30 (0.0 .. 1.0)
param tilt = 1.0 (0.4 .. 2.0)

shared data wave(2048)

init {
    for (var i = 0; i < 2048; ++i) {
        var ph = i / 2048.0
        var sum = 0.0
        for (var h = 1; h <= 8; ++h) {
            sum += sin(twopi * ph * h) / pow(h, 1.05)
        }
        wave.write(i, sum * 0.62)
    }
}

var f0 = mtof(pitchNote)
var phMain = phasor(f0)
var phSub = phasor(f0 * 0.5)
var phDet = phasor(f0 * 1.0045)

var sA = wave.lookup(phMain)
var sB = wave.lookup(phDet)
var sub = sin(twopi * phSub) * subMix

var cutHz = clamp(220.0 + bright * 9000.0, 80.0, 18000.0)
var outL = lowpass((sA + sub) * tilt, cutHz)
var outR = lowpass((sB + sub) * tilt, cutHz)

out1 = tanh(outL * 0.7)
out2 = tanh(outR * 0.7)
)"
    });

    // 5.66 32-Band spectral Cross-Synthesis Vocoder
    out.push_back(DatitShowcaseProgram{
        "v2.spectral_vocoder",
        "32-Band Spectral Tilt Vocoder (v2)",
        "Spectral",
        "Uses spectral(1024, 4) across 32 log-frequency bands with resonant spectral comb teeth and brightness focus.",
        R"(@name "32-Band Spectral Vocoder"
@category "Spectral"

param focus = 0.55 (0.0 .. 1.0)
param teeth = 12.0 (4.0 .. 32.0 step 1.0)
param brightness = 0.35 (-0.8 .. 0.8)
param mixWet = 0.85 (0.0 .. 1.0)

spectral vocSpec(1024, 4) {
    var nyq = max(1000.0, samplerate * 0.5)
    var normF = clamp(freq / nyq, 0.001, 1.0)
    // Quantize bin index into 32 perceptual bands
    var bandIdx = floor(sqrt(normF) * 32.0)
    var bandCenter = pow((bandIdx + 0.5) / 32.0, 2.0)
    var bandShaper = 0.55 + 0.45 * cos(twopi * bandCenter * teeth)
    var formantMask = exp(-abs(normF - focus) * 4.5) * 1.6 + 0.25
    var tiltScale = pow(normF * 6.0 + 0.15, brightness)

    mag = clamp(mag * bandShaper * formantMask * tiltScale, 0.0, 512.0)
}

var dryL = in1
var dryR = in2
var wetL = vocSpec(dryL)
var wetR = vocSpec(dryR)
out1 = mix(dryL, wetL, mixWet)
out2 = mix(dryR, wetR, mixWet)
)"
    });

    // 5.67 Dynamic Spectral Tilt/Threshold Compressor
    out.push_back(DatitShowcaseProgram{
        "v2.spectral_compressor",
        "Dynamic Spectral Compressor (v2)",
        "Spectral",
        "1024-pt STFT per-bin threshold compressor with smooth knee attenuation, HF tilt weighting, and makeup gain.",
        R"(@name "Dynamic Spectral Compressor"
@category "Spectral"

param thresholdDb = -24.0 (-60.0 .. 0.0)
param ratio = 4.0 (1.2 .. 12.0)
param tiltSlope = 0.20 (-0.5 .. 0.5)
param makeupDb = 4.0 (-6.0 .. 18.0)
param mixWet = 1.0 (0.0 .. 1.0)

spectral compSpec(1024, 4) {
    var threshAmp = dbtoa(thresholdDb) * 64.0
    var normF = clamp(freq / max(1000.0, samplerate * 0.5), 0.01, 1.0)
    var tiltWeight = pow(normF * 4.0, tiltSlope)
    var weightedMag = mag * tiltWeight

    if (weightedMag > threshAmp) {
        var over = weightedMag / max(1.0e-5, threshAmp)
        var compOver = pow(over, 1.0 / max(1.0, ratio))
        mag = (threshAmp * compOver) / max(0.05, tiltWeight)
    }
    mag = clamp(mag * dbtoa(makeupDb), 0.0, 1024.0)
}

var yL = compSpec(in1)
var yR = compSpec(in2)
out1 = mix(in1, yL, mixWet)
out2 = mix(in2, yR, mixWet)
)"
    });

    // 5.68 Chaotic Lorenz / Rossler Dual-Attractor Modulation Generator
    out.push_back(DatitShowcaseProgram{
        "v2.chaotic_attractor",
        "Chaotic Lorenz/Rossler Attractor (v2)",
        "Modulation",
        "Solves coupled Lorenz or Rossler ODEs via multi-return tuple destructuring and outputs DC-blocked chaotic stereo oscillators.",
        R"(@name "Chaotic Dual Attractor"
@category "Modulation"

param speed = 18.0 (1.0 .. 60.0)
param chaos = 28.0 (14.0 .. 36.0)
param mode = 0 (0 .. 1 step 1)
param level = 0.35 (0.05 .. 1.0)

history x = 0.1
history y = 0.0
history z = 0.0

function stepAttractor(cx: float, cy: float, cz: float, dt: float, r: float, kind: float) -> (float, float, float) {
    var nx = cx
    var ny = cy
    var nz = cz
    switch (round(kind)) {
        case 1:
            // Rossler attractor
            nx = cx + dt * (-cy - cz)
            ny = cy + dt * (cx + 0.2 * cy)
            nz = cz + dt * (0.2 + cz * (cx - (4.2 + (r - 28.0) * 0.12)))
            break
        default:
            // Lorenz attractor
            nx = cx + dt * (10.0 * (cy - cx))
            ny = cy + dt * (cx * (r - cz) - cy)
            nz = cz + dt * (cx * cy - (8.0 / 3.0) * cz)
            break
    }
    // Soft bounded safety fold to guarantee bounded chaos across all params
    nx = clamp(nx, -45.0, 45.0)
    ny = clamp(ny, -45.0, 45.0)
    nz = clamp(nz, -45.0, 65.0)
    return nx, ny, nz
}

var dt = speed / samplerate
var nx, ny, nz = stepAttractor(x, y, z, dt, chaos, mode)
x = nx
y = ny
z = nz

var audioL = dcblock(nx * 0.032) * level + in1 * 0.25
var audioR = dcblock(ny * 0.032) * level + in2 * 0.25
out1 = tanh(audioL)
out2 = tanh(audioR)
)"
    });
}

} // namespace plugit::nodes::detail
