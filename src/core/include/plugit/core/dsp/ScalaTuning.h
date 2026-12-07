#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace plugit::core::dsp {

struct ScalaTuningTable {
    std::string name{"12-TET Standard"};
    std::vector<double> ratioSemitones{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    double periodSemitones = 12.0;

    [[nodiscard]] double midiToSemitones(double midiNote, int rootNote = 69, double rootHz = 440.0) const noexcept
    {
        const size_t degCount = std::max<size_t>(1, ratioSemitones.size());
        const double rel = midiNote - static_cast<double>(rootNote);
        const double oct = std::floor(rel / static_cast<double>(degCount));
        const double rem = rel - oct * static_cast<double>(degCount);
        const size_t idx = static_cast<size_t>(std::clamp(static_cast<int>(std::round(rem)), 0, static_cast<int>(degCount) - 1));
        const double st = oct * periodSemitones + ratioSemitones[idx];
        const double refMidi = 69.0 + 12.0 * std::log2(std::max(20.0, rootHz) / 440.0);
        return (refMidi + st - 60.0) / 12.0; // 1V/Oct relative to C4=60
    }

    [[nodiscard]] double quantizePitchCv(double inCv, int rootMidi = 60) const noexcept
    {
        const size_t degCount = std::max<size_t>(1, ratioSemitones.size());
        const double rootCv = static_cast<double>(rootMidi - 60) / 12.0;
        const double relSt = (inCv - rootCv) * 12.0;
        const double oct = std::floor(relSt / periodSemitones);
        const double withinPeriod = relSt - oct * periodSemitones;

        double bestSt = ratioSemitones[0];
        double bestDist = 1.0e9;
        for (size_t i = 0; i < degCount; ++i) {
            const double d = std::abs(withinPeriod - ratioSemitones[i]);
            if (d < bestDist) { bestDist = d; bestSt = ratioSemitones[i]; }
        }
        if (std::abs(withinPeriod - periodSemitones) < bestDist)
            bestSt = periodSemitones;
        return rootCv + (oct * periodSemitones + bestSt) / 12.0;
    }

    [[nodiscard]] static ScalaTuningTable parseScl(std::string_view sclText)
    {
        ScalaTuningTable t;
        t.ratioSemitones.clear();
        t.ratioSemitones.push_back(0.0);

        std::istringstream is{std::string(sclText)};
        std::string line;
        int stage = 0; // 0=desc, 1=count, 2=entries
        int expectedCount = 0;

        while (std::getline(is, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
            size_t first = line.find_first_not_of(" \t");
            if (first == std::string::npos || line[first] == '!') continue;
            std::string trimmed = line.substr(first);

            if (stage == 0) {
                t.name = trimmed;
                stage = 1;
            } else if (stage == 1) {
                expectedCount = std::max(1, std::atoi(trimmed.c_str()));
                stage = 2;
            } else {
                const size_t slash = trimmed.find('/');
                const size_t dot = trimmed.find('.');
                double st = 0.0;
                if (slash != std::string::npos) {
                    const double num = std::atof(trimmed.substr(0, slash).c_str());
                    const double den = std::max(1.0e-6, std::atof(trimmed.substr(slash + 1).c_str()));
                    st = 12.0 * std::log2(std::max(1.0e-6, num / den));
                } else if (dot != std::string::npos) {
                    st = std::atof(trimmed.c_str()) / 100.0; // cents -> semitones
                } else {
                    const double ratio = std::max(1.0e-6, std::atof(trimmed.c_str()));
                    st = 12.0 * std::log2(ratio);
                }
                if (static_cast<int>(t.ratioSemitones.size()) < expectedCount) {
                    t.ratioSemitones.push_back(st);
                } else {
                    t.periodSemitones = std::max(0.1, st);
                    break;
                }
            }
        }
        if (t.ratioSemitones.empty()) t.ratioSemitones.push_back(0.0);
        return t;
    }

    [[nodiscard]] static const std::array<ScalaTuningTable, 6>& factoryScales()
    {
        static const std::array<ScalaTuningTable, 6> kScales = {{
            {"12-TET Equal", {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}, 12.0},
            {"5-Limit Just Intonation", {0.0, 1.1173, 2.0391, 3.1564, 3.8631, 4.9804, 5.9022, 7.0196, 8.1369, 8.8436, 9.9609, 10.8827}, 12.0},
            {"Pythagorean 12", {0.0, 0.9022, 2.0391, 2.9413, 4.0782, 4.9804, 6.1173, 7.0196, 7.9218, 9.0587, 9.9609, 11.0978}, 12.0},
            {"19-EDO Microtonal", {0, 0.6316, 1.2632, 1.8947, 2.5263, 3.1579, 3.7895, 4.4211, 5.0526, 5.6842, 6.3158, 6.9474, 7.5789, 8.2105, 8.8421, 9.4737, 10.1053, 10.7368, 11.3684}, 12.0},
            {"Bohlen-Pierce Tritave", {0.0, 1.463, 2.926, 4.389, 5.852, 7.315, 8.778, 10.241, 11.704, 13.167, 14.630, 16.093, 17.556}, 19.0196},
            {"Slendro 5-Tone", {0.0, 2.4, 4.8, 7.2, 9.6}, 12.0},
        }};
        return kScales;
    }
};

} // namespace plugit::core::dsp
