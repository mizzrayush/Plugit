#pragma once
#include "plugit/core/NodeProcessor.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>

namespace plugit::runtime {

struct ParamFormatSpec {
    float minValue = 0.0f;
    float maxValue = 1.0f;
    float defaultValue = 0.5f;
    float skew = 1.0f;
    const char* unit = "";
    float step = 0.0f;
    const char* choiceLabels = "";
};

[[nodiscard]] inline float plainFromNormalized(const ParamFormatSpec& spec, float norm) noexcept
{
    const float clamped = std::clamp(norm, 0.0f, 1.0f);
    const float safeSkew = std::max(0.05f, spec.skew);
    const float prop = std::pow(clamped, 1.0f / safeSkew);
    float val = spec.minValue + (spec.maxValue - spec.minValue) * prop;
    if (spec.step > 0.0f) {
        val = spec.minValue + std::round((val - spec.minValue) / spec.step) * spec.step;
        val = std::clamp(val, spec.minValue, spec.maxValue);
    }
    return val;
}

[[nodiscard]] inline float normalizedFromPlain(const ParamFormatSpec& spec, float plain) noexcept
{
    const float span = std::max(1.0e-6f, spec.maxValue - spec.minValue);
    const float prop = std::clamp((plain - spec.minValue) / span, 0.0f, 1.0f);
    const float safeSkew = std::max(0.05f, spec.skew);
    return std::clamp(std::pow(prop, safeSkew), 0.0f, 1.0f);
}

namespace detail {

[[nodiscard]] inline std::string toLowerAscii(std::string_view sv)
{
    std::string out;
    out.reserve(sv.size());
    for (unsigned char c : sv)
        out.push_back(static_cast<char>(std::tolower(c)));
    return out;
}

[[nodiscard]] inline std::string_view trimView(std::string_view sv) noexcept
{
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front())))
        sv.remove_prefix(1);
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back())))
        sv.remove_suffix(1);
    return sv;
}

[[nodiscard]] inline std::string extractChoiceAt(std::string_view labels, int index)
{
    if (labels.empty() || index < 0)
        return {};
    int cur = 0;
    size_t pos = 0;
    while (pos <= labels.size()) {
        size_t bar = labels.find('|', pos);
        if (bar == std::string_view::npos)
            bar = labels.size();
        if (cur == index)
            return std::string(labels.substr(pos, bar - pos));
        if (bar == labels.size())
            break;
        pos = bar + 1;
        ++cur;
    }
    return {};
}

} // namespace detail

[[nodiscard]] inline std::string formatParameterValue(const ParamFormatSpec& spec, float plainValue)
{
    if (spec.choiceLabels != nullptr && spec.choiceLabels[0] != '\0') {
        const int idx = static_cast<int>(std::round(plainValue));
        const auto lbl = detail::extractChoiceAt(spec.choiceLabels, idx);
        if (!lbl.empty())
            return lbl;
    }

    const std::string_view unitSv = (spec.unit != nullptr) ? detail::trimView(spec.unit) : std::string_view{};
    const std::string unitLow = detail::toLowerAscii(unitSv);

    char buf[64]{};
    if (unitLow == "hz") {
        if (std::abs(plainValue) >= 1000.0f) {
            std::snprintf(buf, sizeof(buf), "%.2f kHz", static_cast<double>(plainValue / 1000.0f));
        } else if (std::abs(plainValue) >= 100.0f) {
            std::snprintf(buf, sizeof(buf), "%.1f Hz", static_cast<double>(plainValue));
        } else {
            std::snprintf(buf, sizeof(buf), "%.2f Hz", static_cast<double>(plainValue));
        }
        return std::string(buf);
    }
    if (unitLow == "khz") {
        std::snprintf(buf, sizeof(buf), "%.2f kHz", static_cast<double>(plainValue));
        return std::string(buf);
    }
    if (unitLow == "db") {
        std::snprintf(buf, sizeof(buf), "%.1f dB", static_cast<double>(plainValue));
        return std::string(buf);
    }
    if (unitLow == "ms") {
        if (std::abs(plainValue) >= 1000.0f)
            std::snprintf(buf, sizeof(buf), "%.2f s", static_cast<double>(plainValue / 1000.0f));
        else
            std::snprintf(buf, sizeof(buf), "%.1f ms", static_cast<double>(plainValue));
        return std::string(buf);
    }
    if (unitLow == "s" || unitLow == "sec") {
        if (std::abs(plainValue) > 0.0f && std::abs(plainValue) < 0.1f)
            std::snprintf(buf, sizeof(buf), "%.1f ms", static_cast<double>(plainValue * 1000.0f));
        else
            std::snprintf(buf, sizeof(buf), "%.2f s", static_cast<double>(plainValue));
        return std::string(buf);
    }
    if (unitLow == "%") {
        std::snprintf(buf, sizeof(buf), "%.1f%%", static_cast<double>(plainValue));
        return std::string(buf);
    }
    if (unitLow == "st" || unitLow == "semi" || unitLow == "semitones") {
        std::snprintf(buf, sizeof(buf), "%+.1f st", static_cast<double>(plainValue));
        return std::string(buf);
    }
    if (unitLow == "ct" || unitLow == "cents") {
        std::snprintf(buf, sizeof(buf), "%+.0f ct", static_cast<double>(plainValue));
        return std::string(buf);
    }

    if (spec.step >= 1.0f && std::abs(spec.step - std::round(spec.step)) < 1.0e-4f) {
        if (unitSv.empty())
            std::snprintf(buf, sizeof(buf), "%d", static_cast<int>(std::round(plainValue)));
        else
            std::snprintf(buf, sizeof(buf), "%d %.*s",
                          static_cast<int>(std::round(plainValue)),
                          static_cast<int>(unitSv.size()), unitSv.data());
    } else {
        if (unitSv.empty())
            std::snprintf(buf, sizeof(buf), "%.2f", static_cast<double>(plainValue));
        else
            std::snprintf(buf, sizeof(buf), "%.2f %.*s",
                          static_cast<double>(plainValue),
                          static_cast<int>(unitSv.size()), unitSv.data());
    }
    return std::string(buf);
}

[[nodiscard]] inline bool parseParameterValue(const ParamFormatSpec& spec, std::string_view text, float& outPlain)
{
    const auto trimmed = detail::trimView(text);
    if (trimmed.empty())
        return false;

    if (spec.choiceLabels != nullptr && spec.choiceLabels[0] != '\0') {
        const int idx = core::resolveChoiceOptionIndex(spec.choiceLabels, trimmed);
        if (idx >= 0) {
            outPlain = std::clamp(static_cast<float>(idx), spec.minValue, spec.maxValue);
            return true;
        }
    }

    const std::string copy(trimmed);
    char* endPtr = nullptr;
    const double parsed = std::strtod(copy.c_str(), &endPtr);
    if (endPtr == copy.c_str() || !std::isfinite(parsed))
        return false;

    const std::string suffix = detail::toLowerAscii(detail::trimView(std::string_view(endPtr)));
    const std::string specUnit = detail::toLowerAscii(
        (spec.unit != nullptr) ? detail::trimView(spec.unit) : std::string_view{});

    double val = parsed;
    if (suffix == "khz") {
        if (specUnit == "khz") {
            // already in kHz
        } else {
            val *= 1000.0;
        }
    } else if (suffix == "hz") {
        if (specUnit == "khz")
            val *= 0.001;
    } else if (suffix == "ms") {
        if (specUnit == "s" || specUnit == "sec")
            val *= 0.001;
    } else if (suffix == "s" || suffix == "sec") {
        if (specUnit == "ms")
            val *= 1000.0;
    } else if (suffix == "%") {
        if (specUnit != "%" && spec.maxValue <= 1.0f && spec.minValue >= 0.0f)
            val *= 0.01;
    }

    const float lo = spec.minValue;
    const float hi = (spec.maxValue > spec.minValue) ? spec.maxValue : (spec.minValue + 1.0f);
    float f = std::clamp(static_cast<float>(val), lo, hi);
    if (spec.step > 0.0f) {
        f = lo + std::round((f - lo) / spec.step) * spec.step;
        f = std::clamp(f, lo, hi);
    }
    outPlain = f;
    return true;
}

} // namespace plugit::runtime
