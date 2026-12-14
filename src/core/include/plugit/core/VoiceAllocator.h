#pragma once
#include "plugit/core/ClapPolyModState.h"
#include "plugit/core/CoreVersion.h"
#include "plugit/core/SignalTypes.h"
#include <algorithm>
#include <array>
#include <cstdint>

namespace plugit::core {

enum class VoiceStealMode : uint8_t {
    Oldest = 0,
    Quietest = 1,
    Newest = 2
};

enum class MonoNotePriority : uint8_t {
    Last = 0,
    Lowest = 1,
    Highest = 2,
    Stack = 3,
    Legato = 4
};

struct VoiceState {
    bool allocated = false;
    bool gate = false;
    bool sustained = false;
    bool retriggerPending = false;
    int note = -1;
    uint8_t channel = 0;
    int32_t noteId = -1;
    float velocity = 0.0f;
    float aftertouch = 0.0f;
    float slide = 0.5f;
    float pitchBendSemis = 0.0f;
    uint64_t ageCounter = 0;
    uint32_t silentBlocks = 0;
    float lastPeak = 0.0f;
};

struct VoiceTelemetryRow {
    bool allocated = false;
    bool gate = false;
    bool sustained = false;
    int note = -1;
    float velocity = 0.0f;
    float lastPeak = 0.0f;
    float pitchCv = 0.0f;
};

struct PolyVoiceSummary {
    uint32_t configuredVoices = 16;
    uint32_t activeVoices = 0;
    uint32_t gatedVoices = 0;
    float avgPeak = 0.0f;
    std::array<VoiceTelemetryRow, kMaxPolyVoices> rows{};
};

// Zero-allocation, lock-free 1..32-voice MIDI polyphony & mono-legato allocator.
class VoiceAllocator {
public:
    void reset() noexcept
    {
        for (size_t i = 0; i < voices_.size(); ++i) {
            if (polyModTable_ && voices_[i].allocated)
                polyModTable_->releaseVoiceNote(i, true);
            voices_[i] = VoiceState{};
        }
        heldCount_ = 0;
        sustainPedal_ = false;
        pitchBendSemis_ = 0.0f;
        modWheel_ = 0.0f;
        pendingChanSlide_.fill(0.5f);
        pendingChanBend_.fill(0.0f);
        pendingChanPressure_.fill(0.0f);
        ageSeq_ = 1;
        roundRobinCursor_ = 0;
    }

    void panicAllNotesOff() noexcept
    {
        for (auto& v : voices_) {
            v.allocated = false;
            v.gate = false;
            v.sustained = false;
            v.note = -1;
            v.lastPeak = 0.0f;
            v.silentBlocks = 0;
        }
        heldCount_ = 0;
        sustainPedal_ = false;
    }

    void setNumVoices(size_t n) noexcept
    {
        numVoices_ = std::clamp(n, size_t{1}, kMaxPolyVoices);
    }
    void setPolyModTable(ClapPolyModTable* tbl) noexcept { polyModTable_ = tbl; }
    [[nodiscard]] size_t numVoices() const noexcept { return numVoices_; }

    void setStealMode(VoiceStealMode mode) noexcept { stealMode_ = mode; }
    void setMonoPriority(MonoNotePriority prio) noexcept { monoPriority_ = prio; }
    void setMpeConfig(bool enabled, uint8_t masterChannel = 0, float bendRangeSemis = 48.0f) noexcept
    {
        mpeMode_ = enabled;
        mpeMasterChannel_ = masterChannel & 0x0Fu;
        mpeBendRangeSemis_ = std::clamp(bendRangeSemis, 1.0f, 96.0f);
    }

    // Distributes incoming sub-block MIDI events into per-voice event arrays (0 heap allocations).
    void processSubBlockMidi(
        std::span<const MidiEvent> events,
        std::array<std::array<MidiEvent, 32>, kMaxPolyVoices>& perVoiceEvents,
        std::array<size_t, kMaxPolyVoices>& perVoiceCounts) noexcept
    {
        perVoiceCounts.fill(0);

        for (const auto& ev : events) {
            const uint8_t kind = ev.status & 0xF0u;
            const uint8_t ch = ev.status & 0x0Fu;

            if (kind == 0x90u && ev.data2 > 0) {
                pushHeldNote(ev.data1, ch, ev.data2);
                const size_t v = allocateVoice(ev.data1, ch, ev.data2);
                if (numVoices_ == 1) {
                    const bool wasActive = (heldCount_ > 1) || voices_[0].gate;
                    const int prevNote = voices_[0].note;
                    const int selected = selectMonoNoteIndex();
                    const uint8_t targetNote = (selected >= 0) ? heldNotes_[static_cast<size_t>(selected)].note : ev.data1;
                    const uint8_t targetVel = (selected >= 0) ? heldNotes_[static_cast<size_t>(selected)].velocity : ev.data2;
                    assignVoice(0, targetNote, ch, targetVel);
                    const bool allowRetrig = (monoPriority_ != MonoNotePriority::Legato);
                    if (wasActive && allowRetrig && (monoPriority_ == MonoNotePriority::Stack || targetNote != prevNote))
                        voices_[0].retriggerPending = true;
                    if (!wasActive || allowRetrig) {
                        MidiEvent fwd = ev;
                        fwd.data1 = targetNote;
                        fwd.data2 = targetVel;
                        pushVoiceEvent(0, fwd, perVoiceEvents, perVoiceCounts);
                    }
                } else {
                    pushVoiceEvent(v, ev, perVoiceEvents, perVoiceCounts);
                }
            } else if (kind == 0x80u || (kind == 0x90u && ev.data2 == 0)) {
                const int prevMonoNote = voices_[0].note;
                removeHeldNote(ev.data1);
                if (numVoices_ == 1 && heldCount_ > 0 && !sustainPedal_ && monoPriority_ != MonoNotePriority::Last) {
                    const int nextIdx = selectMonoNoteIndex();
                    if (nextIdx >= 0) {
                        const auto& hn = heldNotes_[static_cast<size_t>(nextIdx)];
                        assignVoice(0, hn.note, hn.channel, hn.velocity);
                        if (monoPriority_ != MonoNotePriority::Legato && static_cast<int>(hn.note) != prevMonoNote) {
                            voices_[0].retriggerPending = true;
                            MidiEvent legatoOn{static_cast<uint8_t>(0x90u | hn.channel), hn.note, hn.velocity, ev.sampleOffset};
                            pushVoiceEvent(0, legatoOn, perVoiceEvents, perVoiceCounts);
                        }
                        continue;
                    }
                }
                const int32_t offNoteId = polyModTable_ ? polyModTable_->consumeIncomingNoteOffId(ch, ev.data1) : -1;
                for (size_t v = 0; v < numVoices_; ++v) {
                    const bool idMatches = (offNoteId < 0) || (voices_[v].noteId == offNoteId);
                    if (voices_[v].allocated && voices_[v].gate
                        && voices_[v].note == static_cast<int>(ev.data1)
                        && (!mpeMode_ || voices_[v].channel == ch)
                        && idMatches)
                    {
                        if (sustainPedal_) {
                            voices_[v].sustained = true;
                        } else {
                            voices_[v].gate = false;
                            pushVoiceEvent(v, ev, perVoiceEvents, perVoiceCounts);
                        }
                        if (offNoteId >= 0)
                            break;
                    }
                }
            } else if (kind == 0xB0u) {
                if (ev.data1 == 64) { // Sustain pedal
                    const bool down = ev.data2 >= 64;
                    if (sustainPedal_ && !down) {
                        for (size_t v = 0; v < numVoices_; ++v) {
                            if (voices_[v].allocated && voices_[v].sustained) {
                                voices_[v].sustained = false;
                                voices_[v].gate = false;
                                pushVoiceEvent(v,
                                               MidiEvent{static_cast<uint8_t>(0x80u | voices_[v].channel),
                                                         static_cast<uint8_t>(voices_[v].note), 0, ev.sampleOffset},
                                               perVoiceEvents, perVoiceCounts);
                            }
                        }
                    }
                    sustainPedal_ = down;
                } else if (ev.data1 == 1) {
                    modWheel_ = static_cast<float>(ev.data2) / 127.0f;
                } else if (ev.data1 == 74) {
                    const float slideVal = static_cast<float>(ev.data2) / 127.0f;
                    pendingChanSlide_[ch] = slideVal;
                    for (size_t v = 0; v < numVoices_; ++v) {
                        if (voices_[v].allocated && voices_[v].channel == ch)
                            voices_[v].slide = slideVal;
                    }
                } else if (ev.data1 == 123 || ev.data1 == 120) { // All notes / sound off
                    heldCount_ = 0;
                    for (size_t v = 0; v < numVoices_; ++v) {
                        voices_[v].gate = false;
                        voices_[v].sustained = false;
                        if (ev.data1 == 120)
                            voices_[v].allocated = false;
                        pushVoiceEvent(v, ev, perVoiceEvents, perVoiceCounts);
                    }
                }
            } else if (kind == 0xE0u) { // 14-bit Pitch Bend (global or MPE per-channel)
                const int raw14 = (static_cast<int>(ev.data2) << 7) | static_cast<int>(ev.data1);
                const float norm = static_cast<float>(raw14 - 8192) / 8192.0f;
                const bool isMember = (mpeMode_ && ch != mpeMasterChannel_) || (!mpeMode_ && ch != 0);
                if (isMember) {
                    const float semis = norm * (mpeMode_ ? mpeBendRangeSemis_ : 2.0f);
                    pendingChanBend_[ch] = semis;
                    bool matched = false;
                    for (size_t v = 0; v < numVoices_; ++v) {
                        if (voices_[v].allocated && voices_[v].channel == ch) {
                            voices_[v].pitchBendSemis = semis;
                            matched = true;
                        }
                    }
                    if (!matched && !mpeMode_)
                        pitchBendSemis_ = norm * 2.0f;
                } else {
                    pitchBendSemis_ = norm * 2.0f;
                }
            } else if (kind == 0xD0u) { // Channel Pressure (global or MPE per-channel)
                const float at = static_cast<float>(ev.data1) / 127.0f;
                const bool isMember = (mpeMode_ && ch != mpeMasterChannel_) || (!mpeMode_ && ch != 0);
                if (isMember) {
                    pendingChanPressure_[ch] = at;
                    bool matched = false;
                    for (size_t v = 0; v < numVoices_; ++v) {
                        if (voices_[v].allocated && voices_[v].channel == ch) {
                            voices_[v].aftertouch = at;
                            matched = true;
                        }
                    }
                    if (!matched && !mpeMode_) {
                        for (size_t v = 0; v < numVoices_; ++v) {
                            if (voices_[v].allocated)
                                voices_[v].aftertouch = at;
                        }
                    }
                } else {
                    for (size_t v = 0; v < numVoices_; ++v) {
                        if (voices_[v].allocated)
                            voices_[v].aftertouch = at;
                    }
                }
            } else if (kind == 0xA0u) { // Poly Key Pressure
                const float at = static_cast<float>(ev.data2) / 127.0f;
                for (size_t v = 0; v < numVoices_; ++v) {
                    if (voices_[v].allocated && voices_[v].note == static_cast<int>(ev.data1))
                        voices_[v].aftertouch = at;
                }
            }
        }
    }

    // Called after a voice processes a sub-block so idle voices auto-cull cleanly after release tails finish (< -96 dB).
    void reportVoiceEnergy(size_t voiceIdx, float peakAbs) noexcept
    {
        if (voiceIdx >= numVoices_)
            return;
        auto& v = voices_[voiceIdx];
        v.lastPeak = peakAbs;
        if (!v.allocated)
            return;
        if (v.gate || v.sustained) {
            v.silentBlocks = 0;
            return;
        }
        // ~-96 dB threshold (~1.58e-5f) / preserve ~10 ms release settle
        if (peakAbs < 1.5e-5f) {
            if (++v.silentBlocks >= 8) {
                if (polyModTable_)
                    polyModTable_->releaseVoiceNote(voiceIdx, true);
                v.allocated = false;
                v.note = -1;
                v.noteId = -1;
            }
        } else {
            v.silentBlocks = 0;
        }
    }

    void fillSummary(PolyVoiceSummary& out) const noexcept
    {
        out.configuredVoices = static_cast<uint32_t>(numVoices_);
        out.activeVoices = 0;
        out.gatedVoices = 0;
        float peakSum = 0.0f;
        for (size_t i = 0; i < kMaxPolyVoices; ++i) {
            const auto& src = voices_[i];
            auto& dst = out.rows[i];
            if (i < numVoices_) {
                dst.allocated = src.allocated;
                dst.gate = src.gate;
                dst.sustained = src.sustained;
                dst.note = src.note;
                dst.velocity = src.velocity;
                dst.lastPeak = src.lastPeak;
                dst.pitchCv = (src.note >= 0) ? (static_cast<float>(src.note - 60) / 12.0f) : 0.0f;
                if (src.allocated) {
                    ++out.activeVoices;
                    peakSum += src.lastPeak;
                }
                if (src.gate)
                    ++out.gatedVoices;
            } else {
                dst = VoiceTelemetryRow{};
            }
        }
        out.avgPeak = (out.activeVoices > 0) ? (peakSum / static_cast<float>(out.activeVoices)) : 0.0f;
    }

    [[nodiscard]] const VoiceState& voice(size_t idx) const noexcept { return voices_[idx]; }
    bool consumeRetrigger(size_t idx) noexcept
    {
        if (idx >= numVoices_) return false;
        const bool r = voices_[idx].retriggerPending;
        voices_[idx].retriggerPending = false;
        return r;
    }
    [[nodiscard]] float pitchBendSemitones() const noexcept { return pitchBendSemis_; }
    [[nodiscard]] float voicePitchBendSemitones(size_t idx) const noexcept
    {
        return (idx < numVoices_) ? (pitchBendSemis_ + voices_[idx].pitchBendSemis) : pitchBendSemis_;
    }
    [[nodiscard]] float modWheel() const noexcept { return modWheel_; }
    [[nodiscard]] size_t activeVoiceCount() const noexcept
    {
        size_t cnt = 0;
        for (size_t i = 0; i < numVoices_; ++i)
            if (voices_[i].allocated) ++cnt;
        return cnt;
    }

private:
    struct HeldNote {
        uint8_t note = 0;
        uint8_t channel = 0;
        uint8_t velocity = 100;
    };

    void pushHeldNote(uint8_t note, uint8_t ch, uint8_t vel) noexcept
    {
        removeHeldNote(note);
        if (heldCount_ >= heldNotes_.size()) {
            for (size_t i = 1; i < heldNotes_.size(); ++i)
                heldNotes_[i - 1] = heldNotes_[i];
            heldCount_ = heldNotes_.size() - 1;
        }
        heldNotes_[heldCount_++] = HeldNote{note, ch, vel};
    }

    void removeHeldNote(uint8_t note) noexcept
    {
        for (size_t i = 0; i < heldCount_; ++i) {
            if (heldNotes_[i].note == note) {
                for (size_t j = i + 1; j < heldCount_; ++j)
                    heldNotes_[j - 1] = heldNotes_[j];
                --heldCount_;
                return;
            }
        }
    }

    [[nodiscard]] int selectMonoNoteIndex() const noexcept
    {
        if (heldCount_ == 0)
            return -1;
        if (monoPriority_ == MonoNotePriority::Last
            || monoPriority_ == MonoNotePriority::Stack
            || monoPriority_ == MonoNotePriority::Legato)
            return static_cast<int>(heldCount_ - 1);
        int best = 0;
        for (size_t i = 1; i < heldCount_; ++i) {
            if (monoPriority_ == MonoNotePriority::Lowest && heldNotes_[i].note < heldNotes_[best].note)
                best = static_cast<int>(i);
            else if (monoPriority_ == MonoNotePriority::Highest && heldNotes_[i].note > heldNotes_[best].note)
                best = static_cast<int>(i);
        }
        return best;
    }

    size_t allocateVoice(uint8_t note, uint8_t ch, uint8_t vel) noexcept
    {
        const int32_t incomingId = polyModTable_ ? polyModTable_->peekIncomingNoteId(ch, note) : -1;
        // 1. Retrigger existing voice playing the same note only when note_id matches (or no overlapping CLAP note_id)
        for (size_t i = 0; i < numVoices_; ++i) {
            if (voices_[i].allocated
                && voices_[i].note == static_cast<int>(note)
                && (!mpeMode_ || voices_[i].channel == ch)
                && (incomingId < 0 || voices_[i].noteId == incomingId))
            {
                assignVoice(i, note, ch, vel);
                return i;
            }
        }

        // 2. Round-robin search for a completely free voice
        for (size_t offset = 0; offset < numVoices_; ++offset) {
            const size_t idx = (roundRobinCursor_ + offset) % numVoices_;
            if (!voices_[idx].allocated) {
                roundRobinCursor_ = (idx + 1) % numVoices_;
                assignVoice(idx, note, ch, vel);
                return idx;
            }
        }

        // 3. Releasing-voice-first steal policy: steal released (non-gated) voice first (quietest/oldest), then stealMode_
        size_t victim = 0;
        bool foundReleased = false;
        for (size_t i = 0; i < numVoices_; ++i) {
            if (!voices_[i].gate) {
                if (!foundReleased) {
                    victim = i;
                    foundReleased = true;
                } else if (voices_[i].lastPeak < voices_[victim].lastPeak - 1.0e-4f
                           || (std::abs(voices_[i].lastPeak - voices_[victim].lastPeak) <= 1.0e-4f
                               && voices_[i].ageCounter < voices_[victim].ageCounter)) {
                    victim = i;
                }
            }
        }

        if (!foundReleased) {
            for (size_t i = 1; i < numVoices_; ++i) {
                if (stealMode_ == VoiceStealMode::Oldest && voices_[i].ageCounter < voices_[victim].ageCounter)
                    victim = i;
                else if (stealMode_ == VoiceStealMode::Newest && voices_[i].ageCounter > voices_[victim].ageCounter)
                    victim = i;
                else if (stealMode_ == VoiceStealMode::Quietest && voices_[i].lastPeak < voices_[victim].lastPeak)
                    victim = i;
            }
        }

        assignVoice(victim, note, ch, vel);
        return victim;
    }

    void assignVoice(size_t idx, uint8_t note, uint8_t ch, uint8_t vel) noexcept
    {
        auto& v = voices_[idx];
        if (polyModTable_ && v.allocated)
            polyModTable_->releaseVoiceNote(idx, true);
        v.allocated = true;
        v.gate = true;
        v.sustained = false;
        v.note = static_cast<int>(note);
        v.channel = ch;
        v.noteId = polyModTable_ ? polyModTable_->consumeIncomingNoteId(ch, note) : -1;
        v.velocity = static_cast<float>(vel) / 127.0f;
        const bool isMpeMember = mpeMode_ && (ch != mpeMasterChannel_);
        v.aftertouch = isMpeMember ? pendingChanPressure_[ch] : 0.0f;
        v.slide = isMpeMember ? pendingChanSlide_[ch] : 0.5f;
        v.pitchBendSemis = isMpeMember ? pendingChanBend_[ch] : 0.0f;
        v.ageCounter = ageSeq_++;
        v.silentBlocks = 0;
        if (polyModTable_)
            polyModTable_->registerVoiceNote(idx, v.noteId, static_cast<int16_t>(ch), static_cast<int16_t>(note));
    }

    static void pushVoiceEvent(
        size_t v, const MidiEvent& ev,
        std::array<std::array<MidiEvent, 32>, kMaxPolyVoices>& perVoiceEvents,
        std::array<size_t, kMaxPolyVoices>& perVoiceCounts) noexcept
    {
        auto& cnt = perVoiceCounts[v];
        if (cnt < perVoiceEvents[v].size())
            perVoiceEvents[v][cnt++] = ev;
    }

    std::array<VoiceState, kMaxPolyVoices> voices_{};
    std::array<HeldNote, 32> heldNotes_{};
    size_t heldCount_ = 0;
    size_t numVoices_ = 16;
    VoiceStealMode stealMode_ = VoiceStealMode::Oldest;
    MonoNotePriority monoPriority_ = MonoNotePriority::Last;
    bool sustainPedal_ = false;
    bool mpeMode_ = false;
    uint8_t mpeMasterChannel_ = 0;
    float mpeBendRangeSemis_ = 48.0f;
    float pitchBendSemis_ = 0.0f;
    float modWheel_ = 0.0f;
    std::array<float, 16> pendingChanSlide_{0.5f,0.5f,0.5f,0.5f,0.5f,0.5f,0.5f,0.5f,0.5f,0.5f,0.5f,0.5f,0.5f,0.5f,0.5f,0.5f};
    std::array<float, 16> pendingChanBend_{};
    std::array<float, 16> pendingChanPressure_{};
    uint64_t ageSeq_ = 1;
    size_t roundRobinCursor_ = 0;
    ClapPolyModTable* polyModTable_ = nullptr;
};

} // namespace plugit::core
