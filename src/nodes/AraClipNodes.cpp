#include "plugit/core/NodeProcessor.h"
#include "plugit/core/ara/AraSharedClipStore.h"
#include "plugit/core/dsp/DspMath.h"
#include "plugit/nodes/AraNodes.h"
#include "plugit/nodes/NodeRegistry.h"
#include "plugit/nodes/SelectiveNodes.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <string>

namespace plugit::nodes {

namespace {

using namespace core;

class AraClipReaderNode final : public NodeProcessor, public AraNodeInterface {
public:
    const char* getTypeId() const noexcept override { return "ara.clip_reader"; }

    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false},
            {"inR", SignalType::Audio, false},
            {"seekCv", SignalType::CV, false},
            {"outL", SignalType::Audio, true},
            {"outR", SignalType::Audio, true},
            {"pitchOut", SignalType::CV, true},
            {"gateOut", SignalType::CV, true},
            {"transientTrig", SignalType::CV, true},
        };
        return kPorts;
    }

    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"gainDb", "Gain", -36.0f, 12.0f, 0.0f, 1.0f, "dB"},
            {"playbackSpeed", "Speed", 0.25f, 4.0f, 1.0f, 0.5f, "x"},
            {"followHost", "Host Sync", 0.0f, 1.0f, 1.0f, 1.0f, "", "Free|Host", 1.0f},
            {"loopEnable", "Loop", 0.0f, 1.0f, 1.0f, 1.0f, "", "Off|Loop", 1.0f},
            {"passthroughMix", "Thru Mix", 0.0f, 1.0f, 0.0f, 1.0f, ""},
            {"auditionPlay", "Audition", 0.0f, 1.0f, 0.0f, 1.0f, "", "Stop|Play", 1.0f},
        };
        return kParams;
    }

    void prepare(double sampleRate, size_t) override
    {
        sampleRate_ = std::max(8000.0, sampleRate);
        reset();
    }

    void reset() noexcept override
    {
        freeCursorSamples_ = 0.0;
        fadeEnvelope_ = 0.0f;
    }

    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) gainDb_.store(std::clamp(value, -36.0f, 12.0f), std::memory_order_relaxed);
        else if (idx == 1) speed_.store(std::clamp(value, 0.25f, 4.0f), std::memory_order_relaxed);
        else if (idx == 2) followHost_.store(value >= 0.5f, std::memory_order_relaxed);
        else if (idx == 3) loopEnable_.store(value >= 0.5f, std::memory_order_relaxed);
        else if (idx == 4) thruMix_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 5) auditionPlay_.store(value >= 0.5f, std::memory_order_relaxed);
    }

    void setSharedClipStore(core::ara::AraSharedClipStore* store) noexcept override
    {
        clipStore_.store(store, std::memory_order_release);
    }

    core::ara::AraSharedClipStore* sharedClipStore() const noexcept override
    {
        return clipStore_.load(std::memory_order_acquire);
    }

    void setAraClipId(std::string_view clipId) override { clipId_ = std::string(clipId); }
    std::string_view araClipId() const noexcept override { return clipId_; }

    void processSubBlock(
        const ProcessContext& ctx,
        std::span<const PortView> inputs,
        std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        const float gain = dsp::dbToGain(gainDb_.load(std::memory_order_relaxed));
        const float speed = speed_.load(std::memory_order_relaxed);
        const bool followHost = followHost_.load(std::memory_order_relaxed);
        const bool loop = loopEnable_.load(std::memory_order_relaxed);
        const float thru = thruMix_.load(std::memory_order_relaxed);
        const bool localAudition = auditionPlay_.load(std::memory_order_relaxed);

        auto* store = clipStore_.load(std::memory_order_acquire);
        const bool storeAudition = (store != nullptr) && store->isAuditionPlaying();
        const bool hostPlaying = followHost && ctx.isPlaying;
        const bool activeRead = (store != nullptr) && (hostPlaying || localAudition || storeAudition);

        std::array<float, kSubBlockSize> araL{};
        std::array<float, kSubBlockSize> araR{};
        float midiPitch = 60.0f;
        bool gate = false;
        bool transient = false;

        if (activeRead) {
            double startPos = freeCursorSamples_;
            if (hostPlaying && !storeAudition) {
                startPos = static_cast<double>(ctx.samplePosition) * static_cast<double>(speed);
            } else if (store != nullptr && !hostPlaying) {
                if (std::abs(freeCursorSamples_ - static_cast<double>(store->playheadSample())) > sampleRate_ * 0.15)
                    freeCursorSamples_ = static_cast<double>(store->playheadSample());
                startPos = freeCursorSamples_;
            }

            if (!inputs.empty() && inputs.size() > 2 && inputs[2].audioOrCv.size() >= n) {
                const float rawSeek = inputs[2].audioOrCv[0];
                if (std::isfinite(rawSeek)) {
                    const float seekOffset = rawSeek * static_cast<float>(sampleRate_);
                    startPos = std::max(0.0, startPos + static_cast<double>(seekOffset));
                }
            }
            if (!std::isfinite(startPos))
                startPos = 0.0;

            store->readStereoBlock(
                startPos,
                static_cast<double>(speed),
                n,
                loop,
                0,
                0,
                araL.data(),
                araR.data(),
                midiPitch,
                gate,
                transient);

            freeCursorSamples_ = startPos + static_cast<double>(n) * static_cast<double>(speed);
            if (!std::isfinite(freeCursorSamples_))
                freeCursorSamples_ = 0.0;
            const int64_t clipLen = store ? store->clipNumSamples() : 0;
            if (loop && clipLen > 0) {
                const double dLen = static_cast<double>(clipLen);
                freeCursorSamples_ = std::fmod(freeCursorSamples_, dLen);
                if (freeCursorSamples_ < 0.0)
                    freeCursorSamples_ += dLen;
            }
            if (store != nullptr) {
                if (!hostPlaying || storeAudition) {
                    store->setPlayheadSample(static_cast<int64_t>(std::llround(freeCursorSamples_)));
                } else if (clipLen > 0) {
                    const int64_t hp = static_cast<int64_t>(std::llround(startPos));
                    store->setPlayheadSample(((hp % clipLen) + clipLen) % clipLen);
                }
            }
        }

        const float targetEnv = activeRead ? 1.0f : 0.0f;
        const float pitchVo = (midiPitch - 60.0f) / 12.0f;
        const float gateVal = gate ? 1.0f : 0.0f;
        const float trigVal = transient ? 1.0f : 0.0f;

        for (size_t i = 0; i < n; ++i) {
            fadeEnvelope_ += (targetEnv - fadeEnvelope_) * 0.04f;
            const float inL = (inputs.size() > 0 && i < inputs[0].audioOrCv.size()) ? inputs[0].audioOrCv[i] : 0.0f;
            const float inR = (inputs.size() > 1 && i < inputs[1].audioOrCv.size()) ? inputs[1].audioOrCv[i] : inL;

            const float clipL = araL[i] * fadeEnvelope_;
            const float clipR = araR[i] * fadeEnvelope_;

            if (outputs.size() > 0 && i < outputs[0].audioOrCv.size())
                outputs[0].audioOrCv[i] = dsp::sanitizeAudio((clipL * (1.0f - thru) + inL * thru) * gain);
            if (outputs.size() > 1 && i < outputs[1].audioOrCv.size())
                outputs[1].audioOrCv[i] = dsp::sanitizeAudio((clipR * (1.0f - thru) + inR * thru) * gain);
            if (outputs.size() > 2 && i < outputs[2].audioOrCv.size())
                outputs[2].audioOrCv[i] = pitchVo;
            if (outputs.size() > 3 && i < outputs[3].audioOrCv.size())
                outputs[3].audioOrCv[i] = gateVal;
            if (outputs.size() > 4 && i < outputs[4].audioOrCv.size())
                outputs[4].audioOrCv[i] = (i == 0) ? trigVal : 0.0f;
        }
    }

private:
    std::atomic<core::ara::AraSharedClipStore*> clipStore_{nullptr};
    std::string clipId_{"default"};
    double sampleRate_ = 48000.0;
    double freeCursorSamples_ = 0.0;
    float fadeEnvelope_ = 0.0f;
    std::atomic<float> gainDb_{0.0f};
    std::atomic<float> speed_{1.0f};
    std::atomic<bool> followHost_{true};
    std::atomic<bool> loopEnable_{true};
    std::atomic<float> thruMix_{0.0f};
    std::atomic<bool> auditionPlay_{false};
};

} // namespace

void register_ara_clip_reader(NodeRegistry& registry)
{
    registry.registerType<AraClipReaderNode>("ARA2 Clip Reader", "ARA2 Timeline");
}

} // namespace plugit::nodes
