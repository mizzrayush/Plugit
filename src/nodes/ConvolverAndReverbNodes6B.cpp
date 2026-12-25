#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/DspMath.h"
#include "plugit/core/dsp/AudioFileDecoder.h"
#include "plugit/core/dsp/PartitionedConvolver.h"
#include "plugit/core/dsp/PathSandbox.h"
#include "plugit/core/dsp/ReverbTopologies6B.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>

namespace plugit::nodes {

using namespace plugit::core;
using namespace plugit::core::dsp;

void registerConvolverAndReverbNodes6BPart2(NodeRegistry&);

namespace {

// 1-3 & 5-6. Partitioned Stereo Convolver Family (Hall Convolver, IR Loader, Reverse Reverb, Guitar Cabinet IR)
// Phase 7 Section E (7.110): Worker-thread IR decoding + epoch-guarded atomic swap + 10ms click-free wet crossfade.
class PartitionedConvolverNode final : public NodeProcessor {
public:
    PartitionedConvolverNode(const char* typeId, int defaultPreset, float defaultDecay, float defaultMix)
        : typeId_(typeId), preset_(defaultPreset), decay_(defaultDecay), mix_(defaultMix)
    {
        auto init = std::make_shared<PartitionedStereoConvolver>();
        init->prebakeAllPresets(defaultDecay, 1.0f, 48000.0);
        ownedConv_ = std::move(init);
        activeConv_.store(ownedConv_.get(), std::memory_order_release);
        startWorker();
    }
    ~PartitionedConvolverNode() override { shutdownWorker(); }

    const char* getTypeId() const noexcept override { return typeId_; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false}, {"inR", SignalType::Audio, false},
            {"pathData", SignalType::Data, false},
            {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"irPreset", "IR Preset", 0.0f, 5.0f, 0.0f, 1.0f, "", "Hall|Cabinet|EarlyRef|Spring|Reverse|CustomWAV", 1.0f},
            {"preDelayMs", "Pre-Delay", 0.0f, 80.0f, 8.0f, 1.0f, "ms"},
            {"damp", "HF Damp", 0.0f, 0.9f, 0.25f, 1.0f, ""},
            {"width", "Stereo Width", 0.0f, 1.5f, 1.0f, 1.0f, ""},
            {"mix", "Dry/Wet", 0.0f, 1.0f, 0.38f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override
    {
        const double clampedSr = std::max(8000.0, sr);
        sr_.store(clampedSr, std::memory_order_release);
        const float w = width_.load(std::memory_order_relaxed);
        const float d = decay_.load(std::memory_order_relaxed);
        std::string curPath;
        {
            std::lock_guard<std::mutex> lock(pathMutex_);
            curPath = wavPath_;
        }
        auto next = std::make_shared<PartitionedStereoConvolver>();
        next->prebakeAllPresets(d, w, clampedSr);
        next->reset();
        publishConvolver(std::move(next), false);
        if (!curPath.empty())
            queueIrLoad(curPath);
    }
    void reset() noexcept override
    {
        const uint64_t enterEpoch = audioEpoch_.fetch_add(1u, std::memory_order_seq_cst);
        if (auto* c = activeConv_.load(std::memory_order_acquire))
            c->reset();
        xfadePos_ = xfadeTotal_;
        audioEpoch_.store(enterEpoch + 2u, std::memory_order_release);
    }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) preset_.store(static_cast<int>(std::clamp(std::round(v), 0.0f, 5.0f)), std::memory_order_relaxed);
        else if (idx == 1) preDelayMs_.store(std::clamp(v, 0.0f, 80.0f), std::memory_order_relaxed);
        else if (idx == 2) damp_.store(std::clamp(v, 0.0f, 0.9f), std::memory_order_relaxed);
        else if (idx == 3) width_.store(std::clamp(v, 0.0f, 1.5f), std::memory_order_relaxed);
        else if (idx == 4) mix_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    bool setProgramSource(std::string_view s, std::string* errOut = nullptr) override
    {
        std::string resolved;
        if (!s.empty()) {
            std::vector<std::string> roots;
            {
                std::lock_guard<std::mutex> lock(pathMutex_);
                roots = allowedRoots_;
            }
            std::string sbErr;
            if (!PathSandbox::validatePath(s, resolved, sbErr, roots)) {
                {
                    std::lock_guard<std::mutex> lock(pathMutex_);
                    wavPath_ = std::string(s);
                }
                loadState_.store(2, std::memory_order_release); // Missing/Error
                loadComplete_.store(true, std::memory_order_release);
                if (errOut) *errOut = sbErr;
                return false;
            }
        }
        {
            std::lock_guard<std::mutex> lock(pathMutex_);
            wavPath_ = std::string(s);
        }
        if (s.empty()) {
            loadState_.store(0, std::memory_order_release);
            loadComplete_.store(true, std::memory_order_release);
            return true;
        }
        queueIrLoad(resolved);
        return true;
    }
    bool waitForPendingWork(int timeoutMs = 2000) override
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        while (!loadComplete_.load(std::memory_order_acquire)) {
            if (std::chrono::steady_clock::now() > deadline)
                return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return true;
    }
    void setAllowedSandboxRoots(std::vector<std::string> roots) override
    {
        std::lock_guard<std::mutex> lock(pathMutex_);
        allowedRoots_ = std::move(roots);
    }
    std::string_view getProgramSource() const noexcept override
    {
        std::lock_guard<std::mutex> lock(pathMutex_);
        cachedPathView_ = wavPath_;
        return cachedPathView_;
    }
    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        out.stage = loadState_.load(std::memory_order_acquire); // 0=idle, 1=loaded, 2=error/missing, 3=loading
        out.primaryValue = mix_.load(std::memory_order_relaxed);
        return true;
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const uint64_t enterEpoch = audioEpoch_.fetch_add(1u, std::memory_order_seq_cst);
        struct EpochGuard {
            std::atomic<uint64_t>& e;
            uint64_t base;
            ~EpochGuard() { e.store(base + 2u, std::memory_order_release); }
        } guard{audioEpoch_, enterEpoch};

        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        auto* conv = activeConv_.load(std::memory_order_acquire);
        if (!conv) {
            std::fill_n(outputs[0].audioOrCv.data(), n, 0.0f);
            std::fill_n(outputs[1].audioOrCv.data(), n, 0.0f);
            return;
        }

        const double curSr = std::max(8000.0, ctx.sampleRate > 0.0 ? ctx.sampleRate : sr_.load(std::memory_order_acquire));
        const uint32_t seq = swapSeq_.load(std::memory_order_acquire);
        if (seq != lastSwapSeq_) {
            lastSwapSeq_ = seq;
            xfadeTotal_ = std::max<size_t>(128u, static_cast<size_t>(std::round(0.010 * curSr)));
            xfadePos_ = 0u;
        }

        const size_t pdSamples = static_cast<size_t>(std::max(0.0f, preDelayMs_.load(std::memory_order_relaxed)) * 0.001f * static_cast<float>(curSr));
        const float mx = mix_.load(std::memory_order_relaxed);
        const float dp = damp_.load(std::memory_order_relaxed);
        const int slot = preset_.load(std::memory_order_relaxed);

        conv->processStereoSubBlock(n, inputs[0].audioOrCv.data(), inputs[1].audioOrCv.data(),
                                    outputs[0].audioOrCv.data(), outputs[1].audioOrCv.data(),
                                    pdSamples, dp, mx, 1.0f - mx, slot);

        if (xfadePos_ < xfadeTotal_) {
            auto* fadeOutConv = fadingConv_.load(std::memory_order_acquire);
            if (fadeOutConv && fadeOutConv != conv) {
                fadeOutConv->processStereoSubBlock(n, inputs[0].audioOrCv.data(), inputs[1].audioOrCv.data(),
                                                   fadeL_.data(), fadeR_.data(),
                                                   pdSamples, dp, mx, 1.0f - mx, slot);
                constexpr float kHalfPi = 1.57079632679f;
                for (size_t i = 0; i < n; ++i) {
                    const float t = std::clamp(static_cast<float>(xfadePos_) / static_cast<float>(xfadeTotal_), 0.0f, 1.0f);
                    const float gOld = std::cos(t * kHalfPi);
                    const float gNew = std::sin(t * kHalfPi);
                    outputs[0].audioOrCv[i] = sanitizeAudio(outputs[0].audioOrCv[i] * gNew + fadeL_[i] * gOld);
                    outputs[1].audioOrCv[i] = sanitizeAudio(outputs[1].audioOrCv[i] * gNew + fadeR_[i] * gOld);
                    if (xfadePos_ < xfadeTotal_) ++xfadePos_;
                }
            } else {
                xfadePos_ = xfadeTotal_;
            }
        }
    }

private:
    void queueIrLoad(const std::string& resolvedPath)
    {
        const uint64_t nextGen = ++loadGen_;
        loadState_.store(3, std::memory_order_release);
        loadComplete_.store(false, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lock(workerMutex_);
            queuedPath_ = resolvedPath;
            queuedGen_ = nextGen;
            hasJob_ = true;
        }
        workerCv_.notify_one();
    }

    void publishConvolver(std::shared_ptr<PartitionedStereoConvolver> next, bool withCrossfade)
    {
        std::lock_guard<std::mutex> lock(convLifetimeMutex_);
        if (ownedConv_) {
            if (withCrossfade) {
                if (fadingOwner_)
                    retiredConvs_.push_back({0u, std::move(fadingOwner_), false});
                fadingOwner_ = std::move(ownedConv_);
                fadingConv_.store(fadingOwner_.get(), std::memory_order_seq_cst);
            } else {
                fadingConv_.store(nullptr, std::memory_order_seq_cst);
                if (fadingOwner_)
                    retiredConvs_.push_back({0u, std::move(fadingOwner_), false});
                retiredConvs_.push_back({0u, std::move(ownedConv_), false});
            }
        }
        ownedConv_ = std::move(next);
        activeConv_.store(ownedConv_.get(), std::memory_order_seq_cst);
        if (withCrossfade)
            swapSeq_.fetch_add(1u, std::memory_order_release);

        const uint64_t nowEpoch = audioEpoch_.load(std::memory_order_seq_cst);
        for (auto& r : retiredConvs_) {
            if (!r.epochAssigned) {
                r.epoch = nowEpoch;
                r.epochAssigned = true;
            }
        }
        const bool idle = (nowEpoch & 1u) == 0u;
        while (!retiredConvs_.empty()) {
            const auto& front = retiredConvs_.front();
            if ((idle && nowEpoch >= front.epoch) || ((nowEpoch >> 1) > (front.epoch >> 1)))
                retiredConvs_.pop_front();
            else
                break;
        }
    }

    void startWorker()
    {
        std::lock_guard<std::mutex> lock(workerMutex_);
        if (worker_.joinable()) return;
        quitWorker_ = false;
        worker_ = std::thread([this]() { try { workerLoop(); } catch (...) {} });
    }

    void shutdownWorker()
    {
        {
            std::lock_guard<std::mutex> lock(workerMutex_);
            if (!worker_.joinable()) return;
            quitWorker_ = true;
            hasJob_ = false;
        }
        workerCv_.notify_one();
        worker_.join();
    }

    static void resampleLinearIr(std::span<const float> src, double srcSr, double dstSr, std::vector<float>& dst)
    {
        if (src.empty() || srcSr <= 0.0 || dstSr <= 0.0 || std::abs(srcSr - dstSr) <= 1.0) {
            dst.assign(src.begin(), src.end());
            return;
        }
        const double ratio = srcSr / dstSr;
        const size_t outLen = std::max<size_t>(16u, static_cast<size_t>(std::round(static_cast<double>(src.size()) * (dstSr / srcSr))));
        dst.resize(outLen);
        for (size_t i = 0; i < outLen; ++i) {
            const double pos = static_cast<double>(i) * ratio;
            const size_t i0 = std::min(static_cast<size_t>(pos), src.size() - 1u);
            const size_t i1 = std::min(i0 + 1u, src.size() - 1u);
            const float frac = static_cast<float>(pos - static_cast<double>(i0));
            dst[i] = src[i0] * (1.0f - frac) + src[i1] * frac;
        }
    }

    void workerLoop()
    {
        for (;;) {
            std::string path;
            uint64_t jobGen = 0;
            {
                std::unique_lock<std::mutex> lock(workerMutex_);
                workerCv_.wait(lock, [this]() { return quitWorker_ || hasJob_; });
                if (quitWorker_) return;
                path = std::move(queuedPath_);
                jobGen = queuedGen_;
                hasJob_ = false;
            }
            std::string err;
            auto clip = AudioClipCache::loadOrGet(path, err);
            if (jobGen != loadGen_.load(std::memory_order_acquire))
                continue;
            if (!clip || !clip->valid || clip->left.empty()) {
                loadState_.store(2, std::memory_order_release);
                loadComplete_.store(true, std::memory_order_release);
                continue;
            }
            const double targetSr = sr_.load(std::memory_order_acquire);
            std::vector<float> irL, irR;
            const auto& srcR = clip->right.empty() ? clip->left : clip->right;
            resampleLinearIr(clip->left, static_cast<double>(clip->sampleRate), targetSr, irL);
            resampleLinearIr(srcR, static_cast<double>(clip->sampleRate), targetSr, irR);

            auto next = std::make_shared<PartitionedStereoConvolver>();
            const float d = decay_.load(std::memory_order_relaxed);
            const float w = width_.load(std::memory_order_relaxed);
            next->prebakeAllPresets(d, w, targetSr);
            next->loadCustomWavIr(irL, irR, w);
            next->reset();
            if (jobGen != loadGen_.load(std::memory_order_acquire))
                continue;
            preset_.store(5, std::memory_order_relaxed);
            publishConvolver(std::move(next), true);
            loadState_.store(1, std::memory_order_release);
            loadComplete_.store(true, std::memory_order_release);
        }
    }

    const char* typeId_;
    std::atomic<PartitionedStereoConvolver*> activeConv_{nullptr};
    std::atomic<PartitionedStereoConvolver*> fadingConv_{nullptr};
    std::atomic<uint64_t> audioEpoch_{0};
    struct RetiredConv { uint64_t epoch = 0; std::shared_ptr<PartitionedStereoConvolver> conv; bool epochAssigned = false; };
    std::mutex convLifetimeMutex_;
    std::shared_ptr<PartitionedStereoConvolver> ownedConv_;
    std::shared_ptr<PartitionedStereoConvolver> fadingOwner_;
    std::deque<RetiredConv> retiredConvs_;

    std::array<float, kSubBlockSize> fadeL_{};
    std::array<float, kSubBlockSize> fadeR_{};
    std::atomic<uint32_t> swapSeq_{0};
    uint32_t lastSwapSeq_ = 0;
    size_t xfadePos_ = 0;
    size_t xfadeTotal_ = 0;

    std::atomic<double> sr_{48000.0};
    std::atomic<int> preset_{0};
    std::atomic<int> loadState_{0};
    std::atomic<bool> loadComplete_{true};
    std::atomic<float> decay_{1.6f};
    std::atomic<float> preDelayMs_{8.0f};
    std::atomic<float> damp_{0.25f};
    std::atomic<float> width_{1.0f};
    std::atomic<float> mix_{0.38f};

    mutable std::mutex pathMutex_;
    std::string wavPath_;
    mutable std::string cachedPathView_;
    std::vector<std::string> allowedRoots_;

    std::atomic<uint64_t> loadGen_{0};
    std::mutex workerMutex_;
    std::condition_variable workerCv_;
    std::thread worker_;
    bool quitWorker_ = false;
    bool hasJob_ = false;
    std::string queuedPath_;
    uint64_t queuedGen_ = 0;
};

// 3. fx.early_reflections — Dedicated 16-Tap Image-Source Room Reflection Matrix
class EarlyReflectionsRoomNode final : public NodeProcessor {
public:
    EarlyReflectionsRoomNode() : room_(std::make_unique<EarlyReflectionRoom16>()) {}
    const char* getTypeId() const noexcept override { return "fx.early_reflections"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false}, {"inR", SignalType::Audio, false},
            {"pathData", SignalType::Data, false},
            {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"roomSize", "Room Scale", 0.2f, 2.0f, 0.85f, 1.0f, ""},
            {"width", "Stereo Spread", 0.0f, 1.5f, 1.0f, 1.0f, ""},
            {"damp", "Air Absorption", 0.0f, 0.9f, 0.32f, 1.0f, ""},
            {"mix", "Dry/Wet", 0.0f, 1.0f, 0.45f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { if (room_) room_->prepare(sr); }
    void reset() noexcept override { if (room_) room_->reset(); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) size_.store(std::clamp(v, 0.2f, 2.0f), std::memory_order_relaxed);
        else if (idx == 1) width_.store(std::clamp(v, 0.0f, 1.5f), std::memory_order_relaxed);
        else if (idx == 2) damp_.store(std::clamp(v, 0.0f, 0.9f), std::memory_order_relaxed);
        else if (idx == 3) mix_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        if (!room_) return;
        const float sz = size_.load(std::memory_order_relaxed);
        const float wd = width_.load(std::memory_order_relaxed);
        const float dp = damp_.load(std::memory_order_relaxed);
        const float mx = mix_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) {
            const float l = inputs[0].audioOrCv[i], r = inputs[1].audioOrCv[i];
            float wL = 0.0f, wR = 0.0f;
            room_->processSample(l, r, sz, wd, dp, wL, wR);
            outputs[0].audioOrCv[i] = sanitizeAudio(l * (1.0f - mx) + wL * mx);
            outputs[1].audioOrCv[i] = sanitizeAudio(r * (1.0f - mx) + wR * mx);
        }
    }

private:
    std::unique_ptr<EarlyReflectionRoom16> room_;
    std::atomic<float> size_{0.85f}, width_{1.0f}, damp_{0.32f}, mix_{0.45f};
};

// 4. fx.spring_reverb — 12-Stage Allpass Chirp Dispersion + Metallic Tank Reverb
class SpringReverbNode final : public NodeProcessor {
public:
    SpringReverbNode() : spring_(std::make_unique<SpringDispersionBank>()) {}
    const char* getTypeId() const noexcept override { return "fx.spring_reverb"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false}, {"inR", SignalType::Audio, false},
            {"pathData", SignalType::Data, false},
            {"outL", SignalType::Audio, true}, {"outR", SignalType::Audio, true},
        };
        return kPorts;
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"tension", "Spring Tension", 0.0f, 1.0f, 0.45f, 1.0f, ""},
            {"decay", "Tank Decay", 0.1f, 0.92f, 0.68f, 1.0f, ""},
            {"damp", "Tone Damp", 0.0f, 0.9f, 0.35f, 1.0f, ""},
            {"mix", "Dry/Wet", 0.0f, 1.0f, 0.38f, 1.0f, ""},
        };
        return kParams;
    }
    void prepare(double sr, size_t) override { if (spring_) spring_->prepare(sr); }
    void reset() noexcept override { if (spring_) spring_->reset(); }
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) tension_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 1) decay_.store(std::clamp(v, 0.1f, 0.92f), std::memory_order_relaxed);
        else if (idx == 2) damp_.store(std::clamp(v, 0.0f, 0.9f), std::memory_order_relaxed);
        else if (idx == 3) mix_.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        if (!spring_) return;
        const float tn = tension_.load(std::memory_order_relaxed);
        const float dc = decay_.load(std::memory_order_relaxed);
        const float dp = damp_.load(std::memory_order_relaxed);
        const float mx = mix_.load(std::memory_order_relaxed);
        for (size_t i = 0; i < n; ++i) {
            const float l = inputs[0].audioOrCv[i], r = inputs[1].audioOrCv[i];
            float wL = 0.0f, wR = 0.0f;
            spring_->processSample(l, r, tn, dc, dp, wL, wR);
            outputs[0].audioOrCv[i] = sanitizeAudio(l * (1.0f - mx) + wL * mx);
            outputs[1].audioOrCv[i] = sanitizeAudio(r * (1.0f - mx) + wR * mx);
        }
    }

private:
    std::unique_ptr<SpringDispersionBank> spring_;
    std::atomic<float> tension_{0.45f}, decay_{0.68f}, damp_{0.35f}, mix_{0.38f};
};

} // namespace

template <typename NodeT, typename... Args>
void regConv6B1(NodeRegistry& reg, const char* id, const char* name, Args... args)
{
    NodeT proto(id, args...);
    auto ports = proto.getPorts();
    auto params = proto.getParameters();
    NodeMetadata meta{
        .typeId = id, .displayName = name, .category = "Reverb & Convolver",
        .ports = std::vector<PortDescriptor>(ports.begin(), ports.end()),
        .parameters = std::vector<ParameterDescriptor>(params.begin(), params.end()),
    };
    reg.registerNode(std::move(meta), [id, args...]() { return std::make_unique<NodeT>(id, args...); });
}

void register_fx_convolver(NodeRegistry& reg)         { regConv6B1<PartitionedConvolverNode>(reg, "fx.convolver", "Partitioned Convolver", 0, 1.8f, 0.42f); }
void register_fx_ir_loader(NodeRegistry& reg)         { regConv6B1<PartitionedConvolverNode>(reg, "fx.ir_loader", "IR Loader Convolver", 0, 2.1f, 0.50f); }
void register_fx_early_reflections(NodeRegistry& reg) { reg.registerType<EarlyReflectionsRoomNode>("Early Reflections", "Reverb & Convolver"); }
void register_fx_spring_reverb(NodeRegistry& reg)     { reg.registerType<SpringReverbNode>("Spring Reverb", "Reverb & Convolver"); }
void register_fx_reverse_reverb(NodeRegistry& reg)    { regConv6B1<PartitionedConvolverNode>(reg, "fx.reverse_reverb", "Reverse Reverb", 4, 1.5f, 0.55f); }
void register_fx_cabinet_sim(NodeRegistry& reg)       { regConv6B1<PartitionedConvolverNode>(reg, "fx.cabinet_sim", "Guitar Cabinet IR", 1, 0.3f, 1.0f); }

void registerConvolverAndReverbNodes6B(NodeRegistry& reg)
{
    register_fx_convolver(reg);
    register_fx_ir_loader(reg);
    register_fx_early_reflections(reg);
    register_fx_spring_reverb(reg);
    register_fx_reverse_reverb(reg);
    register_fx_cabinet_sim(reg);
    registerConvolverAndReverbNodes6BPart2(reg);
}

} // namespace plugit::nodes
