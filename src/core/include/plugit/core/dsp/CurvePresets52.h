#pragma once
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace plugit::core::dsp {

// 52-Curve Algorithmic Shape Evaluator (shared by mod.lfo_wide, mod.curve_shaper, and Inline Editors).
// Input x in [0, 1], curveIdx in [0..51]; returns value in [-1, 1] (or [0, 1] when unipolar mapped).
[[nodiscard]] inline float evalCurvePreset52(float phase01, int curveIdx) noexcept
{
    const float x = phase01 - std::floor(phase01);
    const int idx = std::clamp(curveIdx, 0, 51);
    const float w = x * kTwoPi;

    switch (idx) {
    case 0:  return std::sin(w);                                                     // Sine
    case 1:  return 1.0f - 4.0f * std::abs(x - 0.5f);                                // Triangle
    case 2:  return 2.0f * x - 1.0f;                                                 // Saw Up
    case 3:  return 1.0f - 2.0f * x;                                                 // Saw Down
    case 4:  return (x < 0.5f) ? 1.0f : -1.0f;                                       // Square
    case 5:  return (x < 0.25f) ? 1.0f : -1.0f;                                      // Pulse 25%
    case 6:  return (x < 0.125f) ? 1.0f : -1.0f;                                     // Pulse 12.5%
    case 7:  return std::sin(w) + 0.5f * std::sin(w * 2.0f);                         // Warm Sine 2nd
    case 8:  return std::sin(w) + 0.33f * std::sin(w * 3.0f);                        // Hollow Sine 3rd
    case 9:  return std::tanh(std::sin(w) * 2.5f);                                   // Saturated Sine
    case 10: return std::sin(w) * std::sin(w) * 2.0f - 1.0f;                         // Half-Wave Bell
    case 11: return std::abs(std::sin(w * 0.5f)) * 2.0f - 1.0f;                      // Arch
    case 12: return 2.0f * (x * x) - 1.0f;                                           // Exp Up
    case 13: return 1.0f - 2.0f * (1.0f - x) * (1.0f - x);                           // Log Up
    case 14: return 2.0f * std::pow(x, 4.0f) - 1.0f;                                 // Sharp Exp
    case 15: return 1.0f - 2.0f * std::pow(x, 0.25f);                                // Fast Decay
    case 16: return (x < 0.5f) ? (8.0f * x * x - 1.0f) : (1.0f - 8.0f * (1.0f - x) * (1.0f - x)); // S-Curve
    case 17: return std::sin(w) * 0.7f + 0.3f * std::sin(w * 5.0f);                  // Organ Wobble
    case 18: return (static_cast<int>(x * 4.0f) / 3.0f) * 2.0f - 1.0f;               // Stepped 4
    case 19: return (static_cast<int>(x * 8.0f) / 7.0f) * 2.0f - 1.0f;               // Stepped 8
    case 20: return (static_cast<int>(x * 16.0f) / 15.0f) * 2.0f - 1.0f;             // Stepped 16
    case 21: return (static_cast<int>(x * 4.0f) & 1) ? 0.5f : -0.5f;                 // Trill
    case 22: return std::sin(w * 2.0f) * std::cos(w * 0.5f);                         // Double Arch
    case 23: return std::cos(w * 3.0f) * (1.0f - x);                                 // Damped Ring
    case 24: return std::sin(w + 0.8f * std::sin(w * 2.0f));                         // FM Bell Sweep
    case 25: return std::sin(w + 1.5f * std::sin(w));                                // Phase Skew
    case 26: return (x < 0.1f) ? (x * 10.0f * 2.0f - 1.0f) : (1.0f - (x - 0.1f) / 0.45f); // Pluck Env
    case 27: return (x < 0.7f) ? (x / 0.35f - 1.0f) : (1.0f - (x - 0.7f) / 0.15f);   // Reverse Env
    case 28: return std::sin(w) * (1.0f - x * 0.6f);                                 // Fade Sine
    case 29: return (std::floor(std::sin(w) * 3.0f)) / 3.0f;                         // Quantized Sine
    case 30: return (std::sin(w) >= 0.0f) ? 0.8f * std::sqrt(std::sin(w)) : -0.8f * std::sqrt(-std::sin(w)); // Fat Sine
    case 31: return std::sin(w * 1.0f) * 0.5f + std::sin(w * 3.0f) * 0.3f + std::sin(w * 7.0f) * 0.2f; // Formant Odd
    case 32: return (x < 0.5f) ? (4.0f * x * x - 1.0f) : (4.0f * (x - 1.0f) * (x - 1.0f) - 1.0f); // Parabolic Dip
    case 33: return 1.0f - std::abs(std::sin(w * 2.0f)) * 2.0f;                      // Double Bounce
    case 34: return 1.0f - std::abs(std::sin(w * 4.0f)) * 2.0f;                      // Quad Bounce
    case 35: return std::sin(w * 6.0f) * std::sin(w * 0.5f);                         // Packet Burst
    case 36: return (x < 0.33f) ? -1.0f : ((x < 0.66f) ? 0.0f : 1.0f);               // Ternary Step
    case 37: return (x < 0.2f) ? 1.0f : ((x < 0.4f) ? -0.5f : ((x < 0.6f) ? 0.5f : -1.0f)); // Gate Pattern A
    case 38: return std::tanh((2.0f * x - 1.0f) * 3.5f);                             // Sigmoid Ramp
    case 39: return std::sin(kTwoPi * std::pow(x, 1.8f));                            // Chirp Up
    case 40: return std::sin(kTwoPi * (1.0f - std::pow(1.0f - x, 1.8f)));            // Chirp Down
    case 41: return std::clamp(std::tan((x - 0.5f) * 2.2f) * 0.35f, -1.0f, 1.0f);    // Tangent Inflect
    case 42: return std::sin(w) * (x < 0.5f ? 1.0f : 0.4f);                          // Asymmetric Wobble
    case 43: return std::cos(w) * 0.65f + std::cos(w * 4.0f) * 0.35f;                // Cos + Harmonic 4
    case 44: return 2.0f * std::exp(-x * 5.0f) - 1.0f;                               // Exp Ping
    case 45: return 2.0f * (1.0f - std::exp(-x * 5.0f)) - 1.0f;                      // RC Rise
    case 46: return std::sin(w * 3.0f) * 0.5f + (2.0f * x - 1.0f) * 0.5f;            // Rippled Saw
    case 47: return (x < 0.5f) ? (std::sin(x * kTwoPi * 2.0f)) : 0.0f;               // Half-Cycle Pulse
    case 48: return (x < 0.25f) ? (4.0f * x) : ((x < 0.75f) ? (2.0f - 4.0f * x) : (4.0f * x - 4.0f)); // Triangle 0-phase
    case 49: return std::sin(w) * std::sin(w * 3.0f);                                // Ring Mod Curve
    case 50: return std::sin(w * 2.0f) * (x < 0.5f ? 1.0f : -1.0f);                  // Inverted Dual
    default: return std::clamp(std::sin(w * 0.5f) * 1.4f - 0.5f, -1.0f, 1.0f);       // Swell Shape 52
    }
}

[[nodiscard]] inline const char* curvePresetName(int idx) noexcept
{
    static constexpr const char* kNames[52] = {
        "Sine", "Triangle", "Saw Up", "Saw Down", "Square", "Pulse 25%", "Pulse 12%", "Warm 2nd",
        "Hollow 3rd", "Sat Sine", "Half Bell", "Arch", "Exp Up", "Log Up", "Sharp Exp", "Fast Decay",
        "S-Curve", "Organ Wobble", "Step 4", "Step 8", "Step 16", "Trill", "Double Arch", "Damped Ring",
        "FM Sweep", "Phase Skew", "Pluck Env", "Rev Env", "Fade Sine", "Quant Sine", "Fat Sine", "Formant Odd",
        "Parabolic", "Bounce 2x", "Bounce 4x", "Packet", "Ternary", "Gate Pat A", "Sigmoid", "Chirp Up",
        "Chirp Down", "Tangent", "Asym Wobble", "Cos+4th", "Exp Ping", "RC Rise", "Rippled Saw", "Half Pulse",
        "Tri Zero", "Ring Mod", "Inv Dual", "Swell 52"
    };
    return kNames[std::clamp(idx, 0, 51)];
}

} // namespace plugit::core::dsp
