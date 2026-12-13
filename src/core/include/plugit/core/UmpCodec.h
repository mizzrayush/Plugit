#pragma once
#include "plugit/core/SignalTypes.h"
#include <algorithm>
#include <array>
#include <cstdint>

namespace plugit::core {

// Phase 7 Section F (7.123, 7.124, 7.129): Zero-allocation pure C++20 MIDI 2.0 UMP codec.
// Encodes/decodes MIDI 1.0 Channel Voice packets (MT 0x2) and MIDI 2.0 Channel Voice
// packets (MT 0x4) including Per-Note Pitch Bend (0x60) and Per-Note Management (0xF0).
struct UmpPacket {
    uint32_t word0 = 0;
    uint32_t word1 = 0;
    uint8_t wordCount = 1; // 1 for 32-bit (MT 0x2), 2 for 64-bit (MT 0x4)
    uint32_t sampleOffset = 0;

    [[nodiscard]] constexpr uint8_t messageType() const noexcept
    {
        return static_cast<uint8_t>((word0 >> 28) & 0x0Fu);
    }
    [[nodiscard]] constexpr uint8_t group() const noexcept
    {
        return static_cast<uint8_t>((word0 >> 24) & 0x0Fu);
    }
    [[nodiscard]] constexpr uint8_t statusNibble() const noexcept
    {
        return static_cast<uint8_t>((word0 >> 20) & 0x0Fu);
    }
    [[nodiscard]] constexpr uint8_t channel() const noexcept
    {
        return static_cast<uint8_t>((word0 >> 16) & 0x0Fu);
    }
};

class UmpCodec {
public:
    static constexpr uint8_t kMtMidi1ChannelVoice = 0x2u;
    static constexpr uint8_t kMtMidi2ChannelVoice = 0x4u;

    static constexpr UmpPacket encodeMidi1Ump(const MidiEvent& ev, uint8_t group = 0) noexcept
    {
        UmpPacket p;
        p.wordCount = 1;
        p.sampleOffset = ev.sampleOffset;
        p.word0 = (static_cast<uint32_t>(kMtMidi1ChannelVoice) << 28)
                | (static_cast<uint32_t>(group & 0x0Fu) << 24)
                | (static_cast<uint32_t>(ev.status) << 16)
                | (static_cast<uint32_t>(ev.data1 & 0x7Fu) << 8)
                | static_cast<uint32_t>(ev.data2 & 0x7Fu);
        return p;
    }

    static constexpr bool decodeMidi1Ump(const UmpPacket& p, MidiEvent& out) noexcept
    {
        if (p.messageType() != kMtMidi1ChannelVoice)
            return false;
        out.status = static_cast<uint8_t>((p.word0 >> 16) & 0xFFu);
        out.data1 = static_cast<uint8_t>((p.word0 >> 8) & 0x7Fu);
        out.data2 = static_cast<uint8_t>(p.word0 & 0x7Fu);
        out.sampleOffset = p.sampleOffset;
        return true;
    }

    // Encodes standard MIDI 1.0 channel voice messages into 64-bit MIDI 2.0 UMP (MT 0x4)
    // using top-bit-aligned upscaling so 7-bit and 14-bit values round-trip bit-exactly.
    static constexpr UmpPacket encodeMidi2FromMidi1(const MidiEvent& ev, uint8_t group = 0) noexcept
    {
        UmpPacket p;
        p.wordCount = 2;
        p.sampleOffset = ev.sampleOffset;
        const uint8_t st = ev.status & 0xF0u;
        const uint8_t ch = ev.status & 0x0Fu;
        const uint8_t d1 = ev.data1 & 0x7Fu;
        const uint8_t d2 = ev.data2 & 0x7Fu;

        p.word0 = (static_cast<uint32_t>(kMtMidi2ChannelVoice) << 28)
                | (static_cast<uint32_t>(group & 0x0Fu) << 24)
                | (static_cast<uint32_t>(ev.status) << 16);

        switch (st) {
        case 0x80u:
        case 0x90u: {
            p.word0 |= (static_cast<uint32_t>(d1) << 8); // attributeType = 0
            const uint32_t vel16 = (static_cast<uint32_t>(d2) << 9)
                                 | (d2 > 64u ? (static_cast<uint32_t>(d2 & 0x3Fu) << 3) : 0u);
            p.word1 = (vel16 << 16);
            break;
        }
        case 0xA0u: // Poly Pressure
        case 0xB0u: // Control Change
            p.word0 |= (static_cast<uint32_t>(d1) << 8);
            p.word1 = static_cast<uint32_t>(d2) << 25;
            break;
        case 0xC0u: // Program Change (bank invalid, low word stores program MSB)
            p.word1 = static_cast<uint32_t>(d1) << 24;
            break;
        case 0xD0u: // Channel Pressure
            p.word1 = static_cast<uint32_t>(d1) << 25;
            break;
        case 0xE0u: { // 14-bit Pitch Bend -> 32-bit unsigned (MSB in data2, LSB in data1)
            const uint32_t val14 = (static_cast<uint32_t>(d2) << 7) | static_cast<uint32_t>(d1);
            p.word1 = val14 << 18;
            break;
        }
        default:
            p = encodeMidi1Ump(ev, group);
            break;
        }
        return p;
    }

    static constexpr bool decodeToMidi1(const UmpPacket& p, MidiEvent& out) noexcept
    {
        if (p.messageType() == kMtMidi1ChannelVoice)
            return decodeMidi1Ump(p, out);
        if (p.messageType() != kMtMidi2ChannelVoice)
            return false;

        out.sampleOffset = p.sampleOffset;
        const uint8_t stNib = p.statusNibble();
        const uint8_t ch = p.channel();
        const uint8_t st = static_cast<uint8_t>((stNib << 4) | ch);
        out.status = st;
        const uint8_t idx = static_cast<uint8_t>((p.word0 >> 8) & 0x7Fu);

        switch (st & 0xF0u) {
        case 0x80u:
        case 0x90u: {
            out.data1 = idx;
            const uint32_t vel16 = (p.word1 >> 16) & 0xFFFFu;
            uint8_t vel7 = static_cast<uint8_t>(std::min<uint32_t>(127u, vel16 >> 9));
            if ((st & 0xF0u) == 0x90u && vel16 > 0u && vel7 == 0u)
                vel7 = 1u;
            out.data2 = vel7;
            return true;
        }
        case 0xA0u:
        case 0xB0u:
            out.data1 = idx;
            out.data2 = static_cast<uint8_t>((p.word1 >> 25) & 0x7Fu);
            return true;
        case 0xC0u:
            out.data1 = static_cast<uint8_t>((p.word1 >> 24) & 0x7Fu);
            out.data2 = 0;
            return true;
        case 0xD0u:
            out.data1 = static_cast<uint8_t>((p.word1 >> 25) & 0x7Fu);
            out.data2 = 0;
            return true;
        case 0xE0u: {
            const uint32_t val14 = (p.word1 >> 18) & 0x3FFFu;
            out.data1 = static_cast<uint8_t>(val14 & 0x7Fu);
            out.data2 = static_cast<uint8_t>((val14 >> 7) & 0x7Fu);
            return true;
        }
        case 0x60u: { // Per-Note Pitch Bend -> fallback channel pitch bend on MIDI 1.0
            out.status = static_cast<uint8_t>(0xE0u | ch);
            const uint32_t val14 = (p.word1 >> 18) & 0x3FFFu;
            out.data1 = static_cast<uint8_t>(val14 & 0x7Fu);
            out.data2 = static_cast<uint8_t>((val14 >> 7) & 0x7Fu);
            return true;
        }
        default:
            return false;
        }
    }

    static constexpr UmpPacket makePerNotePitchBend(uint8_t channel, uint8_t note,
                                                    double normalizedMinus1To1,
                                                    uint32_t sampleOffset = 0,
                                                    uint8_t group = 0) noexcept
    {
        const double clamped = std::clamp(normalizedMinus1To1, -1.0, 1.0);
        const uint64_t val32 = static_cast<uint64_t>(
            std::clamp((clamped * 0.5 + 0.5) * 4294967295.0, 0.0, 4294967295.0));
        UmpPacket p;
        p.wordCount = 2;
        p.sampleOffset = sampleOffset;
        p.word0 = (static_cast<uint32_t>(kMtMidi2ChannelVoice) << 28)
                | (static_cast<uint32_t>(group & 0x0Fu) << 24)
                | (0x60u << 16)
                | (static_cast<uint32_t>(channel & 0x0Fu) << 16)
                | (static_cast<uint32_t>(note & 0x7Fu) << 8);
        p.word1 = static_cast<uint32_t>(val32);
        return p;
    }

    static constexpr UmpPacket makePerNoteManagement(uint8_t channel, uint8_t note,
                                                     bool detach, bool resetControllers,
                                                     uint32_t sampleOffset = 0,
                                                     uint8_t group = 0) noexcept
    {
        const uint8_t opts = static_cast<uint8_t>((detach ? 0x02u : 0u) | (resetControllers ? 0x01u : 0u));
        UmpPacket p;
        p.wordCount = 2;
        p.sampleOffset = sampleOffset;
        p.word0 = (static_cast<uint32_t>(kMtMidi2ChannelVoice) << 28)
                | (static_cast<uint32_t>(group & 0x0Fu) << 24)
                | (0xF0u << 16)
                | (static_cast<uint32_t>(channel & 0x0Fu) << 16)
                | (static_cast<uint32_t>(note & 0x7Fu) << 8)
                | static_cast<uint32_t>(opts);
        p.word1 = 0;
        return p;
    }
};

} // namespace plugit::core
