#include "plugit/model/StyleProfile.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace plugit::model {

namespace {

std::string toLowerTrim(std::string_view s)
{
    size_t a = 0;
    size_t b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    std::string out;
    out.reserve(b - a);
    for (size_t i = a; i < b; ++i)
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(s[i]))));
    return out;
}

std::string trimStr(std::string_view s)
{
    size_t a = 0;
    size_t b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return std::string(s.substr(a, b - a));
}

struct RgbFloat {
    float r = 0.0f, g = 0.0f, b = 0.0f;
};

RgbFloat argbToRgb(uint32_t c) noexcept
{
    return {
        static_cast<float>((c >> 16) & 0xFFu) / 255.0f,
        static_cast<float>((c >> 8) & 0xFFu) / 255.0f,
        static_cast<float>(c & 0xFFu) / 255.0f
    };
}

uint32_t rgbToArgb(float r, float g, float b, uint8_t a = 0xFFu) noexcept
{
    const auto cr = static_cast<uint32_t>(std::clamp(std::round(r * 255.0f), 0.0f, 255.0f));
    const auto cg = static_cast<uint32_t>(std::clamp(std::round(g * 255.0f), 0.0f, 255.0f));
    const auto cb = static_cast<uint32_t>(std::clamp(std::round(b * 255.0f), 0.0f, 255.0f));
    return (static_cast<uint32_t>(a) << 24) | (cr << 16) | (cg << 8) | cb;
}

float luminance(uint32_t c) noexcept
{
    const auto rgb = argbToRgb(c);
    return 0.2126f * rgb.r + 0.7152f * rgb.g + 0.0722f * rgb.b;
}

uint32_t lerpArgb(uint32_t a, uint32_t b, float t) noexcept
{
    const auto ra = argbToRgb(a);
    const auto rb = argbToRgb(b);
    return rgbToArgb(ra.r + (rb.r - ra.r) * t,
                     ra.g + (rb.g - ra.g) * t,
                     ra.b + (rb.b - ra.b) * t);
}

bool isValidHeaderKey(std::string_view keyLower) noexcept
{
    return keyLower == "background" || keyLower == "plates" || keyLower == "plate"
        || keyLower == "text" || keyLower == "secondary" || keyLower == "light"
        || keyLower == "accent" || keyLower == "knobs" || keyLower == "knob"
        || keyLower == "meters" || keyLower == "meter" || keyLower == "wood" || keyLower == "cheeks"
        || keyLower == "border" || keyLower == "borders" || keyLower == "font"
        || keyLower == "look";
}

std::string stripInlineHashComment(std::string_view val)
{
    const std::string trimmed = trimStr(val);
    for (size_t i = 0; i < trimmed.size(); ++i) {
        if (trimmed[i] == '#' && i > 0 && std::isspace(static_cast<unsigned char>(trimmed[i - 1]))) {
            const char next = (i + 1 < trimmed.size()) ? trimmed[i + 1] : '\0';
            if (!std::isxdigit(static_cast<unsigned char>(next)))
                return trimStr(std::string_view(trimmed).substr(0, i));
        }
    }
    return trimmed;
}

void parseProseRules(StyleProfile& p)
{
    const std::string lc = toLowerTrim(p.rulesText);
    if (lc.empty())
        return;

    auto has = [&](std::initializer_list<const char*> kws) {
        for (const char* k : kws) {
            if (lc.find(k) != std::string::npos) return true;
        }
        return false;
    };

    if (has({"wood cheeks", "wooden cheeks", "walnut cheeks", "side cheeks", "wood side"}))
        p.hasWoodCheeks = true;
    if (has({"needle", "vu meter", "backlit meter", "analog meter"}))
        p.meterStyle = "needle_vu";
    if (has({"brushed_cap", "brushed cap", "brushed aluminum", "brushed metal", "knurled"}) && p.knobStyle == "standard")
        p.knobStyle = "brushed_cap";
    if (has({"no badge", "no badges", "no section badge", "without badge"}))
        p.noSectionBadges = true;
    if (has({"one accent", "single accent", "only one accent", "monochrome accent"}))
        p.singleAccentOnly = true;
    if (has({"capital", "uppercase", "all caps", "all-caps"}))
        p.uppercaseLabels = true;
    if (has({"short label", "short control label", "concise label"}))
        p.preferShortLabels = true;
    if (has({"limiter", "safety limiter", "soft clip"}))
        p.preferLimiter = true;

    for (std::string_view kw : {"at most ", "max "}) {
        const size_t pos = lc.find(kw);
        if (pos != std::string::npos) {
            size_t i = pos + kw.size();
            while (i < lc.size() && lc[i] == ' ') ++i;
            if (i < lc.size() && std::isdigit(static_cast<unsigned char>(lc[i]))) {
                int v = 0;
                while (i < lc.size() && std::isdigit(static_cast<unsigned char>(lc[i]))) {
                    v = v * 10 + (lc[i] - '0');
                    ++i;
                }
                if (v >= 2 && v <= 16) {
                    p.maxKnobsPerSection = v;
                    break;
                }
            }
        }
    }
}

} // namespace

std::string StyleProfileParser::stripHtmlComments(std::string_view text)
{
    std::string out;
    out.reserve(text.size());
    size_t i = 0;
    while (i < text.size()) {
        if (i + 3 < text.size() && text.substr(i, 4) == "<!--") {
            const size_t end = text.find("-->", i + 4);
            if (end == std::string_view::npos)
                break;
            i = end + 3;
            continue;
        }
        out.push_back(text[i++]);
    }
    return out;
}

bool StyleProfileParser::tryParseColorHexOrName(std::string_view token, uint32_t& outArgb) noexcept
{
    std::string t = toLowerTrim(token);
    if (t.empty())
        return false;

    static const std::unordered_map<std::string, uint32_t> kNamedColors = {
        {"obsidian", 0xff090e14u}, {"black", 0xff0a0c10u}, {"charcoal", 0xff181c24u},
        {"slate", 0xff1e293bu},    {"navy", 0xff0f1e36u},  {"midnight", 0xff0c1424u},
        {"emerald", 0xff10b981u},  {"mint", 0xff6ee7b7u},  {"cyan", 0xff22d3eeu},
        {"teal", 0xff14b8a6u},     {"cobalt", 0xff2563ebu},{"blue", 0xff38bdf8u},
        {"amber", 0xfff59e0bu},    {"gold", 0xffd8b65au},  {"orange", 0xfffb923cu},
        {"rose", 0xfff43f5eu},     {"crimson", 0xffdc2626u},{"violet", 0xffa78bfau},
        {"purple", 0xff8b5cf6u},   {"cream", 0xfff5efe6u}, {"ivory", 0xfffdfbf7u},
        {"white", 0xfff8fafcu},    {"silver", 0xffcbd5e1u},{"aluminum", 0xffdce3edu},
        {"walnut", 0xff291d14u},   {"oak", 0xff463222u},   {"bronze", 0xffb45309u}
    };
    if (const auto it = kNamedColors.find(t); it != kNamedColors.end()) {
        outArgb = it->second;
        return true;
    }

    if (t[0] == '#')
        t.erase(t.begin());
    else if (t.rfind("0x", 0) == 0)
        t.erase(0, 2);
    else
        return false;

    if (t.size() != 3 && t.size() != 6 && t.size() != 8)
        return false;
    for (char c : t) {
        if (!std::isxdigit(static_cast<unsigned char>(c)))
            return false;
    }

    auto hexByte = [](char hi, char lo) -> uint32_t {
        auto val = [](char ch) -> uint32_t {
            if (ch >= '0' && ch <= '9') return static_cast<uint32_t>(ch - '0');
            return static_cast<uint32_t>(10 + (ch - 'a'));
        };
        return (val(hi) << 4) | val(lo);
    };

    if (t.size() == 3) {
        const uint32_t r = hexByte(t[0], t[0]);
        const uint32_t g = hexByte(t[1], t[1]);
        const uint32_t b = hexByte(t[2], t[2]);
        outArgb = 0xff000000u | (r << 16) | (g << 8) | b;
        return true;
    }
    if (t.size() == 6) {
        const uint32_t r = hexByte(t[0], t[1]);
        const uint32_t g = hexByte(t[2], t[3]);
        const uint32_t b = hexByte(t[4], t[5]);
        outArgb = 0xff000000u | (r << 16) | (g << 8) | b;
        return true;
    }
    const uint32_t a = hexByte(t[0], t[1]);
    const uint32_t r = hexByte(t[2], t[3]);
    const uint32_t g = hexByte(t[4], t[5]);
    const uint32_t b = hexByte(t[6], t[7]);
    outArgb = (a << 24) | (r << 16) | (g << 8) | b;
    return true;
}

void StyleProfileParser::deriveHarmoniousColors(StyleProfile& p) noexcept
{
    const float bgLum = luminance(p.backgroundColor);
    const bool isLightBg = (bgLum > 0.52f);

    if (!p.hasExplicitLight && !p.hasExplicitKnobs && isLightBg) {
        p.lightColor = 0xff0284c7u;
        p.knobsColor = 0xff0284c7u;
    }
    if (!p.hasExplicitPlates) {
        p.platesColor = isLightBg
            ? lerpArgb(p.backgroundColor, 0xffffffffu, 0.45f)
            : lerpArgb(p.backgroundColor, 0xff2a3646u, 0.28f);
    }
    if (!p.hasExplicitText) {
        p.textColor = isLightBg ? 0xff0f172au : 0xffe6edf3u;
    }
    p.secondaryTextColor = lerpArgb(p.platesColor, p.textColor, isLightBg ? 0.68f : 0.62f);
    p.bordersColor = lerpArgb(p.platesColor, p.lightColor, isLightBg ? 0.24f : 0.30f);
    if (!p.hasExplicitKnobs) {
        p.knobsColor = p.hasExplicitLight ? p.lightColor : (isLightBg ? 0xff0369a1u : 0xff38bdf8u);
    }
    if (!p.hasExplicitLight && p.hasExplicitKnobs) {
        p.lightColor = p.knobsColor;
    }
    if (!p.hasExplicitLook || p.lookMode.empty()) {
        p.lookMode = isLightBg ? "Day" : "Night";
    }
}

StyleProfile StyleProfileParser::parseStyleMarkdown(
    std::string_view markdown,
    std::filesystem::path sourceFolder)
{
    StyleProfile p;
    p.folderPath = std::move(sourceFolder);
    p.folderName = p.folderPath.empty() ? "Custom Style" : p.folderPath.filename().string();
    p.styleFileFound = true;
    p.folderExists = true;

    const std::string clean = stripHtmlComments(markdown);
    std::istringstream iss(clean);
    std::string line;
    std::ostringstream prose;
    bool headerEnded = false;
    bool sawFirstNonEmpty = false;
    size_t lineNo = 0;

    while (std::getline(iss, line)) {
        ++lineNo;
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        const std::string trimmed = trimStr(line);

        if (!sawFirstNonEmpty && trimmed.empty())
            continue;
        if (!sawFirstNonEmpty) {
            sawFirstNonEmpty = true;
            if (trimmed == "---" || trimmed == "+++") {
                p.warnings.push_back("YAML '---' frontmatter fence detected on line 1; use plain header-first 'key: value' lines without fences.");
                headerEnded = true;
                continue;
            }
        }

        if (!headerEnded) {
            if (trimmed.empty()) {
                headerEnded = true;
                continue;
            }
            const size_t colon = trimmed.find(':');
            if (!trimmed.empty() && trimmed[0] != '#' && colon != std::string::npos && colon > 0 && colon < 32) {
                const std::string key = toLowerTrim(std::string_view(trimmed).substr(0, colon));
                const std::string val = stripInlineHashComment(std::string_view(trimmed).substr(colon + 1));
                if (isValidHeaderKey(key)) {
                    uint32_t colArgb = 0;
                    if (key == "background") {
                        if (tryParseColorHexOrName(val, colArgb)) {
                            p.backgroundColor = colArgb;
                            p.hasExplicitBackground = true;
                        }
                    } else if (key == "plates" || key == "plate") {
                        if (tryParseColorHexOrName(val, colArgb)) {
                            p.platesColor = colArgb;
                            p.hasExplicitPlates = true;
                        }
                    } else if (key == "text") {
                        if (tryParseColorHexOrName(val, colArgb)) {
                            p.textColor = colArgb;
                            p.hasExplicitText = true;
                        }
                    } else if (key == "secondary") {
                        if (tryParseColorHexOrName(val, colArgb))
                            p.secondaryTextColor = colArgb;
                    } else if (key == "light" || key == "accent") {
                        if (tryParseColorHexOrName(val, colArgb)) {
                            p.lightColor = colArgb;
                            p.hasExplicitLight = true;
                        }
                    } else if (key == "knobs" || key == "knob") {
                        std::istringstream kss(val);
                        std::string tok;
                        while (kss >> tok) {
                            const std::string tokL = toLowerTrim(tok);
                            if (tokL == "brushed_cap" || tokL == "brushed" || tokL == "minimal"
                                || tokL == "hardware_dial" || tokL == "hardware" || tokL == "standard") {
                                p.knobStyle = (tokL == "brushed") ? "brushed_cap"
                                    : (tokL == "hardware" ? "hardware_dial" : tokL);
                            } else if (tryParseColorHexOrName(tok, colArgb)) {
                                p.knobsColor = colArgb;
                                p.hasExplicitKnobs = true;
                            }
                        }
                    } else if (key == "meters" || key == "meter") {
                        const std::string ml = toLowerTrim(val);
                        if (ml == "needle_vu" || ml == "needle" || ml == "vu") p.meterStyle = "needle_vu";
                        else if (ml == "seg_led" || ml == "led") p.meterStyle = "seg_led";
                        else if (ml == "bar") p.meterStyle = "bar";
                    } else if (key == "wood" || key == "cheeks") {
                        const std::string wl = toLowerTrim(val);
                        p.hasWoodCheeks = (wl == "true" || wl == "yes" || wl == "on" || wl == "walnut" || wl == "1");
                    } else if (key == "border" || key == "borders") {
                        if (tryParseColorHexOrName(val, colArgb))
                            p.bordersColor = colArgb;
                    } else if (key == "font" && !val.empty()) {
                        p.fontName = val;
                    } else if (key == "look" && !val.empty()) {
                        p.hasExplicitLook = true;
                        const std::string ll = toLowerTrim(val);
                        if (ll == "software" || ll == "vector" || ll == "hardware") {
                            p.lookMode = ll;
                            if (ll == "hardware" && p.knobStyle == "standard")
                                p.knobStyle = "hardware_dial";
                        } else if (ll == "night") p.lookMode = "Night";
                        else if (ll == "day") p.lookMode = "Day";
                        else if (ll == "flat") p.lookMode = "Flat";
                        else if (ll == "warm") p.lookMode = "Warm";
                        else if (ll == "glass") p.lookMode = "Glass";
                        else p.lookMode = val;
                    }
                    continue;
                }
            }
            // First non-key line ends header cleanly
            headerEnded = true;
        }

        if (headerEnded) {
            if (prose.tellp() > 0)
                prose << '\n';
            prose << line;
        }
    }

    std::string rules = trimStr(prose.str());
    if (rules.size() > StyleProfile::kMaxRulesChars) {
        rules.resize(StyleProfile::kMaxRulesChars);
        const size_t lastSpace = rules.find_last_of(" \n\t");
        if (lastSpace != std::string::npos && lastSpace > StyleProfile::kMaxRulesChars - 120)
            rules.resize(lastSpace);
        p.rulesTruncated = true;
        p.warnings.push_back("style.md prose rules exceeded 6,000 characters and were trimmed.");
    }
    p.rulesText = std::move(rules);

    parseProseRules(p);
    deriveHarmoniousColors(p);
    return p;
}

} // namespace plugit::model
