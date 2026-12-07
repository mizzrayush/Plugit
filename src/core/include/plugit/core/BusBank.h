#pragma once
#include "plugit/core/CoreVersion.h"
#include "plugit/core/SignalTypes.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <span>
#include <string_view>

namespace plugit::core {

// Lock-free, zero-allocation typed wireless BusBank for global (bus.send_*/bus.recv_*)
// and container-local (sub.send_*/sub.recv_*) modulation, audio, MIDI, Data, and Scene buses.
class BusBank {
public:
    static constexpr size_t kMaxSlots = 64;
    static constexpr size_t kMaxMidiPerSlot = 32;
    static constexpr size_t kMaxDataPerSlot = 16;

    [[nodiscard]] static constexpr uint64_t hashKey(std::string_view name, SignalType type) noexcept
    {
        uint64_t h = 14695981039346656037ULL;
        for (unsigned char c : name) {
            h ^= static_cast<uint64_t>(c);
            h *= 1099511628211ULL;
        }
        h ^= static_cast<uint64_t>(type) + 0x9e3779b97f4a7c15ULL;
        h *= 1099511628211ULL;
        return (h == 0) ? 1ULL : h;
    }

    [[nodiscard]] static constexpr uint64_t hashChannelIndex(int channelIdx, SignalType type) noexcept
    {
        const uint64_t ch = static_cast<uint64_t>(channelIdx < 0 ? 0 : channelIdx);
        return hashKey("ch", type) ^ (ch * 1099511628211ULL + 0x517cc1b727220a95ULL);
    }

    void reset() noexcept
    {
        for (auto& s : slots_) {
            s.occupied = false;
            s.key = 0;
            s.type = SignalType::Audio;
            s.writeGen = 0;
            s.consumedSameGen = false;
            s.audioSamples.fill(0.0f);
            s.midiCount = 0;
            s.dataCount = 0;
        }
        currentGen_ = 1;
    }

    void beginSubBlock() noexcept
    {
        ++currentGen_;
        if (currentGen_ == 0)
            currentGen_ = 1;
    }

    void writeAudioOrCv(uint64_t key, SignalType type, std::span<const float> src, float gain = 1.0f) noexcept
    {
        if (Slot* s = findOrAlloc(key, type)) {
            const size_t n = std::min(src.size(), kSubBlockSize);
            if (s->writeGen != currentGen_) {
                s->writeGen = currentGen_;
                for (size_t i = 0; i < n; ++i)
                    s->audioSamples[i] = src[i] * gain;
                for (size_t i = n; i < kSubBlockSize; ++i)
                    s->audioSamples[i] = 0.0f;
            } else {
                for (size_t i = 0; i < n; ++i)
                    s->audioSamples[i] += src[i] * gain;
            }
        }
    }

    bool readAudioOrCv(uint64_t key, SignalType type, std::span<float> dst, float gain = 1.0f) const noexcept
    {
        const size_t n = std::min(dst.size(), kSubBlockSize);
        if (const Slot* s = findExisting(key, type)) {
            // Allow current-block reads or 1-sub-block wireless feedback reads
            if (s->writeGen == currentGen_ || s->writeGen + 1 == currentGen_) {
                for (size_t i = 0; i < n; ++i)
                    dst[i] = s->audioSamples[i] * gain;
                return true;
            }
        }
        std::fill_n(dst.data(), n, 0.0f);
        return false;
    }

    void writeMidi(uint64_t key, std::span<const MidiEvent> src) noexcept
    {
        if (Slot* s = findOrAlloc(key, SignalType::Midi)) {
            if (s->writeGen != currentGen_) {
                s->writeGen = currentGen_;
                s->consumedSameGen = false;
                s->midiCount = 0;
            }
            const size_t room = kMaxMidiPerSlot - s->midiCount;
            const size_t n = std::min(src.size(), room);
            for (size_t i = 0; i < n; ++i)
                s->midiEvents[s->midiCount++] = src[i];
        }
    }

    size_t readMidi(uint64_t key, std::span<MidiEvent> dst) const noexcept
    {
        if (const Slot* s = findExisting(key, SignalType::Midi)) {
            const bool sameGen = (s->writeGen == currentGen_);
            const bool prevUnconsumed = (s->writeGen + 1 == currentGen_) && !s->consumedSameGen;
            if (sameGen || prevUnconsumed) {
                if (sameGen) s->consumedSameGen = true;
                const size_t n = std::min(s->midiCount, dst.size());
                for (size_t i = 0; i < n; ++i)
                    dst[i] = s->midiEvents[i];
                return n;
            }
        }
        return 0;
    }

    void writeData(uint64_t key, SignalType type, std::span<const DataAtom> src) noexcept
    {
        if (Slot* s = findOrAlloc(key, type)) {
            if (s->writeGen != currentGen_) {
                s->writeGen = currentGen_;
                s->consumedSameGen = false;
                s->dataCount = 0;
            }
            const size_t room = kMaxDataPerSlot - s->dataCount;
            const size_t n = std::min(src.size(), room);
            for (size_t i = 0; i < n; ++i)
                s->dataEvents[s->dataCount++] = src[i];
        }
    }

    size_t readData(uint64_t key, SignalType type, std::span<DataAtom> dst) const noexcept
    {
        if (const Slot* s = findExisting(key, type)) {
            const bool sameGen = (s->writeGen == currentGen_);
            const bool prevUnconsumed = (s->writeGen + 1 == currentGen_) && !s->consumedSameGen;
            if (sameGen || prevUnconsumed) {
                if (sameGen) s->consumedSameGen = true;
                const size_t n = std::min(s->dataCount, dst.size());
                for (size_t i = 0; i < n; ++i)
                    dst[i] = s->dataEvents[i];
                return n;
            }
        }
        return 0;
    }

    [[nodiscard]] size_t occupiedCount() const noexcept
    {
        size_t cnt = 0;
        for (const auto& s : slots_)
            if (s.occupied) ++cnt;
        return cnt;
    }

    [[nodiscard]] uint64_t generation() const noexcept { return currentGen_; }

private:
    struct Slot {
        bool occupied = false;
        uint64_t key = 0;
        SignalType type = SignalType::Audio;
        uint64_t writeGen = 0;
        mutable bool consumedSameGen = false;
        std::array<float, kSubBlockSize> audioSamples{};
        std::array<MidiEvent, kMaxMidiPerSlot> midiEvents{};
        size_t midiCount = 0;
        std::array<DataAtom, kMaxDataPerSlot> dataEvents{};
        size_t dataCount = 0;
    };

    Slot* findOrAlloc(uint64_t key, SignalType type) noexcept
    {
        if (key == 0) key = 1;
        const size_t start = static_cast<size_t>(key % kMaxSlots);
        for (size_t i = 0; i < kMaxSlots; ++i) {
            auto& s = slots_[(start + i) % kMaxSlots];
            if (!s.occupied) {
                s.occupied = true;
                s.key = key;
                s.type = type;
                s.writeGen = 0;
                return &s;
            }
            if (s.key == key && s.type == type)
                return &s;
        }
        return nullptr;
    }

    const Slot* findExisting(uint64_t key, SignalType type) const noexcept
    {
        if (key == 0) key = 1;
        const size_t start = static_cast<size_t>(key % kMaxSlots);
        for (size_t i = 0; i < kMaxSlots; ++i) {
            const auto& s = slots_[(start + i) % kMaxSlots];
            if (!s.occupied)
                return nullptr;
            if (s.key == key && s.type == type)
                return &s;
        }
        return nullptr;
    }

    std::array<Slot, kMaxSlots> slots_{};
    uint64_t currentGen_ = 1;
};

} // namespace plugit::core
