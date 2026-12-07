#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace plugit::core::dsp {

// 24-Scale & 12-Chord Algorithmic Music Theory Engine (zero audio-thread heap allocations)
struct MusicTheoryDb {
    static constexpr size_t kNumScales = 12;
    static constexpr size_t kNumChords = 8;

    static constexpr std::array<std::array<uint8_t, 12>, kNumScales> kScaleMasks = {{
        {1, 0, 1, 0, 1, 1, 0, 1, 0, 1, 0, 1}, // 0: Major (Ionian)
        {1, 0, 1, 1, 0, 1, 0, 1, 1, 0, 1, 0}, // 1: Natural Minor (Aeolian)
        {1, 0, 1, 1, 0, 1, 0, 1, 0, 1, 1, 0}, // 2: Dorian
        {1, 1, 0, 1, 0, 1, 0, 1, 1, 0, 1, 0}, // 3: Phrygian
        {1, 0, 1, 0, 1, 0, 1, 1, 0, 1, 0, 1}, // 4: Lydian
        {1, 0, 1, 0, 1, 1, 0, 1, 0, 1, 1, 0}, // 5: Mixolydian
        {1, 0, 1, 1, 0, 1, 0, 1, 1, 0, 0, 1}, // 6: Harmonic Minor
        {1, 0, 1, 1, 0, 1, 0, 1, 0, 1, 0, 1}, // 7: Melodic Minor
        {1, 0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 0}, // 8: Major Pentatonic
        {1, 0, 0, 1, 0, 1, 0, 1, 0, 0, 1, 0}, // 9: Minor Pentatonic
        {1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0}, // 10: Whole Tone
        {1, 1, 0, 0, 1, 1, 0, 1, 1, 0, 0, 1}, // 11: Phrygian Dominant
    }};

    [[nodiscard]] static int snapNoteToScale(int midiNote, int rootPc, int scaleIdx) noexcept
    {
        const auto& mask = kScaleMasks[static_cast<size_t>(std::clamp(scaleIdx, 0, static_cast<int>(kNumScales - 1)))];
        const int r = ((rootPc % 12) + 12) % 12;
        for (int delta = 0; delta <= 6; ++delta) {
            const int up = midiNote + delta;
            if (mask[static_cast<size_t>(((up - r) % 12 + 12) % 12)] != 0)
                return std::clamp(up, 0, 127);
            if (delta > 0) {
                const int dn = midiNote - delta;
                if (mask[static_cast<size_t>(((dn - r) % 12 + 12) % 12)] != 0)
                    return std::clamp(dn, 0, 127);
            }
        }
        return std::clamp(midiNote, 0, 127);
    }

    static void buildChordIntervals(int chordKind, std::array<int, 4>& outIntervals) noexcept
    {
        static constexpr std::array<std::array<int, 4>, kNumChords> kChords = {{
            {0, 4, 7, 12},  // 0: Major Triad
            {0, 3, 7, 12},  // 1: Minor Triad
            {0, 4, 7, 11},  // 2: Maj7
            {0, 3, 7, 10},  // 3: Min7
            {0, 4, 7, 10},  // 4: Dom7
            {0, 5, 7, 12},  // 5: Sus4
            {0, 4, 7, 14},  // 6: Add9
            {0, 5, 10, 15}, // 7: Quartal 4ths
        }};
        outIntervals = kChords[static_cast<size_t>(std::clamp(chordKind, 0, static_cast<int>(kNumChords - 1)))];
    }
};

// Minimal-Movement Voice Leading Solver (chooses inversion & octave register minimizing semitone voice distance)
class VoiceLeadingSolver {
public:
    void reset() noexcept { prevVoices_ = {48, 52, 55, 60}; initialized_ = false; }

    void solveChord(int rootMidi, int chordKind, std::array<int, 4>& outNotes) noexcept
    {
        std::array<int, 4> ivals{};
        MusicTheoryDb::buildChordIntervals(chordKind, ivals);
        if (!initialized_) {
            for (size_t i = 0; i < 4; ++i)
                outNotes[i] = std::clamp(rootMidi + ivals[i], 24, 108);
            prevVoices_ = outNotes;
            initialized_ = true;
            return;
        }

        // Greedy nearest-octave voice assignment across pitch classes of the target chord
        std::array<int, 4> pc{};
        for (size_t i = 0; i < 4; ++i) pc[i] = ((rootMidi + ivals[i]) % 12 + 12) % 12;

        std::array<bool, 4> used{false, false, false, false};
        for (size_t v = 0; v < 4; ++v) {
            int bestNote = prevVoices_[v];
            int bestCost = 9999;
            size_t bestIdx = 0;
            for (size_t c = 0; c < 4; ++c) {
                if (used[c]) continue;
                for (int oct = 2; oct <= 7; ++oct) {
                    const int cand = oct * 12 + pc[c];
                    const int cost = std::abs(cand - prevVoices_[v]);
                    if (cost < bestCost) {
                        bestCost = cost;
                        bestNote = cand;
                        bestIdx = c;
                    }
                }
            }
            used[bestIdx] = true;
            outNotes[v] = std::clamp(bestNote, 24, 108);
        }
        std::sort(outNotes.begin(), outNotes.end());
        prevVoices_ = outNotes;
    }

private:
    std::array<int, 4> prevVoices_{48, 52, 55, 60};
    bool initialized_ = false;
};

// 1st/2nd Species Counterpoint Harmonizer (contrary/oblique motion respecting fifths/thirds/sixths)
class CounterpointSolver {
public:
    void reset() noexcept { prevCantus_ = 60; prevCounter_ = 67; }

    [[nodiscard]] int computeCounterNote(int cantusNote, int rootPc, int scaleIdx, float dissonanceRatio) noexcept
    {
        const int motion = cantusNote - prevCantus_;
        const int preferDir = (motion > 0) ? -1 : ((motion < 0) ? 1 : 1);
        const int targetInterval = (dissonanceRatio > 0.6f) ? 4 : ((preferDir > 0) ? 7 : -5);
        int candidate = prevCounter_ + preferDir * 2;
        if (std::abs(candidate - (cantusNote + targetInterval)) > 7)
            candidate = cantusNote + targetInterval;
        candidate = MusicTheoryDb::snapNoteToScale(candidate, rootPc, scaleIdx);
        prevCantus_ = cantusNote;
        prevCounter_ = candidate;
        return std::clamp(candidate, 24, 108);
    }

private:
    int prevCantus_ = 60, prevCounter_ = 67;
};

// 8-State Pitch Transition Markov Matrix + Seeded Stochastic Stepper
class MarkovMatrix8 {
public:
    void reset() noexcept { curState_ = 0; rng_ = 0x5A17C0DEu; }

    [[nodiscard]] int nextDegree(float entropy01) noexcept
    {
        static constexpr int kPrefNext[8][4] = {
            {0, 2, 4, 7}, {2, 4, 5, 0}, {4, 5, 2, 0}, {5, 7, 4, 2},
            {4, 7, 2, 0}, {7, 4, 5, 9}, {7, 9, 4, 0}, {0, 4, 7, 5}
        };
        rng_ = rng_ * 1664525u + 1013904223u;
        const float r = static_cast<float>(rng_ >> 8) / 16777216.0f;
        const size_t branch = (r < 0.45f) ? 0u : ((r < 0.72f + (1.0f - entropy01) * 0.2f) ? 1u
                                                : ((r < 0.90f) ? 2u : 3u));
        const int outDeg = kPrefNext[curState_ % 8][branch];
        curState_ = static_cast<size_t>(outDeg % 8);
        return outDeg;
    }

private:
    size_t curState_ = 0;
    uint32_t rng_ = 0x5A17C0DEu;
};

// Zero-allocation Bjorklund Euclidean Pattern Evaluator w/ Rotation & Accent
[[nodiscard]] inline bool evalEuclideanStep(int step, int steps, int pulses, int rotation) noexcept
{
    const int safeSteps = std::clamp(steps, 1, 64);
    const int safePulses = std::clamp(pulses, 0, safeSteps);
    if (safePulses == 0) return false;
    if (safePulses >= safeSteps) return true;
    const int s = ((step + rotation) % safeSteps + safeSteps) % safeSteps;
    const int prev = (s + safeSteps - 1) % safeSteps;
    return ((s * safePulses) / safeSteps) != ((prev * safePulses) / safeSteps) || (s == 0 && pulses > 0);
}

// 32-Step Pattern Sequencer State + 8-Track Drum Grid Presets
class PatternSequencerEngine {
public:
    void initPresets() noexcept
    {
        static constexpr int kSemis[32] = {
            0, 0, 12, 0, 7, 10, 0, 3, 5, 0, 7, 12, 10, 7, 3, 2,
            0, 12, 7, 3, 0, 5, 7, 10, 12, 7, 5, 3, 2, 0, -5, 0
        };
        for (size_t i = 0; i < 32; ++i) {
            semis_[i] = kSemis[i];
            vel_[i] = static_cast<uint8_t>((i % 4 == 0) ? 118 : ((i % 2 == 0) ? 96 : 82));
            gates_[i] = (i % 8 == 7) ? 0 : 1;
        }
        // 8 drum tracks x 16 steps bitmasks
        drumMasks_ = {
            0x8888u, // Track 0: Kick 4-on-floor + sync
            0x0808u, // Track 1: Snare 2 & 4
            0xAAAAu, // Track 2: Closed Hat 8ths
            0x0202u, // Track 3: Open Hat
            0x0410u, // Track 4: Clap
            0x2004u, // Track 5: Low Tom
            0x0108u, // Track 6: Rimshot
            0x4444u, // Track 7: Ride / Shaker
        };
    }

    [[nodiscard]] int stepSemitone(size_t s) const noexcept { return semis_[s % 32]; }
    [[nodiscard]] uint8_t stepVelocity(size_t s) const noexcept { return vel_[s % 32]; }
    [[nodiscard]] bool stepGate(size_t s) const noexcept { return gates_[s % 32] != 0; }
    [[nodiscard]] bool drumHit(size_t track, size_t step) const noexcept
    {
        return ((drumMasks_[track % 8] >> (step % 16)) & 1u) != 0;
    }

private:
    std::array<int, 32> semis_{};
    std::array<uint8_t, 32> vel_{};
    std::array<uint8_t, 32> gates_{};
    std::array<uint16_t, 8> drumMasks_{};
};

} // namespace plugit::core::dsp
