#include "plugit/core/datit/DatitType.h"
#include <array>
#include <unordered_map>

namespace plugit::core::datit {

std::string DatitType::toString() const
{
    switch (kind) {
    case TypeKind::Error:  return "<error>";
    case TypeKind::Void:   return "void";
    case TypeKind::Float:  return "float";
    case TypeKind::Int:    return "int";
    case TypeKind::Bool:   return "bool";
    case TypeKind::Buffer: return "buffer[" + std::to_string(length) + "]";
    case TypeKind::Table:  return "table[" + std::to_string(length) + "]";
    case TypeKind::Delay:  return "delay[" + std::to_string(length) + "]";
    case TypeKind::Struct: return structName.empty() ? "struct" : structName;
    }
    return "<unknown>";
}

namespace {

inline constexpr std::array<TypeKind, 0> kNoArgs{};
inline constexpr std::array<TypeKind, 1> kFloat1{TypeKind::Float};
inline constexpr std::array<TypeKind, 2> kFloat2{TypeKind::Float, TypeKind::Float};
inline constexpr std::array<TypeKind, 3> kFloat3{TypeKind::Float, TypeKind::Float, TypeKind::Float};
inline constexpr std::array<TypeKind, 4> kFloat4{TypeKind::Float, TypeKind::Float, TypeKind::Float, TypeKind::Float};
inline constexpr std::array<TypeKind, 5> kBiquadArgs{TypeKind::Float, TypeKind::Float, TypeKind::Float, TypeKind::Float, TypeKind::Int};
inline constexpr std::array<TypeKind, 4> kSvfArgs{TypeKind::Float, TypeKind::Float, TypeKind::Float, TypeKind::Int};
inline constexpr std::array<TypeKind, 2> kDelayReadArgs{TypeKind::Buffer, TypeKind::Float};
inline constexpr std::array<TypeKind, 2> kDelayWriteArgs{TypeKind::Buffer, TypeKind::Float};
inline constexpr std::array<TypeKind, 2> kPhasorArgs{TypeKind::Float, TypeKind::Bool};
inline constexpr std::array<TypeKind, 2> kSahArgs{TypeKind::Float, TypeKind::Bool};
inline constexpr std::array<TypeKind, 2> kInt2{TypeKind::Int, TypeKind::Int};

} // namespace

const std::vector<BuiltinSignature>& BuiltinCatalog::all()
{
    static const std::vector<BuiltinSignature> kBuiltins = {
        // Pure & Constant-Foldable Trigonometry / Transcendental
        {"sin",        BuiltinKind::ConstantFoldable, TypeKind::Float, 1, 1, kFloat1, "Sine of angle in radians"},
        {"cos",        BuiltinKind::ConstantFoldable, TypeKind::Float, 1, 1, kFloat1, "Cosine of angle in radians"},
        {"tan",        BuiltinKind::ConstantFoldable, TypeKind::Float, 1, 1, kFloat1, "Tangent of angle in radians"},
        {"asin",       BuiltinKind::ConstantFoldable, TypeKind::Float, 1, 1, kFloat1, "Inverse sine"},
        {"acos",       BuiltinKind::ConstantFoldable, TypeKind::Float, 1, 1, kFloat1, "Inverse cosine"},
        {"atan",       BuiltinKind::ConstantFoldable, TypeKind::Float, 1, 1, kFloat1, "Inverse tangent"},
        {"atan2",      BuiltinKind::ConstantFoldable, TypeKind::Float, 2, 2, kFloat2, "Two-argument inverse tangent (y, x)"},
        {"sinh",       BuiltinKind::ConstantFoldable, TypeKind::Float, 1, 1, kFloat1, "Hyperbolic sine"},
        {"cosh",       BuiltinKind::ConstantFoldable, TypeKind::Float, 1, 1, kFloat1, "Hyperbolic cosine"},
        {"tanh",       BuiltinKind::ConstantFoldable, TypeKind::Float, 1, 1, kFloat1, "Hyperbolic tangent waveshaper"},
        {"exp",        BuiltinKind::ConstantFoldable, TypeKind::Float, 1, 1, kFloat1, "Natural exponential e^x"},
        {"exp2",       BuiltinKind::ConstantFoldable, TypeKind::Float, 1, 1, kFloat1, "Base-2 exponential 2^x"},
        {"log",        BuiltinKind::ConstantFoldable, TypeKind::Float, 1, 1, kFloat1, "Natural logarithm"},
        {"log2",       BuiltinKind::ConstantFoldable, TypeKind::Float, 1, 1, kFloat1, "Base-2 logarithm"},
        {"log10",      BuiltinKind::ConstantFoldable, TypeKind::Float, 1, 1, kFloat1, "Base-10 logarithm"},
        {"pow",        BuiltinKind::ConstantFoldable, TypeKind::Float, 2, 2, kFloat2, "Power base^exponent"},
        {"sqrt",       BuiltinKind::ConstantFoldable, TypeKind::Float, 1, 1, kFloat1, "Square root (clamped >= 0)"},

        // Rounding, Shaping & Conversions
        {"abs",        BuiltinKind::ConstantFoldable, TypeKind::Float, 1, 1, kFloat1, "Absolute value"},
        {"floor",      BuiltinKind::ConstantFoldable, TypeKind::Float, 1, 1, kFloat1, "Floor to largest integer <= x"},
        {"ceil",       BuiltinKind::ConstantFoldable, TypeKind::Float, 1, 1, kFloat1, "Ceiling to smallest integer >= x"},
        {"round",      BuiltinKind::ConstantFoldable, TypeKind::Float, 1, 1, kFloat1, "Round to nearest integer"},
        {"trunc",      BuiltinKind::ConstantFoldable, TypeKind::Float, 1, 1, kFloat1, "Truncate toward zero"},
        {"fract",      BuiltinKind::ConstantFoldable, TypeKind::Float, 1, 1, kFloat1, "Fractional part x - floor(x)"},
        {"sign",       BuiltinKind::ConstantFoldable, TypeKind::Float, 1, 1, kFloat1, "Sign (-1, 0, +1)"},
        {"hypot",      BuiltinKind::ConstantFoldable, TypeKind::Float, 2, 2, kFloat2, "Euclidean distance sqrt(x^2 + y^2)"},
        {"min",        BuiltinKind::ConstantFoldable, TypeKind::Float, 2, 16, kFloat2, "Minimum of values"},
        {"max",        BuiltinKind::ConstantFoldable, TypeKind::Float, 2, 16, kFloat2, "Maximum of values"},
        {"clamp",      BuiltinKind::ConstantFoldable, TypeKind::Float, 3, 3, kFloat3, "Clamp x into [lo, hi]"},
        {"mix",        BuiltinKind::ConstantFoldable, TypeKind::Float, 3, 3, kFloat3, "Linear blend mix(a, b, t)"},
        {"lerp",       BuiltinKind::ConstantFoldable, TypeKind::Float, 3, 3, kFloat3, "Linear interpolation lerp(a, b, t)"},
        {"smoothstep", BuiltinKind::ConstantFoldable, TypeKind::Float, 3, 3, kFloat3, "Hermite smoothstep(edge0, edge1, x)"},
        {"wrap",       BuiltinKind::ConstantFoldable, TypeKind::Float, 1, 3, kFloat3, "Wrap x cyclically inside [lo, hi) (defaults [0, 1))"},
        {"fold",       BuiltinKind::ConstantFoldable, TypeKind::Float, 1, 3, kFloat3, "Triangle-fold x inside [lo, hi] (defaults [-1, 1])"},
        {"mtof",       BuiltinKind::ConstantFoldable, TypeKind::Float, 1, 1, kFloat1, "MIDI note number to Hz"},
        {"ftom",       BuiltinKind::ConstantFoldable, TypeKind::Float, 1, 1, kFloat1, "Frequency Hz to MIDI note number"},
        {"dbtoa",      BuiltinKind::ConstantFoldable, TypeKind::Float, 1, 1, kFloat1, "Decibels to linear amplitude"},
        {"atodb",      BuiltinKind::ConstantFoldable, TypeKind::Float, 1, 1, kFloat1, "Linear amplitude to decibels"},
        {"select",     BuiltinKind::ConstantFoldable, TypeKind::Float, 3, 3, kFloat3, "Branchless select(cond, trueVal, falseVal)"},
        {"imin",       BuiltinKind::ConstantFoldable, TypeKind::Int,   2, 2, kInt2,   "Integer minimum"},
        {"imax",       BuiltinKind::ConstantFoldable, TypeKind::Int,   2, 2, kInt2,   "Integer maximum"},

        // Stateful Real-Time DSP Intrinsics (Zero-Alloc Fixed Slots in VM)
        {"delay_write",      BuiltinKind::StatefulDsp, TypeKind::Void,  2, 2, kDelayWriteArgs, "Write sample into ring buffer"},
        {"delay_read",       BuiltinKind::StatefulDsp, TypeKind::Float, 2, 2, kDelayReadArgs,  "Linear-interpolated tap read from buffer"},
        {"delay_read_cubic", BuiltinKind::StatefulDsp, TypeKind::Float, 2, 2, kDelayReadArgs,  "4-point Hermite cubic tap read from buffer"},
        {"delay_tap",        BuiltinKind::StatefulDsp, TypeKind::Float, 3, 3, kFloat3,         "Self-contained delay(input, maxSamples, delaySamples)"},
        {"svf",              BuiltinKind::StatefulDsp, TypeKind::Float, 4, 4, kSvfArgs,        "Zero-delay-feedback SVF(in, cutoffHz, q, mode)"},
        {"biquad",           BuiltinKind::StatefulDsp, TypeKind::Float, 5, 5, kBiquadArgs,     "RBJ Biquad(in, freqHz, q, gainDb, mode)"},
        {"onepole",          BuiltinKind::StatefulDsp, TypeKind::Float, 2, 2, kFloat2,         "1-pole lowpass smoother onepole(in, cutoffHz)"},
        {"lowpass",          BuiltinKind::StatefulDsp, TypeKind::Float, 2, 2, kFloat2,         "1-pole lowpass filter lowpass(in, cutoffHz)"},
        {"highpass",         BuiltinKind::StatefulDsp, TypeKind::Float, 2, 2, kFloat2,         "1-pole highpass filter highpass(in, cutoffHz)"},
        {"dcblock",          BuiltinKind::StatefulDsp, TypeKind::Float, 1, 1, kFloat1,         "DC blocking filter dcblock(in)"},
        {"delta",            BuiltinKind::StatefulDsp, TypeKind::Float, 1, 1, kFloat1,         "Single-sample derivative delta(in)"},
        {"cycle",            BuiltinKind::StatefulDsp, TypeKind::Float, 1, 1, kFloat1,         "Sine wave oscillator cycle(freqHz)"},
        {"phasor",           BuiltinKind::StatefulDsp, TypeKind::Float, 1, 2, kPhasorArgs,     "Band-free [0, 1) phase ramp phasor(freqHz [, reset])"},
        {"slew",             BuiltinKind::StatefulDsp, TypeKind::Float, 3, 3, kFloat3,         "Asymmetric slew limiter slew(in, riseSec, fallSec)"},
        {"noise",            BuiltinKind::StatefulDsp, TypeKind::Float, 0, 0, kNoArgs,         "XorShift32 white noise [-1, 1]"},
        {"sah",              BuiltinKind::StatefulDsp, TypeKind::Float, 2, 2, kSahArgs,        "Sample-and-hold sah(in, trig)"},
    };
    return kBuiltins;
}

const BuiltinSignature* BuiltinCatalog::find(std::string_view name) noexcept
{
    static const auto kIndex = []() {
        std::unordered_map<std::string_view, const BuiltinSignature*> map;
        for (const auto& sig : all())
            map.emplace(sig.name, &sig);
        return map;
    }();
    const auto it = kIndex.find(name);
    return (it != kIndex.end()) ? it->second : nullptr;
}

} // namespace plugit::core::datit
