#pragma once
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace plugit::core::dsp {

enum class MultisampleLoopMode : uint8_t {
    NoLoop         = 0,
    OneShot        = 1,
    LoopContinuous = 2,
    LoopSustain    = 3
};

enum class MultisampleOffMode : uint8_t {
    Fast   = 0,
    Normal = 1
};

enum class MultisampleTrigger : uint8_t {
    Attack  = 0,
    Release = 1,
    First   = 2,
    Legato  = 3
};

struct ZoneAhdsrSpec {
    float attackSec  = 0.002f;
    float holdSec    = 0.0f;
    float decaySec   = 0.25f;
    float sustain    = 1.0f;
    float releaseSec = 0.08f;
};

struct MultisampleRegion {
    uint32_t id = 1;
    std::string name;
    std::string samplePath;   // Relative / original SFZ token or URI
    std::string resolvedPath; // Canonical/sandboxed path or embedded:// URI

    int lokey = 0;
    int hikey = 127;
    int pitchKeycenter = 60;

    int lovel = 0;
    int hivel = 127;

    int xfinLokey = 0;
    int xfinHikey = 0;
    int xfoutLokey = 127;
    int xfoutHikey = 127;

    int xfinLovel = 0;
    int xfinHivel = 0;
    int xfoutLovel = 127;
    int xfoutHivel = 127;

    int seqLength = 1;
    int seqPosition = 1; // 1-based SFZ convention

    int group = 0;
    int offBy = 0;
    MultisampleOffMode offMode = MultisampleOffMode::Fast;
    MultisampleTrigger trigger = MultisampleTrigger::Attack;

    MultisampleLoopMode loopMode = MultisampleLoopMode::NoLoop;
    uint64_t loopStart = 0;
    uint64_t loopEnd = 0;
    uint32_t loopCrossfadeSamples = 128;

    uint64_t offset = 0;
    uint64_t end = 0; // 0 = full length

    float tuneCents = 0.0f;
    int transpose = 0;
    float volumeDb = 0.0f;
    float pan = 0.0f;          // -100..+100 (or -1..+1 converted cleanly)
    float ampVeltrack = 100.0f; // % 0..100
    float pitchKeytrack = 100.0f;
    int outputBus = 0;         // 0 = Main 1-2, 1..15 = Aux bus
    ZoneAhdsrSpec ahdsr{};
};

struct ZoneMatchResult {
    size_t regionIndex = 0;
    float crossfadeGain = 1.0f;
};

[[nodiscard]] inline bool parseNoteToken(std::string_view tok, int& outMidi) noexcept
{
    if (tok.empty())
        return false;
    bool allDigits = true;
    size_t idx = 0;
    if (tok[0] == '-' || tok[0] == '+')
        idx = 1;
    if (idx < tok.size()) {
        for (size_t i = idx; i < tok.size(); ++i) {
            if (!std::isdigit(static_cast<unsigned char>(tok[i]))) {
                allDigits = false;
                break;
            }
        }
        if (allDigits) {
            int val = 0;
            bool neg = (tok[0] == '-');
            for (size_t i = idx; i < tok.size(); ++i)
                val = val * 10 + (tok[i] - '0');
            if (neg) val = -val;
            outMidi = std::clamp(val, 0, 127);
            return true;
        }
    }

    const char c0 = static_cast<char>(std::tolower(static_cast<unsigned char>(tok[0])));
    int base = -1;
    switch (c0) {
    case 'c': base = 0; break;
    case 'd': base = 2; break;
    case 'e': base = 4; break;
    case 'f': base = 5; break;
    case 'g': base = 7; break;
    case 'a': base = 9; break;
    case 'b': base = 11; break;
    default: return false;
    }

    size_t pos = 1;
    if (pos < tok.size()) {
        if (tok[pos] == '#') {
            ++base;
            ++pos;
        } else if (tok[pos] == 'b' || tok[pos] == 'B') {
            --base;
            ++pos;
        }
    }
    if (pos >= tok.size())
        return false;

    bool negOct = false;
    if (tok[pos] == '-') {
        negOct = true;
        ++pos;
    }
    if (pos >= tok.size() || !std::isdigit(static_cast<unsigned char>(tok[pos])))
        return false;
    int oct = 0;
    while (pos < tok.size() && std::isdigit(static_cast<unsigned char>(tok[pos]))) {
        oct = oct * 10 + (tok[pos] - '0');
        ++pos;
    }
    if (pos != tok.size())
        return false;
    if (negOct) oct = -oct;
    const int midi = (oct + 1) * 12 + base;
    if (midi < 0 || midi > 127)
        return false;
    outMidi = midi;
    return true;
}

[[nodiscard]] inline std::string formatMidiNoteName(int midi)
{
    static constexpr const char* kNames[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    const int m = std::clamp(midi, 0, 127);
    const int pc = m % 12;
    const int oct = (m / 12) - 1;
    return std::string(kNames[pc]) + std::to_string(oct);
}

[[nodiscard]] inline bool parseFilenameKeyVelocity(
    std::string_view filename,
    int& outRootKey,
    int& outVelLow,
    int& outVelHigh,
    int& outRrPos) noexcept
{
    outRootKey = 60;
    outVelLow = 0;
    outVelHigh = 127;
    outRrPos = 1;
    bool foundAny = false;

    // Strip extension
    const size_t slash = filename.find_last_of("/\\");
    std::string_view stem = (slash == std::string_view::npos) ? filename : filename.substr(slash + 1);
    const size_t dot = stem.find_last_of('.');
    if (dot != std::string_view::npos)
        stem = stem.substr(0, dot);

    size_t start = 0;
    while (start < stem.size()) {
        while (start < stem.size() && (stem[start] == '_' || stem[start] == '-' || stem[start] == ' '))
            ++start;
        if (start >= stem.size()) break;
        size_t end = start;
        while (end < stem.size() && stem[end] != '_' && stem[end] != ' ')
            ++end;
        const std::string_view tok = stem.substr(start, end - start);

        if (!tok.empty()) {
            // Check note token first (avoid bare integer matching unless keyN)
            const bool startsAlpha = std::isalpha(static_cast<unsigned char>(tok[0])) != 0;
            if (startsAlpha) {
                int noteVal = -1;
                if (parseNoteToken(tok, noteVal)) {
                    outRootKey = noteVal;
                    foundAny = true;
                } else {
                    std::string lower;
                    for (unsigned char c : tok)
                        lower.push_back(static_cast<char>(std::tolower(c)));
                    if (lower.rfind("rr", 0) == 0 && lower.size() > 2 && std::isdigit(static_cast<unsigned char>(lower[2]))) {
                        outRrPos = std::max(1, std::atoi(lower.c_str() + 2));
                        foundAny = true;
                    } else if ((lower.rfind("vel", 0) == 0 || lower.rfind("v", 0) == 0)) {
                        const size_t numStart = (lower.rfind("vel", 0) == 0) ? 3u : 1u;
                        if (numStart < lower.size() && std::isdigit(static_cast<unsigned char>(lower[numStart]))) {
                            const size_t dash = lower.find('-', numStart);
                            if (dash != std::string::npos) {
                                int a = std::clamp(std::atoi(lower.substr(numStart, dash - numStart).c_str()), 0, 127);
                                int b = std::clamp(std::atoi(lower.substr(dash + 1).c_str()), 0, 127);
                                outVelLow = std::min(a, b);
                                outVelHigh = std::max(a, b);
                            } else {
                                const int v = std::clamp(std::atoi(lower.c_str() + numStart), 1, 127);
                                outVelHigh = v;
                                outVelLow = std::max(0, v - 31);
                            }
                            foundAny = true;
                        }
                    } else if (lower.rfind("key", 0) == 0 && lower.size() > 3 && std::isdigit(static_cast<unsigned char>(lower[3]))) {
                        outRootKey = std::clamp(std::atoi(lower.c_str() + 3), 0, 127);
                        foundAny = true;
                    }
                }
            }
        }
        start = end + 1;
    }
    return foundAny;
}

class MultisampleBank {
public:
    std::string bankName;
    std::string sourcePath;
    std::string defaultPath;
    std::vector<MultisampleRegion> regions;

    [[nodiscard]] size_t matchRegions(
        int note,
        int velocity127,
        uint64_t roundRobinStep,
        MultisampleTrigger triggerKind,
        std::array<ZoneMatchResult, 16>& outMatches) const noexcept
    {
        size_t count = 0;
        const int n = std::clamp(note, 0, 127);
        const int v = std::clamp(velocity127, 0, 127);

        for (size_t i = 0; i < regions.size(); ++i) {
            const auto& r = regions[i];
            if (r.trigger != triggerKind)
                continue;
            if (n < r.lokey || n > r.hikey)
                continue;
            if (v < r.lovel || v > r.hivel)
                continue;
            if (r.seqLength > 1) {
                const int activeSeq = static_cast<int>(roundRobinStep % static_cast<uint64_t>(r.seqLength)) + 1;
                if (activeSeq != std::clamp(r.seqPosition, 1, r.seqLength))
                    continue;
            }

            float xfGain = 1.0f;
            if (r.xfinHikey > r.xfinLokey && n >= r.xfinLokey && n <= r.xfinHikey) {
                const float t = static_cast<float>(n - r.xfinLokey) / static_cast<float>(r.xfinHikey - r.xfinLokey);
                xfGain *= std::sin(t * 1.5707963268f);
            }
            if (r.xfoutHikey > r.xfoutLokey && n >= r.xfoutLokey && n <= r.xfoutHikey) {
                const float t = static_cast<float>(n - r.xfoutLokey) / static_cast<float>(r.xfoutHikey - r.xfoutLokey);
                xfGain *= std::cos(t * 1.5707963268f);
            }
            if (r.xfinHivel > r.xfinLovel && v >= r.xfinLovel && v <= r.xfinHivel) {
                const float t = static_cast<float>(v - r.xfinLovel) / static_cast<float>(r.xfinHivel - r.xfinLovel);
                xfGain *= std::sin(t * 1.5707963268f);
            }
            if (r.xfoutHivel > r.xfoutLovel && v >= r.xfoutLovel && v <= r.xfoutHivel) {
                const float t = static_cast<float>(v - r.xfoutLovel) / static_cast<float>(r.xfoutHivel - r.xfoutLovel);
                xfGain *= std::cos(t * 1.5707963268f);
            }

            if (count < outMatches.size())
                outMatches[count++] = ZoneMatchResult{i, std::clamp(xfGain, 0.0f, 1.0f)};
        }
        return count;
    }

    [[nodiscard]] std::string exportToSfz() const
    {
        std::ostringstream os;
        os << "// Generated by Plugit Multisampler\n";
        if (!defaultPath.empty())
            os << "<control>\ndefault_path=" << defaultPath << "\n\n";
        for (const auto& r : regions) {
            os << "<region>\n";
            os << "sample=" << (r.samplePath.empty() ? r.resolvedPath : r.samplePath) << "\n";
            os << "lokey=" << r.lokey << " hikey=" << r.hikey << " pitch_keycenter=" << r.pitchKeycenter << "\n";
            os << "lovel=" << r.lovel << " hivel=" << r.hivel << "\n";
            if (r.seqLength > 1)
                os << "seq_length=" << r.seqLength << " seq_position=" << r.seqPosition << "\n";
            if (r.group > 0)
                os << "group=" << r.group << "\n";
            if (r.offBy > 0)
                os << "off_by=" << r.offBy << " off_mode=" << (r.offMode == MultisampleOffMode::Fast ? "fast" : "normal") << "\n";
            if (r.trigger == MultisampleTrigger::Release) os << "trigger=release\n";
            else if (r.trigger == MultisampleTrigger::First) os << "trigger=first\n";
            else if (r.trigger == MultisampleTrigger::Legato) os << "trigger=legato\n";
            if (r.loopMode == MultisampleLoopMode::OneShot) os << "loop_mode=one_shot\n";
            else if (r.loopMode == MultisampleLoopMode::LoopContinuous) os << "loop_mode=loop_continuous\n";
            else if (r.loopMode == MultisampleLoopMode::LoopSustain) os << "loop_mode=loop_sustain\n";
            if (r.loopEnd > r.loopStart)
                os << "loop_start=" << r.loopStart << " loop_end=" << r.loopEnd << "\n";
            if (r.loopCrossfadeSamples > 0 && r.loopMode >= MultisampleLoopMode::LoopContinuous)
                os << "loop_crossfade=" << r.loopCrossfadeSamples << "\n";
            if (r.offset > 0) os << "offset=" << r.offset << "\n";
            if (r.end > 0) os << "end=" << r.end << "\n";
            if (std::abs(r.tuneCents) > 0.001f) os << "tune=" << r.tuneCents << "\n";
            if (r.transpose != 0) os << "transpose=" << r.transpose << "\n";
            if (std::abs(r.volumeDb) > 0.001f) os << "volume=" << r.volumeDb << "\n";
            if (std::abs(r.pan) > 0.001f) os << "pan=" << r.pan << "\n";
            if (r.outputBus > 0) os << "output=" << r.outputBus << "\n";
            os << "ampeg_attack=" << r.ahdsr.attackSec
               << " ampeg_decay=" << r.ahdsr.decaySec
               << " ampeg_sustain=" << (r.ahdsr.sustain * 100.0f)
               << " ampeg_release=" << r.ahdsr.releaseSec << "\n\n";
        }
        return os.str();
    }
};

} // namespace plugit::core::dsp
