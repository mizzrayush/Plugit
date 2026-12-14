#pragma once
#include "plugit/core/NodeProcessor.h"
#include "plugit/core/UmpCodec.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <span>

namespace plugit::nodes {

// Phase 7 Section F (7.120 - 7.129): Pure C++20 MPE + MIDI 2.0 (UMP) output router.
// Zero audio-thread heap allocations; falls back to MIDI 1.0 MPE on legacy hosts automatically.
class MpeOutNode final : public core::NodeProcessor {
public:
    static constexpr size_t kMaxMemberChannels = 15;
    static constexpr size_t kMaxUmpPerBlock = 256;

    const char* getTypeId() const noexcept override { return "midi.mpe_out"; }

    std::span<const core::PortDescriptor> getPorts() const noexcept override
    {
        static constexpr core::PortDescriptor kPorts[] = {
            {"MIDI In",    core::SignalType::Midi, false},
            {"Note",       core::SignalType::CV,   false},
            {"Gate",       core::SignalType::CV,   false},
            {"Velocity",   core::SignalType::CV,   false},
            {"Pitch Bend", core::SignalType::CV,   false},
            {"Pressure",   core::SignalType::CV,   false},
            {"Timbre",     core::SignalType::CV,   false},
            {"MIDI Out",   core::SignalType::Midi, true},
        };
        return kPorts;
    }

    std::span<const core::ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr core::ParameterDescriptor kParams[] = {
            {"zone",        "Zone",          0.0f,  1.0f,  0.0f,  1.0f, "",   "Lower|Upper",         1.0f},
            {"members",     "Member Ch",     1.0f, 15.0f, 15.0f,  1.0f, "",   "",                    1.0f},
            {"bendRange",   "Bend Range",    1.0f, 96.0f, 48.0f,  1.0f, "st", "",                    1.0f},
            {"stealPolicy", "Steal Policy",  0.0f,  1.0f,  0.0f,  1.0f, "",   "Oldest|ReleaseFirst", 1.0f},
            {"retriggerCh", "Retrigger Ch",  0.0f,  1.0f,  1.0f,  1.0f, "",   "",                    1.0f},
        };
        return kParams;
    }

    void prepare(double, size_t) override { reset(); }

    void reset() noexcept override
    {
        for (auto& s : slots_)
            s = MemberSlot{};
        ageCounter_ = 1;
        prevGateCv_ = false;
        cvNoteActive_ = -1;
        cvChannel_ = 0xFFu;
        prevCvBend_ = 0.0f;
        prevCvPress_ = -1.0f;
        prevCvTimbre_ = -1.0f;
        umpCount_ = 0;
        lastBlockUsedMidi2_ = false;
        pendingConfigRpn_ = false;
        hasProcessedBlock_.store(false, std::memory_order_release);
    }

    void queueMpeConfigRpn() noexcept { pendingConfigRpn_.store(true, std::memory_order_release); }

    void setParameter(uint32_t idx, float value) noexcept override
    {
        switch (idx) {
        case 0: {
            const bool next = (value >= 0.5f);
            if (next != upperZone_.exchange(next, std::memory_order_relaxed)
                && hasProcessedBlock_.load(std::memory_order_acquire))
                pendingConfigRpn_.store(true, std::memory_order_release);
            break;
        }
        case 1: {
            const int next = static_cast<int>(std::clamp(std::round(value), 1.0f, 15.0f));
            if (next != memberCount_.exchange(next, std::memory_order_relaxed)
                && hasProcessedBlock_.load(std::memory_order_acquire))
                pendingConfigRpn_.store(true, std::memory_order_release);
            break;
        }
        case 2: {
            const int next = static_cast<int>(std::clamp(std::round(value), 1.0f, 96.0f));
            if (next != bendRangeSemis_.exchange(next, std::memory_order_relaxed)
                && hasProcessedBlock_.load(std::memory_order_acquire))
                pendingConfigRpn_.store(true, std::memory_order_release);
            break;
        }
        case 3: stealReleaseFirst_.store(value >= 0.5f, std::memory_order_relaxed); break;
        case 4: retriggerSameCh_.store(value >= 0.5f, std::memory_order_relaxed); break;
        default: break;
        }
    }

    void processSubBlock(const core::ProcessContext& ctx,
                         std::span<const core::PortView> inputs,
                         std::span<core::PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, core::kSubBlockSize);
        if (outputs[0].midiCount) *outputs[0].midiCount = 0;
        umpCount_ = 0;
        lastBlockUsedMidi2_ = ctx.hostNegotiatesMidi2;

        const bool upper = upperZone_.load(std::memory_order_relaxed);
        const int members = std::clamp(memberCount_.load(std::memory_order_relaxed), 1, 15);
        const int bendSt = std::clamp(bendRangeSemis_.load(std::memory_order_relaxed), 1, 96);
        const uint8_t masterCh = upper ? 15u : 0u; // 0-based channel: Lower master=0(ch1), Upper master=15(ch16)

        auto emitMidiPortOnly = [&](const core::MidiEvent& ev) noexcept {
            if (outputs[0].midiCount && *outputs[0].midiCount < outputs[0].midiEvents.size()) {
                outputs[0].midiEvents[*outputs[0].midiCount] = ev;
                (*outputs[0].midiCount)++;
            }
        };
        auto pushUmpPacket = [&](const core::UmpPacket& pkt) noexcept {
            if (umpCount_ < kMaxUmpPerBlock)
                umpOut_[umpCount_++] = pkt;
            if (ctx.hostUmpOutBuffer && ctx.hostUmpOutCount && *ctx.hostUmpOutCount < ctx.hostUmpOutCapacity)
                ctx.hostUmpOutBuffer[(*ctx.hostUmpOutCount)++] = pkt;
        };
        auto emitEvent = [&](const core::MidiEvent& ev) noexcept {
            emitMidiPortOnly(ev);
            if (ctx.hostNegotiatesMidi2)
                pushUmpPacket(core::UmpCodec::encodeMidi2FromMidi1(ev));
        };

        auto memberChannelAt = [upper](int slotIdx) noexcept -> uint8_t {
            // Lower zone uses 0-based channels 1..15 (MIDI 2..16).
            // Upper zone uses 0-based channels 14..0 (MIDI 15..1).
            return upper
                ? static_cast<uint8_t>(14 - slotIdx)
                : static_cast<uint8_t>(1 + slotIdx);
        };

        // Emit standard MPE Configuration Message (RPN 00 06) + Pitch Bend Sensitivity (RPN 00 00)
        // when zone/members/bendRange changes dynamically (without altering default initial setup streams).
        if (pendingConfigRpn_.exchange(false, std::memory_order_acq_rel)) {
            emitEvent(core::MidiEvent{static_cast<uint8_t>(0xB0u | masterCh), 101u, 0u, 0u});
            emitEvent(core::MidiEvent{static_cast<uint8_t>(0xB0u | masterCh), 100u, 6u, 0u});
            emitEvent(core::MidiEvent{static_cast<uint8_t>(0xB0u | masterCh), 6u, static_cast<uint8_t>(members), 0u});
            emitEvent(core::MidiEvent{static_cast<uint8_t>(0xB0u | masterCh), 38u, 0u, 0u});
            const uint8_t firstMember = memberChannelAt(0);
            emitEvent(core::MidiEvent{static_cast<uint8_t>(0xB0u | firstMember), 101u, 0u, 0u});
            emitEvent(core::MidiEvent{static_cast<uint8_t>(0xB0u | firstMember), 100u, 0u, 0u});
            emitEvent(core::MidiEvent{static_cast<uint8_t>(0xB0u | firstMember), 6u, static_cast<uint8_t>(bendSt), 0u});
            emitEvent(core::MidiEvent{static_cast<uint8_t>(0xB0u | firstMember), 38u, 0u, 0u});
        }

        // 1. Incoming MIDI stream: pass through existing non-master MPE notes/expressions (7.127)
        //    or allocate member channels for master-channel / mono MIDI input (7.121, 7.122).
        const size_t mCount = inputs[0].midiCount ? *inputs[0].midiCount : 0;
        for (size_t i = 0; i < mCount; ++i) {
            const auto& ev = inputs[0].midiEvents[i];
            const uint8_t kind = ev.status & 0xF0u;
            const uint8_t srcCh = ev.status & 0x0Fu;

            if (kind == 0x90u && ev.data2 > 0) {
                const bool alreadyMpeMember = isMemberChannel(srcCh, upper, members);
                uint8_t assignedCh = srcCh;
                if (alreadyMpeMember) {
                    markChannelSlotActive(srcCh, ev.data1, upper, members);
                } else {
                    assignedCh = allocateMemberChannel(ev.data1, upper, members, ev.sampleOffset, emitEvent);
                }
                core::MidiEvent outEv = ev;
                outEv.status = static_cast<uint8_t>(0x90u | assignedCh);
                emitEvent(outEv);
            } else if (kind == 0x80u || (kind == 0x90u && ev.data2 == 0)) {
                uint8_t outCh = srcCh;
                bool matched = false;
                if (isMemberChannel(srcCh, upper, members)) {
                    for (int s = 0; s < members; ++s) {
                        if (memberChannelAt(s) == srcCh && slots_[s].note == ev.data1 && slots_[s].gate) {
                            slots_[s].gate = false;
                            slots_[s].released = true;
                            matched = true;
                            break;
                        }
                    }
                }
                if (!matched) {
                    // Find active member slot holding this note
                    for (int s = 0; s < members; ++s) {
                        if (slots_[s].active && slots_[s].gate && slots_[s].note == static_cast<int>(ev.data1)) {
                            outCh = memberChannelAt(s);
                            slots_[s].gate = false;
                            slots_[s].released = true;
                            matched = true;
                            break;
                        }
                    }
                }
                if (matched) {
                    core::MidiEvent outEv = ev;
                    outEv.status = static_cast<uint8_t>(0x80u | outCh);
                    emitEvent(outEv);
                }
            } else if (kind == 0xA0u) { // Poly Key Pressure -> map to per-channel pressure on holding member
                bool routed = false;
                for (int s = 0; s < members; ++s) {
                    if (slots_[s].active && slots_[s].note == static_cast<int>(ev.data1)) {
                        emitEvent(core::MidiEvent{static_cast<uint8_t>(0xD0u | memberChannelAt(s)), ev.data2, 0, ev.sampleOffset});
                        routed = true;
                        break;
                    }
                }
                if (!routed) emitEvent(ev);
            } else {
                // Global CC/PitchBend/ChannelPressure on master or per-member passthrough
                core::MidiEvent outEv = ev;
                if (!isMemberChannel(srcCh, upper, members) && (kind == 0xB0u || kind == 0xD0u || kind == 0xE0u))
                    outEv.status = static_cast<uint8_t>(kind | masterCh);
                emitEvent(outEv);
            }
        }

        // 2. CV Note/Gate/Velocity/PitchBend/Pressure/Timbre inputs (7.120)
        for (size_t i = 0; i < n; ++i) {
            const float noteCv = inputs[1].audioOrCv[i];
            const bool gateCv = inputs[2].audioOrCv[i] > 0.5f;
            const float velCv = std::clamp(inputs[3].audioOrCv[i], 0.0f, 1.0f);
            const float bendCv = std::clamp(inputs[4].audioOrCv[i], -1.0f, 1.0f);
            const float pressCv = std::clamp(inputs[5].audioOrCv[i], 0.0f, 1.0f);
            const float timbreCv = std::clamp(inputs[6].audioOrCv[i], 0.0f, 1.0f);
            const uint32_t off = static_cast<uint32_t>(i);

            auto cvToNote = [](float cv) noexcept -> uint8_t {
                // Supports both direct MIDI note CV (12..127) and Plugit 1V/oct normalized around C4=0.0
                const int raw = (cv >= 12.0f)
                    ? static_cast<int>(std::round(cv))
                    : static_cast<int>(std::round(60.0f + cv * 12.0f));
                return static_cast<uint8_t>(std::clamp(raw, 0, 127));
            };

            if (gateCv && !prevGateCv_) {
                const uint8_t note = cvToNote(noteCv);
                const uint8_t vel = static_cast<uint8_t>(std::clamp(
                    static_cast<int>(std::round((velCv > 1.0e-4f ? velCv : 0.787f) * 127.0f)), 1, 127));
                cvChannel_ = allocateMemberChannel(note, upper, members, off, emitEvent);
                cvNoteActive_ = note;
                // Emit initial timbre & bend before Note-On per MPE spec
                const uint8_t cc74 = static_cast<uint8_t>(std::round(timbreCv * 127.0f));
                emitEvent(core::MidiEvent{static_cast<uint8_t>(0xB0u | cvChannel_), 74u, cc74, off});
                const int raw14 = std::clamp(static_cast<int>(std::round((bendCv * 0.5f + 0.5f) * 16383.0f)), 0, 16383);
                emitEvent(core::MidiEvent{static_cast<uint8_t>(0xE0u | cvChannel_),
                                          static_cast<uint8_t>(raw14 & 0x7Fu),
                                          static_cast<uint8_t>((raw14 >> 7) & 0x7Fu), off});
                emitEvent(core::MidiEvent{static_cast<uint8_t>(0x90u | cvChannel_), note, vel, off});
                prevCvBend_ = bendCv;
                prevCvTimbre_ = timbreCv;
                prevCvPress_ = pressCv;
            } else if (!gateCv && prevGateCv_ && cvNoteActive_ >= 0 && cvChannel_ < 16u) {
                for (int s = 0; s < members; ++s) {
                    if (memberChannelAt(s) == cvChannel_ && slots_[s].note == cvNoteActive_) {
                        slots_[s].gate = false;
                        slots_[s].released = true;
                        break;
                    }
                }
                emitEvent(core::MidiEvent{static_cast<uint8_t>(0x80u | cvChannel_),
                                          static_cast<uint8_t>(cvNoteActive_), 0u, off});
                cvNoteActive_ = -1;
            } else if (gateCv && cvNoteActive_ >= 0 && cvChannel_ < 16u) {
                if (std::abs(bendCv - prevCvBend_) > 1.0e-4f) {
                    prevCvBend_ = bendCv;
                    const int raw14 = std::clamp(static_cast<int>(std::round((bendCv * 0.5f + 0.5f) * 16383.0f)), 0, 16383);
                    const core::MidiEvent pbEv{
                        static_cast<uint8_t>(0xE0u | cvChannel_),
                        static_cast<uint8_t>(raw14 & 0x7Fu),
                        static_cast<uint8_t>((raw14 >> 7) & 0x7Fu),
                        off
                    };
                    emitMidiPortOnly(pbEv);
                    if (ctx.hostNegotiatesMidi2) {
                        pushUmpPacket(core::UmpCodec::makePerNotePitchBend(
                            cvChannel_, static_cast<uint8_t>(cvNoteActive_), bendCv, off));
                    }
                }
                if (std::abs(pressCv - prevCvPress_) > 5.0e-3f) {
                    prevCvPress_ = pressCv;
                    emitEvent(core::MidiEvent{static_cast<uint8_t>(0xD0u | cvChannel_),
                                              static_cast<uint8_t>(std::round(pressCv * 127.0f)), 0u, off});
                }
                if (std::abs(timbreCv - prevCvTimbre_) > 5.0e-3f) {
                    prevCvTimbre_ = timbreCv;
                    emitEvent(core::MidiEvent{static_cast<uint8_t>(0xB0u | cvChannel_),
                                              74u, static_cast<uint8_t>(std::round(timbreCv * 127.0f)), off});
                }
            }
            prevGateCv_ = gateCv;
        }
        hasProcessedBlock_.store(true, std::memory_order_release);
    }

    [[nodiscard]] bool isUpperZone() const noexcept { return upperZone_.load(std::memory_order_relaxed); }
    [[nodiscard]] int memberChannelCount() const noexcept { return memberCount_.load(std::memory_order_relaxed); }
    [[nodiscard]] int bendRangeSemitones() const noexcept { return bendRangeSemis_.load(std::memory_order_relaxed); }
    [[nodiscard]] uint8_t masterChannel() const noexcept { return isUpperZone() ? 15u : 0u; }
    [[nodiscard]] bool lastBlockUsedMidi2() const noexcept { return lastBlockUsedMidi2_; }
    [[nodiscard]] std::span<const core::UmpPacket> lastBlockUmpPackets() const noexcept
    {
        return {umpOut_.data(), umpCount_};
    }

    // Utility to inspect assigned channels in unit tests
    [[nodiscard]] uint8_t slotChannel(int slotIdx) const noexcept
    {
        return isUpperZone() ? static_cast<uint8_t>(14 - slotIdx) : static_cast<uint8_t>(1 + slotIdx);
    }

private:
    struct MemberSlot {
        bool active = false;
        bool gate = false;
        bool released = false;
        int note = -1;
        uint64_t age = 0;
    };

    static bool isMemberChannel(uint8_t ch, bool upper, int members) noexcept
    {
        if (upper)
            return ch <= 14u && static_cast<int>(14u - ch) < members;
        return ch >= 1u && static_cast<int>(ch) <= members;
    }

    void markChannelSlotActive(uint8_t ch, uint8_t note, bool upper, int members) noexcept
    {
        for (int s = 0; s < members; ++s) {
            const uint8_t mCh = upper ? static_cast<uint8_t>(14 - s) : static_cast<uint8_t>(1 + s);
            if (mCh == ch) {
                slots_[s] = MemberSlot{true, true, false, static_cast<int>(note), ageCounter_++};
                return;
            }
        }
    }

    template <typename EmitFn>
    uint8_t allocateMemberChannel(uint8_t note, bool upper, int members, uint32_t sampleOffset, EmitFn&& emit) noexcept
    {
        auto chOf = [upper](int s) noexcept -> uint8_t {
            return upper ? static_cast<uint8_t>(14 - s) : static_cast<uint8_t>(1 + s);
        };

        // 1. Retrigger same note on same member channel when enabled
        if (retriggerSameCh_.load(std::memory_order_relaxed)) {
            for (int s = 0; s < members; ++s) {
                if (slots_[s].active && slots_[s].note == static_cast<int>(note)) {
                    const uint8_t ch = chOf(s);
                    if (slots_[s].gate)
                        emit(core::MidiEvent{static_cast<uint8_t>(0x80u | ch), note, 0u, sampleOffset});
                    slots_[s] = MemberSlot{true, true, false, static_cast<int>(note), ageCounter_++};
                    return ch;
                }
            }
        }

        // 2. Unused slot
        for (int s = 0; s < members; ++s) {
            if (!slots_[s].active) {
                slots_[s] = MemberSlot{true, true, false, static_cast<int>(note), ageCounter_++};
                return chOf(s);
            }
        }

        // 3. Steal victim according to stealPolicy: ReleaseFirst prefers released (!gate) slots first;
        //    Oldest always picks the minimum-age slot across all member channels.
        int victim = -1;
        if (stealReleaseFirst_.load(std::memory_order_relaxed)) {
            for (int s = 0; s < members; ++s) {
                if (!slots_[s].gate && (victim < 0 || slots_[s].age < slots_[victim].age))
                    victim = s;
            }
        }

        if (victim < 0) {
            victim = 0;
            for (int s = 1; s < members; ++s) {
                if (slots_[s].age < slots_[victim].age)
                    victim = s;
            }
        }

        const uint8_t victimCh = chOf(victim);
        if (slots_[victim].gate && slots_[victim].note >= 0) {
            emit(core::MidiEvent{static_cast<uint8_t>(0x80u | victimCh),
                                 static_cast<uint8_t>(slots_[victim].note), 0u, sampleOffset});
        }
        slots_[victim] = MemberSlot{true, true, false, static_cast<int>(note), ageCounter_++};
        return victimCh;
    }

    std::array<MemberSlot, kMaxMemberChannels> slots_{};
    uint64_t ageCounter_ = 1;

    std::atomic<bool> upperZone_{false};
    std::atomic<int> memberCount_{15};
    std::atomic<int> bendRangeSemis_{48};
    std::atomic<bool> stealReleaseFirst_{false};
    std::atomic<bool> retriggerSameCh_{true};

    bool prevGateCv_ = false;
    int cvNoteActive_ = -1;
    uint8_t cvChannel_ = 0xFFu;
    float prevCvBend_ = 0.0f;
    float prevCvPress_ = -1.0f;
    float prevCvTimbre_ = -1.0f;

    std::array<core::UmpPacket, kMaxUmpPerBlock> umpOut_{};
    size_t umpCount_ = 0;
    bool lastBlockUsedMidi2_ = false;
    std::atomic<bool> pendingConfigRpn_{false};
    std::atomic<bool> hasProcessedBlock_{false};
};

} // namespace plugit::nodes
