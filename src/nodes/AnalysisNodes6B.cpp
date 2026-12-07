#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/DynamicsAndTapeKernels.h"
#include "plugit/core/dsp/DspMath.h"
#include "plugit/core/dsp/Oversampler.h"
#include "plugit/core/dsp/PhysicalModelingKernels.h"
#include "plugit/core/dsp/SpectralDspKernels.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>

namespace plugit::nodes {

using namespace plugit::core;
using namespace plugit::core::dsp;

namespace {

// 1. ana.lufs_meter — ITU-R BS.1770 K-weighted Momentary & Short-Term LUFS meter
class LufsMeterNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "ana.lufs_meter"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false},
            {"inR", SignalType::Audio, false},
            {"thruL", SignalType::Audio, true},
            {"thruR", SignalType::Audio, true},
            {"lufsCv", SignalType::CV, true},
            {"momentaryData", SignalType::Data, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"targetLufs", "Target LUFS", -36.0f, -6.0f, -14.0f, 1.0f, "LUFS"},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override
    {
        sr_ = std::max(8000.0, sr);
        kwL_.prepare(sr_);
        kwR_.prepare(sr_);
        reset();
    }
    void reset() noexcept override { kwL_.reset(); kwR_.reset(); meanSqM_ = 1.0e-9f; meanSqS_ = 1.0e-9f; }
    void setParameter(uint32_t idx, float v) noexcept override { if (idx == 0) target_.store(std::clamp(v, -36.0f, -6.0f), std::memory_order_relaxed); }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float cM = std::exp(-1.0f / std::max(1.0f, static_cast<float>(sr_) * 0.4f));
        const float cS = std::exp(-1.0f / std::max(1.0f, static_cast<float>(sr_) * 3.0f));
        float lastLufs = -70.0f;
        for (size_t i = 0; i < n; ++i) {
            const float l = inputs[0].audioOrCv[i];
            const float r = inputs[1].audioOrCv[i];
            outputs[0].audioOrCv[i] = l;
            outputs[1].audioOrCv[i] = r;
            const float kl = kwL_.process(l);
            const float kr = kwR_.process(r);
            const float sq = kl * kl + kr * kr;
            meanSqM_ = sq * (1.0f - cM) + meanSqM_ * cM;
            meanSqS_ = sq * (1.0f - cS) + meanSqS_ * cS;
            lastLufs = std::clamp(-0.691f + 10.0f * std::log10(std::max(1.0e-9f, meanSqM_)), -70.0f, 3.0f);
            outputs[2].audioOrCv[i] = std::clamp((lastLufs + 70.0f) / 70.0f, 0.0f, 1.0f);
        }
        lastLufs_.store(lastLufs, std::memory_order_relaxed);
        if (++dataDiv_ >= 8) {
            dataDiv_ = 0;
            outputs[3].dataEvents[0] = DataAtom{DataAtom::Kind::Float, static_cast<double>(lastLufs), 0};
            *outputs[3].dataCount = 1;
        } else {
            *outputs[3].dataCount = 0;
        }
    }
    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        out.primaryValue = std::clamp((lastLufs_.load(std::memory_order_relaxed) + 70.0f) / 70.0f, 0.0f, 1.0f);
        out.secondaryValue = target_.load(std::memory_order_relaxed);
        return true;
    }

private:
    double sr_ = 48000.0;
    std::atomic<float> target_{-14.0f};
    KWeightingFilter kwL_, kwR_;
    float meanSqM_ = 1.0e-9f, meanSqS_ = 1.0e-9f;
    std::atomic<float> lastLufs_{-70.0f};
    int dataDiv_ = 0;
};

// 2. ana.true_peak — 4x Oversampled Inter-Sample True Peak dBTP meter
class TruePeakMeterNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "ana.true_peak"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false}, {"inR", SignalType::Audio, false},
            {"thruL", SignalType::Audio, true}, {"thruR", SignalType::Audio, true}, {"peakCv", SignalType::CV, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {{"holdSec", "Peak Hold", 0.05f, 5.0f, 0.5f, 1.0f, "s"}};
        return kParams;
    }
    void prepare(double sr, size_t) override { sr_ = sr; reset(); }
    void reset() noexcept override { os_.reset(); peakHold_ = 0.0f; }
    void setParameter(uint32_t idx, float v) noexcept override { if (idx == 0) holdSec_.store(std::clamp(v, 0.05f, 5.0f), std::memory_order_relaxed); }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        std::array<float, kSubBlockSize> tmpL{}, tmpR{};
        float subPeak = 0.0f;
        os_.processStereo(4, n, inputs[0].audioOrCv.data(), inputs[1].audioOrCv.data(), tmpL.data(), tmpR.data(),
                           [&](size_t count, float* bL, float* bR) noexcept {
            for (size_t i = 0; i < count; ++i)
                subPeak = std::max(subPeak, std::max(std::abs(bL[i]), std::abs(bR[i])));
        });
        const float decay = std::exp(-static_cast<float>(n) / std::max(1.0f, static_cast<float>(sr_) * holdSec_.load(std::memory_order_relaxed)));
        peakHold_ = std::max(subPeak, peakHold_ * decay);
        lastTpDb_.store(20.0f * std::log10(std::max(1.0e-5f, peakHold_)), std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) {
            outputs[0].audioOrCv[i] = inputs[0].audioOrCv[i];
            outputs[1].audioOrCv[i] = inputs[1].audioOrCv[i];
            outputs[2].audioOrCv[i] = std::clamp(peakHold_, 0.0f, 2.0f);
        }
    }
    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        out.primaryValue = std::clamp(peakHold_, 0.0f, 1.5f);
        out.secondaryValue = lastTpDb_.load(std::memory_order_relaxed);
        return true;
    }

private:
    double sr_ = 48000.0;
    std::atomic<float> holdSec_{0.5f};
    float peakHold_ = 0.0f;
    std::atomic<float> lastTpDb_{-100.0f};
    StereoOversampler os_;
};

// 3. ana.spectrum_fft — 512-pt Hann STFT spectrum analyzer with decimated 64-bin thumbnail
class SpectrumFftNode final : public NodeProcessor {
public:
    SpectrumFftNode() { stft_ = std::make_unique<StftSpectralEngine>(); }
    const char* getTypeId() const noexcept override { return "ana.spectrum_fft"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in", SignalType::Audio, false}, {"thru", SignalType::Audio, true}, {"magCv", SignalType::CV, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {{"smoothing", "Smoothing", 0.0f, 0.96f, 0.7f, 1.0f, ""}};
        return kParams;
    }
    void prepare(double, size_t) override { if (stft_) stft_->reset(); }
    void reset() noexcept override { if (stft_) stft_->reset(); }
    void setParameter(uint32_t idx, float v) noexcept override { if (idx == 0) smooth_.store(std::clamp(v, 0.0f, 0.96f), std::memory_order_relaxed); }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const auto& mags = stft_->latestMagnitudes();
        const float sm = smooth_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) {
            const float x = inputs[0].audioOrCv[i];
            outputs[0].audioOrCv[i] = x;
            (void)stft_->processSample(x, StftSpectralEngine::Mode::Blur, sm, 0.0f, false);
            outputs[1].audioOrCv[i] = std::clamp(mags[std::min<size_t>(i * 4, mags.size() - 1)] * 0.02f, 0.0f, 1.0f);
        }
    }
    size_t readWaveformThumb(std::span<float> dst) const noexcept override
    {
        if (!stft_ || dst.empty()) return 0;
        const auto& mags = stft_->latestMagnitudes();
        const size_t cnt = std::min<size_t>(dst.size(), 64);
        for (size_t i = 0; i < cnt; ++i)
            dst[i] = std::clamp(mags[std::min<size_t>(i * 4, mags.size() - 1)] * 0.025f, 0.0f, 1.0f);
        return cnt;
    }

private:
    std::unique_ptr<StftSpectralEngine> stft_;
    std::atomic<float> smooth_{0.7f};
};

// 4. ana.correlation — Stereo phase correlation (-1..+1) & balance meter
class CorrelationMeterNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "ana.correlation"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false}, {"inR", SignalType::Audio, false},
            {"corrCv", SignalType::CV, true}, {"balanceCv", SignalType::CV, true},
        };
        return kPorts;
    }
    void prepare(double sr, size_t) override { sr_ = sr; reset(); }
    void reset() noexcept override { cross_ = 0.0f; eL_ = 1.0e-7f; eR_ = 1.0e-7f; }
    void setParameter(uint32_t, float) noexcept override {}
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float c = std::exp(-1.0f / std::max(1.0f, static_cast<float>(sr_) * 0.15f));
        for (size_t i = 0; i < n; ++i) {
            const float l = inputs[0].audioOrCv[i];
            const float r = inputs[1].audioOrCv[i];
            cross_ = (l * r) * (1.0f - c) + cross_ * c;
            eL_ = (l * l) * (1.0f - c) + eL_ * c;
            eR_ = (r * r) * (1.0f - c) + eR_ * c;
            const float denom = std::sqrt(std::max(1.0e-12f, eL_ * eR_));
            const float corr = std::clamp(cross_ / denom, -1.0f, 1.0f);
            const float bal = std::clamp((eR_ - eL_) / std::max(1.0e-8f, eR_ + eL_), -1.0f, 1.0f);
            outputs[0].audioOrCv[i] = corr;
            outputs[1].audioOrCv[i] = bal;
            lastCorr_.store(corr, std::memory_order_relaxed);
        }
    }
    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        out.primaryValue = lastCorr_.load(std::memory_order_relaxed) * 0.5f + 0.5f;
        return true;
    }

private:
    double sr_ = 48000.0;
    float cross_ = 0.0f, eL_ = 1.0e-7f, eR_ = 1.0e-7f;
    std::atomic<float> lastCorr_{0.0f};
};

// 5. ana.pitch_detect — Cumulative Mean Normalized YIN Fundamental Tracker (Hz + V/Oct CV + Confidence)
class PitchDetectNode final : public NodeProcessor {
public:
    PitchDetectNode() { yin_ = std::make_unique<YinPitchTracker>(); yin_->prepare(48000.0); }
    const char* getTypeId() const noexcept override { return "ana.pitch_detect"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in", SignalType::Audio, false}, {"pitchCv", SignalType::CV, true},
            {"confidenceCv", SignalType::CV, true}, {"hzData", SignalType::Data, true},
        };
        return kPorts;
    }
    void prepare(double sr, size_t) override { if (yin_) yin_->prepare(sr); }
    void reset() noexcept override { if (yin_) yin_->reset(); dataDiv_ = 0; }
    void setParameter(uint32_t, float) noexcept override {}
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        if (!yin_) return;
        for (size_t i = 0; i < n; ++i) {
            yin_->pushSample(inputs[0].audioOrCv[i]);
            outputs[0].audioOrCv[i] = sanitizeAudio(yin_->pitchCvOct());
            outputs[1].audioOrCv[i] = yin_->confidence();
        }
        if (++dataDiv_ >= 4) {
            dataDiv_ = 0;
            outputs[2].dataEvents[0] = DataAtom{DataAtom::Kind::Float, static_cast<double>(yin_->frequencyHz()), 0};
            *outputs[2].dataCount = 1;
        } else {
            *outputs[2].dataCount = 0;
        }
    }

private:
    std::unique_ptr<YinPitchTracker> yin_;
    int dataDiv_ = 0;
};

// 6. ana.onset_detect — Fast-vs-slow energy flux onset gate & Data Bang trigger
class OnsetDetectNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "ana.onset_detect"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in", SignalType::Audio, false}, {"gateOut", SignalType::CV, true}, {"bangOut", SignalType::Data, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"sensitivity", "Sensitivity", 1.1f, 8.0f, 2.4f, 1.0f, "x"},
            {"floorDb", "Floor dB", -60.0f, -6.0f, -38.0f, 1.0f, "dB"},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { sr_ = sr; reset(); }
    void reset() noexcept override { fast_ = 0.0f; slow_ = 0.0f; cool_ = 0; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) sens_.store(std::clamp(v, 1.1f, 8.0f), std::memory_order_relaxed);
        else if (idx == 1) floorLin_.store(dbToGain(std::clamp(v, -60.0f, -6.0f)), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float sens = sens_.load(std::memory_order_relaxed);
        const float floorLin = floorLin_.load(std::memory_order_relaxed);
        size_t dc = 0;
        for (size_t i = 0; i < n; ++i) {
            const float a = std::abs(inputs[0].audioOrCv[i]);
            fast_ = a * 0.15f + fast_ * 0.85f;
            slow_ = a * 0.0025f + slow_ * 0.9975f;
            if (cool_ > 0) --cool_;
            float trig = 0.0f;
            if (cool_ == 0 && fast_ > floorLin && fast_ > slow_ * sens) {
                trig = 1.0f;
                cool_ = static_cast<int>(sr_ * 0.045);
                if (dc < outputs[1].dataEvents.size())
                    outputs[1].dataEvents[dc++] = DataAtom{DataAtom::Kind::Bang, 1.0, static_cast<uint32_t>(i)};
            }
            outputs[0].audioOrCv[i] = trig;
        }
        *outputs[1].dataCount = dc;
    }

private:
    double sr_ = 48000.0;
    std::atomic<float> sens_{2.4f}, floorLin_{0.012f};
    float fast_ = 0.0f, slow_ = 0.0f;
    int cool_ = 0;
};

// 7. ana.transient_track — Splits transient attack CV & sustain body CV
class TransientTrackNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "ana.transient_track"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in", SignalType::Audio, false}, {"attackCv", SignalType::CV, true}, {"sustainCv", SignalType::CV, true},
        };
        return kPorts;
    }
    void prepare(double, size_t) override { reset(); }
    void reset() noexcept override { fast_ = 0.0f; slow_ = 0.0f; }
    void setParameter(uint32_t, float) noexcept override {}
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float x = std::abs(inputs[0].audioOrCv[i]);
            fast_ = (x > fast_) ? (x * 0.35f + fast_ * 0.65f) : (x * 0.01f + fast_ * 0.99f);
            slow_ = x * 0.004f + slow_ * 0.996f;
            outputs[0].audioOrCv[i] = std::max(0.0f, fast_ - slow_);
            outputs[1].audioOrCv[i] = slow_;
        }
    }

private:
    float fast_ = 0.0f, slow_ = 0.0f;
};

// 8. ana.centroid — Spectral brightness / centroid CV estimator (0..1)
class SpectralCentroidNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "ana.centroid"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {{"in", SignalType::Audio, false}, {"centroidCv", SignalType::CV, true}};
        return kPorts;
    }
    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept override { prev_ = 0.0f; num_ = 0.0f; den_ = 1.0e-6f; }
    void setParameter(uint32_t, float) noexcept override {}
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float x = inputs[0].audioOrCv[i];
            const float dx = x - prev_;
            prev_ = x;
            num_ = (dx * dx) * 0.02f + num_ * 0.98f;
            den_ = (x * x) * 0.02f + den_ * 0.98f;
            const float ratio = std::sqrt(num_ / std::max(1.0e-8f, den_));
            outputs[0].audioOrCv[i] = std::clamp(ratio * 0.5f, 0.0f, 1.0f);
        }
    }

private:
    double sr_ = 48000.0;
    float prev_ = 0.0f, num_ = 0.0f, den_ = 1.0e-6f;
};

// 9. ana.zero_cross — Zero-crossing frequency estimator CV & pulse gate
class ZeroCrossNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "ana.zero_cross"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in", SignalType::Audio, false}, {"rateCv", SignalType::CV, true}, {"pulseCv", SignalType::CV, true},
        };
        return kPorts;
    }
    void prepare(double, size_t) override { reset(); }
    void reset() noexcept override { prev_ = 0.0f; smoothed_ = 0.0f; }
    void setParameter(uint32_t, float) noexcept override {}
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float x = inputs[0].audioOrCv[i];
            const float zc = ((prev_ <= 0.0f && x > 0.0f) || (prev_ >= 0.0f && x < 0.0f)) ? 1.0f : 0.0f;
            prev_ = x;
            smoothed_ = zc * 0.02f + smoothed_ * 0.98f;
            outputs[0].audioOrCv[i] = std::clamp(smoothed_ * 4.0f, 0.0f, 1.0f);
            outputs[1].audioOrCv[i] = zc;
        }
    }

private:
    float prev_ = 0.0f, smoothed_ = 0.0f;
};

// 10. ana.phase_scope — Lissajous / Mid-Side X-Y telemetry probe with buffer capture
class PhaseScopeNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "ana.phase_scope"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false}, {"inR", SignalType::Audio, false},
            {"midOut", SignalType::Audio, true}, {"sideOut", SignalType::Audio, true},
        };
        return kPorts;
    }
    void prepare(double, size_t) override { reset(); }
    void reset() noexcept override { ring_.fill(0.0f); wr_ = 0; }
    void setParameter(uint32_t, float) noexcept override {}
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        for (size_t i = 0; i < n; ++i) {
            const float l = inputs[0].audioOrCv[i];
            const float r = inputs[1].audioOrCv[i];
            outputs[0].audioOrCv[i] = 0.5f * (l + r);
            outputs[1].audioOrCv[i] = 0.5f * (l - r);
            ring_[wr_] = outputs[0].audioOrCv[i];
            wr_ = (wr_ + 1) % ring_.size();
        }
    }
    size_t readScopePreview(std::span<float> dst) const noexcept override
    {
        const size_t cnt = std::min(dst.size(), ring_.size());
        std::copy_n(ring_.data(), cnt, dst.data());
        return cnt;
    }

private:
    std::array<float, 128> ring_{};
    size_t wr_ = 0;
};

} // namespace

void register_ana_lufs_meter(NodeRegistry& reg)      { reg.registerType<LufsMeterNode>("LUFS Loudness Meter", "Analysis"); }
void register_ana_true_peak(NodeRegistry& reg)       { reg.registerType<TruePeakMeterNode>("True Peak Meter (4x)", "Analysis"); }
void register_ana_spectrum_fft(NodeRegistry& reg)    { reg.registerType<SpectrumFftNode>("FFT Spectrum Analyzer", "Analysis"); }
void register_ana_correlation(NodeRegistry& reg)     { reg.registerType<CorrelationMeterNode>("Phase Correlation", "Analysis"); }
void register_ana_pitch_detect(NodeRegistry& reg)    { reg.registerType<PitchDetectNode>("Pitch Detector", "Analysis"); }
void register_ana_onset_detect(NodeRegistry& reg)    { reg.registerType<OnsetDetectNode>("Onset Detector", "Analysis"); }
void register_ana_transient_track(NodeRegistry& reg) { reg.registerType<TransientTrackNode>("Transient Tracker", "Analysis"); }
void register_ana_centroid(NodeRegistry& reg)        { reg.registerType<SpectralCentroidNode>("Spectral Centroid", "Analysis"); }
void register_ana_zero_cross(NodeRegistry& reg)      { reg.registerType<ZeroCrossNode>("Zero Crossing Rate", "Analysis"); }
void register_ana_phase_scope(NodeRegistry& reg)     { reg.registerType<PhaseScopeNode>("Phase Scope (M/S)", "Analysis"); }

void registerAnalysisNodes6B(NodeRegistry& reg)
{
    register_ana_lufs_meter(reg);
    register_ana_true_peak(reg);
    register_ana_spectrum_fft(reg);
    register_ana_correlation(reg);
    register_ana_pitch_detect(reg);
    register_ana_onset_detect(reg);
    register_ana_transient_track(reg);
    register_ana_centroid(reg);
    register_ana_zero_cross(reg);
    register_ana_phase_scope(reg);
}

} // namespace plugit::nodes
