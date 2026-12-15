#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace plugit::core::ara {

enum class AraScaleType : uint8_t {
    Chromatic = 0,
    Major = 1,
    Minor = 2,
    Pentatonic = 3,
    Dorian = 4,
    Mixolydian = 5,
    HarmonicMinor = 6
};

struct AraMusicalContext {
    double tempoBpm = 120.0;
    int timeSigNum = 4;
    int timeSigDen = 4;
    int rootPitchClass = 0; // 0=C .. 11=B
    AraScaleType scale = AraScaleType::Major;
    double barOriginPpq = 0.0;
};

struct AraNoteSegment {
    uint64_t id = 0;
    int64_t startSample = 0;
    int64_t endSample = 0;
    float detectedMidiPitch = 60.0f;
    float detectedFreqHz = 261.6256f;
    float pitchOffsetSemitones = 0.0f;
    float fineTuneCents = 0.0f;
    float pitchDriftScale = 1.0f;  // 0 = perfectly flat pitch center, 1 = natural drift
    float vibratoScale = 1.0f;     // 0 = flat, 1 = natural, 2 = exaggerated vibrato
    float formantShiftSemitones = 0.0f;
    float gainDb = 0.0f;
    float sibilanceRatio = 0.0f;  // 0..1 fraction of fricative/sibilant energy
    float sibilanceGainDb = 0.0f; // -24..+12 dB independent sibilance trim
    int64_t timeOffsetSamples = 0;
    float stretchRatio = 1.0f;
    bool muted = false;
    float confidence = 0.0f;
    std::array<float, 32> pitchCurve{}; // Per-frame deviation (semitones) across segment
};

struct AraWarpMarker {
    uint64_t id = 0;
    int64_t sourceSample = 0;
    int64_t targetSample = 0;
    float strength = 1.0f;
    bool locked = false;
};

struct AraChordEvent {
    int64_t startSample = 0;
    int64_t endSample = 0;
    uint8_t rootPitchClass = 0;
    uint16_t pitchMask = 0x0FFFu;
    std::string label{"Cmaj"};
};

struct AraRenderSettings {
    int rootPitchClass = 0;
    AraScaleType scale = AraScaleType::Major;
    float globalPitchSnap = 0.0f;      // 0..1 strength of scale snap
    float globalDriftFlatten = 0.0f;   // 0..1 additional drift flatten
    float globalFormantShift = 0.0f;   // -12..+12 st
    float globalStretchFactor = 1.0f;  // 0.25..4.0
    float globalWarpQuantize = 0.0f;   // 0..1 grid snap strength
    bool preserveFormants = true;
    int64_t loopStartSample = 0;
    int64_t loopEndSample = 0;
    bool loopEnabled = true;
};

struct AraRegionDescriptor {
    std::string clipId{"default"};
    std::string clipName{"Clip"};
    int64_t timelineStartSample = 0;
    int64_t regionLengthSamples = 0;
    int64_t startInSourceSamples = 0;
    double sampleRate = 48000.0;
};

struct AraSourceAudio {
    std::string clipId{"default"};
    std::string clipName{"Clip"};
    double sampleRate = 48000.0;
    std::vector<float> left;
    std::vector<float> right;

    [[nodiscard]] int64_t numSamples() const noexcept
    {
        return static_cast<int64_t>(std::min(left.size(), right.size()));
    }

    [[nodiscard]] bool empty() const noexcept { return numSamples() <= 0; }
};

struct AraAnalysisResult {
    double sampleRate = 48000.0;
    int64_t totalSamples = 0;
    double detectedTempoBpm = 120.0;
    int detectedRootPitchClass = 0;
    AraScaleType detectedScale = AraScaleType::Major;
    std::vector<AraNoteSegment> notes;
    std::vector<AraWarpMarker> warpMarkers;
    std::vector<AraChordEvent> chords;
    std::array<float, 512> peaksMin{};
    std::array<float, 512> peaksMax{};
};

struct AraRenderedClip {
    std::string clipId{"default"};
    std::string clipName{"Clip"};
    double sampleRate = 48000.0;
    uint64_t version = 1;
    std::vector<float> left;
    std::vector<float> right;
    std::array<float, 512> peaksMin{};
    std::array<float, 512> peaksMax{};
    std::vector<AraNoteSegment> notes;
    std::vector<AraWarpMarker> warpMarkers;
    std::vector<AraChordEvent> chords;
    AraMusicalContext musicalContext{};

    [[nodiscard]] int64_t numSamples() const noexcept
    {
        return static_cast<int64_t>(std::min(left.size(), right.size()));
    }
};

struct AraClipTelemetry {
    uint64_t clipVersion = 0;
    int64_t playheadSample = 0;
    int64_t clipLengthSamples = 0;
    float currentDetectedMidi = 60.0f;
    float currentEditedMidi = 60.0f;
    bool gateActive = false;
    bool transientPulse = false;
    float analysisProgress = 1.0f;
    bool isAnalyzing = false;
};

enum class AraHarmonyVoicingMode : uint8_t {
    Off = 0,
    ThirdAbove = 1,
    FifthAbove = 2,
    Triad = 3,
    Octaves = 4,
    Gospel4 = 5,
    ChordFollow = 6
};

struct AraHarmonyVoice {
    bool enabled = false;
    int diatonicSteps = 2; // +2 = 3rd above, -2 = 3rd below, 0 = octave/unison
    int octaveOffset = 0;
    float formantShiftSemis = 0.0f;
    float gainDb = -4.5f;
    float pan = 0.0f;            // -1.0 left .. +1.0 right
    float timingHumanizeMs = 6.0f;
    float detuneCents = 4.0f;
};

struct AraHarmonyConfig {
    AraHarmonyVoicingMode mode = AraHarmonyVoicingMode::Off;
    float wetMix = 0.35f;
    float stereoWidth = 0.75f;
    float formantTrack = 0.85f;
    float humanizeAmount = 0.35f;
    bool followDetectedChords = true;
    std::array<AraHarmonyVoice, 4> voices{};
};

enum class AraTimelineTool : uint8_t {
    Pitch = 0,
    DriftVibrato = 1,
    Formant = 2,
    GainSibilance = 3,
    SplitJoin = 4,
    Warp = 5
};

} // namespace plugit::core::ara
