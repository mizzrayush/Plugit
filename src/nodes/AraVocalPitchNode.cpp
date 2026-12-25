#include "plugit/core/NodeProcessor.h"
#include "plugit/core/ara/AraSharedClipStore.h"
#include "plugit/core/dsp/DspMath.h"
#include "plugit/core/dsp/StretchPitchEngine.h"
#include "plugit/nodes/AraNodes.h"
#include "plugit/nodes/NodeRegistry.h"
#include "plugit/nodes/SelectiveNodes.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <string>

namespace plugit::nodes {

namespace {

using namespace core;

class AraVocalPitchNode final : public NodeProcessor, public AraNodeInterface {
public:
    const char* getTypeId() const noexcept override { return "ara.pitch_editor"; }

    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false},
            {"inR", SignalType::Audio, false},
            {"pitchShiftCv", SignalType::CV, false},
            {"outL", SignalType::Audio, true},
            {"outR", SignalType::Audio, true},
            {"detectedPitchCv", SignalType::CV, true},
            {"correctionCents", SignalType::CV, true},
        };
        return kPorts;
    }

    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"snapAmount", "Scale Snap", 0.0f, 1.0f, 0.75f, 1.0f, ""},
            {"driftFlatten", "Drift Flatten", 0.0f, 1.0f, 0.45f, 1.0f, ""},
            {"formantShift", "Formant Shift", -12.0f, 12.0f, 0.0f, 1.0f, "st"},
            {"transposeSemis", "Transpose", -24.0f, 24.0f, 0.0f, 1.0f, "st"},
            {"scaleRoot", "Key Root", 0.0f, 11.0f, 0.0f, 1.0f, "", "C|C#|D|Eb|E|F|F#|G|Ab|A|Bb|B", 1.0f},
            {"scaleType", "Scale", 0.0f, 6.0f, 1.0f, 1.0f, "", "Chromatic|Major|Minor|Pentatonic|Dorian|Mixolydian|HarmonicMinor", 1.0f},
            {"preserveFormant", "Formant Lock", 0.0f, 1.0f, 1.0f, 1.0f, "", "Off|Preserve", 1.0f},
            {"mix", "Dry/Wet", 0.0f, 1.0f, 1.0f, 1.0f, ""},
        };
        return kParams;
    }

    void prepare(double sampleRate, size_t maxSubBlock) override
    {
        stretch_.prepare(sampleRate, maxSubBlock);
        reset();
    }

    void reset() noexcept override { stretch_.reset(); }

    uint32_t getLatencySamples() const noexcept override
    {
        return lastUsedLiveStretch_.load(std::memory_order_relaxed) ? stretch_.latencySamples() : 0u;
    }

    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) snapAmount_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 1) driftFlatten_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 2) formantShift_.store(std::clamp(value, -12.0f, 12.0f), std::memory_order_relaxed);
        else if (idx == 3) transpose_.store(std::clamp(value, -24.0f, 24.0f), std::memory_order_relaxed);
        else if (idx == 4) root_.store(std::clamp(static_cast<int>(value + 0.5f), 0, 11), std::memory_order_relaxed);
        else if (idx == 5) scale_.store(std::clamp(static_cast<int>(value + 0.5f), 0, 6), std::memory_order_relaxed);
        else if (idx == 6) preserveFormant_.store(value >= 0.5f, std::memory_order_relaxed);
        else if (idx == 7) mix_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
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
        std::array<float, kSubBlockSize> inL{};
        std::array<float, kSubBlockSize> inR{};
        std::array<float, kSubBlockSize> wetL{};
        std::array<float, kSubBlockSize> wetR{};

        float cvShift = 0.0f;
        if (inputs.size() > 2 && !inputs[2].audioOrCv.empty())
            cvShift = inputs[2].audioOrCv[0] * 12.0f;

        for (size_t i = 0; i < n; ++i) {
            inL[i] = (inputs.size() > 0 && i < inputs[0].audioOrCv.size()) ? inputs[0].audioOrCv[i] : 0.0f;
            inR[i] = (inputs.size() > 1 && i < inputs[1].audioOrCv.size()) ? inputs[1].audioOrCv[i] : inL[i];
        }

        const float snap = snapAmount_.load(std::memory_order_relaxed);
        const float drift = driftFlatten_.load(std::memory_order_relaxed);
        const float formant = formantShift_.load(std::memory_order_relaxed);
        const float trans = transpose_.load(std::memory_order_relaxed) + cvShift;
        const int root = root_.load(std::memory_order_relaxed);
        const int scale = scale_.load(std::memory_order_relaxed);
        const bool pForm = preserveFormant_.load(std::memory_order_relaxed);
        const float mix = mix_.load(std::memory_order_relaxed);

        // When ARA clip is actively pre-rendered with edits, skip double pitch shifting on live signal unless extra manual transpose/formant is dialed
        dsp::StretchParams p;
        p.semitones = trans;
        p.formantShift = formant;
        p.formantLock = pForm;
        p.autoTune = (snap > 0.02f) && (clipStore_.load(std::memory_order_acquire) == nullptr);
        p.scale = scale;
        p.root = root;
        p.retuneSpeedMs = 40.0f - snap * 36.0f;
        p.humanize = 1.0f - drift;

        const bool needLiveStretch = p.autoTune
            || std::abs(p.semitones) > 0.01f
            || std::abs(p.formantShift) > 0.01f;
        lastUsedLiveStretch_.store(needLiveStretch, std::memory_order_relaxed);

        if (needLiveStretch) {
            stretch_.processBlock(n, p, inL.data(), inR.data(), wetL.data(), wetR.data());
        } else {
            wetL = inL;
            wetR = inR;
        }

        float detPitch = stretch_.lastStatus().detectedMidi;
        float cents = stretch_.lastStatus().correctionCents;
        if (auto* store = clipStore_.load(std::memory_order_acquire)) {
            core::ara::AraSharedClipStore::ScopedClipReader reader(*store);
            if (const auto* clip = reader.clip()) {
                const int64_t pos = store->playheadSample();
                for (const auto& note : clip->notes) {
                    if (pos >= note.startSample && pos <= note.endSample) {
                        detPitch = note.detectedMidiPitch;
                        cents = (note.pitchOffsetSemitones * 100.0f) + note.fineTuneCents;
                        break;
                    }
                }
            }
        }

        const float detVo = (detPitch - 60.0f) / 12.0f;
        const float centsNorm = std::clamp(cents / 100.0f, -1.0f, 1.0f);
        for (size_t i = 0; i < n; ++i) {
            if (outputs.size() > 0 && i < outputs[0].audioOrCv.size())
                outputs[0].audioOrCv[i] = dsp::sanitizeAudio(inL[i] * (1.0f - mix) + wetL[i] * mix);
            if (outputs.size() > 1 && i < outputs[1].audioOrCv.size())
                outputs[1].audioOrCv[i] = dsp::sanitizeAudio(inR[i] * (1.0f - mix) + wetR[i] * mix);
            if (outputs.size() > 2 && i < outputs[2].audioOrCv.size())
                outputs[2].audioOrCv[i] = detVo;
            if (outputs.size() > 3 && i < outputs[3].audioOrCv.size())
                outputs[3].audioOrCv[i] = centsNorm;
        }
    }

private:
    dsp::StretchPitchEngine stretch_;
    std::atomic<core::ara::AraSharedClipStore*> clipStore_{nullptr};
    std::atomic<bool> lastUsedLiveStretch_{false};
    std::string clipId_{"default"};
    std::atomic<float> snapAmount_{0.75f};
    std::atomic<float> driftFlatten_{0.45f};
    std::atomic<float> formantShift_{0.0f};
    std::atomic<float> transpose_{0.0f};
    std::atomic<int> root_{0};
    std::atomic<int> scale_{1};
    std::atomic<bool> preserveFormant_{true};
    std::atomic<float> mix_{1.0f};
};

} // namespace

void register_ara_pitch_editor(NodeRegistry& registry)
{
    registry.registerType<AraVocalPitchNode>("ARA2 Vocal Pitch & Formant", "ARA2 Timeline");
}

} // namespace plugit::nodes
