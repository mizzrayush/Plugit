#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/NodeProcessor.h"
#include "plugit/core/dsp/AudioFileDecoder.h"
#include "plugit/core/dsp/DspMath.h"
#include "plugit/core/dsp/NeuralModelLoader.h"
#include "plugit/core/dsp/PathSandbox.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace plugit::nodes {

using namespace plugit::core;
using namespace plugit::core::dsp;

namespace {

inline float hermite4(float y0, float y1, float y2, float y3, float t) noexcept
{
    const float c0 = y1;
    const float c1 = 0.5f * (y2 - y0);
    const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * t + c2) * t + c1) * t + c0;
}

struct ResampledChannelState {
    std::array<float, 4> inHist{};
    std::array<float, 4> outHist{};
    double phase = 0.0;

    void reset() noexcept
    {
        inHist.fill(0.0f);
        outHist.fill(0.0f);
        phase = 0.0;
    }

    inline float step(float x, double ratio, INeuralEngine& eng) noexcept
    {
        if (std::abs(ratio - 1.0) < 1.0e-4)
            return eng.processSample(x);

        inHist[0] = inHist[1];
        inHist[1] = inHist[2];
        inHist[2] = inHist[3];
        inHist[3] = x;

        phase += ratio;
        int guard = 0;
        while (phase >= 1.0 && guard++ < 8) {
            const float backT = static_cast<float>(std::clamp(1.0 - (phase - 1.0), 0.0, 1.0));
            const float xModel = hermite4(inHist[0], inHist[1], inHist[2], inHist[3], backT);
            const float yModel = eng.processSample(xModel);
            outHist[0] = outHist[1];
            outHist[1] = outHist[2];
            outHist[2] = outHist[3];
            outHist[3] = yModel;
            phase -= 1.0;
        }
        return hermite4(outHist[0], outHist[1], outHist[2], outHist[3], static_cast<float>(std::clamp(phase, 0.0, 1.0)));
    }
};

struct NeuralAmpSnapshot {
    std::shared_ptr<INeuralEngine> engL;
    std::shared_ptr<INeuralEngine> engR;
    NeuralModelMetadata meta;
    std::string sourcePath;
};

} // namespace

// Neural amp / pedal / capture modeler (`fx.neural_amp`) using RTNeural + .nam / AIDA-X loaders.
class NeuralAmpNode final : public NodeProcessor {
public:
    NeuralAmpNode() { startWorker(); }
    ~NeuralAmpNode() override { shutdownWorker(); }

    const char* getTypeId() const noexcept override { return "fx.neural_amp"; }

    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"In L",     SignalType::Audio, false},
            {"In R",     SignalType::Audio, false},
            {"pathData", SignalType::Data,  false},
            {"Out L",    SignalType::Audio, true},
            {"Out R",    SignalType::Audio, true},
        };
        return kPorts;
    }

    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"inputGainDb",   "Input Gain",    -24.0f, 24.0f, 0.0f, 1.0f, "dB"},
            {"outputLevelDb", "Output Level",  -24.0f, 24.0f, 0.0f, 1.0f, "dB"},
            {"tone",          "Tone",          -1.0f,  1.0f,  0.0f, 1.0f, ""},
            {"mix",           "Mix",           0.0f,   1.0f,  1.0f, 1.0f, ""},
            {"autoResample",  "Auto-Resample", 0.0f,   1.0f,  1.0f, 1.0f, "", "Off|On",      1.0f},
            {"stereoLink",    "Channel Mode",  0.0f,   1.0f,  0.0f, 1.0f, "", "Mono|Stereo", 1.0f},
        };
        return kParams;
    }

    void prepare(double sampleRate, size_t) override
    {
        hostSampleRate_.store(std::max(8000.0, sampleRate), std::memory_order_relaxed);
        reset();
    }

    void reset() noexcept override
    {
        resampL_.reset();
        resampR_.reset();
        resampFadeL_.reset();
        resampFadeR_.reset();
        toneStateL_ = 0.0f;
        toneStateR_ = 0.0f;
        fadeRemain_ = 0;
        fadeTotal_ = 1;
        fadingSnapRaw_ = nullptr;
        audioHeldFade_.store(nullptr, std::memory_order_release);
        lastActiveSnapRaw_ = activeSnap_.load(std::memory_order_acquire);
        audioHeldMain_.store(lastActiveSnapRaw_, std::memory_order_release);
        if (lastActiveSnapRaw_) {
            if (lastActiveSnapRaw_->engL) lastActiveSnapRaw_->engL->reset();
            if (lastActiveSnapRaw_->engR) lastActiveSnapRaw_->engR->reset();
        }
    }

    void setParameter(uint32_t idx, float value) noexcept override
    {
        switch (idx) {
        case 0: inputGainDb_.store(std::clamp(value, -24.0f, 24.0f), std::memory_order_relaxed); break;
        case 1: outputLevelDb_.store(std::clamp(value, -24.0f, 24.0f), std::memory_order_relaxed); break;
        case 2: tone_.store(std::clamp(value, -1.0f, 1.0f), std::memory_order_relaxed); break;
        case 3: mix_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed); break;
        case 4: autoResample_.store(value >= 0.5f, std::memory_order_relaxed); break;
        case 5: stereoMode_.store(value >= 0.5f, std::memory_order_relaxed); break;
        default: break;
        }
    }

    bool setProgramSource(std::string_view source, std::string* errOut = nullptr) override
    {
        {
            std::lock_guard<std::mutex> lock(configMutex_);
            configuredPath_ = std::string(source);
        }
        configuredPathView_ = std::string(source);
        if (errOut) errOut->clear();
        queueModelLoad(source);
        return true;
    }

    std::string_view getProgramSource() const noexcept override
    {
        return configuredPathView_;
    }

    void setAllowedSandboxRoots(std::vector<std::string> roots) override
    {
        std::lock_guard<std::mutex> lock(configMutex_);
        allowedRoots_ = std::move(roots);
    }

    bool waitForPendingWork(int timeoutMs = 2000) override
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        while (pendingLoad_.load(std::memory_order_acquire) || loading_.load(std::memory_order_acquire)) {
            if (std::chrono::steady_clock::now() > deadline)
                return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return true;
    }

    void processSubBlock(const ProcessContext& ctx,
                         std::span<const PortView> inputs,
                         std::span<PortView> outputs) noexcept override
    {
        const uint64_t enterEpoch = audioEpoch_.fetch_add(1u, std::memory_order_seq_cst);
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);

        // Poll incoming Data path index / trigger if wired
        if (inputs.size() > 2 && inputs[2].dataCount != nullptr && *inputs[2].dataCount > 0) {
            const auto& atom = inputs[2].dataEvents[0];
            if (atom.kind == DataAtom::Kind::Int && atom.numericValue >= 0.0) {
                const int newIdx = static_cast<int>(atom.numericValue);
                if (newIdx != lastDataTrigger_.load(std::memory_order_relaxed)) {
                    lastDataTrigger_.store(newIdx, std::memory_order_relaxed);
                    dataTriggerSeq_.fetch_add(1u, std::memory_order_release);
                }
            }
        }

        const float* inL = inputs[0].audioOrCv.data();
        const float* inR = inputs[1].audioOrCv.data();
        float* outL = outputs[0].audioOrCv.data();
        float* outR = outputs[1].audioOrCv.data();

        const float inGain = std::pow(10.0f, inputGainDb_.load(std::memory_order_relaxed) / 20.0f);
        const float outGain = std::pow(10.0f, outputLevelDb_.load(std::memory_order_relaxed) / 20.0f);
        const float toneVal = tone_.load(std::memory_order_relaxed);
        const float mix = mix_.load(std::memory_order_relaxed);
        const bool doResample = autoResample_.load(std::memory_order_relaxed);
        const bool doStereo = stereoMode_.load(std::memory_order_relaxed);
        const double hostSr = hostSampleRate_.load(std::memory_order_relaxed);

        const NeuralAmpSnapshot* snap = activeSnap_.load(std::memory_order_acquire);
        audioHeldMain_.store(snap, std::memory_order_release);
        if (snap != lastActiveSnapRaw_) {
            if (lastActiveSnapRaw_ != nullptr && fadingSnapRaw_ == nullptr) {
                fadingSnapRaw_ = lastActiveSnapRaw_;
                audioHeldFade_.store(fadingSnapRaw_, std::memory_order_release);
                fadeTotal_ = std::max(64, static_cast<int>(hostSr * 0.01));
                fadeRemain_ = fadeTotal_;
                resampFadeL_ = resampL_;
                resampFadeR_ = resampR_;
            }
            lastActiveSnapRaw_ = snap;
        }

        auto runSnapSample = [&](const NeuralAmpSnapshot* sPtr, ResampledChannelState& rL, ResampledChannelState& rR,
                                 float xl, float xr, float& yl, float& yr) noexcept {
            if (!sPtr || !sPtr->engL) {
                // Smooth fallback soft tube saturation when no .nam is loaded yet
                yl = std::tanh(xl);
                yr = doStereo ? std::tanh(xr) : yl;
                return;
            }
            const double ratio = doResample ? (sPtr->meta.sampleRate / hostSr) : 1.0;
            yl = rL.step(xl, ratio, *sPtr->engL);
            if (doStereo && sPtr->engR)
                yr = rR.step(xr, ratio, *sPtr->engR);
            else
                yr = yl;
        };

        float inPk = 0.0f;
        float outPk = 0.0f;
        const float lpAlpha = std::exp(-2.0f * 3.14159265f * 1000.0f / static_cast<float>(hostSr));

        for (size_t i = 0; i < n; ++i) {
            const float dl = sanitizeSample(inL[i]);
            const float dr = sanitizeSample(inR[i]);
            const float monoIn = 0.5f * (dl + dr);
            const float xl = std::clamp((doStereo ? dl : monoIn) * inGain, -8.0f, 8.0f);
            const float xr = std::clamp((doStereo ? dr : monoIn) * inGain, -8.0f, 8.0f);
            inPk = std::max(inPk, std::max(std::abs(xl), std::abs(xr)));

            float wl = 0.0f, wr = 0.0f;
            runSnapSample(snap, resampL_, resampR_, xl, xr, wl, wr);

            if (fadeRemain_ > 0 && fadingSnapRaw_ != nullptr) {
                float fl = 0.0f, fr = 0.0f;
                runSnapSample(fadingSnapRaw_, resampFadeL_, resampFadeR_, xl, xr, fl, fr);
                const float t = 1.0f - static_cast<float>(fadeRemain_) / static_cast<float>(fadeTotal_);
                const float ang = t * 1.57079632679f;
                const float c = std::cos(ang);
                const float sn = std::sin(ang);
                wl = fl * c + wl * sn;
                wr = fr * c + wr * sn;
                if (--fadeRemain_ == 0) {
                    fadingSnapRaw_ = nullptr;
                    audioHeldFade_.store(nullptr, std::memory_order_release);
                }
            }

            // Gentle post-amp tilt filter controlled by Tone [-1..+1]
            toneStateL_ = (1.0f - lpAlpha) * wl + lpAlpha * toneStateL_;
            toneStateR_ = (1.0f - lpAlpha) * wr + lpAlpha * toneStateR_;
            if (toneVal < -1.0e-3f) {
                wl = wl + (-toneVal) * (toneStateL_ - wl);
                wr = wr + (-toneVal) * (toneStateR_ - wr);
            } else if (toneVal > 1.0e-3f) {
                const float hiL = wl - toneStateL_;
                const float hiR = wr - toneStateR_;
                wl += toneVal * hiL;
                wr += toneVal * hiR;
            }

            wl = std::clamp(sanitizeSample(wl * outGain), -4.0f, 4.0f);
            wr = std::clamp(sanitizeSample(wr * outGain), -4.0f, 4.0f);
            outPk = std::max(outPk, std::max(std::abs(wl), std::abs(wr)));

            outL[i] = sanitizeSample(dl * (1.0f - mix) + wl * mix);
            outR[i] = sanitizeSample(dr * (1.0f - mix) + wr * mix);
        }

        inPeakAtom_.store(inPk, std::memory_order_relaxed);
        outPeakAtom_.store(outPk, std::memory_order_relaxed);
        audioEpoch_.store(enterEpoch + 2u, std::memory_order_seq_cst);
    }

    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        out.primaryValue = inPeakAtom_.load(std::memory_order_relaxed);
        out.secondaryValue = outPeakAtom_.load(std::memory_order_relaxed);
        const double metaSr = metaSampleRateAtom_.load(std::memory_order_acquire);
        const double fallbackSr = hostSampleRate_.load(std::memory_order_relaxed);
        out.packedColor = static_cast<uint32_t>(std::lround(metaSr > 0.0 ? metaSr : fallbackSr));
        out.stage = metaArchKindAtom_.load(std::memory_order_acquire);
        out.phase = hasError_.load(std::memory_order_acquire) ? 1.0f : 0.0f;
        return true;
    }

    std::string readTextOutput(uint32_t portIdx) const override
    {
        if (portIdx == 3) {
            std::lock_guard<std::mutex> lock(configMutex_);
            return configuredPath_;
        }
        std::lock_guard<std::mutex> lock(statusMutex_);
        if (portIdx == 0) return statusMeta_.modelName;
        if (portIdx == 1) return statusMeta_.architecture;
        if (portIdx == 2) return statusMessage_;
        return {};
    }

private:
    void queueModelLoad(std::string_view src)
    {
        {
            std::lock_guard<std::mutex> lock(workerMutex_);
            queuedSource_ = std::string(src);
            hasJob_ = true;
            pendingLoad_.store(true, std::memory_order_release);
        }
        workerCv_.notify_one();
    }

    void publishSnapshot(std::shared_ptr<NeuralAmpSnapshot> next)
    {
        std::lock_guard<std::mutex> lock(publishMutex_);
        metaSampleRateAtom_.store(next ? next->meta.sampleRate : 0.0, std::memory_order_release);
        metaArchKindAtom_.store(next ? static_cast<int32_t>(next->meta.archKind) : 0, std::memory_order_release);
        activeSnap_.store(next.get(), std::memory_order_seq_cst);
        const uint64_t epoch = audioEpoch_.load(std::memory_order_seq_cst);
        if ((epoch & 1u) != 0u) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(50);
            while (audioEpoch_.load(std::memory_order_seq_cst) == epoch
                   && std::chrono::steady_clock::now() < deadline) {
                std::this_thread::yield();
            }
        }
        if (ownedSnap_)
            retiredSnaps_.push_back(RetiredSnap{std::move(ownedSnap_), audioEpoch_.load(std::memory_order_seq_cst)});
        ownedSnap_ = std::move(next);

        const auto* heldMain = audioHeldMain_.load(std::memory_order_acquire);
        const auto* heldFade = audioHeldFade_.load(std::memory_order_acquire);
        const auto* curActive = activeSnap_.load(std::memory_order_acquire);
        const uint64_t curEpoch = audioEpoch_.load(std::memory_order_seq_cst);
        const bool epochIdle = (curEpoch & 1u) == 0u;
        for (auto it = retiredSnaps_.begin(); it != retiredSnaps_.end();) {
            const auto* p = it->snap.get();
            const bool referencedByAudio = (p == heldMain) || (p == heldFade) || (p == curActive);
            const bool epochAdvanced = epochIdle && (curEpoch > it->retiredAtEpoch);
            if (!referencedByAudio && (epochAdvanced || retiredSnaps_.size() > 64u))
                it = retiredSnaps_.erase(it);
            else
                ++it;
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
        }
        workerCv_.notify_all();
        worker_.join();
    }

    void workerLoop()
    {
        for (;;) {
            std::string jobPath;
            {
                std::unique_lock<std::mutex> lock(workerMutex_);
                workerCv_.wait(lock, [&]() { return quitWorker_ || hasJob_; });
                if (quitWorker_) return;
                jobPath = std::move(queuedSource_);
                hasJob_ = false;
            }
            loading_.store(true, std::memory_order_release);
            pendingLoad_.store(false, std::memory_order_release);

            if (jobPath.empty()) {
                publishSnapshot(nullptr);
                hasError_.store(false, std::memory_order_release);
                std::lock_guard<std::mutex> sl(statusMutex_);
                statusMeta_ = NeuralModelMetadata{};
                statusMessage_.clear();
                loading_.store(false, std::memory_order_release);
                continue;
            }

            std::vector<std::string> roots;
            {
                std::lock_guard<std::mutex> cl(configMutex_);
                roots = allowedRoots_;
            }

            NeuralParseResult resL, resR;
            const auto embeddedSpan = EmbeddedAudioRegistry::findAsset(jobPath);
            if (!embeddedSpan.empty()) {
                const std::string_view jsonText(reinterpret_cast<const char*>(embeddedSpan.data()), embeddedSpan.size());
                resL = NeuralModelLoader::loadFromJsonText(jsonText, jobPath);
                resR = NeuralModelLoader::loadFromJsonText(jsonText, jobPath);
            } else {
                std::string resolved, sbErr;
                if (!PathSandbox::validatePath(jobPath, resolved, sbErr, roots)) {
                    hasError_.store(true, std::memory_order_release);
                    std::lock_guard<std::mutex> sl(statusMutex_);
                    statusMessage_ = sbErr;
                    loading_.store(false, std::memory_order_release);
                    continue;
                }
                resL = NeuralModelLoader::loadFromFile(resolved);
                resR = NeuralModelLoader::loadFromFile(resolved);
            }

            if (!resL.valid || !resL.engine) {
                hasError_.store(true, std::memory_order_release);
                std::lock_guard<std::mutex> sl(statusMutex_);
                statusMessage_ = resL.errorMessage;
                loading_.store(false, std::memory_order_release);
                continue;
            }

            // Pre-warm neural inference pipeline on worker thread before publishing
            for (int k = 0; k < 256; ++k) {
                (void)resL.engine->processSample(0.0f);
                if (resR.engine) (void)resR.engine->processSample(0.0f);
            }
            resL.engine->reset();
            if (resR.engine) resR.engine->reset();

            auto snap = std::make_shared<NeuralAmpSnapshot>();
            snap->engL = std::move(resL.engine);
            snap->engR = std::move(resR.engine);
            snap->meta = resL.metadata;
            snap->sourcePath = jobPath;
            {
                std::lock_guard<std::mutex> sl(statusMutex_);
                statusMeta_ = snap->meta;
                statusMessage_.clear();
            }
            hasError_.store(false, std::memory_order_release);
            publishSnapshot(std::move(snap));
            loading_.store(false, std::memory_order_release);
        }
    }

    struct RetiredSnap {
        std::shared_ptr<NeuralAmpSnapshot> snap;
        uint64_t retiredAtEpoch = 0;
    };

    mutable std::mutex configMutex_;
    std::string configuredPath_;
    std::string configuredPathView_;
    std::vector<std::string> allowedRoots_;

    mutable std::mutex statusMutex_;
    NeuralModelMetadata statusMeta_;
    std::string statusMessage_;
    std::atomic<bool> hasError_{false};
    std::atomic<double> metaSampleRateAtom_{0.0};
    std::atomic<int32_t> metaArchKindAtom_{0};

    std::atomic<float> inputGainDb_{0.0f};
    std::atomic<float> outputLevelDb_{0.0f};
    std::atomic<float> tone_{0.0f};
    std::atomic<float> mix_{1.0f};
    std::atomic<bool> autoResample_{true};
    std::atomic<bool> stereoMode_{false};
    std::atomic<double> hostSampleRate_{48000.0};

    ResampledChannelState resampL_, resampR_, resampFadeL_, resampFadeR_;
    float toneStateL_ = 0.0f;
    float toneStateR_ = 0.0f;
    int fadeRemain_ = 0;
    int fadeTotal_ = 1;
    const NeuralAmpSnapshot* lastActiveSnapRaw_ = nullptr;
    const NeuralAmpSnapshot* fadingSnapRaw_ = nullptr;

    std::atomic<const NeuralAmpSnapshot*> activeSnap_{nullptr};
    std::atomic<const NeuralAmpSnapshot*> audioHeldMain_{nullptr};
    std::atomic<const NeuralAmpSnapshot*> audioHeldFade_{nullptr};
    std::mutex publishMutex_;
    std::shared_ptr<NeuralAmpSnapshot> ownedSnap_;
    std::deque<RetiredSnap> retiredSnaps_;

    std::atomic<uint64_t> audioEpoch_{0};
    std::atomic<float> inPeakAtom_{0.0f};
    std::atomic<float> outPeakAtom_{0.0f};
    std::atomic<int> lastDataTrigger_{-1};
    std::atomic<uint64_t> dataTriggerSeq_{0};

    std::mutex workerMutex_;
    std::condition_variable workerCv_;
    std::string queuedSource_;
    bool hasJob_ = false;
    bool quitWorker_ = false;
    std::atomic<bool> pendingLoad_{false};
    std::atomic<bool> loading_{false};
    std::thread worker_;
};

void register_fx_neural_amp(NodeRegistry& registry)
{
    registry.registerType<NeuralAmpNode>("Neural Amp", "Effects");
}

} // namespace plugit::nodes
