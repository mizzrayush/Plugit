#include "WorkerAudioLoop.h"

#include <algorithm>
#include <cmath>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace plugit::host_worker {

using namespace plugit::core::host;

WorkerAudioLoop::WorkerAudioLoop(SharedAudioBlock* audioBlock,
                                 OsNamedSignal* reqSignal,
                                 OsNamedSignal* doneSignal)
    : audio_(audioBlock), reqSignal_(reqSignal), doneSignal_(doneSignal)
{
    scratchBuffer_.setSize(static_cast<int>(kVst3MaxAudioChannels),
                           static_cast<int>(kVst3MaxHostBlockFrames), false, true, false);
    dryBypassScratch_.setSize(static_cast<int>(kVst3MaxAudioChannels),
                              static_cast<int>(kVst3MaxHostBlockFrames), false, true, false);
}

WorkerAudioLoop::~WorkerAudioLoop()
{
    stop();
}

void WorkerAudioLoop::start()
{
    if (running_.exchange(true)) return;
    workerThread_ = std::thread([this]() { threadEntry(); });
}

void WorkerAudioLoop::stop()
{
    if (!running_.exchange(false)) return;
    if (reqSignal_) reqSignal_->signal();
    if (workerThread_.joinable()) workerThread_.join();
}

void WorkerAudioLoop::setPluginInstance(std::shared_ptr<juce::AudioPluginInstance> plugin,
                                        double sampleRate,
                                        int blockSize)
{
    std::lock_guard<std::mutex> lock(pluginMutex_);
    plugin_ = std::move(plugin);
    sampleRate_ = sampleRate > 0.0 ? sampleRate : 48000.0;
    preparedBlockSize_ = std::clamp(blockSize, 1, static_cast<int>(kVst3MaxHostBlockFrames));
    lastAppliedSampleRate_ = 0.0;
    lastAppliedBlockSize_ = 0;
}

void WorkerAudioLoop::clearPluginInstance()
{
    std::lock_guard<std::mutex> lock(pluginMutex_);
    if (plugin_) {
        plugin_->setPlayHead(nullptr);
        plugin_->releaseResources();
    }
    plugin_.reset();
}

void WorkerAudioLoop::resetAudioState()
{
    std::lock_guard<std::mutex> lock(pluginMutex_);
    if (plugin_) plugin_->reset();
}

std::shared_ptr<juce::AudioPluginInstance> WorkerAudioLoop::currentPlugin() const
{
    std::lock_guard<std::mutex> lock(pluginMutex_);
    return plugin_;
}

void WorkerAudioLoop::threadEntry()
{
#ifdef _WIN32
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
#endif
    uint64_t lastProcessedSeq = audio_ ? audio_->header.requestSeq.load(std::memory_order_acquire) : 0;

    while (running_.load(std::memory_order_acquire)) {
        if (audio_ != nullptr) {
            const uint64_t reqSeq = audio_->header.requestSeq.load(std::memory_order_acquire);
            if (reqSeq > lastProcessedSeq) {
                lastProcessedSeq = reqSeq;
                processOneBlock();
                audio_->header.responseSeq.store(lastProcessedSeq, std::memory_order_release);
                if (doneSignal_) doneSignal_->signal();
                continue;
            }
        }
        if (reqSignal_) {
            (void)reqSignal_->waitForMs(5);
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
}

void WorkerAudioLoop::processOneBlock()
{
    if (audio_ == nullptr) return;

    const uint64_t startUs = monotonicNowMicroseconds();
    audio_->header.workerState.store(static_cast<uint32_t>(WorkerState::Processing), std::memory_order_relaxed);

    const uint32_t numSamples = std::clamp(audio_->header.numSamples.load(std::memory_order_relaxed),
                                           1u, kVst3MaxHostBlockFrames);
    const uint32_t inChans = std::min(audio_->header.activeInputChannels.load(std::memory_order_relaxed),
                                      kVst3MaxAudioChannels);
    const uint32_t outChans = std::min(audio_->header.activeOutputChannels.load(std::memory_order_relaxed),
                                       kVst3MaxAudioChannels);

    std::shared_ptr<juce::AudioPluginInstance> plugin;
    double targetRate = 48000.0;
    {
        std::lock_guard<std::mutex> lock(pluginMutex_);
        plugin = plugin_;
        targetRate = audio_->header.transport.sampleRate > 0.0
                         ? audio_->header.transport.sampleRate
                         : sampleRate_;
    }

    if (!plugin) {
        for (uint32_t ch = 0; ch < outChans; ++ch) {
            if (ch < inChans) {
                std::copy_n(audio_->inputAudio[ch], numSamples, audio_->outputAudio[ch]);
            } else {
                std::fill_n(audio_->outputAudio[ch], numSamples, 0.0f);
            }
        }
        audio_->header.outputMidiCount.store(0, std::memory_order_relaxed);
        audio_->header.workerProcessTimeUs.store(
            static_cast<uint32_t>(monotonicNowMicroseconds() - startUs), std::memory_order_relaxed);
        audio_->header.workerState.store(static_cast<uint32_t>(WorkerState::Ready), std::memory_order_relaxed);
        return;
    }

    // Re-prepare seamlessly if parent host dynamically switched sample rate or block size.
    if (std::abs(targetRate - lastAppliedSampleRate_) > 0.5
        || static_cast<int>(numSamples) > lastAppliedBlockSize_) {
        const int prepBlock = std::max(static_cast<int>(numSamples), preparedBlockSize_);
        plugin->prepareToPlay(targetRate, prepBlock);
        lastAppliedSampleRate_ = targetRate;
        lastAppliedBlockSize_ = prepBlock;
    }

    playHead_.updateFromIpc(audio_->header.transport);
    plugin->setPlayHead(&playHead_);

    // Apply incoming sample-accurate parameter deltas from CV / UI bindings.
    const uint32_t deltaCount = std::min(audio_->header.inputParamDeltaCount.load(std::memory_order_relaxed),
                                         kVst3MaxParamDeltas);
    const auto& params = plugin->getParameters();
    for (uint32_t i = 0; i < deltaCount; ++i) {
        const auto& d = audio_->inputParamDeltas[i];
        if (d.paramIndex < static_cast<uint32_t>(params.size())) {
            if (auto* p = params[static_cast<int>(d.paramIndex)]) {
                const float v = std::clamp(d.normalizedValue, 0.0f, 1.0f);
                p->setValue(v);
            }
        }
    }

    const int pluginTotalChans = std::max({plugin->getTotalNumInputChannels(),
                                           plugin->getTotalNumOutputChannels(),
                                           static_cast<int>(inChans),
                                           static_cast<int>(outChans)});
    const int activeChans = std::min(pluginTotalChans, static_cast<int>(kVst3MaxAudioChannels));
    scratchBuffer_.setSize(activeChans, static_cast<int>(numSamples), false, false, true);
    scratchBuffer_.clear();

    for (uint32_t ch = 0; ch < inChans && static_cast<int>(ch) < activeChans; ++ch) {
        scratchBuffer_.copyFrom(static_cast<int>(ch), 0, audio_->inputAudio[ch], static_cast<int>(numSamples));
    }

    midiBuffer_.clear();
    const uint32_t midiInCount = std::min(audio_->header.inputMidiCount.load(std::memory_order_relaxed),
                                          kVst3MaxMidiEvents);
    for (uint32_t i = 0; i < midiInCount; ++i) {
        const auto& ev = audio_->inputMidi[i];
        const int pos = std::clamp(static_cast<int>(ev.sampleOffset), 0, static_cast<int>(numSamples) - 1);
        midiBuffer_.addEvent(juce::MidiMessage(ev.status, ev.data1, ev.data2), pos);
    }

    const bool bypassed = (audio_->header.transport.bypassed != 0);
    const auto tailMode = static_cast<BypassTailMode>(
        audio_->header.bypassTailMode.load(std::memory_order_relaxed));

    if (bypassed && tailMode == BypassTailMode::RingOut) {
        // Save dry input, feed silence to plugin so reverb/delay tails decay naturally, then add dry pass-through
        dryBypassScratch_.setSize(activeChans, static_cast<int>(numSamples), false, false, true);
        for (int ch = 0; ch < activeChans; ++ch) {
            if (ch < static_cast<int>(inChans))
                dryBypassScratch_.copyFrom(ch, 0, scratchBuffer_.getReadPointer(ch), static_cast<int>(numSamples));
            else
                dryBypassScratch_.clear(ch, 0, static_cast<int>(numSamples));
        }
        scratchBuffer_.clear();
        midiBuffer_.clear();
        if (!tailAsleep_) {
            plugin->processBlock(scratchBuffer_, midiBuffer_);
            float tailPeak = 0.0f;
            for (int ch = 0; ch < activeChans; ++ch) {
                const float* p = scratchBuffer_.getReadPointer(ch);
                for (uint32_t s = 0; s < numSamples; ++s)
                    tailPeak = std::max(tailPeak, std::abs(p[s]));
            }
            if (tailPeak < 1.0e-5f) {
                if (++tailSilentBlocks_ >= 16) tailAsleep_ = true;
            } else {
                tailSilentBlocks_ = 0;
            }
        }
        for (int ch = 0; ch < activeChans; ++ch)
            scratchBuffer_.addFrom(ch, 0, dryBypassScratch_, ch, 0, static_cast<int>(numSamples));
    } else if (bypassed) {
        // BypassTailMode::Cut: pass dry stereo immediately with zero residual tail.
        tailSilentBlocks_ = 0;
        tailAsleep_ = false;
        for (int ch = 0; ch < activeChans; ++ch) {
            if (ch < static_cast<int>(inChans)) {
                scratchBuffer_.copyFrom(ch, 0, audio_->inputAudio[ch], static_cast<int>(numSamples));
            } else {
                scratchBuffer_.clear(ch, 0, static_cast<int>(numSamples));
            }
        }
        midiBuffer_.clear();
    } else {
        tailSilentBlocks_ = 0;
        tailAsleep_ = false;
        plugin->processBlock(scratchBuffer_, midiBuffer_);
    }

    const auto unusedMode = static_cast<UnusedOutputMode>(
        audio_->header.unusedOutputMode.load(std::memory_order_relaxed));
    const int pluginOutLimit = plugin->getTotalNumOutputChannels();
    for (uint32_t ch = 0; ch < outChans; ++ch) {
        if (static_cast<int>(ch) < pluginOutLimit && static_cast<int>(ch) < activeChans) {
            const float* src = scratchBuffer_.getReadPointer(static_cast<int>(ch));
            for (uint32_t s = 0; s < numSamples; ++s) {
                const float v = src[s];
                audio_->outputAudio[ch][s] = std::isfinite(v) ? v : 0.0f;
            }
        } else if (unusedMode == UnusedOutputMode::Pass && ch < inChans) {
            std::copy_n(audio_->inputAudio[ch], numSamples, audio_->outputAudio[ch]);
        } else {
            std::fill_n(audio_->outputAudio[ch], numSamples, 0.0f);
        }
    }

    uint32_t midiOutIdx = 0;
    for (const auto meta : midiBuffer_) {
        if (midiOutIdx >= kVst3MaxMidiEvents) break;
        const auto msg = meta.getMessage();
        const uint8_t* raw = msg.getRawData();
        const int rawSize = msg.getRawDataSize();
        if (raw != nullptr && rawSize > 0) {
            auto& dst = audio_->outputMidi[midiOutIdx++];
            dst.status = raw[0];
            dst.data1 = rawSize > 1 ? raw[1] : 0;
            dst.data2 = rawSize > 2 ? raw[2] : 0;
            dst.channel = static_cast<uint8_t>(msg.getChannel());
            dst.sampleOffset = static_cast<uint32_t>(
                std::clamp(meta.samplePosition, 0, static_cast<int>(numSamples) - 1));
        }
    }
    audio_->header.outputMidiCount.store(midiOutIdx, std::memory_order_relaxed);
    audio_->header.latencySamples.store(static_cast<uint32_t>(std::max(0, plugin->getLatencySamples())),
                                        std::memory_order_relaxed);

    // Mirror parameter snapshots for Read-Only output pins and live Inspector UI.
    const uint32_t paramMirrorCount = std::min(static_cast<uint32_t>(params.size()), kVst3MaxPairedParams);
    for (uint32_t i = 0; i < paramMirrorCount; ++i) {
        if (auto* p = params[static_cast<int>(i)]) {
            audio_->paramReadback[i].store(p->getValue(), std::memory_order_relaxed);
        }
    }
    audio_->paramReadbackCount.store(paramMirrorCount, std::memory_order_relaxed);

    audio_->header.workerProcessTimeUs.store(
        static_cast<uint32_t>(monotonicNowMicroseconds() - startUs), std::memory_order_relaxed);
    audio_->header.workerState.store(static_cast<uint32_t>(WorkerState::Ready), std::memory_order_relaxed);
}

} // namespace plugit::host_worker
