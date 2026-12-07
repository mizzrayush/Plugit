#include "plugit/core/ExecutionTape.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace plugit::core {

namespace {

void executeSumAudio(const CompiledExecutionTape& tape, const ExecutionStep& step, size_t numSamples) noexcept
{
    const auto& dstPort = tape.portPool[step.dstPortIndex];
    if (dstPort.audioOrCv.empty())
        return;

    const size_t count = std::min(numSamples, dstPort.audioOrCv.size());
    std::fill_n(dstPort.audioOrCv.data(), count, 0.0f);

    for (size_t i = 0; i < step.srcSliceCount; ++i) {
        const size_t srcPortIdx = tape.mergeSourcePortIndices[step.srcSliceStart + i];
        const auto& srcPort = tape.portPool[srcPortIdx];
        const size_t n = std::min(count, srcPort.audioOrCv.size());
        float* dst = dstPort.audioOrCv.data();
        const float* src = srcPort.audioOrCv.data();
        for (size_t s = 0; s < n; ++s) {
            dst[s] += src[s];
        }
    }
}

void executeMergeMidi(const CompiledExecutionTape& tape, const ExecutionStep& step) noexcept
{
    const auto& dstPort = tape.portPool[step.dstPortIndex];
    if (dstPort.midiCount == nullptr)
        return;

    size_t writeCount = 0;
    const size_t cap = dstPort.midiEvents.size();

    for (size_t i = 0; i < step.srcSliceCount; ++i) {
        const size_t srcPortIdx = tape.mergeSourcePortIndices[step.srcSliceStart + i];
        const auto& srcPort = tape.portPool[srcPortIdx];
        if (srcPort.midiCount == nullptr)
            continue;
        const size_t n = std::min(*srcPort.midiCount, srcPort.midiEvents.size());
        for (size_t e = 0; e < n && writeCount < cap; ++e) {
            dstPort.midiEvents[writeCount++] = srcPort.midiEvents[e];
        }
    }

    // Insertion sort by sampleOffset (allocation-free, stable for small sub-block event counts)
    for (size_t i = 1; i < writeCount; ++i) {
        const MidiEvent key = dstPort.midiEvents[i];
        size_t j = i;
        while (j > 0 && dstPort.midiEvents[j - 1].sampleOffset > key.sampleOffset) {
            dstPort.midiEvents[j] = dstPort.midiEvents[j - 1];
            --j;
        }
        dstPort.midiEvents[j] = key;
    }

    *dstPort.midiCount = writeCount;
}

void executeMergeData(const CompiledExecutionTape& tape, const ExecutionStep& step) noexcept
{
    const auto& dstPort = tape.portPool[step.dstPortIndex];
    if (dstPort.dataCount == nullptr)
        return;

    size_t writeCount = 0;
    const size_t cap = dstPort.dataEvents.size();

    for (size_t i = 0; i < step.srcSliceCount; ++i) {
        const size_t srcPortIdx = tape.mergeSourcePortIndices[step.srcSliceStart + i];
        const auto& srcPort = tape.portPool[srcPortIdx];
        if (srcPort.dataCount == nullptr)
            continue;
        const size_t n = std::min(*srcPort.dataCount, srcPort.dataEvents.size());
        for (size_t e = 0; e < n && writeCount < cap; ++e) {
            dstPort.dataEvents[writeCount++] = srcPort.dataEvents[e];
        }
    }

    for (size_t i = 1; i < writeCount; ++i) {
        const DataAtom key = dstPort.dataEvents[i];
        size_t j = i;
        while (j > 0 && dstPort.dataEvents[j - 1].sampleOffset > key.sampleOffset) {
            dstPort.dataEvents[j] = dstPort.dataEvents[j - 1];
            --j;
        }
        dstPort.dataEvents[j] = key;
    }

    *dstPort.dataCount = writeCount;
}

void executeDelayRead(CompiledExecutionTape& tape, const ExecutionStep& step, size_t numSamples) noexcept
{
    const auto& dstPort = tape.portPool[step.dstPortIndex];
    switch (step.signalType) {
    case SignalType::Audio:
    case SignalType::CV: {
        const size_t base = step.delaySlotIndex * kSubBlockSize;
        const size_t n = std::min(numSamples, dstPort.audioOrCv.size());
        if (base + n <= tape.delayAudioBuffers.size()) {
            std::memcpy(dstPort.audioOrCv.data(), &tape.delayAudioBuffers[base], n * sizeof(float));
        }
        break;
    }
    case SignalType::Midi: {
        if (dstPort.midiCount != nullptr && step.delaySlotIndex < tape.delayMidiCounters.size()) {
            const size_t base = step.delaySlotIndex * kMaxEventsPerSubBlock;
            const size_t n = std::min(tape.delayMidiCounters[step.delaySlotIndex], dstPort.midiEvents.size());
            for (size_t i = 0; i < n; ++i) {
                dstPort.midiEvents[i] = tape.delayMidiBuffers[base + i];
            }
            *dstPort.midiCount = n;
        }
        break;
    }
    case SignalType::Data:
    case SignalType::SceneObject:
    case SignalType::SceneMaterial:
    case SignalType::SceneSurface: {
        if (dstPort.dataCount != nullptr && step.delaySlotIndex < tape.delayDataCounters.size()) {
            const size_t base = step.delaySlotIndex * kMaxEventsPerSubBlock;
            const size_t n = std::min(tape.delayDataCounters[step.delaySlotIndex], dstPort.dataEvents.size());
            for (size_t i = 0; i < n; ++i) {
                dstPort.dataEvents[i] = tape.delayDataBuffers[base + i];
            }
            *dstPort.dataCount = n;
        }
        break;
    }
    }
}

void executeDelayWrite(CompiledExecutionTape& tape, const ExecutionStep& step, size_t numSamples) noexcept
{
    if (step.srcSliceCount == 0)
        return;

    const size_t srcPortIdx = tape.mergeSourcePortIndices[step.srcSliceStart];
    const auto& srcPort = tape.portPool[srcPortIdx];

    switch (step.signalType) {
    case SignalType::Audio:
    case SignalType::CV: {
        const size_t base = step.delaySlotIndex * kSubBlockSize;
        const size_t n = std::min(numSamples, srcPort.audioOrCv.size());
        if (base + n <= tape.delayAudioBuffers.size()) {
            std::memcpy(&tape.delayAudioBuffers[base], srcPort.audioOrCv.data(), n * sizeof(float));
        }
        break;
    }
    case SignalType::Midi: {
        if (srcPort.midiCount != nullptr && step.delaySlotIndex < tape.delayMidiCounters.size()) {
            const size_t base = step.delaySlotIndex * kMaxEventsPerSubBlock;
            const size_t n = std::min(*srcPort.midiCount, kMaxEventsPerSubBlock);
            for (size_t i = 0; i < n; ++i) {
                tape.delayMidiBuffers[base + i] = srcPort.midiEvents[i];
            }
            tape.delayMidiCounters[step.delaySlotIndex] = n;
        }
        break;
    }
    case SignalType::Data:
    case SignalType::SceneObject:
    case SignalType::SceneMaterial:
    case SignalType::SceneSurface: {
        if (srcPort.dataCount != nullptr && step.delaySlotIndex < tape.delayDataCounters.size()) {
            const size_t base = step.delaySlotIndex * kMaxEventsPerSubBlock;
            const size_t n = std::min(*srcPort.dataCount, kMaxEventsPerSubBlock);
            for (size_t i = 0; i < n; ++i) {
                tape.delayDataBuffers[base + i] = srcPort.dataEvents[i];
            }
            tape.delayDataCounters[step.delaySlotIndex] = n;
        }
        break;
    }
    }
}

void executePdcDelay(CompiledExecutionTape& tape, uint32_t slotIdx, std::span<const float> src, std::span<float> dst, size_t numSamples) noexcept
{
    if (slotIdx >= tape.pdcSlots.size() || dst.size() < numSamples)
        return;
    auto& slot = tape.pdcSlots[slotIdx];
    const uint32_t ringSize = slot.ringSize;
    if (ringSize == 0 || slot.offset + ringSize > tape.pdcAudioBuffers.size())
        return;
    float* ring = tape.pdcAudioBuffers.data() + slot.offset;
    for (size_t s = 0; s < numSamples; ++s) {
        const float inS = (s < src.size()) ? src[s] : 0.0f;
        ring[slot.writePos] = inS;
        const uint32_t readPos = (slot.writePos + ringSize - slot.delaySamples) % ringSize;
        dst[s] = ring[readPos];
        slot.writePos = (slot.writePos + 1u) % ringSize;
    }
}

} // namespace

void executeConvertCvToData(CompiledExecutionTape& tape, const ExecutionStep& step, size_t numSamples) noexcept
{
    const auto& src = tape.portPool[step.pdcSrcPortIndex];
    const auto& dst = tape.portPool[step.dstPortIndex];
    if (dst.dataCount == nullptr || dst.dataEvents.empty())
        return;
    const size_t n = std::min(numSamples, src.audioOrCv.size());
    const float v = (n > 0) ? src.audioOrCv[n - 1] : 0.0f;
    const size_t slot = step.delaySlotIndex;
    size_t cnt = 0;
    if (slot < tape.convertHoldValues.size() && slot < tape.convertHasLast.size()) {
        if (tape.convertHasLast[slot] == 0u || std::abs(v - tape.convertHoldValues[slot]) >= 1.0e-5f) {
            tape.convertHoldValues[slot] = v;
            tape.convertHasLast[slot] = 1u;
            dst.dataEvents[cnt++] = DataAtom{DataAtom::Kind::Float, static_cast<double>(v), 0u};
        }
    }
    *dst.dataCount = cnt;
}

void executeConvertDataToCv(CompiledExecutionTape& tape, const ExecutionStep& step, size_t numSamples) noexcept
{
    const auto& src = tape.portPool[step.pdcSrcPortIndex];
    const auto& dst = tape.portPool[step.dstPortIndex];
    if (dst.audioOrCv.empty())
        return;
    const size_t slot = step.delaySlotIndex;
    float hold = (slot < tape.convertHoldValues.size()) ? tape.convertHoldValues[slot] : 0.0f;
    if (src.dataCount != nullptr && *src.dataCount > 0) {
        hold = static_cast<float>(src.dataEvents[*src.dataCount - 1].numericValue);
        if (slot < tape.convertHoldValues.size())
            tape.convertHoldValues[slot] = hold;
    }
    const size_t n = std::min(numSamples, dst.audioOrCv.size());
    std::fill_n(dst.audioOrCv.data(), n, hold);
}

std::span<const float> CompiledExecutionTape::masterLeft(size_t numSamples) const noexcept
{
    if (!hasMasterOutput || masterOutLeftOffset == kInvalidOffset)
        return {};
    const size_t n = std::min(numSamples, kSubBlockSize);
    if (masterOutLeftOffset + n > audioArena.size())
        return {};
    return {audioArena.data() + masterOutLeftOffset, n};
}

std::span<const float> CompiledExecutionTape::masterRight(size_t numSamples) const noexcept
{
    if (!hasMasterOutput || masterOutRightOffset == kInvalidOffset)
        return {};
    const size_t n = std::min(numSamples, kSubBlockSize);
    if (masterOutRightOffset + n > audioArena.size())
        return {};
    return {audioArena.data() + masterOutRightOffset, n};
}

void CompiledExecutionTape::executeSubBlock(const ProcessContext& ctx) noexcept
{
    std::fill(midiCounters.begin(), midiCounters.end(), size_t{0});
    std::fill(dataCounters.begin(), dataCounters.end(), size_t{0});

    const size_t numSamples = std::min(ctx.numSamples, kSubBlockSize);

    for (const auto& step : steps) {
        switch (step.kind) {
        case ExecutionStepKind::ProcessNode:
            if (step.processor != nullptr) {
                const std::span<const PortView> inputs(
                    stepPortViews.data() + step.inputStart, step.inputCount);
                const std::span<PortView> outputs(
                    stepPortViews.data() + step.outputStart, step.outputCount);
                if (!step.bypassed) {
                    const bool doFadeIn = step.bypassFade
                        && step.bypassFadeSlot < bypassFadeDone.size()
                        && bypassFadeDone[step.bypassFadeSlot] < CompiledExecutionTape::kBypassFadeSamples;
                    if (!doFadeIn) {
                        step.processor->processSubBlock(ctx, inputs, outputs);
                    } else {
                        std::array<std::array<float, kSubBlockSize>, 8> drySave{};
                        size_t outTypeOrdinal[kSignalTypeCount] = {};
                        size_t dryCursor = 0;
                        for (size_t o = 0; o < outputs.size() && dryCursor < drySave.size(); ++o) {
                            const auto& out = outputs[o];
                            if (out.type != SignalType::Audio && out.type != SignalType::CV)
                                continue;
                            const size_t tIdx = static_cast<size_t>(out.type);
                            const size_t wantOrd = (tIdx < kSignalTypeCount) ? outTypeOrdinal[tIdx]++ : 0;
                            const bool forceSilence = (out.type == SignalType::Audio && step.bypassSilencesAudio)
                                                   || (out.type == SignalType::CV && step.bypassSilencesCv);
                            const PortView* matchIn = nullptr;
                            if (!forceSilence) {
                                size_t seenOrd = 0;
                                for (const auto& in : inputs) {
                                    if (in.type == out.type) {
                                        if (seenOrd == wantOrd) { matchIn = &in; break; }
                                        ++seenOrd;
                                    }
                                }
                            }
                            if (matchIn != nullptr && matchIn->audioOrCv.size() >= numSamples)
                                std::memcpy(drySave[dryCursor].data(), matchIn->audioOrCv.data(), numSamples * sizeof(float));
                            else
                                std::fill_n(drySave[dryCursor].data(), numSamples, 0.0f);
                            ++dryCursor;
                        }
                        step.processor->processSubBlock(ctx, inputs, outputs);
                        const uint16_t startDone = bypassFadeDone[step.bypassFadeSlot];
                        const float invFade = 1.0f / static_cast<float>(CompiledExecutionTape::kBypassFadeSamples);
                        size_t applyCursor = 0;
                        for (size_t o = 0; o < outputs.size() && applyCursor < dryCursor; ++o) {
                            auto& out = outputs[o];
                            if ((out.type == SignalType::Audio || out.type == SignalType::CV)
                                && out.audioOrCv.size() >= numSamples)
                            {
                                const float* dry = drySave[applyCursor].data();
                                float* dst = out.audioOrCv.data();
                                for (size_t s = 0; s < numSamples; ++s) {
                                    const uint16_t pos = std::min<uint16_t>(
                                        CompiledExecutionTape::kBypassFadeSamples,
                                        static_cast<uint16_t>(startDone + s + 1u));
                                    const float wetMix = static_cast<float>(pos) * invFade;
                                    dst[s] = dry[s] * (1.0f - wetMix) + dst[s] * wetMix;
                                }
                                ++applyCursor;
                            }
                        }
                        bypassFadeDone[step.bypassFadeSlot] = std::min<uint16_t>(
                            CompiledExecutionTape::kBypassFadeSamples,
                            static_cast<uint16_t>(startDone + numSamples));
                    }
                } else {
                    const uint16_t startDone = (step.bypassFade && step.bypassFadeSlot < bypassFadeDone.size())
                        ? bypassFadeDone[step.bypassFadeSlot]
                        : CompiledExecutionTape::kBypassFadeSamples;
                    const bool doFadeOut = step.bypassFade
                        && step.bypassFadeSlot < bypassFadeDone.size()
                        && startDone < CompiledExecutionTape::kBypassFadeSamples;
                    std::array<std::array<float, kSubBlockSize>, 8> wetSave{};
                    size_t savedAudioCount = 0;
                    if (doFadeOut) {
                        step.processor->processSubBlock(ctx, inputs, outputs);
                        for (size_t o = 0; o < outputs.size() && savedAudioCount < wetSave.size(); ++o) {
                            if ((outputs[o].type == SignalType::Audio || outputs[o].type == SignalType::CV)
                                && outputs[o].audioOrCv.size() >= numSamples)
                            {
                                std::memcpy(wetSave[savedAudioCount].data(), outputs[o].audioOrCv.data(), numSamples * sizeof(float));
                                ++savedAudioCount;
                            }
                        }
                        bypassFadeDone[step.bypassFadeSlot] = std::min<uint16_t>(
                            CompiledExecutionTape::kBypassFadeSamples,
                            static_cast<uint16_t>(startDone + numSamples));
                    }

                    // Count occurrences by signal type so k-th output only maps to k-th input (extra outs -> silent)
                    size_t outTypeOrdinal[kSignalTypeCount] = {};
                    size_t wetCursor = 0;
                    const float invFade = 1.0f / static_cast<float>(CompiledExecutionTape::kBypassFadeSamples);
                    for (size_t o = 0; o < outputs.size(); ++o) {
                        auto& out = outputs[o];
                        const size_t tIdx = static_cast<size_t>(out.type);
                        const size_t wantOrd = (tIdx < kSignalTypeCount) ? outTypeOrdinal[tIdx]++ : 0;
                        const bool forceSilence = (out.type == SignalType::Audio && step.bypassSilencesAudio)
                                               || (out.type == SignalType::CV && step.bypassSilencesCv);
                        const PortView* matchIn = nullptr;
                        if (!forceSilence) {
                            size_t seenOrd = 0;
                            for (const auto& in : inputs) {
                                if (in.type == out.type) {
                                    if (seenOrd == wantOrd) {
                                        matchIn = &in;
                                        break;
                                    }
                                    ++seenOrd;
                                }
                            }
                        }
                        switch (out.type) {
                        case SignalType::Audio:
                        case SignalType::CV:
                            if (matchIn != nullptr)
                                std::memcpy(out.audioOrCv.data(), matchIn->audioOrCv.data(), numSamples * sizeof(float));
                            else
                                std::fill_n(out.audioOrCv.data(), numSamples, 0.0f);
                            // Apply PDC alignment to dry signal FIRST so wet (already latent) is not double-delayed
                            if (o < step.bypassPdcCount && step.bypassPdcStart + o < bypassPdcSlots.size()) {
                                const uint32_t pdcSlot = bypassPdcSlots[step.bypassPdcStart + o];
                                if (pdcSlot != CompiledExecutionTape::kInvalidPdcSlot)
                                    executePdcDelay(*this, pdcSlot, out.audioOrCv, out.audioOrCv, numSamples);
                            }
                            if (doFadeOut && wetCursor < wetSave.size() && numSamples > 0) {
                                const float* wet = wetSave[wetCursor].data();
                                float* dst = out.audioOrCv.data();
                                for (size_t s = 0; s < numSamples; ++s) {
                                    const uint16_t pos = std::min<uint16_t>(
                                        CompiledExecutionTape::kBypassFadeSamples,
                                        static_cast<uint16_t>(startDone + s + 1u));
                                    const float dryMix = static_cast<float>(pos) * invFade;
                                    dst[s] = wet[s] * (1.0f - dryMix) + dst[s] * dryMix;
                                }
                                ++wetCursor;
                            }
                            break;
                        case SignalType::Midi:
                            if (matchIn != nullptr && matchIn->midiCount != nullptr && out.midiCount != nullptr) {
                                const size_t cnt = std::min(*matchIn->midiCount, out.midiEvents.size());
                                for (size_t e = 0; e < cnt; ++e) out.midiEvents[e] = matchIn->midiEvents[e];
                                *out.midiCount = cnt;
                            } else if (out.midiCount != nullptr) {
                                *out.midiCount = 0;
                            }
                            break;
                        case SignalType::Data:
                        case SignalType::SceneObject:
                        case SignalType::SceneMaterial:
                        case SignalType::SceneSurface:
                            if (matchIn != nullptr && matchIn->dataCount != nullptr && out.dataCount != nullptr) {
                                const size_t cnt = std::min(*matchIn->dataCount, out.dataEvents.size());
                                for (size_t e = 0; e < cnt; ++e) out.dataEvents[e] = matchIn->dataEvents[e];
                                *out.dataCount = cnt;
                            } else if (out.dataCount != nullptr) {
                                *out.dataCount = 0;
                            }
                            break;
                        }
                    }
                }
            }
            break;
        case ExecutionStepKind::SumAudio:
            executeSumAudio(*this, step, numSamples);
            break;
        case ExecutionStepKind::MergeMidi:
            executeMergeMidi(*this, step);
            break;
        case ExecutionStepKind::MergeData:
            executeMergeData(*this, step);
            break;
        case ExecutionStepKind::DelayRead:
            executeDelayRead(*this, step, numSamples);
            break;
        case ExecutionStepKind::DelayWrite:
            executeDelayWrite(*this, step, numSamples);
            break;
        case ExecutionStepKind::DelayComp:
            executePdcDelay(*this,
                            static_cast<uint32_t>(step.delaySlotIndex),
                            portPool[step.pdcSrcPortIndex].audioOrCv,
                            portPool[step.dstPortIndex].audioOrCv,
                            numSamples);
            break;
        case ExecutionStepKind::ConvertCvToData:
            executeConvertCvToData(*this, step, numSamples);
            break;
        case ExecutionStepKind::ConvertDataToCv:
            executeConvertDataToCv(*this, step, numSamples);
            break;
        }
    }
}

} // namespace plugit::core
