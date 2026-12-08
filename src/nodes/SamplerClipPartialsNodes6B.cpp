#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/DspMath.h"
#include "plugit/core/dsp/PartitionedConvolver.h"
#include "plugit/core/dsp/SamplerEngines6B.h"
#include "plugit/core/dsp/WavLoader.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <memory>
#include <string>

namespace plugit::nodes {

using namespace plugit::core;
using namespace plugit::core::dsp;

namespace {

// 1. sampler.multi_zone — 8-Layer Velocity & Keyzone Multi-Sampler w/ Cubic Hermite Interpolation
class MultiZoneSamplerNode final : public NodeProcessor {
public:
    MultiZoneSamplerNode() { engine_ = std::make_unique<MultiZoneVoiceEngine>(); engine_->prepare(48000.0); }
    const char* getTypeId() const noexcept override { return "sampler.multi_zone"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"midiIn", SignalType::Midi, false}, {"pitchCv", SignalType::CV, false},
            {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"tune", "Transpose", -24.0f, 24.0f, 0.0f, 1.0f, "st"},
            {"loopMode", "Loop Mode", 0.0f, 1.0f, 1.0f, 1.0f, "", "OneShot|Loop", 1.0f},
            {"releaseMs", "Release", 10.0f, 1500.0f, 240.0f, 1.0f, "ms"},
            {"brightness", "Filter Open", 0.1f, 1.0f, 0.85f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { if (engine_) engine_->prepare(sr); }
    void reset() noexcept override { if (engine_) engine_->reset(); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) tune_.store(std::clamp(v, -24.0f, 24.0f), std::memory_order_relaxed);
        else if (idx == 1) loop_.store(v >= 0.5f, std::memory_order_relaxed);
        else if (idx == 2) relMs_.store(std::clamp(v, 10.0f, 1500.0f), std::memory_order_relaxed);
        else if (idx == 3) bright_.store(std::clamp(v, 0.1f, 1.0f), std::memory_order_relaxed);
    }
    bool setProgramSource(std::string_view s, std::string* errOut = nullptr) override
    {
        wavPath_ = std::string(s);
        if (wavPath_.empty())
            return true;
        const auto wav = WavLoader::loadFromFile(wavPath_);
        if (!wav.valid || wav.left.size() < 4) {
            if (errOut) *errOut = "Failed to decode WAV sample: " + wavPath_;
            return false;
        }
        if (engine_)
            engine_->loadCustomWav(wav.left, wav.right.empty() ? wav.left : wav.right, static_cast<double>(wav.sampleRate));
        return true;
    }
    std::string_view getProgramSource() const noexcept override { return wavPath_; }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        if (!engine_) return;
        const size_t mc = inputs[0].midiCount ? *inputs[0].midiCount : 0;
        for (size_t e = 0; e < mc; ++e) {
            const auto& ev = inputs[0].midiEvents[e];
            if ((ev.status & 0xF0u) == 0x90u && ev.data2 > 0)
                engine_->triggerNote(ev.data1, ev.data2);
            else if ((ev.status & 0xF0u) == 0x80u || ((ev.status & 0xF0u) == 0x90u && ev.data2 == 0))
                engine_->releaseNote();
        }
        const float tn = tune_.load(std::memory_order_relaxed);
        const bool lp = loop_.load(std::memory_order_relaxed);
        const float rel = relMs_.load(std::memory_order_relaxed);
        const float br = bright_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) {
            float l = 0.0f, r = 0.0f;
            engine_->processStereoSample(tn, inputs[1].audioOrCv[i], lp, rel, br, l, r);
            outputs[0].audioOrCv[i] = l;
            outputs[1].audioOrCv[i] = r;
        }
        zoneTele_.store(static_cast<int>(engine_->activeZone()), std::memory_order_relaxed);
        playheadTele_.store(engine_->normalizedPlayhead(), std::memory_order_relaxed);
    }
    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        out.stage = zoneTele_.load(std::memory_order_relaxed);
        out.phase = playheadTele_.load(std::memory_order_relaxed);
        return true;
    }

private:
    std::unique_ptr<MultiZoneVoiceEngine> engine_;
    std::atomic<float> tune_{0.0f}, relMs_{240.0f}, bright_{0.85f};
    std::atomic<bool> loop_{true};
    std::string wavPath_;
    std::atomic<int> zoneTele_{0};
    std::atomic<float> playheadTele_{0.0f};
};

// 2. sampler.clip_track — 64-Slot Quantized Live Clip Launcher & Looper
class ClipTrack64Node final : public NodeProcessor {
public:
    ClipTrack64Node() { engine_ = std::make_unique<ClipTrack64Engine>(); engine_->prepare(48000.0); }
    const char* getTypeId() const noexcept override { return "sampler.clip_track"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false}, {"inR", SignalType::Audio, false},
            {"trigIn", SignalType::Data, false},
            {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true}, {"slotData", SignalType::Data, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"activeSlot", "Clip Slot (1-64)", 0.0f, 63.0f, 0.0f, 1.0f, "", "", 1.0f},
            {"record", "Record Arm", 0.0f, 1.0f, 0.0f, 1.0f, "", "Play|Record", 1.0f},
            {"gain", "Clip Gain", 0.0f, 2.0f, 0.85f, 1.0f, ""},
            {"playing", "Transport", 0.0f, 1.0f, 1.0f, 1.0f, "", "Stopped|Playing", 1.0f},
            {"quantize", "Quantize Launch", 0.0f, 1.0f, 1.0f, 1.0f, "", "Free|16thSync", 1.0f},
            {"overdub", "Overdub Feedback", 0.0f, 0.95f, 0.55f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { if (engine_) engine_->prepare(sr); }
    void reset() noexcept override { if (engine_) engine_->reset(); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) {
            const int s = static_cast<int>(std::clamp(std::round(v), 0.0f, 63.0f));
            activeSlot_.store(s, std::memory_order_relaxed);
            if (engine_) engine_->requestSlot(s, quantize_.load(std::memory_order_relaxed));
        } else if (idx == 1) rec_.store(v >= 0.5f, std::memory_order_relaxed);
        else if (idx == 2) gain_.store(std::clamp(v, 0.0f, 2.0f), std::memory_order_relaxed);
        else if (idx == 3) playing_.store(v >= 0.5f, std::memory_order_relaxed);
        else if (idx == 4) quantize_.store(v >= 0.5f, std::memory_order_relaxed);
        else if (idx == 5) overdub_.store(std::clamp(v, 0.0f, 0.95f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        if (!engine_) return;
        const size_t dc = inputs[2].dataCount ? *inputs[2].dataCount : 0;
        const bool qLaunch = quantize_.load(std::memory_order_relaxed);
        for (size_t e = 0; e < dc; ++e) {
            if (inputs[2].dataEvents[e].kind == DataAtom::Kind::Int) {
                const int s = std::clamp(static_cast<int>(inputs[2].dataEvents[e].numericValue), 0, 63);
                activeSlot_.store(s, std::memory_order_relaxed);
                engine_->requestSlot(s, qLaunch);
            }
        }
        const bool isRec = rec_.load(std::memory_order_relaxed);
        const bool isPlay = playing_.load(std::memory_order_relaxed) && (ctx.isPlaying || isRec);
        const float g = gain_.load(std::memory_order_relaxed);
        const float odb = overdub_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) {
            engine_->processStereo(inputs[0].audioOrCv[i], inputs[1].audioOrCv[i],
                                   outputs[0].audioOrCv[i], outputs[1].audioOrCv[i],
                                   ctx.bpm, isPlay, isRec, odb, g);
        }
        const int liveSlot = engine_->activeSlot();
        if (liveSlot != prevReportedSlot_ && outputs[2].dataEvents.size() >= 1) {
            prevReportedSlot_ = liveSlot;
            outputs[2].dataEvents[0] = DataAtom{DataAtom::Kind::Int, static_cast<double>(liveSlot), 0};
            *outputs[2].dataCount = 1;
        } else {
            *outputs[2].dataCount = 0;
        }
        phaseNorm_.store(engine_->normalizedPlayhead(), std::memory_order_relaxed);
    }
    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        out.stage = engine_ ? engine_->activeSlot() : activeSlot_.load(std::memory_order_relaxed);
        out.phase = phaseNorm_.load(std::memory_order_relaxed);
        out.primaryValue = rec_.load(std::memory_order_relaxed) ? 1.0f : 0.5f;
        return true;
    }

private:
    std::unique_ptr<ClipTrack64Engine> engine_;
    std::atomic<int> activeSlot_{0};
    std::atomic<bool> rec_{false}, playing_{true}, quantize_{true};
    std::atomic<float> gain_{0.85f}, overdub_{0.55f}, phaseNorm_{0.0f};
    int prevReportedSlot_ = -1;
};

// 3. sampler.partials — 64-Partial Spectral Partial Resynthesis Sampler
class PartialsSamplerNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "sampler.partials"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"pitchCv", SignalType::CV, false}, {"morphCv", SignalType::CV, false},
            {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"stretch", "Spectral Stretch", 0.5f, 2.0f, 1.0f, 1.0f, "x"},
            {"formant", "Formant Shift", 0.5f, 2.5f, 1.0f, 1.0f, "x"},
            {"partials", "Active Partials", 4.0f, 64.0f, 36.0f, 1.0f, "", "", 1.0f},
            {"oddTilt", "Odd/Even Tilt", -1.0f, 1.0f, 0.0f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { sr_ = std::max(8000.0, sr); reset(); }
    void reset() noexcept override { phases_.fill(0.0); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) stretch_.store(std::clamp(v, 0.5f, 2.0f), std::memory_order_relaxed);
        else if (idx == 1) formant_.store(std::clamp(v, 0.5f, 2.5f), std::memory_order_relaxed);
        else if (idx == 2) count_.store(static_cast<size_t>(std::clamp(std::round(v), 4.0f, 64.0f)), std::memory_order_relaxed);
        else if (idx == 3) oddTilt_.store(std::clamp(v, -1.0f, 1.0f), std::memory_order_relaxed);
    }
    bool setProgramSource(std::string_view s, std::string* errOut = nullptr) override
    {
        wavPath_ = std::string(s);
        if (wavPath_.empty()) {
            hasCustom_.store(false, std::memory_order_release);
            return true;
        }
        const auto wav = WavLoader::loadFromFile(wavPath_);
        if (!wav.valid || wav.left.size() < 64) {
            if (errOut) *errOut = "Failed to decode WAV partials source: " + wavPath_;
            return false;
        }
        constexpr size_t kN = 2048;
        std::array<float, kN> re{}, im{};
        const size_t start = wav.left.size() > kN ? (wav.left.size() / 4) : 0;
        const size_t nCopy = std::min(kN, wav.left.size() - start);
        for (size_t i = 0; i < nCopy; ++i) {
            const float w = 0.5f * (1.0f - std::cos(kTwoPi * static_cast<float>(i) / static_cast<float>(std::max<size_t>(2, nCopy - 1))));
            re[i] = wav.left[start + i] * w;
        }
        FixedRadix2Fft<kN>::transform(re, im, kN, false);

        struct BinPeak { float ratio = 1.0f; float amp = 0.0f; };
        std::array<BinPeak, 512> cands{};
        size_t nCand = 0;
        for (size_t k = 2; k + 1 < kN / 2 && nCand < cands.size(); ++k) {
            const float m = std::hypot(re[k], im[k]);
            const float mPrev = std::hypot(re[k - 1], im[k - 1]);
            const float mNext = std::hypot(re[k + 1], im[k + 1]);
            if (m > mPrev && m >= mNext && m > 1.0e-5f)
                cands[nCand++] = {static_cast<float>(k), m};
        }
        std::sort(cands.begin(), cands.begin() + static_cast<ptrdiff_t>(nCand),
                  [](const BinPeak& a, const BinPeak& b) { return a.amp > b.amp; });

        const float f0Bin = (nCand > 0) ? std::max(1.0f, cands[0].ratio) : 1.0f;
        const float maxAmp = (nCand > 0) ? std::max(1.0e-5f, cands[0].amp) : 1.0f;
        const uint8_t wIdx = (customReadIdx_.load(std::memory_order_acquire) ^ 1u) & 1u;
        auto& bank = customBank_[wIdx];
        for (size_t p = 0; p < 64; ++p) {
            if (p < nCand) {
                bank.ratios[p] = std::clamp(cands[p].ratio / f0Bin, 0.25f, 32.0f);
                bank.amps[p] = std::clamp(cands[p].amp / maxAmp, 0.01f, 1.0f);
            } else {
                bank.ratios[p] = static_cast<float>(p + 1);
                bank.amps[p] = 0.0f;
            }
        }
        customReadIdx_.store(wIdx, std::memory_order_release);
        hasCustom_.store(nCand > 0, std::memory_order_release);
        return true;
    }
    std::string_view getProgramSource() const noexcept override { return wavPath_; }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float srF = static_cast<float>(sr_);
        const float stretch = stretch_.load(std::memory_order_relaxed);
        const float formant = formant_.load(std::memory_order_relaxed);
        const float oddTilt = oddTilt_.load(std::memory_order_relaxed);
        const size_t count = count_.load(std::memory_order_relaxed);
        const bool useCustom = hasCustom_.load(std::memory_order_acquire);
        const auto& custom = customBank_[customReadIdx_.load(std::memory_order_acquire)];

        for (size_t i = 0; i < n; ++i) {
            const float f0 = 220.0f * std::pow(2.0f, std::clamp(inputs[0].audioOrCv[i], -4.0f, 4.0f));
            const float morph = std::clamp(formant + inputs[1].audioOrCv[i] * 0.5f, 0.35f, 3.0f);
            float sumL = 0.0f, sumR = 0.0f;
            for (size_t p = 0; p < count; ++p) {
                const float k = useCustom ? custom.ratios[p] : static_cast<float>(p + 1);
                const float f = f0 * std::pow(k, stretch);
                if (f >= srF * 0.45f || f <= 10.0f) continue;
                phases_[p] += static_cast<double>(f) / sr_;
                if (phases_[p] >= 1.0) phases_[p] -= std::floor(phases_[p]);
                const float parity = ((p & 1u) == 0) ? (1.0f - oddTilt * 0.5f) : (1.0f + oddTilt * 0.5f);
                const float baseAmp = useCustom ? custom.amps[p] : (1.0f / (1.0f + k * 0.32f));
                const float env = std::exp(-std::abs(k - 4.0f * morph) * 0.12f) * parity * baseAmp;
                if (env < 1.0e-5f) continue;
                const float s = std::sin(static_cast<float>(phases_[p]) * kTwoPi) * env;
                if (p & 1u) sumL += s; else sumR += s;
            }
            outputs[0].audioOrCv[i] = sanitizeSample((sumL * 0.8f + sumR * 0.4f) * 0.36f);
            outputs[1].audioOrCv[i] = sanitizeSample((sumR * 0.8f + sumL * 0.4f) * 0.36f);
        }
    }
    size_t readWaveformThumb(std::span<float> dst) const noexcept override
    {
        const size_t cnt = std::min<size_t>(dst.size(), 48);
        const float formant = formant_.load(std::memory_order_relaxed);
        const bool useCustom = hasCustom_.load(std::memory_order_acquire);
        const auto& custom = customBank_[customReadIdx_.load(std::memory_order_acquire)];
        for (size_t i = 0; i < cnt; ++i) {
            const float k = static_cast<float>(i + 1);
            dst[i] = useCustom
                ? std::clamp(custom.amps[i], 0.02f, 1.0f)
                : std::clamp(std::exp(-std::abs(k - 4.0f * formant) * 0.14f) / (1.0f + k * 0.25f) * 2.0f, 0.02f, 1.0f);
        }
        return cnt;
    }

private:
    struct PartialSet {
        std::array<float, 64> ratios{};
        std::array<float, 64> amps{};
    };
    double sr_ = 48000.0;
    std::atomic<float> stretch_{1.0f}, formant_{1.0f}, oddTilt_{0.0f};
    std::atomic<size_t> count_{36};
    std::array<double, 64> phases_{};
    std::array<PartialSet, 2> customBank_{};
    std::atomic<uint8_t> customReadIdx_{0};
    std::atomic<bool> hasCustom_{false};
    std::string wavPath_;
};

// 4. sampler.slicer — 16-Slice Transient Beat Slicer
class BeatSlicerNode final : public NodeProcessor {
public:
    BeatSlicerNode() { engine_ = std::make_unique<BeatSlicerEngine>(); engine_->prepare(48000.0); }
    const char* getTypeId() const noexcept override { return "sampler.slicer"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false}, {"inR", SignalType::Audio, false},
            {"trigCv", SignalType::CV, false}, {"sliceCv", SignalType::CV, false},
            {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"slice", "Slice Index (0-15)", 0.0f, 15.0f, 0.0f, 1.0f, "", "", 1.0f},
            {"pitch", "Slice Pitch", 0.5f, 2.0f, 1.0f, 1.0f, "x"},
            {"reverse", "Reverse Slice", 0.0f, 1.0f, 0.0f, 1.0f, "", "Fwd|Rev", 1.0f},
            {"decay", "Slice Decay", 0.0f, 1.0f, 0.25f, 1.0f, ""},
            {"mix", "Dry/Wet", 0.0f, 1.0f, 0.9f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { if (engine_) engine_->prepare(sr); }
    void reset() noexcept override { if (engine_) engine_->reset(); prevTr_ = 0.0f; }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) slice_.store(static_cast<int>(std::clamp(std::round(v), 0.0f, 15.0f)), std::memory_order_relaxed);
        else if (idx == 1) pitch_.store(std::clamp(v, 0.5f, 2.0f), std::memory_order_relaxed);
        else if (idx == 2) rev_.store(v >= 0.5f, std::memory_order_relaxed);
        else if (idx == 3) dec_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 4) mix_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        if (!engine_) return;
        const int sl = slice_.load(std::memory_order_relaxed);
        const float pt = pitch_.load(std::memory_order_relaxed);
        const bool rv = rev_.load(std::memory_order_relaxed);
        const float dc = dec_.load(std::memory_order_relaxed);
        const float mx = mix_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) {
            const float tr = inputs[2].audioOrCv[i];
            if (tr > 0.5f && prevTr_ <= 0.5f) {
                const int sIdx = std::clamp(sl + static_cast<int>(std::round(inputs[3].audioOrCv[i] * 15.0f)), 0, 15);
                engine_->triggerSlice(sIdx, pt, rv);
            }
            prevTr_ = tr;
            engine_->processStereo(inputs[0].audioOrCv[i], inputs[1].audioOrCv[i],
                                   outputs[0].audioOrCv[i], outputs[1].audioOrCv[i], dc, mx);
        }
    }

private:
    std::unique_ptr<BeatSlicerEngine> engine_;
    std::atomic<int> slice_{0};
    std::atomic<float> pitch_{1.0f}, dec_{0.25f}, mix_{0.9f};
    float prevTr_ = 0.0f;
    std::atomic<bool> rev_{false};
};

// 5. sampler.drum_pad16 — 16-Pad Velocity-Sensitive Drum Bank w/ Hi-Hat Choke
class DrumPad16Node final : public NodeProcessor {
public:
    DrumPad16Node() { engine_ = std::make_unique<DrumPad16Engine>(); engine_->prepare(48000.0); }
    const char* getTypeId() const noexcept override { return "sampler.drum_pad16"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"midiIn", SignalType::Midi, false},
            {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"position", "Pad Select (1-16)", 0.0f, 1.0f, 0.0f, 1.0f, ""},
            {"tune", "Master Tune", -12.0f, 12.0f, 0.0f, 1.0f, "st"},
            {"tone", "Punch / Brightness", 0.0f, 1.0f, 0.55f, 1.0f, ""},
            {"decay", "Decay Scale", 0.25f, 2.5f, 1.0f, 1.0f, "x"},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { if (engine_) engine_->prepare(sr); }
    void reset() noexcept override { if (engine_) engine_->reset(); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) padSel_.store(static_cast<int>(std::clamp(v * 15.99f, 0.0f, 15.0f)), std::memory_order_relaxed);
        else if (idx == 1) tune_.store(std::clamp(v, -12.0f, 12.0f), std::memory_order_relaxed);
        else if (idx == 2) tone_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 3) decay_.store(std::clamp(v, 0.25f, 2.5f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        if (!engine_) return;
        const int ps = padSel_.load(std::memory_order_relaxed);
        const float tn = tune_.load(std::memory_order_relaxed);
        const float to = tone_.load(std::memory_order_relaxed);
        const float dc = decay_.load(std::memory_order_relaxed);
        const size_t mc = inputs[0].midiCount ? *inputs[0].midiCount : 0;
        for (size_t e = 0; e < mc; ++e) {
            const auto& ev = inputs[0].midiEvents[e];
            if ((ev.status & 0xF0u) == 0x90u && ev.data2 > 0) {
                const int pad = (ev.data1 >= 36) ? ((ev.data1 - 36) % 16) : ps;
                engine_->triggerPad(pad, static_cast<float>(ev.data2) / 127.0f);
            }
        }
        for (size_t i = 0; i < n; ++i)
            engine_->processStereo(outputs[0].audioOrCv[i], outputs[1].audioOrCv[i], tn, to, dc);
    }

private:
    std::unique_ptr<DrumPad16Engine> engine_;
    std::atomic<int> padSel_{0};
    std::atomic<float> tune_{0.0f}, tone_{0.55f}, decay_{1.0f};
};

} // namespace

void register_sampler_multi_zone(NodeRegistry& reg) { reg.registerType<MultiZoneSamplerNode>("Multi-Zone Sampler (8v)", "Samplers & Clips"); }
void register_sampler_clip_track(NodeRegistry& reg) { reg.registerType<ClipTrack64Node>("64-Slot Clip Track", "Samplers & Clips"); }
void register_sampler_partials(NodeRegistry& reg)   { reg.registerType<PartialsSamplerNode>("Partials Resynthesizer (64p)", "Samplers & Clips"); }
void register_sampler_slicer(NodeRegistry& reg)     { reg.registerType<BeatSlicerNode>("16-Slice Beat Slicer", "Samplers & Clips"); }
void register_sampler_drum_pad16(NodeRegistry& reg) { reg.registerType<DrumPad16Node>("16-Pad Drum Sampler", "Samplers & Clips"); }

void registerSamplerClipPartialsNodes6BPart2(NodeRegistry& reg);

void registerSamplerClipPartialsNodes6B(NodeRegistry& reg)
{
    register_sampler_multi_zone(reg);
    register_sampler_clip_track(reg);
    register_sampler_partials(reg);
    register_sampler_slicer(reg);
    register_sampler_drum_pad16(reg);
    registerSamplerClipPartialsNodes6BPart2(reg);
}

} // namespace plugit::nodes
