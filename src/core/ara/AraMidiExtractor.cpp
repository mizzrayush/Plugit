#include "plugit/core/ara/AraMidiExtractor.h"
#include <algorithm>
#include <cmath>

namespace plugit::core::ara {

namespace {

void pushU16Be(std::vector<uint8_t>& buf, uint16_t v)
{
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    buf.push_back(static_cast<uint8_t>(v & 0xFFu));
}

void pushU32Be(std::vector<uint8_t>& buf, uint32_t v)
{
    buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    buf.push_back(static_cast<uint8_t>(v & 0xFFu));
}

void pushVlq(std::vector<uint8_t>& buf, uint32_t value)
{
    uint32_t buffer = value & 0x7Fu;
    while ((value >>= 7) != 0u) {
        buffer <<= 8;
        buffer |= ((value & 0x7Fu) | 0x80u);
    }
    for (;;) {
        buf.push_back(static_cast<uint8_t>(buffer & 0xFFu));
        if ((buffer & 0x80u) != 0u)
            buffer >>= 8;
        else
            break;
    }
}

uint32_t samplesToTicks(int64_t samples, double sampleRate, double tempoBpm, int ppq) noexcept
{
    const double sr = std::max(8000.0, sampleRate);
    const double bpm = std::clamp(tempoBpm, 30.0, 280.0);
    const double sec = static_cast<double>(std::max<int64_t>(0, samples)) / sr;
    const double ticks = sec * (bpm / 60.0) * static_cast<double>(std::max(24, ppq));
    return static_cast<uint32_t>(std::max<long long>(0LL, std::llround(ticks)));
}

uint32_t quantizeTick(uint32_t tick, int ppq, int denom = 4) noexcept
{
    const uint32_t step = static_cast<uint32_t>(std::max(1, ppq / std::max(1, denom)));
    return ((tick + step / 2u) / step) * step;
}

} // namespace

AraMidiTrackData AraMidiExtractor::extractMidiTrack(
    const AraAnalysisResult& analysis,
    const AraMusicalContext& ctx,
    int ppq,
    int midiChannel,
    bool quantizeTicks16,
    bool includePitchBend)
{
    AraMidiTrackData track;
    track.tempoBpm = std::clamp(ctx.tempoBpm > 1.0 ? ctx.tempoBpm : analysis.detectedTempoBpm, 30.0, 280.0);
    track.timeSigNum = std::clamp(ctx.timeSigNum, 1, 16);
    track.timeSigDen = std::clamp(ctx.timeSigDen, 1, 16);
    track.ppq = std::clamp(ppq, 96, 1920);
    track.preserveMicroPitchBend = includePitchBend;
    track.chords = analysis.chords;

    const int ch = std::clamp(midiChannel, 0, 15);
    const double sr = std::max(8000.0, analysis.sampleRate);

    for (const auto& note : analysis.notes) {
        if (note.muted || note.sibilanceRatio > 0.78f)
            continue;

        const float editedMidi = note.detectedMidiPitch + note.pitchOffsetSemitones + note.fineTuneCents * 0.01f;
        const int midiInt = std::clamp(static_cast<int>(std::lround(editedMidi)), 0, 127);
        const float fracSemis = editedMidi - static_cast<float>(midiInt);

        int64_t s0 = std::max<int64_t>(0, note.startSample + note.timeOffsetSamples);
        int64_t s1 = std::max<int64_t>(s0 + 128, note.endSample + note.timeOffsetSamples);
        uint32_t onTick = samplesToTicks(s0, sr, track.tempoBpm, track.ppq);
        uint32_t offTick = samplesToTicks(s1, sr, track.tempoBpm, track.ppq);
        if (quantizeTicks16) {
            onTick = quantizeTick(onTick, track.ppq, 4);
            offTick = quantizeTick(offTick, track.ppq, 4);
        }
        if (offTick <= onTick)
            offTick = onTick + static_cast<uint32_t>(std::max(24, track.ppq / 8));

        const int vel = std::clamp(
            static_cast<int>(std::lround(72.0f + note.confidence * 36.0f + note.gainDb * 2.0f)),
            16, 127);

        if (includePitchBend) {
            const float centerBend = std::clamp(fracSemis / 2.0f, -1.0f, 1.0f);
            const uint16_t initPb = static_cast<uint16_t>(std::clamp(
                static_cast<int>(std::lround(8192.0f + centerBend * 8191.0f)), 0, 16383));
            AraMidiEvent pbInit;
            pbInit.tick = onTick;
            pbInit.status = static_cast<uint8_t>(0xE0 | ch);
            pbInit.data1 = static_cast<uint8_t>(initPb & 0x7Fu);
            pbInit.data2 = static_cast<uint8_t>((initPb >> 7) & 0x7Fu);
            pbInit.pitchBend14 = initPb;
            pbInit.isPitchBend = true;
            track.events.push_back(pbInit);
        }

        AraMidiEvent noteOn;
        noteOn.tick = onTick;
        noteOn.status = static_cast<uint8_t>(0x90 | ch);
        noteOn.data1 = static_cast<uint8_t>(midiInt);
        noteOn.data2 = static_cast<uint8_t>(vel);
        track.events.push_back(noteOn);

        if (includePitchBend && offTick > onTick + 16) {
            constexpr int kBendPoints = 6;
            for (int p = 1; p < kBendPoints; ++p) {
                const float norm = static_cast<float>(p) / static_cast<float>(kBendPoints);
                const size_t curveIdx = std::min<size_t>(31, static_cast<size_t>(norm * 31.0f));
                const float dev = (note.pitchCurve[curveIdx] * note.pitchDriftScale) + fracSemis;
                const float bNorm = std::clamp(dev / 2.0f, -1.0f, 1.0f);
                const uint16_t pb = static_cast<uint16_t>(std::clamp(
                    static_cast<int>(std::lround(8192.0f + bNorm * 8191.0f)), 0, 16383));
                AraMidiEvent pbEv;
                pbEv.tick = onTick + static_cast<uint32_t>(std::llround(norm * static_cast<double>(offTick - onTick)));
                pbEv.status = static_cast<uint8_t>(0xE0 | ch);
                pbEv.data1 = static_cast<uint8_t>(pb & 0x7Fu);
                pbEv.data2 = static_cast<uint8_t>((pb >> 7) & 0x7Fu);
                pbEv.pitchBend14 = pb;
                pbEv.isPitchBend = true;
                track.events.push_back(pbEv);
            }
        }

        AraMidiEvent noteOff;
        noteOff.tick = offTick;
        noteOff.status = static_cast<uint8_t>(0x80 | ch);
        noteOff.data1 = static_cast<uint8_t>(midiInt);
        noteOff.data2 = 64;
        track.events.push_back(noteOff);
    }

    std::stable_sort(track.events.begin(), track.events.end(),
        [](const AraMidiEvent& a, const AraMidiEvent& b) {
            if (a.tick != b.tick) return a.tick < b.tick;
            // NoteOff before PitchBend/NoteOn on equal ticks to avoid stuck notes
            return (a.status & 0xF0u) == 0x80u && (b.status & 0xF0u) != 0x80u;
        });
    return track;
}

std::vector<uint8_t> AraMidiExtractor::serializeStandardMidiFile(const AraMidiTrackData& track)
{
    std::vector<uint8_t> trkBody;
    trkBody.reserve(track.events.size() * 5 + 64);

    // 1. Set Tempo meta event (FF 51 03 tt tt tt) at tick 0
    const uint32_t usPerBeat = static_cast<uint32_t>(std::clamp(
        std::llround(60000000.0 / std::clamp(track.tempoBpm, 30.0, 280.0)), 100000LL, 3000000LL));
    pushVlq(trkBody, 0);
    trkBody.push_back(0xFFu);
    trkBody.push_back(0x51u);
    trkBody.push_back(0x03u);
    trkBody.push_back(static_cast<uint8_t>((usPerBeat >> 16) & 0xFFu));
    trkBody.push_back(static_cast<uint8_t>((usPerBeat >> 8) & 0xFFu));
    trkBody.push_back(static_cast<uint8_t>(usPerBeat & 0xFFu));

    // 2. Time Signature meta event (FF 58 04 nn dd cc bb)
    uint8_t denomPow = 2;
    int den = std::max(1, track.timeSigDen);
    while ((1 << denomPow) < den && denomPow < 5)
        ++denomPow;
    pushVlq(trkBody, 0);
    trkBody.push_back(0xFFu);
    trkBody.push_back(0x58u);
    trkBody.push_back(0x04u);
    trkBody.push_back(static_cast<uint8_t>(std::clamp(track.timeSigNum, 1, 16)));
    trkBody.push_back(denomPow);
    trkBody.push_back(24u);
    trkBody.push_back(8u);

    // 3. Emit MIDI events in delta-tick order
    uint32_t prevTick = 0;
    for (const auto& ev : track.events) {
        const uint32_t delta = (ev.tick >= prevTick) ? (ev.tick - prevTick) : 0u;
        prevTick = std::max(prevTick, ev.tick);
        pushVlq(trkBody, delta);
        trkBody.push_back(ev.status);
        trkBody.push_back(ev.data1 & 0x7Fu);
        trkBody.push_back(ev.data2 & 0x7Fu);
    }

    // 4. End of Track meta event (FF 2F 00)
    pushVlq(trkBody, 0);
    trkBody.push_back(0xFFu);
    trkBody.push_back(0x2Fu);
    trkBody.push_back(0x00u);

    std::vector<uint8_t> smf;
    smf.reserve(22 + trkBody.size());
    // MThd
    smf.push_back('M'); smf.push_back('T'); smf.push_back('h'); smf.push_back('d');
    pushU32Be(smf, 6u);
    pushU16Be(smf, 0u); // Type 0
    pushU16Be(smf, 1u); // 1 track
    pushU16Be(smf, static_cast<uint16_t>(std::clamp(track.ppq, 96, 1920)));
    // MTrk
    smf.push_back('M'); smf.push_back('T'); smf.push_back('r'); smf.push_back('k');
    pushU32Be(smf, static_cast<uint32_t>(trkBody.size()));
    smf.insert(smf.end(), trkBody.begin(), trkBody.end());
    return smf;
}

} // namespace plugit::core::ara
