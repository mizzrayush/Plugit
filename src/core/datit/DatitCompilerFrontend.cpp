#include "plugit/core/datit/DatitCompilerFrontend.h"

namespace plugit::core::datit {

FrontendResult DatitCompilerFrontend::compileSource(std::string_view source)
{
    FrontendResult out;
    DatitLexer lexer(source, out.diagnostics);
    out.tokens = lexer.tokenize();

    DatitParser parser(out.tokens, out.diagnostics);
    out.program = parser.parseProgram();

    DatitAnalyzer analyzer(out.diagnostics);
    analyzer.analyze(out.program);

    out.success = !out.diagnostics.hasErrors();
    return out;
}

const std::vector<DatitTemplateEntry>& DatitCompilerFrontend::starterTemplates()
{
    static const std::vector<DatitTemplateEntry> kTemplates = {
        {
            "onepole_z1_lpf",
            "1-Pole z^-1 Lowpass",
            "Filter",
            R"(@name "OnePole z^-1 Lowpass";
@category "Filter";

in x: audio;
out y: audio;
param cutoff(min=20.0, max=20000.0, default=1200.0, skew=0.35, unit="Hz");
history prevY: float = 0.0;
state g: float = 0.1;

control {
    let fc = clamp(cutoff, 20.0, NYQUIST * 0.95);
    g = 1.0 - exp(-TAU * fc * INV_SR);
}

sample {
    let filtered = prev(prevY) + g * (x - prev(prevY));
    prevY = filtered;
    y = filtered;
}
)"
        },
        {
            "soft_clip_saturator",
            "Overdrive Soft Saturator",
            "Distortion",
            R"(@name "Soft Clip Saturator";
@category "Distortion";
@oversample 2;

in left: audio;
in right: audio;
out outL: audio;
out outR: audio;
param drive(min=0.0, max=24.0, default=6.0, unit="dB");
param mix(min=0.0, max=1.0, default=1.0);

@inline fn saturate(s: float, gain: float) -> float {
    return tanh(s * gain) / max(0.5, tanh(gain));
}

sample {
    let g = dbtoa(drive);
    outL = lerp(left, saturate(left, g), mix);
    outR = lerp(right, saturate(right, g), mix);
}
)"
        },
        {
            "karplus_strong_string",
            "Karplus-Strong Waveguide",
            "Synth",
            R"(@name "Karplus-Strong Waveguide";
@category "Physical";

in excit: audio;
out sig: audio;
param freq(min=40.0, max=2000.0, default=220.0, unit="Hz");
param damp(min=0.0, max=0.99, default=0.5);
buffer line[4096];

control {
    let safeHz = clamp(freq, 20.0, 4000.0);
}

sample {
    let delaySamples = clamp(SR / freq, 2.0, 4094.0);
    let delayed = delay_read_cubic(line, delaySamples);
    let lp = mix(delayed, z1(delayed), damp);
    let next = excit + lp * 0.992;
    delay_write(line, next);
    sig = next;
}
)"
        },
        {
            "biquad_resonator_struct",
            "Resonant Bandpass + Struct State",
            "Filter",
            R"(@name "Struct SVF Core";
@category "Filter";

in x: audio;
out y: audio;
param cutoff(min=30.0, max=18000.0, default=900.0, unit="Hz");
param q(min=0.5, max=20.0, default=2.0);

struct SvfRegs {
    ic1eq: float = 0.0;
    ic2eq: float = 0.0;
}

state svfState: SvfRegs;

sample {
    let f = tan(PI * clamp(cutoff, 20.0, NYQUIST * 0.9) * INV_SR);
    let k = 1.0 / max(0.5, q);
    let a1 = 1.0 / (1.0 + f * (f + k));
    let a2 = f * a1;
    let a3 = f * a2;
    let v3 = x - svfState.ic2eq;
    let v1 = a1 * svfState.ic1eq + a2 * v3;
    let v2 = svfState.ic2eq + a2 * svfState.ic1eq + a3 * v3;
    svfState.ic1eq = 2.0 * v1 - svfState.ic1eq;
    svfState.ic2eq = 2.0 * v2 - svfState.ic2eq;
    y = v1;
}
)"
        }
    };
    return kTemplates;
}

} // namespace plugit::core::datit
