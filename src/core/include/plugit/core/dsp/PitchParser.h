#pragma once
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace plugit::core::dsp {

/**
 * @brief Parses frequency inputs supporting numeric values, k/Hz suffixes ("1.2k", "440hz"),
 *        and scientific pitch names ("C3", "C#5", "Eb2", "A4 +12c") cleanly without heap allocation.
 * @param raw         Trimmed text typed by user into a frequency control.
 * @param middleC4    False (default MNodes/Plugit convention): C3 = MIDI 60 (261.6256 Hz).
 *                    True (Scientific ISO): C4 = MIDI 60 (261.6256 Hz).
 */
[[nodiscard]] inline std::optional<double> parseFrequencyOrNoteHz(
    std::string_view raw, bool middleC4 = false) noexcept
{
    while (!raw.empty() && std::isspace(static_cast<unsigned char>(raw.front())))
        raw.remove_prefix(1);
    while (!raw.empty() && std::isspace(static_cast<unsigned char>(raw.back())))
        raw.remove_suffix(1);
    if (raw.empty())
        return std::nullopt;

    const char head = static_cast<char>(std::toupper(static_cast<unsigned char>(raw.front())));
    int basePc = -1;
    switch (head) {
    case 'C': basePc = 0; break;
    case 'D': basePc = 2; break;
    case 'E': basePc = 4; break;
    case 'F': basePc = 5; break;
    case 'G': basePc = 7; break;
    case 'A': basePc = 9; break;
    case 'B': basePc = 11; break;
    default: break;
    }

    if (basePc >= 0 && raw.size() >= 2) {
        size_t pos = 1;
        int accidental = 0;
        if (pos < raw.size()) {
            if (raw[pos] == '#') { accidental = 1; ++pos; }
            else if (raw[pos] == 'b' || raw[pos] == 'B') { accidental = -1; ++pos; }
        }
        if (pos < raw.size() && (raw[pos] == '-' || std::isdigit(static_cast<unsigned char>(raw[pos])))) {
            int sign = 1;
            if (raw[pos] == '-') { sign = -1; ++pos; }
            if (pos < raw.size() && std::isdigit(static_cast<unsigned char>(raw[pos]))) {
                int octave = 0;
                while (pos < raw.size() && std::isdigit(static_cast<unsigned char>(raw[pos]))) {
                    octave = octave * 10 + (raw[pos] - '0');
                    ++pos;
                }
                octave *= sign;

                double cents = 0.0;
                while (pos < raw.size() && std::isspace(static_cast<unsigned char>(raw[pos])))
                    ++pos;
                if (pos < raw.size() && (raw[pos] == '+' || raw[pos] == '-')) {
                    char buf[32]{};
                    const size_t copyLen = std::min(raw.size() - pos, size_t{31});
                    for (size_t i = 0; i < copyLen; ++i)
                        buf[i] = raw[pos + i];
                    char* endPtr = nullptr;
                    cents = std::strtod(buf, &endPtr);
                }

                // MIDI 60 (261.6256 Hz): C3 if middleC4 == false (octave + 2), C4 if middleC4 == true (octave + 1)
                const int midiOctOffset = middleC4 ? 1 : 2;
                const double midiNote = static_cast<double>((octave + midiOctOffset) * 12 + basePc + accidental) + (cents / 100.0);
                return 440.0 * std::pow(2.0, (midiNote - 69.0) / 12.0);
            }
        }
    }

    // Numeric fallback supporting optional "k"/"khz"/"hz" suffixes
    double mult = 1.0;
    while (!raw.empty() && std::isalpha(static_cast<unsigned char>(raw.back()))) {
        const char ch = static_cast<char>(std::tolower(static_cast<unsigned char>(raw.back())));
        if (ch == 'k')
            mult = 1000.0;
        raw.remove_suffix(1);
    }
    while (!raw.empty() && std::isspace(static_cast<unsigned char>(raw.back())))
        raw.remove_suffix(1);
    if (raw.empty())
        return std::nullopt;

    char numBuf[48]{};
    const size_t n = std::min(raw.size(), size_t{47});
    for (size_t i = 0; i < n; ++i)
        numBuf[i] = raw[i];
    char* endPtr = nullptr;
    const double val = std::strtod(numBuf, &endPtr);
    if (endPtr == numBuf || !std::isfinite(val))
        return std::nullopt;
    return val * mult;
}

/**
 * @brief Case-insensitive & whitespace-stripped option matching for Choice pins (Phase 5.13).
 */
[[nodiscard]] inline std::optional<int> matchOptionLabel(
    std::string_view input, std::span<const std::string_view> options) noexcept
{
    auto normEq = [](std::string_view a, std::string_view b) noexcept {
        size_t ia = 0, ib = 0;
        while (true) {
            while (ia < a.size() && (std::isspace(static_cast<unsigned char>(a[ia])) || a[ia] == '_' || a[ia] == '-'))
                ++ia;
            while (ib < b.size() && (std::isspace(static_cast<unsigned char>(b[ib])) || b[ib] == '_' || b[ib] == '-'))
                ++ib;
            if (ia == a.size() || ib == b.size())
                return ia == a.size() && ib == b.size();
            if (std::tolower(static_cast<unsigned char>(a[ia])) != std::tolower(static_cast<unsigned char>(b[ib])))
                return false;
            ++ia;
            ++ib;
        }
    };
    for (size_t i = 0; i < options.size(); ++i) {
        if (normEq(input, options[i]))
            return static_cast<int>(i);
    }
    return std::nullopt;
}

} // namespace plugit::core::dsp
