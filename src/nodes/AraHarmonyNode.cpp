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
#include <cmath>
#include <string>

namespace plugit::nodes {

namespace {

using namespace core;

// Zero-allocation scale step table for RT audio-thread harmony pitch computation.
float computeRtDiatonicInterval(
    float baseMidi,
    int rootPc,
    int scaleType,
    uint16_t chordMask,
    bool followChord,
    int diatonicSteps,
    int octaveOffset) noexcept
{
    static constexpr std::array<uint16_t, 7> kScaleMasks = {
        0b111111111111u, // Chromatic
        0b101010110101u, // Major:     0,2,4,5,7,9,11
        0b010110101101u, // Minor:     0,2,3,5,7,8,10
        0b001010010101u, // Pentatonic:0,2,4,7,9
        0b011010101101u, // Dorian:    0,2,3,5,7,9,10
        0b011010110101u, // Mixolydian:0,2,4,5,7,9,10
        0b100110101101u  // HarmMinor: 0,2,3,5,7,8,11
    };

    uint16_t activeMask = 0u;
    if (followChord && chordMask != 0u) {
        activeMask = chordMask;
    } else {
        const uint16_t raw = kScaleMasks[static_cast<size_t>(std::clamp(scaleType, 0, 6))];
        const int r = ((rootPc % 12) + 12) % 12;
        for (int i = 0; i < 12; ++i) {
            if ((raw & (1u << i)) != 0u)
                activeMask |= static_cast<uint16_t>(1u << ((i + r) % 12));
        }
    }

    std::array<int, 120> ladder{};
    int count = 0;
    for (int oct = 0; oct < 10 && count < 120; ++oct) {
        for (int pc = 0; pc < 12 && count < 120; ++pc) {
            if ((activeMask & (1u << pc)) != 0u)
                ladder[static_cast<size_t>(count++)] = oct * 12 + pc;
        }
    }
    if (count == 0)
        return static_cast<float>(diatonicSteps + octaveOffset * 12);

    const int baseInt = static_cast<int>(std::lround(baseMidi));
    int nearest = 0;
    int bestDist = 9999;
    for (int i = 0; i < count; ++i) {
        const int d = std::abs(ladder[static_cast<size_t>(i)] - baseInt);
        if (d < bestDist) {
            bestDist = d;
            nearest = i;
        }
    }
    const int tgtIdx = std::clamp(nearest + diatonicSteps, 0, count - 1);
    const float tgtMidi = static_cast<float>(ladder[static_cast<size_t>(tgtIdx)] + octaveOffset * 12);
    return std::clamp(tgtMidi - baseMidi, -24.0f, 24.0f);
}

class AraHarmonyNode final : public NodeProcessor, public AraNodeInterface {
public:
    const char* getTypeId() const noexcept override { return "ara.harmony_gen"; }

    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false},
            {"inR", SignalType::Audio, false},
            {"pitchCv", SignalType::CV, false},
            {"outL", SignalType::Audio, true},
            {"outR", SignalType::Audio, true},
            {"harmonyRootCv", SignalType::CV, true},
        };
        return kPorts;
    }

    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"voicing", "Voicing", 0.0f, 6.0f, 0.0f, 1.0f, "", "Off|Thirds|Fifths|Triad|Octaves|Gospel|ChordFollow", 1.0f},
            {"wetMix", "Harmony Mix", 0.0f, 1.0f, 0.35f, 1.0f, ""},
            {"stereoWidth", "Width", 0.0f, 1.0f, 0.78f, 1.0f, ""},
            {"formantTrack", "Formant Track", 0.0f, 1.0f, 0.85f, 1.0f, ""},
            {"scaleRoot", "Key Root", 0.0f, 11.0f, 0.0f, 1.0f, "", "C|C#|D|Eb|E|F|F#|G|Ab|A|Bb|B", 1.0f},
            {"scaleType", "Scale", 0.0f, 6.0f, 1.0f, 1.0f, "", "Chromatic|Major|Minor|Pentatonic|Dorian|Mixolydian|HarmonicMinor", 1.0f},
            {"followChords", "Chord Lock", 0.0f, 1.0f, 1.0f, 1.0f, "", "Scale|Chords", 1.0f},
            {"humanize", "Humanize", 0.0f, 1.0f, 0.30f, 1.0f, ""},
        };
        return kParams;
    }

    void prepare(double sampleRate, size_t maxSubBlock) override
    {
        for (auto& v : voices_)
            v.prepare(sampleRate, maxSubBlock);
        const size_t lat = std::max<size_t>(1, voices_[0].latencySamples());
        dryDelayLen_ = lat;
        dryDelayL_.assign(lat, 0.0f);
        dryDelayR_.assign(lat, 0.0f);
        dryDelayPos_ = 0;
        reset();
    }

    void reset() noexcept override
    {
        for (auto& v : voices_)
            v.reset();
        std::fill(dryDelayL_.begin(), dryDelayL_.end(), 0.0f);
        std::fill(dryDelayR_.begin(), dryDelayR_.end(), 0.0f);
        dryDelayPos_ = 0;
    }

    uint32_t getLatencySamples() const noexcept override
    {
        return voices_[0].latencySamples();
    }

    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) voicing_.store(std::clamp(static_cast<int>(value + 0.5f), 0, 6), std::memory_order_relaxed);
        else if (idx == 1) wetMix_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 2) stereoWidth_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 3) formantTrack_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
        else if (idx == 4) root_.store(std::clamp(static_cast<int>(value + 0.5f), 0, 11), std::memory_order_relaxed);
        else if (idx == 5) scale_.store(std::clamp(static_cast<int>(value + 0.5f), 0, 6), std::memory_order_relaxed);
        else if (idx == 6) followChords_.store(value >= 0.5f, std::memory_order_relaxed);
        else if (idx == 7) humanize_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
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
        for (size_t i = 0; i < n; ++i) {
            inL[i] = (inputs.size() > 0 && i < inputs[0].audioOrCv.size()) ? inputs[0].audioOrCv[i] : 0.0f;
            inR[i] = (inputs.size() > 1 && i < inputs[1].audioOrCv.size()) ? inputs[1].audioOrCv[i] : inL[i];
        }

        const int mode = voicing_.load(std::memory_order_relaxed);
        const float mix = wetMix_.load(std::memory_order_relaxed);
        if (mode == 0 || mix <= 0.001f) {
            for (size_t i = 0; i < n; ++i) {
                if (outputs.size() > 0 && i < outputs[0].audioOrCv.size()) outputs[0].audioOrCv[i] = dsp::sanitizeAudio(inL[i]);
                if (outputs.size() > 1 && i < outputs[1].audioOrCv.size()) outputs[1].audioOrCv[i] = dsp::sanitizeAudio(inR[i]);
                if (outputs.size() > 2 && i < outputs[2].audioOrCv.size()) outputs[2].audioOrCv[i] = 0.0f;
            }
            return;
        }

        float baseMidi = 60.0f;
        if (inputs.size() > 2 && !inputs[2].audioOrCv.empty())
            baseMidi = 60.0f + inputs[2].audioOrCv[0] * 12.0f;

        uint16_t chordMask = 0u;
        int clipRoot = root_.load(std::memory_order_relaxed);
        int clipScale = scale_.load(std::memory_order_relaxed);
        const bool useChord = followChords_.load(std::memory_order_relaxed);
        if (auto* store = clipStore_.load(std::memory_order_acquire)) {
            core::ara::AraSharedClipStore::ScopedClipReader reader(*store);
            if (const auto* clip = reader.clip()) {
                clipRoot = clip->musicalContext.rootPitchClass;
                clipScale = static_cast<int>(clip->musicalContext.scale);
                const int64_t pos = store->playheadSample();
                for (const auto& note : clip->notes) {
                    if (pos >= note.startSample && pos <= note.endSample) {
                        baseMidi = note.detectedMidiPitch + note.pitchOffsetSemitones;
                        break;
                    }
                }
                for (const auto& ch : clip->chords) {
                    if (pos >= ch.startSample && pos <= ch.endSample) {
                        chordMask = ch.pitchMask;
                        break;
                    }
                }
            }
        }

        struct VoiceSpec { int steps; int oct; float fmt; float pan; float gain; float detune; };
        std::array<VoiceSpec, 3> specs{};
        int activeVoices = 2;
        if (mode == 1) { // Thirds
            specs[0] = {2, 0, -0.8f, -0.45f, 0.56f, 0.04f};
            specs[1] = {-2, 0, 1.0f, 0.45f, 0.44f, -0.05f};
        } else if (mode == 2) { // Fifths
            specs[0] = {4, 0, -1.4f, -0.50f, 0.52f, 0.04f};
            specs[1] = {-3, 0, 1.2f, 0.50f, 0.44f, -0.05f};
        } else if (mode == 3) { // Triad
            activeVoices = 3;
            specs[0] = {2, 0, -0.8f, -0.60f, 0.48f, 0.04f};
            specs[1] = {4, 0, -1.5f, 0.60f, 0.42f, -0.05f};
            specs[2] = {-2, 0, 1.1f, 0.00f, 0.36f, 0.06f};
        } else if (mode == 4) { // Octaves
            specs[0] = {0, 1, -3.0f, -0.50f, 0.48f, 0.04f};
            specs[1] = {0, -1, 2.5f, 0.50f, 0.52f, -0.04f};
        } else { // Gospel / ChordFollow
            activeVoices = 3;
            specs[0] = {1, 0, -0.7f, -0.65f, 0.48f, 0.04f};
            specs[1] = {2, 0, -1.4f, 0.65f, 0.44f, -0.05f};
            specs[2] = {0, -1, 2.2f, -0.20f, 0.38f, 0.06f};
        }

        const float width = stereoWidth_.load(std::memory_order_relaxed);
        const float fmtTrack = formantTrack_.load(std::memory_order_relaxed);
        const float hum = humanize_.load(std::memory_order_relaxed);

        std::array<float, kSubBlockSize> sumL{};
        std::array<float, kSubBlockSize> sumR{};
        std::array<float, kSubBlockSize> tmpL{};
        std::array<float, kSubBlockSize> tmpR{};

        for (int v = 0; v < activeVoices; ++v) {
            const auto& sp = specs[static_cast<size_t>(v)];
            dsp::StretchParams p;
            p.semitones = computeRtDiatonicInterval(baseMidi, clipRoot, clipScale, chordMask, useChord, sp.steps, sp.oct)
                + sp.detune * hum;
            p.formantShift = sp.fmt * fmtTrack;
            p.formantLock = true;
            p.autoTune = false;
            voices_[static_cast<size_t>(v)].processBlock(n, p, inL.data(), inR.data(), tmpL.data(), tmpR.data());

            const float pan = std::clamp(sp.pan * width, -1.0f, 1.0f);
            const float ang = (pan * 0.5f + 0.5f) * 1.5707963f;
            const float gL = sp.gain * std::cos(ang);
            const float gR = sp.gain * std::sin(ang);
            for (size_t i = 0; i < n; ++i) {
                sumL[i] += tmpL[i] * gL;
                sumR[i] += tmpR[i] * gR;
            }
        }

        const float firstIntervalVo = computeRtDiatonicInterval(
            baseMidi, clipRoot, clipScale, chordMask, useChord, specs[0].steps, specs[0].oct) / 12.0f;

        for (size_t i = 0; i < n; ++i) {
            float dL = inL[i];
            float dR = inR[i];
            if (dryDelayLen_ > 0 && !dryDelayL_.empty()) {
                dL = dryDelayL_[dryDelayPos_];
                dR = dryDelayR_[dryDelayPos_];
                dryDelayL_[dryDelayPos_] = inL[i];
                dryDelayR_[dryDelayPos_] = inR[i];
                dryDelayPos_ = (dryDelayPos_ + 1) % dryDelayLen_;
            }
            const float oL = dsp::fastTanh(dL + sumL[i] * mix);
            const float oR = dsp::fastTanh(dR + sumR[i] * mix);
            if (outputs.size() > 0 && i < outputs[0].audioOrCv.size()) outputs[0].audioOrCv[i] = dsp::sanitizeAudio(oL);
            if (outputs.size() > 1 && i < outputs[1].audioOrCv.size()) outputs[1].audioOrCv[i] = dsp::sanitizeAudio(oR);
            if (outputs.size() > 2 && i < outputs[2].audioOrCv.size()) outputs[2].audioOrCv[i] = firstIntervalVo;
        }
    }

private:
    std::array<dsp::StretchPitchEngine, 3> voices_{};
    std::vector<float> dryDelayL_{};
    std::vector<float> dryDelayR_{};
    size_t dryDelayLen_ = 0;
    size_t dryDelayPos_ = 0;
    std::atomic<core::ara::AraSharedClipStore*> clipStore_{nullptr};
    std::string clipId_{"default"};
    std::atomic<int> voicing_{0};
    std::atomic<float> wetMix_{0.35f};
    std::atomic<float> stereoWidth_{0.78f};
    std::atomic<float> formantTrack_{0.85f};
    std::atomic<int> root_{0};
    std::atomic<int> scale_{1};
    std::atomic<bool> followChords_{true};
    std::atomic<float> humanize_{0.30f};
};

} // namespace

void register_ara_harmony_gen(NodeRegistry& registry)
{
    registry.registerType<AraHarmonyNode>("ARA2 Harmony Generator", "ARA2 Timeline");
}

} // namespace plugit::nodes
