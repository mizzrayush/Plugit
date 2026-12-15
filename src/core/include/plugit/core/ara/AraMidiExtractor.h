#pragma once
#include "plugit/core/ara/AraTypes.h"
#include <cstdint>
#include <vector>

namespace plugit::core::ara {

struct AraMidiEvent {
    uint32_t tick = 0;
    uint8_t status = 0x90;
    uint8_t data1 = 60;
    uint8_t data2 = 100;
    uint16_t pitchBend14 = 8192;
    bool isPitchBend = false;
};

struct AraMidiTrackData {
    double tempoBpm = 120.0;
    int timeSigNum = 4;
    int timeSigDen = 4;
    int ppq = 480;
    bool preserveMicroPitchBend = true;
    std::vector<AraMidiEvent> events;
    std::vector<AraChordEvent> chords;
};

class AraMidiExtractor {
public:
    [[nodiscard]] static AraMidiTrackData extractMidiTrack(
        const AraAnalysisResult& analysis,
        const AraMusicalContext& ctx,
        int ppq = 480,
        int midiChannel = 0,
        bool quantizeTicks16 = false,
        bool includePitchBend = true);

    [[nodiscard]] static std::vector<uint8_t> serializeStandardMidiFile(
        const AraMidiTrackData& track);
};

} // namespace plugit::core::ara
