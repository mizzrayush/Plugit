#include "plugit/nodes/SelectiveNodes.h"
#include "onnx/OnnxRuntimeLoader.h"
#include "plugit/core/NodeProcessor.h"
#include "plugit/core/dsp/AudioFileDecoder.h"
#include "plugit/core/dsp/DspMath.h"
#include "plugit/core/dsp/OnnxTensorLayout.h"
#include "plugit/core/dsp/PathSandbox.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace plugit::nodes {

using namespace plugit::core;
using namespace plugit::core::dsp;

namespace {

inline constexpr uint32_t kFrameSizeChoices[5] = {256u, 512u, 1024u, 2048u, 4096u};
inline constexpr size_t kMaxOnnxFrameSize = 4096u;
inline constexpr size_t kMaxOnnxChannels = 2u;
inline constexpr size_t kRingCapacity = 8u * kMaxOnnxFrameSize * kMaxOnnxChannels;

struct FloatSpscRing {
    std::vector<float> buf;
    size_t capacity = 0;
    std::atomic<size_t> readIdx{0};
    std::atomic<size_t> writeIdx{0};

    void allocate(size_t cap)
    {
        buf.assign(cap, 0.0f);
        capacity = cap;
        clear();
    }

    void clear() noexcept
    {
        readIdx.store(0, std::memory_order_release);
        writeIdx.store(0, std::memory_order_release);
    }

    [[nodiscard]] size_t available() const noexcept
    {
        const size_t w = writeIdx.load(std::memory_order_acquire);
        const size_t r = readIdx.load(std::memory_order_acquire);
        return w - r;
    }

    [[nodiscard]] size_t freeSpace() const noexcept
    {
        return (capacity > 0) ? (capacity - available()) : 0;
    }

    bool push(float v) noexcept
    {
        const size_t w = writeIdx.load(std::memory_order_relaxed);
        const size_t r = readIdx.load(std::memory_order_acquire);
        if (w - r >= capacity || capacity == 0)
            return false;
        buf[w % capacity] = v;
        writeIdx.store(w + 1, std::memory_order_release);
        return true;
    }

    bool pop(float& out) noexcept
    {
        const size_t r = readIdx.load(std::memory_order_relaxed);
        const size_t w = writeIdx.load(std::memory_order_acquire);
        if (w - r == 0 || capacity == 0)
            return false;
        out = buf[r % capacity];
        readIdx.store(r + 1, std::memory_order_release);
        return true;
    }

    void prefillZeros(size_t count) noexcept
    {
        const size_t n = std::min(count, freeSpace());
        for (size_t i = 0; i < n; ++i)
            (void)push(0.0f);
    }
};

struct OnnxSnapshot {
    std::unique_ptr<onnx::OnnxSessionHandle> session;
    OnnxIoLayout layout;
    uint32_t frameSize = 1024u;
    uint32_t channels = 1u;
    int threads = 1;
    std::string sourcePath;
};

struct OnnxJob {
    std::string sourcePath;
    uint32_t frameSize = 1024u;
    uint32_t channels = 1u;
    int threads = 1;
    onnx::OnnxDevicePreference devicePref = onnx::OnnxDevicePreference::Auto;
};

inline uint32_t frameSizeFromChoice(float val) noexcept
{
    const int idx = std::clamp(static_cast<int>(std::lround(val)), 0, 4);
    return kFrameSizeChoices[static_cast<size_t>(idx)];
}

} // namespace

// Generic ONNX Runtime inference node (`ml.onnx_runtime`).
// Loads any user .onnx model off the audio thread using delay-loaded onnxruntime.dll (Windows).
class OnnxRuntimeNode final : public NodeProcessor {
public:
    OnnxRuntimeNode()
    {
        inRing_.allocate(kRingCapacity);
        outRing_.allocate(kRingCapacity);
        dryDelayL_.assign(kMaxOnnxFrameSize, 0.0f);
        dryDelayR_.assign(kMaxOnnxFrameSize, 0.0f);
        workerInBuf_.assign(kMaxOnnxFrameSize * kMaxOnnxChannels, 0.0f);
        workerOutBuf_.reserve(kMaxOnnxFrameSize * kMaxOnnxChannels);
        startWorker();
    }

    ~OnnxRuntimeNode() override { shutdownWorker(); }

    const char* getTypeId() const noexcept override { return "ml.onnx_runtime"; }

    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"In L",     SignalType::Audio, false},
            {"In R",     SignalType::Audio, false},
            {"pathData", SignalType::Data,  false},
            {"Out L",    SignalType::Audio, true},
            {"Out R",    SignalType::Audio, true},
            {"CV 1",     SignalType::CV,    true},
            {"CV 2",     SignalType::CV,    true},
            {"CV 3",     SignalType::CV,    true},
            {"CV 4",     SignalType::CV,    true},
            {"Ready",    SignalType::CV,    true},
        };
        return kPorts;
    }

    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"frameSize",    "Frame Size",   0.0f,   4.0f,  2.0f, 1.0f, "",   "256|512|1024|2048|4096", 1.0f},
            {"channels",     "Channels",     0.0f,   1.0f,  0.0f, 1.0f, "",   "Mono|Stereo",            1.0f},
            {"inputGainDb",  "Input Gain",  -24.0f, 24.0f,  0.0f, 1.0f, "dB", "",                       0.0f},
            {"outputGainDb", "Output Gain", -24.0f, 24.0f,  0.0f, 1.0f, "dB", "",                       0.0f},
            {"mix",          "Mix",          0.0f,   1.0f,  1.0f, 1.0f, "",   "",                       0.0f},
            {"threads",      "Threads",      1.0f,   4.0f,  1.0f, 1.0f, "",   "",                       1.0f},
            {"device",       "Device",       0.0f,   2.0f,  0.0f, 1.0f, "",   "Auto|CPU|DirectML",      1.0f},
        };
        return kParams;
    }

    uint32_t getLatencySamples() const noexcept override
    {
        return frameSize_.load(std::memory_order_relaxed);
    }

    void prepare(double sampleRate, size_t) override
    {
        hostSampleRate_.store(std::max(8000.0, sampleRate), std::memory_order_relaxed);
        processingEnabled_.store(false, std::memory_order_release);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(2000);
        while (inFrame_.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));

        inRing_.allocate(kRingCapacity);
        outRing_.allocate(kRingCapacity);
        dryDelayL_.assign(kMaxOnnxFrameSize, 0.0f);
        dryDelayR_.assign(kMaxOnnxFrameSize, 0.0f);
        dryWritePos_ = 0;
        if (readyAtom_.load(std::memory_order_acquire)
            && stageAtom_.load(std::memory_order_acquire) == static_cast<int32_t>(OnnxIoKind::Audio)) {
            const uint32_t fs = frameSize_.load(std::memory_order_relaxed);
            const uint32_t ch = channels_.load(std::memory_order_relaxed);
            outRing_.prefillZeros(static_cast<size_t>(fs) * static_cast<size_t>(ch));
        }
        processingEnabled_.store(true, std::memory_order_release);
    }

    void reset() noexcept override
    {
        pendingAudioReset_.store(true, std::memory_order_release);
        pendingWorkerReset_.store(true, std::memory_order_release);
    }

    void setParameter(uint32_t idx, float value) noexcept override
    {
        switch (idx) {
        case 0: {
            const uint32_t nextFs = frameSizeFromChoice(value);
            if (nextFs != frameSize_.exchange(nextFs, std::memory_order_relaxed))
                rebuildRequested_.store(true, std::memory_order_release);
            break;
        }
        case 1: {
            const uint32_t nextCh = (value >= 0.5f) ? 2u : 1u;
            if (nextCh != channels_.exchange(nextCh, std::memory_order_relaxed))
                rebuildRequested_.store(true, std::memory_order_release);
            break;
        }
        case 2: inputGainDb_.store(std::clamp(value, -24.0f, 24.0f), std::memory_order_relaxed); break;
        case 3: outputGainDb_.store(std::clamp(value, -24.0f, 24.0f), std::memory_order_relaxed); break;
        case 4: mix_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed); break;
        case 5: {
            const int nextThr = std::clamp(static_cast<int>(std::lround(value)), 1, 4);
            if (nextThr != threads_.exchange(nextThr, std::memory_order_relaxed))
                rebuildRequested_.store(true, std::memory_order_release);
            break;
        }
        case 6: {
            const int nextDev = std::clamp(static_cast<int>(std::lround(value)), 0, 2);
            if (nextDev != devicePref_.exchange(nextDev, std::memory_order_relaxed))
                rebuildRequested_.store(true, std::memory_order_release);
            break;
        }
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

    std::string_view getProgramSource() const noexcept override { return configuredPathView_; }

    void setAllowedSandboxRoots(std::vector<std::string> roots) override
    {
        std::lock_guard<std::mutex> lock(configMutex_);
        allowedRoots_ = std::move(roots);
    }

    bool waitForPendingWork(int timeoutMs = 2000) override
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        while (pendingLoad_.load(std::memory_order_acquire)
               || loading_.load(std::memory_order_acquire)
               || rebuildRequested_.load(std::memory_order_acquire)
               || inFrame_.load(std::memory_order_acquire)
               || (readyAtom_.load(std::memory_order_acquire)
                   && inRing_.available() >= static_cast<size_t>(frameSize_.load(std::memory_order_relaxed))
                                                 * static_cast<size_t>(channels_.load(std::memory_order_relaxed)))) {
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

        const float* inL = inputs[0].audioOrCv.data();
        const float* inR = inputs[1].audioOrCv.data();
        float* outL = outputs[0].audioOrCv.data();
        float* outR = outputs[1].audioOrCv.data();

        const bool ready = readyAtom_.load(std::memory_order_acquire)
            && processingEnabled_.load(std::memory_order_acquire);
        const int32_t stage = stageAtom_.load(std::memory_order_acquire);
        const uint32_t fs = activeFrameSize_.load(std::memory_order_acquire);
        const uint32_t ch = activeChannels_.load(std::memory_order_acquire);
        if (pendingAudioReset_.exchange(false, std::memory_order_acq_rel)) {
            std::fill(dryDelayL_.begin(), dryDelayL_.end(), 0.0f);
            std::fill(dryDelayR_.begin(), dryDelayR_.end(), 0.0f);
            dryWritePos_ = 0;
            if (ready && stage == static_cast<int32_t>(OnnxIoKind::Audio)) {
                outRing_.readIdx.store(outRing_.writeIdx.load(std::memory_order_acquire), std::memory_order_release);
            }
        }
        const float inGain = std::pow(10.0f, inputGainDb_.load(std::memory_order_relaxed) / 20.0f);
        const float outGain = std::pow(10.0f, outputGainDb_.load(std::memory_order_relaxed) / 20.0f);
        const float mix = mix_.load(std::memory_order_relaxed);

        float inPk = 0.0f;
        float outPk = 0.0f;
        const size_t dLen = std::max<size_t>(1, std::min<size_t>(fs, dryDelayL_.size()));

        for (size_t i = 0; i < n; ++i) {
            const float dl = sanitizeSample(inL[i]);
            const float dr = sanitizeSample(inR[i]);
            inPk = std::max(inPk, std::max(std::abs(dl), std::abs(dr)));

            const size_t rPos = (dryWritePos_ + dryDelayL_.size() - dLen) % dryDelayL_.size();
            const float ddL = dryDelayL_[rPos];
            const float ddR = dryDelayR_[rPos];
            dryDelayL_[dryWritePos_] = dl;
            dryDelayR_[dryWritePos_] = dr;
            dryWritePos_ = (dryWritePos_ + 1) % dryDelayL_.size();

            if (!ready) {
                outL[i] = dl;
                outR[i] = dr;
                outPk = std::max(outPk, std::max(std::abs(dl), std::abs(dr)));
                continue;
            }

            if (ch == 1u) {
                (void)inRing_.push(std::clamp(0.5f * (dl + dr) * inGain, -8.0f, 8.0f));
            } else {
                (void)inRing_.push(std::clamp(dl * inGain, -8.0f, 8.0f));
                (void)inRing_.push(std::clamp(dr * inGain, -8.0f, 8.0f));
            }

            float wl = ddL;
            float wr = ddR;
            if (stage == static_cast<int32_t>(OnnxIoKind::Audio)) {
                float sL = 0.0f, sR = 0.0f;
                const bool okL = outRing_.pop(sL);
                const bool okR = (ch == 2u) ? outRing_.pop(sR) : okL;
                if (okL && okR) {
                    wl = sanitizeSample(sL * outGain);
                    wr = sanitizeSample((ch == 2u ? sR : sL) * outGain);
                } else {
                    underruns_.fetch_add(1u, std::memory_order_relaxed);
                }
            }

            const float ol = sanitizeSample(ddL * (1.0f - mix) + wl * mix);
            const float or_ = sanitizeSample(ddR * (1.0f - mix) + wr * mix);
            outL[i] = ol;
            outR[i] = or_;
            outPk = std::max(outPk, std::max(std::abs(ol), std::abs(or_)));
        }

        // Fill CV 1..4 (output indices 2..5) and Ready (output index 6)
        for (size_t c = 0; c < 4; ++c) {
            if (outputs.size() > 2 + c) {
                const float cvVal = sanitizeSample(cvOut_[c].load(std::memory_order_relaxed));
                std::fill_n(outputs[2 + c].audioOrCv.data(), n, cvVal);
            }
        }
        if (outputs.size() > 6) {
            const float rdy = ready ? 1.0f : 0.0f;
            std::fill_n(outputs[6].audioOrCv.data(), n, rdy);
        }

        inPeakAtom_.store(inPk, std::memory_order_relaxed);
        outPeakAtom_.store(outPk, std::memory_order_relaxed);
        audioEpoch_.store(enterEpoch + 2u, std::memory_order_seq_cst);
    }

    bool readVisualTelemetry(NodeVisualTelemetry& out) const noexcept override
    {
        out.primaryValue = inPeakAtom_.load(std::memory_order_relaxed);
        out.secondaryValue = outPeakAtom_.load(std::memory_order_relaxed);
        out.stage = stageAtom_.load(std::memory_order_acquire);
        out.phase = hasError_.load(std::memory_order_acquire) ? 1.0f : 0.0f;
        out.packedColor = std::min<uint32_t>(lastInferenceUs_.load(std::memory_order_relaxed), 9999999u);
        return true;
    }

    std::string readTextOutput(uint32_t portIdx) const override
    {
        if (portIdx == 3) {
            std::lock_guard<std::mutex> lock(configMutex_);
            return configuredPath_;
        }
        if (portIdx == 4)
            return std::to_string(underruns_.load(std::memory_order_relaxed));
        std::lock_guard<std::mutex> lock(statusMutex_);
        if (portIdx == 0) return modelName_;
        if (portIdx == 1) return ioSummary_;
        if (portIdx == 2) return statusMessage_;
        return {};
    }

private:
    void queueModelLoad(std::string_view src)
    {
        {
            std::lock_guard<std::mutex> lock(workerMutex_);
            queuedJob_.sourcePath = std::string(src);
            queuedJob_.frameSize = frameSize_.load(std::memory_order_relaxed);
            queuedJob_.channels = channels_.load(std::memory_order_relaxed);
            queuedJob_.threads = threads_.load(std::memory_order_relaxed);
            queuedJob_.devicePref = static_cast<onnx::OnnxDevicePreference>(devicePref_.load(std::memory_order_relaxed));
            hasJob_ = true;
            rebuildRequested_.store(false, std::memory_order_release);
            pendingLoad_.store(true, std::memory_order_release);
        }
    }

    void startWorker()
    {
        std::lock_guard<std::mutex> lock(workerMutex_);
        if (worker_.joinable()) return;
        quitWorker_ = false;
        worker_ = std::thread([this]() { workerLoop(); });
    }

    void shutdownWorker()
    {
        {
            std::lock_guard<std::mutex> lock(workerMutex_);
            if (!worker_.joinable()) return;
            quitWorker_ = true;
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
        while (inFrame_.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        if (worker_.joinable())
            worker_.join();
    }

    void handleLoadJob(const OnnxJob& job)
    {
        loading_.store(true, std::memory_order_release);
        pendingLoad_.store(false, std::memory_order_release);
        readyAtom_.store(false, std::memory_order_release);

        if (job.sourcePath.empty()) {
            workerSnap_.reset();
            hasError_.store(false, std::memory_order_release);
            stageAtom_.store(static_cast<int32_t>(OnnxIoKind::None), std::memory_order_release);
            std::lock_guard<std::mutex> sl(statusMutex_);
            modelName_.clear();
            ioSummary_.clear();
            statusMessage_.clear();
            loading_.store(false, std::memory_order_release);
            return;
        }

        std::vector<std::string> roots;
        {
            std::lock_guard<std::mutex> cl(configMutex_);
            roots = allowedRoots_;
        }

        std::string loadErr;
        std::unique_ptr<onnx::OnnxSessionHandle> session;
        const auto embeddedSpan = EmbeddedAudioRegistry::findAsset(job.sourcePath);
        if (!embeddedSpan.empty()) {
            session = onnx::createSessionFromMemory(embeddedSpan, job.sourcePath, job.threads, loadErr, job.devicePref);
        } else {
            std::string resolved, sbErr;
            if (!PathSandbox::validatePath(job.sourcePath, resolved, sbErr, roots)) {
                setLoadError(sbErr);
                return;
            }
            session = onnx::createSessionFromFile(resolved, job.threads, loadErr, job.devicePref);
        }

        if (!session) {
            setLoadError(loadErr);
            return;
        }

        const auto layout = resolveOnnxIoLayout(session->inputDims, session->outputDims, job.frameSize, job.channels);
        if (!layout.valid) {
            setLoadError(layout.errorMessage);
            return;
        }

        auto snap = std::make_unique<OnnxSnapshot>();
        snap->session = std::move(session);
        snap->layout = layout;
        snap->frameSize = job.frameSize;
        snap->channels = job.channels;
        snap->threads = job.threads;
        snap->sourcePath = job.sourcePath;

        {
            std::lock_guard<std::mutex> sl(statusMutex_);
            modelName_ = snap->session->modelName;
            ioSummary_ = snap->layout.summary;
            statusMessage_ = "Ready [" + snap->session->activeProvider + "]";
        }
        const auto epochDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(50);
        while ((audioEpoch_.load(std::memory_order_seq_cst) & 1u) != 0u
               && std::chrono::steady_clock::now() < epochDeadline) {
            std::this_thread::yield();
        }
        inRing_.clear();
        outRing_.clear();
        if (snap->layout.kind == OnnxIoKind::Audio)
            outRing_.prefillZeros(static_cast<size_t>(snap->frameSize) * static_cast<size_t>(snap->channels));

        hasError_.store(false, std::memory_order_release);
        stageAtom_.store(static_cast<int32_t>(snap->layout.kind), std::memory_order_release);
        workerSnap_ = std::move(snap);
        activeFrameSize_.store(static_cast<uint32_t>(job.frameSize), std::memory_order_release);
        activeChannels_.store(static_cast<uint32_t>(job.channels), std::memory_order_release);
        readyAtom_.store(true, std::memory_order_release);
        loading_.store(false, std::memory_order_release);
    }

    void setLoadError(const std::string& msg)
    {
        workerSnap_.reset();
        hasError_.store(true, std::memory_order_release);
        stageAtom_.store(static_cast<int32_t>(OnnxIoKind::Error), std::memory_order_release);
        std::lock_guard<std::mutex> sl(statusMutex_);
        ioSummary_.clear();
        statusMessage_ = msg.empty() ? "ONNX load failed" : msg;
        loading_.store(false, std::memory_order_release);
    }

    void workerLoop()
    {
        for (;;) {
            try {
                if (pendingWorkerReset_.exchange(false, std::memory_order_acq_rel)) {
                    inRing_.readIdx.store(inRing_.writeIdx.load(std::memory_order_acquire), std::memory_order_release);
                    std::fill(workerInBuf_.begin(), workerInBuf_.end(), 0.0f);
                    std::fill(workerOutBuf_.begin(), workerOutBuf_.end(), 0.0f);
                }
                bool gotJob = false;
                OnnxJob job;
                {
                    std::lock_guard<std::mutex> lock(workerMutex_);
                    if (quitWorker_) return;
                    if (hasJob_) {
                        job = std::move(queuedJob_);
                        hasJob_ = false;
                        gotJob = true;
                    }
                }
                if (gotJob) {
                    handleLoadJob(job);
                    continue;
                }
                if (rebuildRequested_.exchange(false, std::memory_order_acq_rel)) {
                    std::string curPath;
                    {
                        std::lock_guard<std::mutex> cl(configMutex_);
                        curPath = configuredPath_;
                    }
                    if (!curPath.empty()) {
                        handleLoadJob(OnnxJob{
                            curPath,
                            frameSize_.load(std::memory_order_relaxed),
                            channels_.load(std::memory_order_relaxed),
                            threads_.load(std::memory_order_relaxed),
                            static_cast<onnx::OnnxDevicePreference>(devicePref_.load(std::memory_order_relaxed))
                        });
                        continue;
                    }
                }

            if (workerSnap_ && workerSnap_->session && processingEnabled_.load(std::memory_order_acquire)) {
                const size_t fs = workerSnap_->frameSize;
                const size_t ch = workerSnap_->channels;
                const size_t needed = fs * ch;
                if (inRing_.available() >= needed) {
                    inFrame_.store(true, std::memory_order_release);
                    for (size_t i = 0; i < fs; ++i) {
                        for (size_t c = 0; c < ch; ++c) {
                            float s = 0.0f;
                            (void)inRing_.pop(s);
                            workerInBuf_[c * fs + i] = s;
                        }
                    }

                    std::string runErr;
                    const auto t0 = std::chrono::steady_clock::now();
                    const bool ok = workerSnap_->session->runFloat(
                        workerSnap_->layout.inputShape,
                        std::span<const float>(workerInBuf_.data(), needed),
                        workerOutBuf_,
                        runErr);
                    const auto elapsedUs = static_cast<uint64_t>(
                        std::chrono::duration_cast<std::chrono::microseconds>(
                            std::chrono::steady_clock::now() - t0).count());
                    lastInferenceUs_.store(static_cast<uint32_t>(std::min<uint64_t>(elapsedUs, 0xFFFFFFFFull)),
                                           std::memory_order_relaxed);
                    const double budgetUs = (static_cast<double>(fs) / hostSampleRate_.load(std::memory_order_relaxed)) * 1.0e6;
                    if (static_cast<double>(elapsedUs) > budgetUs)
                        overruns_.fetch_add(1u, std::memory_order_relaxed);

                    if (ok) {
                        if (workerSnap_->layout.kind == OnnxIoKind::Audio && workerOutBuf_.size() >= needed) {
                            for (size_t i = 0; i < fs; ++i) {
                                for (size_t c = 0; c < ch; ++c)
                                    (void)outRing_.push(workerOutBuf_[c * fs + i]);
                            }
                        } else if (workerSnap_->layout.kind == OnnxIoKind::CvVector) {
                            const size_t nCv = std::min<size_t>(4u, workerOutBuf_.size());
                            for (size_t c = 0; c < nCv; ++c)
                                cvOut_[c].store(sanitizeSample(workerOutBuf_[c]), std::memory_order_release);
                        }
                    } else {
                        hasError_.store(true, std::memory_order_release);
                        std::lock_guard<std::mutex> sl(statusMutex_);
                        statusMessage_ = runErr;
                    }
                    inFrame_.store(false, std::memory_order_release);
                    continue;
                }
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            } catch (...) {
                setLoadError("ONNX worker caught unexpected exception");
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
        }
    }

    mutable std::mutex configMutex_;
    std::string configuredPath_;
    std::string configuredPathView_;
    std::vector<std::string> allowedRoots_;

    mutable std::mutex statusMutex_;
    std::string modelName_;
    std::string ioSummary_;
    std::string statusMessage_;

    std::atomic<uint32_t> frameSize_{1024u};
    std::atomic<uint32_t> channels_{1u};
    std::atomic<uint32_t> activeFrameSize_{1024u};
    std::atomic<uint32_t> activeChannels_{1u};
    std::atomic<bool> pendingAudioReset_{false};
    std::atomic<bool> pendingWorkerReset_{false};
    std::atomic<float> inputGainDb_{0.0f};
    std::atomic<float> outputGainDb_{0.0f};
    std::atomic<float> mix_{1.0f};
    std::atomic<int> threads_{1};
    std::atomic<int> devicePref_{0};
    std::atomic<double> hostSampleRate_{48000.0};

    std::atomic<bool> processingEnabled_{true};
    std::atomic<bool> readyAtom_{false};
    std::atomic<bool> hasError_{false};
    std::atomic<int32_t> stageAtom_{0};
    std::atomic<bool> inFrame_{false};
    std::atomic<bool> rebuildRequested_{false};
    std::atomic<uint32_t> lastInferenceUs_{0};
    std::atomic<uint64_t> underruns_{0};
    std::atomic<uint64_t> overruns_{0};
    std::atomic<uint64_t> audioEpoch_{0};
    std::atomic<float> inPeakAtom_{0.0f};
    std::atomic<float> outPeakAtom_{0.0f};
    std::array<std::atomic<float>, 4> cvOut_{};

    FloatSpscRing inRing_;
    FloatSpscRing outRing_;
    std::vector<float> dryDelayL_;
    std::vector<float> dryDelayR_;
    size_t dryWritePos_ = 0;

    std::vector<float> workerInBuf_;
    std::vector<float> workerOutBuf_;
    std::unique_ptr<OnnxSnapshot> workerSnap_;

    std::mutex workerMutex_;
    OnnxJob queuedJob_;
    bool hasJob_ = false;
    bool quitWorker_ = false;
    std::atomic<bool> pendingLoad_{false};
    std::atomic<bool> loading_{false};
    std::thread worker_;
};

void register_ml_onnx_runtime(NodeRegistry& registry)
{
    registry.registerType<OnnxRuntimeNode>("ONNX Runtime", "Effects");
}

} // namespace plugit::nodes
