#pragma once
#include "plugit/core/CoreVersion.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace plugit::core {

class NodeProcessor;

inline constexpr size_t kMaxClapModSlots = 128;

struct VoiceNoteExpressions {
    float tuningSemis = 0.0f;
    float volumeGain  = 1.0f;
    float pan         = 0.0f;
    float brightness  = 0.0f;
    float pressure    = 0.0f;
    float vibrato     = 0.0f;
    float expression  = 1.0f;

    void reset() noexcept
    {
        tuningSemis = 0.0f;
        volumeGain  = 1.0f;
        pan         = 0.0f;
        brightness  = 0.0f;
        pressure    = 0.0f;
        vibrato     = 0.0f;
        expression  = 1.0f;
    }
};

struct NoteEndEvent {
    int32_t noteId       = -1;
    int16_t portIndex    = 0;
    int16_t channel      = 0;
    int16_t key          = 0;
    uint32_t sampleOffset = 0;
};

struct PolyVoiceParamModBinding {
    uint32_t dawSlot = 0;
    uint32_t paramIndex = 0;
    float basePlain = 0.0f;
    float minValue = 0.0f;
    float maxValue = 1.0f;
    float skew = 1.0f;
    std::array<NodeProcessor*, kMaxPolyVoices> voiceProcs{};
};

// Pure C++20 zero-allocation lock-free CLAP polyphonic modulation & note-expression state bank.
class ClapPolyModTable {
public:
    static constexpr size_t kNoteEndCapacity = 128;

    ClapPolyModTable() noexcept { reset(); }

    void reset() noexcept
    {
        for (auto& m : monoOffsets_)
            m.store(0.0f, std::memory_order_relaxed);
        for (auto& bn : slotBaseNorm_)
            bn.store(-1.0f, std::memory_order_relaxed);
        for (auto& v : voices_)
            clearVoiceSlot(v);
        noteEndHead_.store(0, std::memory_order_relaxed);
        noteEndTail_.store(0, std::memory_order_relaxed);
        for (auto& b : pendingNoteIds_)
            b.reset();
        for (auto& b : pendingNoteOffIds_)
            b.reset();
    }

    void setSlotBaseNormalized(uint32_t slot, float baseNorm) noexcept
    {
        if (slot < kMaxClapModSlots)
            slotBaseNorm_[slot].store(std::clamp(baseNorm, 0.0f, 1.0f), std::memory_order_relaxed);
    }

    [[nodiscard]] bool hasSlotBaseNormalized(uint32_t slot) const noexcept
    {
        return (slot < kMaxClapModSlots) && (slotBaseNorm_[slot].load(std::memory_order_relaxed) >= 0.0f);
    }

    [[nodiscard]] float slotBaseNormalized(uint32_t slot) const noexcept
    {
        return (slot < kMaxClapModSlots) ? slotBaseNorm_[slot].load(std::memory_order_relaxed) : -1.0f;
    }

    void setMonoModOffset(uint32_t slot, float normalizedDelta) noexcept
    {
        if (slot < kMaxClapModSlots)
            monoOffsets_[slot].store(std::clamp(normalizedDelta, -1.0f, 1.0f), std::memory_order_relaxed);
    }

    [[nodiscard]] float monoModOffset(uint32_t slot) const noexcept
    {
        return (slot < kMaxClapModSlots) ? monoOffsets_[slot].load(std::memory_order_relaxed) : 0.0f;
    }

    // Bind active voice slot `v` to a playing note's CLAP (noteId, ch, key), clearing stale residue.
    void registerVoiceNote(size_t voiceIdx, int32_t noteId, int16_t channel, int16_t key) noexcept
    {
        if (voiceIdx >= kMaxPolyVoices)
            return;
        auto& v = voices_[voiceIdx];
        clearVoiceSlot(v);
        v.noteId.store(noteId, std::memory_order_relaxed);
        v.channel.store(channel, std::memory_order_relaxed);
        v.key.store(key, std::memory_order_relaxed);
        v.active.store(true, std::memory_order_release);
    }

    void releaseVoiceNote(size_t voiceIdx, bool enqueueClapNoteEnd = true, uint32_t sampleOffset = 0) noexcept
    {
        if (voiceIdx >= kMaxPolyVoices)
            return;
        auto& v = voices_[voiceIdx];
        if (enqueueClapNoteEnd && v.active.load(std::memory_order_acquire)) {
            const int32_t nid = v.noteId.load(std::memory_order_relaxed);
            const int16_t ch = v.channel.load(std::memory_order_relaxed);
            const int16_t ky = v.key.load(std::memory_order_relaxed);
            if (nid >= 0 || ky >= 0) {
                pushNoteEnd(NoteEndEvent{nid, 0, ch, ky, sampleOffset});
            }
        }
        clearVoiceSlot(v);
    }

    void queueIncomingNoteId(uint8_t channel, uint8_t key, int32_t noteId) noexcept
    {
        const size_t idx = (static_cast<size_t>(channel & 0x0Fu) << 7) | static_cast<size_t>(key & 0x7Fu);
        if (idx < pendingNoteIds_.size())
            pendingNoteIds_[idx].push(noteId);
    }

    [[nodiscard]] int32_t peekIncomingNoteId(uint8_t channel, uint8_t key) const noexcept
    {
        const size_t idx = (static_cast<size_t>(channel & 0x0Fu) << 7) | static_cast<size_t>(key & 0x7Fu);
        if (idx < pendingNoteIds_.size())
            return pendingNoteIds_[idx].peek();
        return -1;
    }

    [[nodiscard]] int32_t consumeIncomingNoteId(uint8_t channel, uint8_t key) noexcept
    {
        const size_t idx = (static_cast<size_t>(channel & 0x0Fu) << 7) | static_cast<size_t>(key & 0x7Fu);
        if (idx < pendingNoteIds_.size())
            return pendingNoteIds_[idx].pop();
        return -1;
    }

    void queueIncomingNoteOffId(uint8_t channel, uint8_t key, int32_t noteId) noexcept
    {
        const size_t idx = (static_cast<size_t>(channel & 0x0Fu) << 7) | static_cast<size_t>(key & 0x7Fu);
        if (idx < pendingNoteOffIds_.size())
            pendingNoteOffIds_[idx].push(noteId);
    }

    [[nodiscard]] int32_t consumeIncomingNoteOffId(uint8_t channel, uint8_t key) noexcept
    {
        const size_t idx = (static_cast<size_t>(channel & 0x0Fu) << 7) | static_cast<size_t>(key & 0x7Fu);
        if (idx < pendingNoteOffIds_.size())
            return pendingNoteOffIds_[idx].pop();
        return -1;
    }

    [[nodiscard]] bool findActiveVoiceByNoteId(int32_t noteId, int16_t channel, int16_t key, size_t& outVoiceIdx) const noexcept
    {
        if (noteId >= 0) {
            for (size_t i = 0; i < kMaxPolyVoices; ++i) {
                const auto& v = voices_[i];
                if (v.active.load(std::memory_order_acquire)
                    && v.noteId.load(std::memory_order_relaxed) == noteId)
                {
                    outVoiceIdx = i;
                    return true;
                }
            }
        }
        for (size_t i = 0; i < kMaxPolyVoices; ++i) {
            const auto& v = voices_[i];
            if (v.active.load(std::memory_order_acquire)
                && (channel < 0 || v.channel.load(std::memory_order_relaxed) == channel)
                && (key < 0 || v.key.load(std::memory_order_relaxed) == key))
            {
                outVoiceIdx = i;
                return true;
            }
        }
        return false;
    }

    void setPolyModOffset(int32_t noteId, int16_t /*portIndex*/, int16_t channel, int16_t key,
                          uint32_t slot, float normalizedDelta) noexcept
    {
        if (slot >= kMaxClapModSlots)
            return;
        const float clamped = std::clamp(normalizedDelta, -1.0f, 1.0f);
        for (size_t i = 0; i < kMaxPolyVoices; ++i) {
            auto& v = voices_[i];
            if (!v.active.load(std::memory_order_acquire))
                continue;
            if (matchesVoice(v, noteId, channel, key))
                v.polyOffsets[slot].store(clamped, std::memory_order_relaxed);
        }
    }

    [[nodiscard]] float polyModOffsetForVoice(size_t voiceIdx, uint32_t slot) const noexcept
    {
        if (voiceIdx >= kMaxPolyVoices || slot >= kMaxClapModSlots)
            return 0.0f;
        const auto& v = voices_[voiceIdx];
        if (!v.active.load(std::memory_order_acquire))
            return 0.0f;
        return v.polyOffsets[slot].load(std::memory_order_relaxed);
    }

    // CLAP Note Expression IDs match <clap/events.h>:
    // 0=VOLUME, 1=PAN, 2=TUNING, 3=VIBRATO, 4=EXPRESSION, 5=BRIGHTNESS, 6=PRESSURE
    void applyNoteExpression(int32_t noteId, int16_t channel, int16_t key, uint32_t expressionId, double value) noexcept
    {
        const float fval = static_cast<float>(value);
        for (size_t i = 0; i < kMaxPolyVoices; ++i) {
            auto& v = voices_[i];
            if (!v.active.load(std::memory_order_acquire))
                continue;
            if (!matchesVoice(v, noteId, channel, key))
                continue;
            switch (expressionId) {
            case 0: v.exprVolume.store(std::clamp(fval, 0.0f, 4.0f), std::memory_order_relaxed); break;
            case 1: v.exprPan.store(std::clamp(fval, 0.0f, 1.0f) * 2.0f - 1.0f, std::memory_order_relaxed); break;
            case 2: v.exprTuning.store(std::clamp(fval, -120.0f, 120.0f), std::memory_order_relaxed); break;
            case 3: v.exprVibrato.store(std::clamp(fval, 0.0f, 1.0f), std::memory_order_relaxed); break;
            case 4: v.exprExpression.store(std::clamp(fval, 0.0f, 1.0f), std::memory_order_relaxed); break;
            case 5: v.exprBrightness.store(std::clamp(fval, 0.0f, 1.0f), std::memory_order_relaxed); break;
            case 6: v.exprPressure.store(std::clamp(fval, 0.0f, 1.0f), std::memory_order_relaxed); break;
            default: break;
            }
        }
    }

    [[nodiscard]] VoiceNoteExpressions readVoiceExpressions(size_t voiceIdx) const noexcept
    {
        VoiceNoteExpressions out;
        if (voiceIdx >= kMaxPolyVoices)
            return out;
        const auto& v = voices_[voiceIdx];
        if (!v.active.load(std::memory_order_acquire))
            return out;
        out.volumeGain = v.exprVolume.load(std::memory_order_relaxed);
        out.pan = v.exprPan.load(std::memory_order_relaxed);
        out.tuningSemis = v.exprTuning.load(std::memory_order_relaxed);
        out.vibrato = v.exprVibrato.load(std::memory_order_relaxed);
        out.expression = v.exprExpression.load(std::memory_order_relaxed);
        out.brightness = v.exprBrightness.load(std::memory_order_relaxed);
        out.pressure = v.exprPressure.load(std::memory_order_relaxed);
        return out;
    }

    void pushNoteEnd(const NoteEndEvent& ev) noexcept
    {
        const uint32_t head = noteEndHead_.load(std::memory_order_relaxed);
        const uint32_t tail = noteEndTail_.load(std::memory_order_acquire);
        if (head - tail >= kNoteEndCapacity)
            return;
        noteEnds_[head % kNoteEndCapacity] = ev;
        noteEndHead_.store(head + 1u, std::memory_order_release);
    }

    size_t drainNoteEnds(NoteEndEvent* out, size_t maxCount) noexcept
    {
        uint32_t tail = noteEndTail_.load(std::memory_order_relaxed);
        const uint32_t head = noteEndHead_.load(std::memory_order_acquire);
        size_t n = 0;
        while (tail != head && n < maxCount) {
            out[n++] = noteEnds_[tail % kNoteEndCapacity];
            ++tail;
        }
        noteEndTail_.store(tail, std::memory_order_release);
        return n;
    }

private:
    struct VoiceBucket {
        std::atomic<bool> active{false};
        std::atomic<int32_t> noteId{-1};
        std::atomic<int16_t> channel{0};
        std::atomic<int16_t> key{-1};
        std::array<std::atomic<float>, kMaxClapModSlots> polyOffsets{};
        std::atomic<float> exprVolume{1.0f};
        std::atomic<float> exprPan{0.0f};
        std::atomic<float> exprTuning{0.0f};
        std::atomic<float> exprVibrato{0.0f};
        std::atomic<float> exprExpression{1.0f};
        std::atomic<float> exprBrightness{0.0f};
        std::atomic<float> exprPressure{0.0f};
    };

    static void clearVoiceSlot(VoiceBucket& v) noexcept
    {
        v.active.store(false, std::memory_order_release);
        v.noteId.store(-1, std::memory_order_relaxed);
        v.channel.store(0, std::memory_order_relaxed);
        v.key.store(-1, std::memory_order_relaxed);
        for (auto& o : v.polyOffsets)
            o.store(0.0f, std::memory_order_relaxed);
        v.exprVolume.store(1.0f, std::memory_order_relaxed);
        v.exprPan.store(0.0f, std::memory_order_relaxed);
        v.exprTuning.store(0.0f, std::memory_order_relaxed);
        v.exprVibrato.store(0.0f, std::memory_order_relaxed);
        v.exprExpression.store(1.0f, std::memory_order_relaxed);
        v.exprBrightness.store(0.0f, std::memory_order_relaxed);
        v.exprPressure.store(0.0f, std::memory_order_relaxed);
    }

    static bool matchesVoice(const VoiceBucket& v, int32_t noteId, int16_t ch, int16_t key) noexcept
    {
        const int32_t vNid = v.noteId.load(std::memory_order_relaxed);
        if (noteId >= 0 && vNid >= 0)
            return vNid == noteId;
        const int16_t vKey = v.key.load(std::memory_order_relaxed);
        const int16_t vCh = v.channel.load(std::memory_order_relaxed);
        if (key >= 0 && vKey != key)
            return false;
        if (ch >= 0 && vCh != ch)
            return false;
        return (key >= 0 || ch >= 0 || noteId < 0);
    }

    struct PendingIdBucket {
        std::array<std::atomic<int32_t>, 4> ids{};
        std::atomic<uint8_t> head{0};
        std::atomic<uint8_t> tail{0};

        void reset() noexcept
        {
            for (auto& x : ids) x.store(-1, std::memory_order_relaxed);
            head.store(0, std::memory_order_relaxed);
            tail.store(0, std::memory_order_relaxed);
        }

        void push(int32_t noteId) noexcept
        {
            const uint8_t h = head.load(std::memory_order_relaxed);
            ids[h & 3u].store(noteId, std::memory_order_relaxed);
            head.store(static_cast<uint8_t>(h + 1u), std::memory_order_release);
        }

        int32_t peek() const noexcept
        {
            const uint8_t t = tail.load(std::memory_order_relaxed);
            const uint8_t h = head.load(std::memory_order_acquire);
            if (t == h)
                return -1;
            return ids[t & 3u].load(std::memory_order_relaxed);
        }

        int32_t pop() noexcept
        {
            const uint8_t t = tail.load(std::memory_order_relaxed);
            const uint8_t h = head.load(std::memory_order_acquire);
            if (t == h)
                return -1;
            const int32_t id = ids[t & 3u].exchange(-1, std::memory_order_relaxed);
            tail.store(static_cast<uint8_t>(t + 1u), std::memory_order_release);
            return id;
        }
    };

    std::array<std::atomic<float>, kMaxClapModSlots> monoOffsets_{};
    std::array<std::atomic<float>, kMaxClapModSlots> slotBaseNorm_{};
    std::array<VoiceBucket, kMaxPolyVoices> voices_{};
    std::array<PendingIdBucket, 2048> pendingNoteIds_{};
    std::array<PendingIdBucket, 2048> pendingNoteOffIds_{};
    std::array<NoteEndEvent, kNoteEndCapacity> noteEnds_{};
    std::atomic<uint32_t> noteEndHead_{0};
    std::atomic<uint32_t> noteEndTail_{0};
};

} // namespace plugit::core
