#include "plugit/nodes/Vst3AudioBridge.h"

#include <algorithm>
#include <cmath>
#include <thread>

namespace plugit::nodes {

using namespace plugit::core::host;

void Vst3AudioBridge::attachSession(SharedAudioBlock* sharedAudio,
                                    OsNamedSignal* reqSignal,
                                    OsNamedSignal* doneSignal) noexcept
{
    attached_.store(false, std::memory_order_release);
    waitForAudioIdle();

    sharedAudio_.store(sharedAudio, std::memory_order_release);
    reqSignal_.store(reqSignal, std::memory_order_release);
    doneSignal_.store(doneSignal, std::memory_order_release);
    hasLastSentCv_.fill(false);
    deltaReadPos_.store(deltaWritePos_.load(std::memory_order_acquire), std::memory_order_release);
    clearFaultFlags();
    attached_.store(sharedAudio != nullptr && reqSignal != nullptr && doneSignal != nullptr,
                    std::memory_order_release);
}

void Vst3AudioBridge::detachSession() noexcept
{
    attached_.store(false, std::memory_order_release);
    waitForAudioIdle();
    sharedAudio_.store(nullptr, std::memory_order_release);
    reqSignal_.store(nullptr, std::memory_order_release);
    doneSignal_.store(nullptr, std::memory_order_release);
}

void Vst3AudioBridge::waitForAudioIdle() const noexcept
{
    for (int spin = 0; spin < 2000; ++spin) {
        if (activeReaderCount_.load(std::memory_order_acquire) <= 0) return;
        std::this_thread::yield();
    }
}

void Vst3AudioBridge::pushParamDelta(uint32_t paramIndex, float normalizedValue) noexcept
{
    const uint32_t w = deltaWritePos_.load(std::memory_order_relaxed);
    const uint32_t r = deltaReadPos_.load(std::memory_order_acquire);
    if ((w - r) >= kDeltaRingCapacity) return; // Drop oldest overflow gracefully without allocating
    deltaRing_[w % kDeltaRingCapacity] = QueuedDelta{paramIndex, std::clamp(normalizedValue, 0.0f, 1.0f)};
    deltaWritePos_.store(w + 1, std::memory_order_release);
}

void Vst3AudioBridge::writeFallbackOutputs(size_t numSamples,
                                           UnusedOutputMode unusedMode,
                                           const float* const* inChannels,
                                           uint32_t numInChannels,
                                           float* const* outChannels,
                                           uint32_t numOutChannels) noexcept
{
    for (uint32_t ch = 0; ch < numOutChannels; ++ch) {
        if (outChannels[ch] == nullptr) continue;
        if (unusedMode == UnusedOutputMode::Pass && ch < numInChannels && inChannels[ch] != nullptr) {
            std::copy_n(inChannels[ch], numSamples, outChannels[ch]);
        } else {
            std::fill_n(outChannels[ch], numSamples, 0.0f);
        }
    }
}

void Vst3AudioBridge::processBlockLockFree(
    double sampleRate,
    size_t numSamples,
    double bpm,
    uint64_t samplePosition,
    bool isPlaying,
    bool bypassed,
    BypassTailMode tailMode,
    UnusedOutputMode unusedMode,
    const float* const* inChannels,
    uint32_t numInChannels,
    float* const* outChannels,
    uint32_t numOutChannels,
    std::span<const plugit::core::MidiEvent> midiIn,
    std::span<plugit::core::MidiEvent> midiOut,
    size_t& outMidiCount,
    const float* pairedCvValues,
    const uint32_t* pairedParamIndices,
    uint32_t numPairedCv,
    float* outParamReadbacks,
    uint32_t numReadbacks) noexcept
{
    outMidiCount = 0;

    struct ReaderGuard {
        std::atomic<int32_t>& cnt;
        explicit ReaderGuard(std::atomic<int32_t>& c) noexcept : cnt(c) {
            cnt.fetch_add(1, std::memory_order_acq_rel);
        }
        ~ReaderGuard() noexcept {
            cnt.fetch_sub(1, std::memory_order_acq_rel);
        }
    } guard(activeReaderCount_);

    const size_t clampedSamples = std::min(numSamples, static_cast<size_t>(kVst3MaxHostBlockFrames));
    const uint32_t clampedInCh = std::min(numInChannels, kVst3MaxAudioChannels);
    const uint32_t clampedOutCh = std::min(numOutChannels, kVst3MaxAudioChannels);

    if (!attached_.load(std::memory_order_acquire)) {
        writeFallbackOutputs(clampedSamples, unusedMode, inChannels, clampedInCh, outChannels, clampedOutCh);
        return;
    }

    auto* audio = sharedAudio_.load(std::memory_order_acquire);
    auto* reqSig = reqSignal_.load(std::memory_order_acquire);
    auto* doneSig = doneSignal_.load(std::memory_order_acquire);
    if (audio == nullptr || reqSig == nullptr || doneSig == nullptr) {
        writeFallbackOutputs(clampedSamples, unusedMode, inChannels, clampedInCh, outChannels, clampedOutCh);
        return;
    }

    const auto state = static_cast<WorkerState>(audio->header.workerState.load(std::memory_order_acquire));
    lastWorkerState_.store(static_cast<uint32_t>(state), std::memory_order_relaxed);
    lastWorkerPid_.store(audio->header.workerPid.load(std::memory_order_relaxed), std::memory_order_relaxed);

    if (state == WorkerState::Crashed || state == WorkerState::HangDetected || state == WorkerState::ShuttingDown) {
        if (state == WorkerState::Crashed) crashTripped_.store(true, std::memory_order_release);
        if (state == WorkerState::HangDetected) hangTripped_.store(true, std::memory_order_release);
        writeFallbackOutputs(clampedSamples, bypassed ? UnusedOutputMode::Pass : unusedMode,
                             inChannels, clampedInCh, outChannels, clampedOutCh);
        return;
    }

    const uint64_t tStartUs = monotonicNowMicroseconds();

    // Populate audio input channels cleanly into shared memory.
    for (uint32_t ch = 0; ch < clampedInCh; ++ch) {
        if (inChannels[ch] != nullptr) {
            std::copy_n(inChannels[ch], clampedSamples, audio->inputAudio[ch]);
        } else {
            std::fill_n(audio->inputAudio[ch], clampedSamples, 0.0f);
        }
    }

    // Copy MIDI inputs.
    const uint32_t midiCount = static_cast<uint32_t>(std::min(midiIn.size(), static_cast<size_t>(kVst3MaxMidiEvents)));
    for (uint32_t i = 0; i < midiCount; ++i) {
        auto& dst = audio->inputMidi[i];
        dst.status = midiIn[i].status;
        dst.data1 = midiIn[i].data1;
        dst.data2 = midiIn[i].data2;
        dst.channel = static_cast<uint8_t>((midiIn[i].status & 0x0Fu) + 1u);
        dst.sampleOffset = std::min(midiIn[i].sampleOffset,
                                    clampedSamples > 0 ? static_cast<uint32_t>(clampedSamples - 1) : 0u);
    }

    // Drain SPSC parameter deltas + paired CV pin changes without allocations.
    uint32_t outDeltaCount = 0;
    uint32_t r = deltaReadPos_.load(std::memory_order_relaxed);
    const uint32_t w = deltaWritePos_.load(std::memory_order_acquire);
    while (r != w && outDeltaCount < kVst3MaxParamDeltas) {
        const auto& item = deltaRing_[r % kDeltaRingCapacity];
        auto& dst = audio->inputParamDeltas[outDeltaCount++];
        dst.paramIndex = item.paramIndex;
        dst.normalizedValue = item.normalizedValue;
        dst.sampleOffset = 0;
        dst.flags = 0;
        ++r;
    }
    deltaReadPos_.store(r, std::memory_order_release);

    const uint32_t cvCount = std::min(numPairedCv, kVst3MaxPairedParams);
    for (uint32_t i = 0; i < cvCount && outDeltaCount < kVst3MaxParamDeltas; ++i) {
        if (pairedCvValues == nullptr || pairedParamIndices == nullptr) break;
        const float val = std::clamp(pairedCvValues[i], 0.0f, 1.0f);
        if (!hasLastSentCv_[i] || std::abs(val - lastSentPairedCv_[i]) > 1e-5f) {
            hasLastSentCv_[i] = true;
            lastSentPairedCv_[i] = val;
            auto& dst = audio->inputParamDeltas[outDeltaCount++];
            dst.paramIndex = pairedParamIndices[i];
            dst.normalizedValue = val;
            dst.sampleOffset = 0;
            dst.flags = 0;
        }
    }

    audio->header.inputMidiCount.store(midiCount, std::memory_order_relaxed);
    audio->header.inputParamDeltaCount.store(outDeltaCount, std::memory_order_relaxed);
    audio->header.numSamples.store(static_cast<uint32_t>(clampedSamples), std::memory_order_relaxed);
    audio->header.activeInputChannels.store(clampedInCh, std::memory_order_relaxed);
    audio->header.activeOutputChannels.store(clampedOutCh, std::memory_order_relaxed);
    audio->header.bypassTailMode.store(static_cast<uint32_t>(tailMode), std::memory_order_relaxed);
    audio->header.unusedOutputMode.store(static_cast<uint32_t>(unusedMode), std::memory_order_relaxed);

    auto& tr = audio->header.transport;
    const double sr = sampleRate > 0.0 ? sampleRate : 48000.0;
    tr.sampleRate = sr;
    tr.bpm = bpm > 1.0 ? bpm : 120.0;
    tr.timeInSamples = static_cast<int64_t>(samplePosition);
    const double secPerBeat = 60.0 / tr.bpm;
    tr.ppqPosition = (static_cast<double>(samplePosition) / sr) / secPerBeat;
    tr.barStartPpq = std::floor(tr.ppqPosition / 4.0) * 4.0;
    tr.timeSigNumerator = 4;
    tr.timeSigDenominator = 4;
    tr.isPlaying = isPlaying ? 1 : 0;
    tr.bypassed = bypassed ? 1 : 0;

    // Publish request sequence & wake worker.
    const uint64_t nextSeq = audio->header.requestSeq.load(std::memory_order_relaxed) + 1ull;
    audio->header.requestSeq.store(nextSeq, std::memory_order_release);
    reqSig->signal();

    // Calibrated deadline watchdog: max(25ms, 0.85 * blockPeriod) unless explicitly overridden.
    uint32_t deadlineMs = deadlineOverrideMs_.load(std::memory_order_acquire);
    if (deadlineMs == 0) {
        const double blockPeriodMs = (static_cast<double>(clampedSamples) * 1000.0) / sr;
        deadlineMs = std::max(25u, static_cast<uint32_t>(blockPeriodMs * 0.85));
    }

    bool completed = (audio->header.responseSeq.load(std::memory_order_acquire) >= nextSeq);
    if (!completed) {
        // Re-check loop with doneSig so spurious early signal never trips a false timeout.
        const uint64_t deadlineUs = tStartUs + static_cast<uint64_t>(deadlineMs) * 1000ull;
        while (!completed) {
            const uint64_t nowUs = monotonicNowMicroseconds();
            if (nowUs >= deadlineUs) break;
            const uint32_t remMs = std::max(1u, static_cast<uint32_t>((deadlineUs - nowUs + 999ull) / 1000ull));
            (void)doneSig->waitForMs(remMs);
            completed = (audio->header.responseSeq.load(std::memory_order_acquire) >= nextSeq);
            const auto curState = static_cast<WorkerState>(audio->header.workerState.load(std::memory_order_acquire));
            if (curState == WorkerState::Crashed) {
                crashTripped_.store(true, std::memory_order_release);
                break;
            }
        }
    }

    if (!completed) {
        // Watchdog tripped (hang or mid-block crash) — stamp fault and never stall DAW audio thread.
        const auto curState = static_cast<WorkerState>(audio->header.workerState.load(std::memory_order_acquire));
        if (curState == WorkerState::Crashed) {
            crashTripped_.store(true, std::memory_order_release);
        } else {
            audio->header.workerState.store(static_cast<uint32_t>(WorkerState::HangDetected), std::memory_order_release);
            hangTripped_.store(true, std::memory_order_release);
        }
        audio->header.timeoutCounter.fetch_add(1u, std::memory_order_relaxed);
        timeoutCount_.fetch_add(1u, std::memory_order_relaxed);
        writeFallbackOutputs(clampedSamples, bypassed ? UnusedOutputMode::Pass : unusedMode,
                             inChannels, clampedInCh, outChannels, clampedOutCh);
        return;
    }

    // Copy sanitized audio outputs back to graph spans.
    for (uint32_t ch = 0; ch < clampedOutCh; ++ch) {
        if (outChannels[ch] == nullptr) continue;
        for (size_t s = 0; s < clampedSamples; ++s) {
            const float v = audio->outputAudio[ch][s];
            outChannels[ch][s] = std::isfinite(v) ? v : 0.0f;
        }
    }

    // Copy outgoing MIDI events.
    const uint32_t outMidiCap = static_cast<uint32_t>(midiOut.size());
    const uint32_t availMidi = std::min(audio->header.outputMidiCount.load(std::memory_order_acquire),
                                        kVst3MaxMidiEvents);
    const uint32_t copyMidi = std::min(availMidi, outMidiCap);
    for (uint32_t i = 0; i < copyMidi; ++i) {
        midiOut[i].status = audio->outputMidi[i].status;
        midiOut[i].data1 = audio->outputMidi[i].data1;
        midiOut[i].data2 = audio->outputMidi[i].data2;
        midiOut[i].sampleOffset = audio->outputMidi[i].sampleOffset;
    }
    outMidiCount = copyMidi;

    // Copy Read-Only / Parameter readbacks cleanly.
    const uint32_t rbCount = std::min({numReadbacks,
                                       audio->paramReadbackCount.load(std::memory_order_acquire),
                                       kVst3MaxPairedParams});
    if (outParamReadbacks != nullptr) {
        for (uint32_t i = 0; i < rbCount; ++i) {
            outParamReadbacks[i] = audio->paramReadback[i].load(std::memory_order_relaxed);
        }
    }

    const uint32_t rttUs = static_cast<uint32_t>(monotonicNowMicroseconds() - tStartUs);
    const uint32_t workerUs = audio->header.workerProcessTimeUs.load(std::memory_order_relaxed);
    lastRoundTripUs_.store(rttUs, std::memory_order_relaxed);
    lastWorkerTimeUs_.store(workerUs, std::memory_order_relaxed);
    lastLatencySamples_.store(audio->header.latencySamples.load(std::memory_order_relaxed), std::memory_order_relaxed);
    lastWorkerState_.store(audio->header.workerState.load(std::memory_order_relaxed), std::memory_order_relaxed);
    totalBlocks_.fetch_add(1u, std::memory_order_relaxed);

    const float blockBudgetUs = static_cast<float>((static_cast<double>(clampedSamples) * 1e6) / sr);
    const float instantCpu = blockBudgetUs > 1.0f ? (static_cast<float>(rttUs) / blockBudgetUs) : 0.0f;
    const float prevCpu = smoothedCpuFrac_.load(std::memory_order_relaxed);
    smoothedCpuFrac_.store(prevCpu * 0.9f + instantCpu * 0.1f, std::memory_order_relaxed);
}

BridgeTelemetrySnapshot Vst3AudioBridge::readTelemetry() const noexcept
{
    BridgeTelemetrySnapshot snap;
    snap.connected = attached_.load(std::memory_order_acquire);
    snap.workerState = static_cast<WorkerState>(lastWorkerState_.load(std::memory_order_relaxed));
    snap.workerPid = lastWorkerPid_.load(std::memory_order_relaxed);
    snap.latencySamples = lastLatencySamples_.load(std::memory_order_relaxed);
    snap.lastRoundTripUs = lastRoundTripUs_.load(std::memory_order_relaxed);
    snap.workerProcessTimeUs = lastWorkerTimeUs_.load(std::memory_order_relaxed);
    snap.timeoutCount = timeoutCount_.load(std::memory_order_relaxed);
    snap.totalBlocks = totalBlocks_.load(std::memory_order_relaxed);
    snap.estimatedCpuFraction = smoothedCpuFrac_.load(std::memory_order_relaxed);
    snap.hangTripped = hangTripped_.load(std::memory_order_acquire);
    snap.crashTripped = crashTripped_.load(std::memory_order_acquire);
    return snap;
}

void Vst3AudioBridge::clearFaultFlags() noexcept
{
    hangTripped_.store(false, std::memory_order_release);
    crashTripped_.store(false, std::memory_order_release);
}

} // namespace plugit::nodes
