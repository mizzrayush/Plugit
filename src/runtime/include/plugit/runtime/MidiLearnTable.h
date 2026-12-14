#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>

namespace plugit::runtime {

struct MidiCcMapping {
    bool active = false;
    uint8_t cc = 0;
    int8_t channel = -1; // -1 = Omni (all 16 channels), 0..15 = specific channel
    bool invert = false;
    int32_t paramSlot = -1;
    float minNorm = 0.0f;
    float maxNorm = 1.0f;
};

/**
 * @brief Fixed-capacity wait-free MIDI CC Learn mapping table (7.150, 7.151).
 *
 * Audio thread reads and updates atomic scalars strictly with zero heap allocations
 * and zero locks. Each slot packs cleanly into one lock-free uint64_t.
 */
class MidiLearnTable final {
public:
    static constexpr size_t kMaxMappings = 64;
    static constexpr size_t kMaxHostNotifySlots = 256;

    MidiLearnTable()
    {
        for (auto& s : slots_)
            s.store(0ULL, std::memory_order_relaxed);
        for (auto& n : pendingNotifyQ16_)
            n.store(-1, std::memory_order_relaxed);
    }

    void armLearn(int32_t paramSlot) noexcept
    {
        capturedCcPacket_.store(0u, std::memory_order_release);
        armedParamSlot_.store(paramSlot, std::memory_order_release);
    }

    void cancelLearn() noexcept
    {
        armedParamSlot_.store(-1, std::memory_order_release);
        capturedCcPacket_.store(0u, std::memory_order_release);
    }

    [[nodiscard]] int32_t armedParamSlot() const noexcept
    {
        return armedParamSlot_.load(std::memory_order_acquire);
    }

    bool addOrReplaceMapping(const MidiCcMapping& m) noexcept
    {
        if (m.paramSlot < 0 || m.paramSlot >= 32767)
            return false;
        const uint64_t packed = pack(m);
        int freeIdx = -1;
        for (size_t i = 0; i < kMaxMappings; ++i) {
            const uint64_t cur = slots_[i].load(std::memory_order_acquire);
            if ((cur >> 63) == 0ULL) {
                if (freeIdx < 0) freeIdx = static_cast<int>(i);
                continue;
            }
            const auto existing = unpack(cur);
            if (existing.paramSlot == m.paramSlot && existing.cc == m.cc && existing.channel == m.channel) {
                slots_[i].store(packed, std::memory_order_release);
                return true;
            }
        }
        if (freeIdx >= 0) {
            slots_[static_cast<size_t>(freeIdx)].store(packed, std::memory_order_release);
            return true;
        }
        return false;
    }

    void clearForSlot(int32_t paramSlot) noexcept
    {
        for (auto& s : slots_) {
            const uint64_t cur = s.load(std::memory_order_acquire);
            if ((cur >> 63) != 0ULL && unpack(cur).paramSlot == paramSlot)
                s.store(0ULL, std::memory_order_release);
        }
    }

    void clearAll() noexcept
    {
        cancelLearn();
        for (auto& s : slots_)
            s.store(0ULL, std::memory_order_release);
    }

    [[nodiscard]] std::vector<MidiCcMapping> snapshot() const
    {
        std::vector<MidiCcMapping> out;
        for (const auto& s : slots_) {
            const uint64_t cur = s.load(std::memory_order_acquire);
            if ((cur >> 63) != 0ULL)
                out.push_back(unpack(cur));
        }
        return out;
    }

    [[nodiscard]] bool hasMappingForSlot(int32_t paramSlot) const noexcept
    {
        return findCcForSlot(paramSlot) >= 0;
    }

    [[nodiscard]] int findCcForSlot(int32_t paramSlot) const noexcept
    {
        for (const auto& s : slots_) {
            const uint64_t cur = s.load(std::memory_order_acquire);
            if ((cur >> 63) != 0ULL) {
                const auto m = unpack(cur);
                if (m.paramSlot == paramSlot)
                    return static_cast<int>(m.cc);
            }
        }
        return -1;
    }

    // Audio-thread MIDI CC evaluation & Learn capture (ZERO allocations, ZERO locks)
    template <typename ApplyFn>
    void processMidiCcAudio(uint8_t status, uint8_t cc, uint8_t value, ApplyFn&& onMappedValue) noexcept
    {
        if ((status & 0xF0u) != 0xB0u || cc >= 120u) // Ignore channel mode messages (120..127)
            return;

        const uint8_t ch = status & 0x0Fu;
        const int32_t armed = armedParamSlot_.load(std::memory_order_acquire);
        if (armed >= 0) {
            const uint32_t pkt = 0x80000000u | (static_cast<uint32_t>(ch) << 8) | static_cast<uint32_t>(cc & 0x7Fu);
            capturedCcPacket_.store(pkt, std::memory_order_release);
            armedParamSlot_.store(-1, std::memory_order_release);
        }

        const float rawNorm = std::clamp(static_cast<float>(value & 0x7Fu) / 127.0f, 0.0f, 1.0f);
        for (const auto& s : slots_) {
            const uint64_t cur = s.load(std::memory_order_acquire);
            if ((cur >> 63) == 0ULL)
                continue;
            const auto m = unpack(cur);
            if (m.cc != (cc & 0x7Fu))
                continue;
            if (m.channel >= 0 && m.channel != static_cast<int8_t>(ch))
                continue;
            const float unit = m.invert ? (1.0f - rawNorm) : rawNorm;
            const float mappedNorm = std::clamp(m.minNorm + (m.maxNorm - m.minNorm) * unit, 0.0f, 1.0f);
            onMappedValue(m.paramSlot, mappedNorm);
            if (m.paramSlot >= 0 && static_cast<size_t>(m.paramSlot) < kMaxHostNotifySlots) {
                const int32_t q16 = static_cast<int32_t>(std::lround(mappedNorm * 65535.0f));
                pendingNotifyQ16_[static_cast<size_t>(m.paramSlot)].store(q16, std::memory_order_release);
            }
        }
    }

    // Message-thread poll: returns true if an armed learn captured (cc, ch) and auto-binds it.
    bool consumeCapturedLearn(int32_t slotTarget, uint8_t& outCc, int8_t& outCh) noexcept
    {
        const uint32_t pkt = capturedCcPacket_.exchange(0u, std::memory_order_acquire);
        if ((pkt & 0x80000000u) == 0u)
            return false;
        outCc = static_cast<uint8_t>(pkt & 0x7Fu);
        outCh = static_cast<int8_t>((pkt >> 8) & 0x0Fu);
        MidiCcMapping m;
        m.active = true;
        m.cc = outCc;
        m.channel = -1; // Omni default on learn for smooth workflow; explicit channel also supported
        m.paramSlot = slotTarget;
        (void)addOrReplaceMapping(m);
        return true;
    }

    // Message-thread poll returning true when a pending Learn event exists waiting to bind.
    [[nodiscard]] bool peekCapturedPacket(uint8_t& outCc, uint8_t& outCh) const noexcept
    {
        const uint32_t pkt = capturedCcPacket_.load(std::memory_order_acquire);
        if ((pkt & 0x80000000u) == 0u)
            return false;
        outCc = static_cast<uint8_t>(pkt & 0x7Fu);
        outCh = static_cast<uint8_t>((pkt >> 8) & 0x0Fu);
        return true;
    }

    void clearCapturedPacket() noexcept { capturedCcPacket_.store(0u, std::memory_order_release); }

    [[nodiscard]] int32_t takePendingNotifyQ16(size_t paramSlot) noexcept
    {
        if (paramSlot >= kMaxHostNotifySlots)
            return -1;
        return pendingNotifyQ16_[paramSlot].exchange(-1, std::memory_order_acq_rel);
    }

private:
    static uint64_t pack(const MidiCcMapping& m) noexcept
    {
        const uint64_t activeBit = 1ULL << 63;
        const uint64_t ccBits = static_cast<uint64_t>(m.cc & 0x7Fu) << 56;
        const uint8_t chEnc = (m.channel < 0) ? 0u : static_cast<uint8_t>((m.channel & 0x0F) + 1);
        const uint64_t chBits = static_cast<uint64_t>(chEnc) << 48;
        const uint64_t invBit = (m.invert ? 1ULL : 0ULL) << 47;
        const uint64_t slotBits = static_cast<uint64_t>(m.paramSlot & 0x7FFF) << 32;
        const uint16_t loQ = static_cast<uint16_t>(std::lround(std::clamp(m.minNorm, 0.0f, 1.0f) * 65535.0f));
        const uint16_t hiQ = static_cast<uint16_t>(std::lround(std::clamp(m.maxNorm, 0.0f, 1.0f) * 65535.0f));
        return activeBit | ccBits | chBits | invBit | slotBits
             | (static_cast<uint64_t>(loQ) << 16) | static_cast<uint64_t>(hiQ);
    }

    static MidiCcMapping unpack(uint64_t v) noexcept
    {
        MidiCcMapping m;
        m.active = (v >> 63) != 0ULL;
        m.cc = static_cast<uint8_t>((v >> 56) & 0x7Fu);
        const uint8_t chEnc = static_cast<uint8_t>((v >> 48) & 0xFFu);
        m.channel = (chEnc == 0u) ? int8_t{-1} : static_cast<int8_t>(chEnc - 1);
        m.invert = ((v >> 47) & 1ULL) != 0ULL;
        m.paramSlot = static_cast<int32_t>((v >> 32) & 0x7FFFu);
        const uint16_t loQ = static_cast<uint16_t>((v >> 16) & 0xFFFFu);
        const uint16_t hiQ = static_cast<uint16_t>(v & 0xFFFFu);
        m.minNorm = static_cast<float>(loQ) / 65535.0f;
        m.maxNorm = static_cast<float>(hiQ) / 65535.0f;
        return m;
    }

    std::array<std::atomic<uint64_t>, kMaxMappings> slots_{};
    std::atomic<int32_t> armedParamSlot_{-1};
    std::atomic<uint32_t> capturedCcPacket_{0};
    std::array<std::atomic<int32_t>, kMaxHostNotifySlots> pendingNotifyQ16_{};
};

} // namespace plugit::runtime
