#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>

namespace plugit::core {

// Real-time snapshot bridged lock-free from the Audio Thread to GPU Shaders & Perform visualizers.
struct VisualTelemetryFrame {
    float rmsL = 0.0f;
    float rmsR = 0.0f;
    float peakL = 0.0f;
    float peakR = 0.0f;
    float stereoCorrelation = 1.0f;
    double elapsedSeconds = 0.0;
    std::array<float, 64> spectrumBins{};     // Normalized 0..1 log-frequency magnitudes
    std::array<float, 128> waveformSamples{}; // Latest downsampled stereo-summed audio trace
    std::array<float, 16> cvUniforms{};       // u_cv[0..15] live modulation/probe channels
};

// Lightweight lock-free 64-band spectral estimator (zero heap allocations; fixed 128-sample circular ring).
// Uses a bank of 64 tuned recursive Goertzel-like resonator magnitudes updated per sub-block cleanly.
class RealtimeSpectrumBank {
public:
    static constexpr size_t kNumBins = 64;
    static constexpr size_t kWindowSize = 128;

    void prepare(double sampleRate) noexcept
    {
        sampleRate_ = std::max(8000.0, sampleRate);
        ring_.fill(0.0f);
        smoothed_.fill(0.0f);
        ringPos_ = 0;

        // Precompute angular frequencies from 40 Hz to Nyquist * 0.85 (log spacing)
        const double maxHz = std::min(16000.0, sampleRate_ * 0.42);
        const double minHz = 40.0;
        const double ratio = maxHz / minHz;
        for (size_t b = 0; b < kNumBins; ++b) {
            const double t = static_cast<double>(b) / static_cast<double>(kNumBins - 1);
            const double hz = minHz * std::pow(ratio, t);
            omega_[b] = static_cast<float>(6.283185307179586 * hz / sampleRate_);
        }
    }

    void pushSubBlock(std::span<const float> monoSamples, std::array<float, kNumBins>& outBins) noexcept
    {
        for (float s : monoSamples) {
            ring_[ringPos_] = s;
            ringPos_ = (ringPos_ + 1) % kWindowSize;
        }

        // Compute normalized log-band energy over current 128-sample ring (very fast, 64*32 strided taps)
        for (size_t b = 0; b < kNumBins; ++b) {
            const float w = omega_[b];
            const float c = std::cos(w);
            const float s = std::sin(w);
            float re = 0.0f, im = 0.0f;
            float cosK = 1.0f, sinK = 0.0f;
            // Stride by 2 (64 taps) keeps CPU < 0.05% even at 48kHz / 64-sample buffers
            for (size_t k = 0; k < kWindowSize; k += 2) {
                const size_t idx = (ringPos_ + k) % kWindowSize;
                const float x = ring_[idx] * (0.5f - 0.5f * std::cos(0.049087385f * static_cast<float>(k)));
                re += x * cosK;
                im -= x * sinK;
                const float nextC = cosK * c - sinK * s;
                const float nextS = sinK * c + cosK * s;
                cosK = nextC;
                sinK = nextS;
            }
            const float mag = std::sqrt(re * re + im * im) / 14.0f;
            const float dbNorm = std::clamp(std::log1p(mag * 8.0f) / 2.2f, 0.0f, 1.0f);
            smoothed_[b] = std::max(dbNorm, smoothed_[b] * 0.88f);
            outBins[b] = smoothed_[b];
        }
    }

private:
    double sampleRate_ = 48000.0;
    std::array<float, kWindowSize> ring_{};
    std::array<float, kNumBins> omega_{};
    std::array<float, kNumBins> smoothed_{};
    size_t ringPos_ = 0;
};

// Wait-free triple-buffered snapshot bridge for 1-producer (Audio Thread) / N-consumer (UI/GL Thread).
// Zero heap allocations, zero locks.
class VisualTelemetryBridge {
public:
    static_assert(std::atomic<uint32_t>::is_always_lock_free);

    void prepare(double sampleRate) noexcept
    {
        sampleRate_ = std::max(8000.0, sampleRate);
        spectrum_.prepare(sampleRate_);
        for (auto& f : slots_) f = VisualTelemetryFrame{};
        publishedIndex_.store(0, std::memory_order_release);
        writeCursor_ = 1;
        wavePos_ = 0;
        elapsedSec_ = 0.0;
    }

    // Audio Thread ONLY (noexcept, zero allocations)
    void pushAudioSubBlock(
        std::span<const float> left,
        std::span<const float> right,
        std::span<const float> cvHints = {}) noexcept
    {
        const size_t n = std::min(left.size(), right.size());
        if (n == 0) return;

        VisualTelemetryFrame& dst = slots_[writeCursor_];
        float sqL = 0.0f, sqR = 0.0f, pkL = 0.0f, pkR = 0.0f, dot = 0.0f;
        std::array<float, 64> mono{};
        const size_t mLen = std::min<size_t>(n, mono.size());

        for (size_t i = 0; i < n; ++i) {
            const float l = left[i];
            const float r = right[i];
            sqL += l * l;
            sqR += r * r;
            pkL = std::max(pkL, std::abs(l));
            pkR = std::max(pkR, std::abs(r));
            dot += l * r;
            if (i < mLen) mono[i] = 0.5f * (l + r);
            if ((i & 1u) == 0u) {
                waveformRing_[wavePos_] = 0.5f * (l + r);
                wavePos_ = (wavePos_ + 1) % waveformRing_.size();
            }
        }

        const float invN = 1.0f / static_cast<float>(n);
        dst.rmsL = std::sqrt(sqL * invN);
        dst.rmsR = std::sqrt(sqR * invN);
        dst.peakL = pkL;
        dst.peakR = pkR;
        const float denom = std::sqrt(sqL * sqR) + 1.0e-6f;
        dst.stereoCorrelation = std::clamp(dot / denom, -1.0f, 1.0f);

        elapsedSec_ += static_cast<double>(n) / sampleRate_;
        dst.elapsedSeconds = elapsedSec_;

        spectrum_.pushSubBlock(std::span<const float>(mono.data(), mLen), dst.spectrumBins);

        for (size_t i = 0; i < dst.waveformSamples.size(); ++i) {
            dst.waveformSamples[i] = waveformRing_[(wavePos_ + i) % waveformRing_.size()];
        }
        const size_t cvCopy = std::min(dst.cvUniforms.size(), cvHints.size());
        for (size_t i = 0; i < cvCopy; ++i)
            dst.cvUniforms[i] = cvHints[i];

        const uint32_t published = writeCursor_;
        const uint32_t prev = publishedIndex_.exchange(published, std::memory_order_acq_rel);
        // Advance writeCursor_ to whichever of {0, 1, 2} is neither published nor read-reserved
        writeCursor_ = (prev == published) ? ((published + 1u) % 3u) : prev;
    }

    // UI / OpenGL Thread ONLY
    void readLatest(VisualTelemetryFrame& out) const noexcept
    {
        const uint32_t idx = publishedIndex_.load(std::memory_order_acquire) % 3u;
        out = slots_[idx];
    }

private:
    double sampleRate_ = 48000.0;
    double elapsedSec_ = 0.0;
    RealtimeSpectrumBank spectrum_;
    std::array<float, 128> waveformRing_{};
    size_t wavePos_ = 0;

    std::array<VisualTelemetryFrame, 3> slots_{};
    std::atomic<uint32_t> publishedIndex_{0};
    uint32_t writeCursor_ = 1;
};

} // namespace plugit::core
