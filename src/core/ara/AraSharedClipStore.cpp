#include "plugit/core/ara/AraSharedClipStore.h"
#include "plugit/core/ara/AraClipRenderEngine.h"
#include "plugit/core/ara/AraNoteOperations.h"
#include "plugit/core/ara/AraPitchAnalyzer.h"
#include "plugit/core/ara/AraTransientDetector.h"
#include "plugit/core/dsp/DspMath.h"
#include <algorithm>
#include <cmath>

namespace plugit::core::ara {

namespace {

float hermiteSample(const float* buf, int64_t len, double pos) noexcept
{
    if (len <= 0) return 0.0f;
    const int64_t i1 = std::clamp<int64_t>(static_cast<int64_t>(std::floor(pos)), 0, len - 1);
    const int64_t i0 = std::max<int64_t>(0, i1 - 1);
    const int64_t i2 = std::min<int64_t>(len - 1, i1 + 1);
    const int64_t i3 = std::min<int64_t>(len - 1, i1 + 2);
    const float t = static_cast<float>(pos - std::floor(pos));

    const float y0 = buf[i0], y1 = buf[i1], y2 = buf[i2], y3 = buf[i3];
    const float c0 = y1;
    const float c1 = 0.5f * (y2 - y0);
    const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * t + c2) * t + c1) * t + c0;
}

} // namespace

void AraSharedClipStore::publishClip(std::unique_ptr<AraRenderedClip> nextClip)
{
    std::lock_guard<std::mutex> lock(lifecycleMutex_);
    const uint64_t nextVer = version_.fetch_add(1, std::memory_order_acq_rel) + 1;
    if (nextClip)
        nextClip->version = nextVer;

    const int64_t nSamples = nextClip ? nextClip->numSamples() : 0;
    clipNumSamples_.store(nSamples, std::memory_order_release);
    activeClip_.store(nextClip.get(), std::memory_order_seq_cst);
    const uint64_t retireEpoch = audioEpoch_.load(std::memory_order_seq_cst);
    if (ownedActive_ != nullptr)
        retired_.push_back({std::move(ownedActive_), retireEpoch});
    ownedActive_ = std::move(nextClip);
}

size_t AraSharedClipStore::reclaimRetired()
{
    std::lock_guard<std::mutex> lock(lifecycleMutex_);
    const uint64_t nowEpoch = audioEpoch_.load(std::memory_order_seq_cst);
    size_t freed = 0;
    for (auto it = retired_.begin(); it != retired_.end();) {
        const bool wasIdle = (it->retireEpoch & 1ULL) == 0ULL;
        const bool advanced = nowEpoch > it->retireEpoch;
        if (wasIdle || advanced) {
            it = retired_.erase(it);
            ++freed;
        } else {
            ++it;
        }
    }
    return freed;
}

void AraSharedClipStore::clearAll()
{
    std::lock_guard<std::mutex> lock(lifecycleMutex_);
    activeClip_.store(nullptr, std::memory_order_seq_cst);
    clipNumSamples_.store(0, std::memory_order_release);
    if (ownedActive_) {
        const uint64_t retireEpoch = audioEpoch_.load(std::memory_order_seq_cst);
        retired_.push_back(RetiredClipEntry{std::move(ownedActive_), retireEpoch});
    }
    const uint64_t nowEpoch = audioEpoch_.load(std::memory_order_seq_cst);
    for (auto it = retired_.begin(); it != retired_.end();) {
        const bool wasIdle = (it->retireEpoch & 1ULL) == 0ULL;
        const bool advanced = nowEpoch > it->retireEpoch;
        if (wasIdle || advanced)
            it = retired_.erase(it);
        else
            ++it;
    }
}

bool AraSharedClipStore::copySnapshotClip(AraRenderedClip& outCopy) const
{
    std::lock_guard<std::mutex> lock(lifecycleMutex_);
    if (!ownedActive_)
        return false;
    outCopy = *ownedActive_;
    return true;
}

void AraSharedClipStore::readStereoBlock(
    double fractionalStartSample,
    double increment,
    size_t numSamples,
    bool loopEnabled,
    int64_t loopStartSample,
    int64_t loopEndSample,
    float* outLeft,
    float* outRight,
    float& outMidiPitch,
    bool& outGateActive,
    bool& outTransientPulse) const noexcept
{
    outMidiPitch = 60.0f;
    outGateActive = false;
    outTransientPulse = false;

    ScopedClipReader reader(*this);
    const auto* clip = reader.clip();
    if (clip == nullptr || clip->numSamples() <= 0) {
        for (size_t i = 0; i < numSamples; ++i) {
            outLeft[i] = 0.0f;
            outRight[i] = 0.0f;
        }
        return;
    }

    const int64_t len = clip->numSamples();
    const int64_t lStart = std::clamp<int64_t>(loopStartSample, 0, len - 1);
    const int64_t lEnd = (loopEndSample > lStart + 16 && loopEndSample <= len) ? loopEndSample : len;
    const double loopSpan = static_cast<double>(std::max<int64_t>(1, lEnd - lStart));

    auto wrapLoop = [lStart, lEnd, loopSpan](double p) noexcept -> double {
        if (!std::isfinite(p))
            return static_cast<double>(lStart);
        double rel = std::fmod(p - static_cast<double>(lStart), loopSpan);
        if (rel < 0.0) rel += loopSpan;
        return static_cast<double>(lStart) + rel;
    };
    const double safeStart = std::isfinite(fractionalStartSample) ? fractionalStartSample : 0.0;
    const double safeInc = std::isfinite(increment) ? increment : 0.0;
    double pos = safeStart;
    for (size_t i = 0; i < numSamples; ++i) {
        if (loopEnabled && loopSpan > 1.0 && (pos >= static_cast<double>(lEnd) || pos < static_cast<double>(lStart)))
            pos = wrapLoop(pos);
        if (pos >= 0.0 && pos < static_cast<double>(len)) {
            outLeft[i] = dsp::sanitizeAudio(hermiteSample(clip->left.data(), len, pos));
            outRight[i] = dsp::sanitizeAudio(hermiteSample(clip->right.data(), len, pos));
        } else {
            outLeft[i] = 0.0f;
            outRight[i] = 0.0f;
        }
        pos += safeInc;
    }

    double wrappedStart = safeStart;
    if (loopEnabled && loopSpan > 1.0)
        wrappedStart = wrapLoop(wrappedStart);
    const int64_t centerSample = std::clamp<int64_t>(static_cast<int64_t>(std::llround(wrappedStart)), 0, len);
    for (const auto& note : clip->notes) {
        const int64_t nStart = note.startSample + note.timeOffsetSamples;
        const int64_t nEnd = note.endSample + note.timeOffsetSamples;
        if (centerSample >= nStart && centerSample <= nEnd && !note.muted) {
            outMidiPitch = note.detectedMidiPitch + note.pitchOffsetSemitones + note.fineTuneCents * 0.01f;
            outGateActive = true;
            break;
        }
    }
    const int64_t blockSpan = std::max<int64_t>(1, static_cast<int64_t>(numSamples));
    for (const auto& wm : clip->warpMarkers) {
        if (wm.targetSample >= centerSample && wm.targetSample < centerSample + blockSpan) {
            outTransientPulse = true;
            break;
        }
    }
}

AraAnalysisWorker::AraAnalysisWorker(AraSharedClipStore& store)
    : store_(store)
    , worker_([this]() { threadMain(); })
{
}

AraAnalysisWorker::~AraAnalysisWorker()
{
    {
        std::lock_guard<std::mutex> lock(jobMutex_);
        stopRequested_ = true;
        cancelFlag_.store(true, std::memory_order_release);
    }
    jobCv_.notify_all();
    if (worker_.joinable())
        worker_.join();
}

void AraAnalysisWorker::submitAnalyzeAndRender(
    AraSourceAudio source,
    AraMusicalContext musicalCtx,
    AraRenderSettings settings,
    CompletionCallback onComplete)
{
    {
        std::lock_guard<std::mutex> lock(jobMutex_);
        cancelFlag_.store(true, std::memory_order_release);
        pendingJobs_.clear();
        pendingJobs_.push_back(Job{true, std::move(source), {}, musicalCtx, settings, std::move(onComplete)});
    }
    jobCv_.notify_one();
}

void AraAnalysisWorker::submitReRender(
    AraSourceAudio source,
    AraAnalysisResult analysis,
    AraMusicalContext musicalCtx,
    AraRenderSettings settings,
    CompletionCallback onComplete)
{
    {
        std::lock_guard<std::mutex> lock(jobMutex_);
        cancelFlag_.store(true, std::memory_order_release);
        pendingJobs_.clear();
        pendingJobs_.push_back(Job{false, std::move(source), std::move(analysis), musicalCtx, settings, std::move(onComplete)});
    }
    jobCv_.notify_one();
}

void AraAnalysisWorker::threadMain()
{
    for (;;) {
        Job job;
        {
            std::unique_lock<std::mutex> lock(jobMutex_);
            jobCv_.wait(lock, [this]() { return stopRequested_ || !pendingJobs_.empty(); });
            if (stopRequested_)
                return;
            job = std::move(pendingJobs_.back());
            pendingJobs_.clear();
            cancelFlag_.store(false, std::memory_order_release);
            busy_.store(true, std::memory_order_release);
            progress_.store(0.05f, std::memory_order_release);
        }

        try {
        if (job.runAnalysis && !job.source.empty()) {
            const int64_t n = job.source.numSamples();
            std::vector<float> mono(static_cast<size_t>(n), 0.0f);
            for (int64_t i = 0; i < n; ++i)
                mono[static_cast<size_t>(i)] = 0.5f * (job.source.left[static_cast<size_t>(i)] + job.source.right[static_cast<size_t>(i)]);

            auto frames = AraPitchAnalyzer::extractPitchTrack(
                mono, job.source.sampleRate, &cancelFlag_,
                [this](float p) { progress_.store(0.05f + p * 0.45f, std::memory_order_release); });
            auto notes = AraPitchAnalyzer::segmentNotes(mono, frames, job.source.sampleRate);
            AraNoteOperations::classifyClipSibilance(mono, notes, job.source.sampleRate);
            auto markers = AraTransientDetector::detectTransients(mono, job.source.sampleRate, 0.55f, &cancelFlag_);

            int detRoot = 0;
            AraScaleType detScale = AraScaleType::Major;
            AraPitchAnalyzer::estimateKeyAndScale(notes, detRoot, detScale);
            const double detBpm = AraTransientDetector::estimateTempoBpm(markers, n, job.source.sampleRate);

            job.analysis.sampleRate = job.source.sampleRate;
            job.analysis.totalSamples = n;
            job.analysis.detectedRootPitchClass = detRoot;
            job.analysis.detectedScale = detScale;
            job.analysis.detectedTempoBpm = detBpm;
            job.analysis.notes = std::move(notes);
            job.analysis.warpMarkers = std::move(markers);
            job.analysis.chords = AraPitchAnalyzer::detectChords(
                job.analysis.notes, n, job.source.sampleRate, job.musicalCtx.tempoBpm);
            AraClipRenderEngine::buildWaveformPeaks(
                job.source.left, job.source.right, job.analysis.peaksMin, job.analysis.peaksMax);
        }

        progress_.store(0.60f, std::memory_order_release);
        if (!cancelFlag_.load(std::memory_order_acquire) && !job.source.empty()) {
            const uint64_t ver = store_.publishedVersion() + 1;
            auto rendered = AraClipRenderEngine::renderClip(
                job.source, job.analysis, job.musicalCtx, job.settings, ver, &cancelFlag_);
            if (!cancelFlag_.load(std::memory_order_acquire) && rendered) {
                AraRenderedClip snapshot = *rendered;
                store_.publishClip(std::move(rendered));
                if (job.onComplete)
                    job.onComplete(std::make_unique<AraRenderedClip>(std::move(snapshot)), job.analysis);
            }
        }
        progress_.store(1.0f, std::memory_order_release);
        busy_.store(false, std::memory_order_release);
        } catch (...) {
            busy_.store(false, std::memory_order_release);
        }
    }
}

} // namespace plugit::core::ara
