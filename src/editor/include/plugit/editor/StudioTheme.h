#pragma once
#include <juce_graphics/juce_graphics.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <random>
#include <string>
#include <vector>

namespace plugit::editor {

// 22 semantic Studio theme color indices matching MNodes Settings -> Appearance
enum class ThemeToken : size_t {
    Background = 0,
    MainAccent = 1,
    Chrome = 2,
    Surfaces = 3,
    Hover = 4,
    Borders = 5,
    InterfaceText = 6,
    SecondaryText = 7,
    TextOnAccent = 8,
    WireAudio = 9,
    WireMidi = 10,
    WireData = 11,
    WireCv = 12,
    WireObjects = 13,
    WireMaterial = 14,
    WireSurface = 15,
    GraphBackground = 16,
    Grid = 17,
    NodeBody = 18,
    SceneNodes = 19,
    FrontPanel = 20,
    PanelGrid = 21,
    Count = 22
};

class StudioTheme {
public:
    static constexpr size_t kTokenCount = static_cast<size_t>(ThemeToken::Count);
    static constexpr size_t kCustomSwatchCount = 14;

    static StudioTheme& instance()
    {
        static StudioTheme inst;
        return inst;
    }

    static constexpr std::array<const char*, kTokenCount> kTokenNames = {
        "Background", "Main / Accent", "Chrome", "Surfaces", "Hover", "Borders",
        "Interface Text", "Secondary Text", "Text on Accent", "Wire: Audio",
        "Wire: MIDI", "Wire: Data", "Wire: CV", "Wire: Objects", "Wire: Material",
        "Wire: Surface", "Graph Background", "Grid", "Node Body", "Scene Nodes",
        "Front Panel", "Panel Grid"
    };

    static constexpr const char* tokenName(size_t idx) noexcept
    {
        return idx < kTokenNames.size() ? kTokenNames[idx] : "Token";
    }

    static constexpr std::array<uint32_t, kTokenCount> factoryDefaults() noexcept
    {
        return {
            0xff060909u, // Background
            0xff22d3eeu, // Main / Accent
            0xff0c1219u, // Chrome
            0xff0e151du, // Surfaces
            0xff16212du, // Hover
            0xff293b4fu, // Borders
            0xffe6edf3u, // Interface Text
            0xff8b9bb0u, // Secondary Text
            0xff070b0eu, // Text on Accent
            0xffd8b65au, // Wire Audio
            0xffff4d6du, // Wire MIDI
            0xff5cb8ffu, // Wire Data
            0xff82dca0u, // Wire CV
            0xffa47bffu, // Wire Objects
            0xffff9147u, // Wire Material
            0xffed78bfu, // Wire Surface
            0xff090e13u, // Graph Background
            0xff1c2937u, // Grid
            0xff121b25u, // Node Body
            0xffa78bfau, // Scene Nodes
            0xff101516u, // Front Panel
            0xff22d3eeu  // Panel Grid
        };
    }

    static constexpr std::array<uint32_t, kCustomSwatchCount> factoryCustomSwatches() noexcept
    {
        return {
            0xff22d3eeu, 0xff0ea5e9u, 0xff10b981u, 0xfff59e0bu, 0xffef4444u, 0xffa78bfau, 0xfff472b6u,
            0xffd8b65au, 0xff82dca0u, 0xff5cb8ffu, 0xffff4d6du, 0xffff9147u, 0xffe6edf3u, 0xff121b25u
        };
    }

    void resetToFactory() noexcept
    {
        tokens_ = factoryDefaults();
        textContrast_ = 1.0f;
        fontScale_ = 1.0f;
        highContrast_ = false;
        ++revision_;
    }

    void apply(const std::array<uint32_t, kTokenCount>& colors, float textContrast) noexcept
    {
        tokens_ = colors;
        textContrast_ = std::clamp(textContrast, 0.0f, 1.0f);
        ++revision_;
    }

    void setFontScale(float scale) noexcept
    {
        fontScale_ = std::clamp(scale, 0.85f, 1.50f);
        ++revision_;
    }

    void setHighContrast(bool enabled) noexcept
    {
        highContrast_ = enabled;
        ++revision_;
    }

    [[nodiscard]] float fontScale() const noexcept { return fontScale_; }
    [[nodiscard]] bool highContrast() const noexcept { return highContrast_; }

    void setToken(ThemeToken tok, uint32_t argb) noexcept
    {
        tokens_[static_cast<size_t>(tok)] = argb;
        ++revision_;
    }

    void setTextContrast(float c) noexcept
    {
        textContrast_ = std::clamp(c, 0.0f, 1.0f);
        ++revision_;
    }

    [[nodiscard]] float textContrast() const noexcept { return textContrast_; }
    [[nodiscard]] uint64_t revision() const noexcept { return revision_; }
    [[nodiscard]] const std::array<uint32_t, kTokenCount>& rawTokens() const noexcept { return tokens_; }

    [[nodiscard]] uint32_t argb(ThemeToken tok) const noexcept
    {
        return tokens_[static_cast<size_t>(tok)];
    }

    [[nodiscard]] juce::Colour colour(ThemeToken tok) const noexcept
    {
        if (highContrast_) {
            switch (tok) {
            case ThemeToken::Background:      return juce::Colour(0xff000000u);
            case ThemeToken::MainAccent:      return juce::Colour(0xff38bdf8u);
            case ThemeToken::Chrome:          return juce::Colour(0xff05080cu);
            case ThemeToken::Surfaces:        return juce::Colour(0xff090e14u);
            case ThemeToken::Hover:           return juce::Colour(0xff172536u);
            case ThemeToken::Borders:         return juce::Colour(0xff94a3b8u);
            case ThemeToken::InterfaceText:   return juce::Colour(0xffffffffu);
            case ThemeToken::SecondaryText:   return juce::Colour(0xffe2e8f0u);
            case ThemeToken::TextOnAccent:    return juce::Colour(0xff000000u);
            case ThemeToken::NodeBody:        return juce::Colour(0xff0f1722u);
            case ThemeToken::GraphBackground: return juce::Colour(0xff020408u);
            case ThemeToken::Grid:            return juce::Colour(0xff334155u);
            case ThemeToken::FrontPanel:      return juce::Colour(0xff080d14u);
            case ThemeToken::PanelGrid:       return juce::Colour(0xff38bdf8u);
            default: break;
            }
        }
        if (tok == ThemeToken::SecondaryText) {
            const auto bg = juce::Colour(tokens_[static_cast<size_t>(ThemeToken::Surfaces)]);
            const auto pri = juce::Colour(tokens_[static_cast<size_t>(ThemeToken::InterfaceText)]);
            const auto sec = juce::Colour(tokens_[static_cast<size_t>(ThemeToken::SecondaryText)]);
            // textContrast 0 -> muted toward bg, 0.5 -> base secondary, 1.0 -> crisp high-contrast toward primary
            if (textContrast_ >= 0.5f)
                return sec.interpolatedWith(pri, (textContrast_ - 0.5f) * 0.8f);
            return bg.interpolatedWith(sec, 0.35f + textContrast_ * 1.3f);
        }
        if (tok == ThemeToken::InterfaceText) {
            const auto bg = juce::Colour(tokens_[static_cast<size_t>(ThemeToken::Surfaces)]);
            const auto pri = juce::Colour(tokens_[static_cast<size_t>(ThemeToken::InterfaceText)]);
            return bg.interpolatedWith(pri, 0.55f + 0.45f * textContrast_);
        }
        return juce::Colour(tokens_[static_cast<size_t>(tok)]);
    }

    // Harmonious procedural theme randomizer (keeps legibility & contrast intact)
    std::array<uint32_t, kTokenCount> generateHarmoniousRandom(uint32_t seed = 0) const
    {
        std::mt19937 rng(seed != 0 ? seed : std::random_device{}());
        std::uniform_real_distribution<float> hueDist(0.0f, 1.0f);
        std::uniform_real_distribution<float> satDist(0.58f, 0.88f);
        const float baseHue = hueDist(rng);
        const float accentHue = std::fmod(baseHue + 0.08f + hueDist(rng) * 0.45f, 1.0f);
        const float compHue = std::fmod(accentHue + 0.5f, 1.0f);
        const float accentSat = satDist(rng);

        auto t = factoryDefaults();
        t[static_cast<size_t>(ThemeToken::Background)] = juce::Colour::fromHSV(baseHue, 0.28f, 0.05f, 1.0f).getARGB();
        t[static_cast<size_t>(ThemeToken::MainAccent)] = juce::Colour::fromHSV(accentHue, accentSat, 0.94f, 1.0f).getARGB();
        t[static_cast<size_t>(ThemeToken::Chrome)] = juce::Colour::fromHSV(baseHue, 0.26f, 0.09f, 1.0f).getARGB();
        t[static_cast<size_t>(ThemeToken::Surfaces)] = juce::Colour::fromHSV(baseHue, 0.24f, 0.12f, 1.0f).getARGB();
        t[static_cast<size_t>(ThemeToken::Hover)] = juce::Colour::fromHSV(baseHue, 0.28f, 0.18f, 1.0f).getARGB();
        t[static_cast<size_t>(ThemeToken::Borders)] = juce::Colour::fromHSV(baseHue, 0.30f, 0.28f, 1.0f).getARGB();
        t[static_cast<size_t>(ThemeToken::InterfaceText)] = juce::Colour::fromHSV(baseHue, 0.08f, 0.94f, 1.0f).getARGB();
        t[static_cast<size_t>(ThemeToken::SecondaryText)] = juce::Colour::fromHSV(baseHue, 0.16f, 0.68f, 1.0f).getARGB();
        t[static_cast<size_t>(ThemeToken::TextOnAccent)] = 0xff070b0eu;
        t[static_cast<size_t>(ThemeToken::GraphBackground)] = juce::Colour::fromHSV(baseHue, 0.30f, 0.07f, 1.0f).getARGB();
        t[static_cast<size_t>(ThemeToken::Grid)] = juce::Colour::fromHSV(accentHue, 0.45f, 0.24f, 1.0f).getARGB();
        t[static_cast<size_t>(ThemeToken::NodeBody)] = juce::Colour::fromHSV(baseHue, 0.26f, 0.14f, 1.0f).getARGB();
        t[static_cast<size_t>(ThemeToken::SceneNodes)] = juce::Colour::fromHSV(compHue, 0.62f, 0.88f, 1.0f).getARGB();
        t[static_cast<size_t>(ThemeToken::FrontPanel)] = juce::Colour::fromHSV(baseHue, 0.22f, 0.10f, 1.0f).getARGB();
        t[static_cast<size_t>(ThemeToken::PanelGrid)] = juce::Colour::fromHSV(accentHue, 0.55f, 0.45f, 1.0f).getARGB();
        return t;
    }

    struct SkinPreset {
        const char* id;
        const char* name;
        std::array<uint32_t, kTokenCount> tokens;
        float textContrast;
    };

    static const std::vector<SkinPreset>& builtInSkins()
    {
        static const std::vector<SkinPreset> kSkins = []() {
            std::vector<SkinPreset> v;
            v.push_back({"midnight", "Plugit Midnight (Default)", factoryDefaults(), 1.0f});

            {
                auto t = factoryDefaults();
                t[0] = 0xff090b10u; t[1] = 0xff60a5fau; t[2] = 0xff0f131au; t[3] = 0xff141923u;
                t[4] = 0xff1e2636u; t[5] = 0xff2e3a52u; t[6] = 0xfff1f5f9u; t[7] = 0xff94a3b8u;
                t[16] = 0xff0b0e14u; t[17] = 0xff1e293bu; t[18] = 0xff161c28u; t[20] = 0xff111620u; t[21] = 0xff60a5fau;
                v.push_back({"obsidian", "MNodes Obsidian", t, 1.0f});
            }
            {
                auto t = factoryDefaults();
                t[0] = 0xffe6ebf2u; t[1] = 0xff0284c7u; t[2] = 0xffdce3edu; t[3] = 0xfff4f7fbu;
                t[4] = 0xffe2e8f0u; t[5] = 0xffcbd5e1u; t[6] = 0xff0f172au; t[7] = 0xff475569u;
                t[8] = 0xffffffffu; t[16] = 0xffedf2f7u; t[17] = 0xffcbd5e1u; t[18] = 0xffffffffu;
                t[19] = 0xff7c3aedu; t[20] = 0xffeef2f6u; t[21] = 0xff0284c7u;
                v.push_back({"nordic_frost", "Nordic Frost (Light)", t, 1.0f});
            }
            {
                auto t = factoryDefaults();
                t[0] = 0xff120c08u; t[1] = 0xfff59e0bu; t[2] = 0xff1a120cu; t[3] = 0xff221710u;
                t[4] = 0xff2e2016u; t[5] = 0xff473222u; t[6] = 0xfffef3c7u; t[7] = 0xffd6b38bu;
                t[16] = 0xff140e09u; t[17] = 0xff362518u; t[18] = 0xff261b13u; t[20] = 0xff1b130du; t[21] = 0xfff59e0bu;
                v.push_back({"analog_amber", "Analog Amber Studio", t, 0.95f});
            }
            {
                auto t = factoryDefaults();
                t[0] = 0xff050e0bu; t[1] = 0xff10b981u; t[2] = 0xff091712u; t[3] = 0xff0d2019u;
                t[4] = 0xff143026u; t[5] = 0xff1f4738u; t[6] = 0xffecfdf5u; t[7] = 0xff6ee7b7u;
                t[16] = 0xff07130fu; t[17] = 0xff18382cu; t[18] = 0xff10261eu; t[20] = 0xff0b1a15u; t[21] = 0xff10b981u;
                v.push_back({"cyber_emerald", "Cyber Emerald", t, 1.0f});
            }
            {
                auto t = factoryDefaults();
                t[0] = 0xff00212bu; t[1] = 0xff2aa198u; t[2] = 0xff042b36u; t[3] = 0xff073642u;
                t[4] = 0xff0f4352u; t[5] = 0xff215968u; t[6] = 0xfffdf6e3u; t[7] = 0xff93a1a1u;
                t[16] = 0xff002530u; t[17] = 0xff124452u; t[18] = 0xff0a3c49u; t[20] = 0xff052e39u; t[21] = 0xff2aa198u;
                v.push_back({"solarized_slate", "Solarized Slate", t, 0.92f});
            }
            {
                auto t = factoryDefaults();
                t[0] = 0xff110816u; t[1] = 0xfff43f5eu; t[2] = 0xff1a0d22u; t[3] = 0xff23122eu;
                t[4] = 0xff321b42u; t[5] = 0xff4c2963u; t[6] = 0xfffdf2f8u; t[7] = 0xffd8b4feu;
                t[16] = 0xff150b1cu; t[17] = 0xff391f4au; t[18] = 0xff281536u; t[20] = 0xff1d0f27u; t[21] = 0xfff43f5eu;
                v.push_back({"synthwave_rose", "Synthwave Rose", t, 1.0f});
            }
            return v;
        }();
        return kSkins;
    }

    [[nodiscard]] nlohmann::json toPluglookJson(const std::string& skinName = "Custom Skin") const
    {
        nlohmann::json tokMap = nlohmann::json::object();
        for (size_t i = 0; i < kTokenCount; ++i)
            tokMap[kTokenNames[i]] = juce::String::toHexString(static_cast<int>(tokens_[i])).paddedLeft('0', 8).toStdString();
        nlohmann::json arr = nlohmann::json::array();
        for (uint32_t c : tokens_) arr.push_back(c);
        return nlohmann::json{
            {"pluglookVersion", 1},
            {"name", skinName},
            {"textContrast", textContrast_},
            {"tokens", std::move(tokMap)},
            {"tokenArray", std::move(arr)}
        };
    }

    static bool parsePluglookJson(const nlohmann::json& j, std::array<uint32_t, kTokenCount>& outTokens, float& outContrast)
    {
        if (!j.is_object()) return false;
        outTokens = instance().rawTokens();
        outContrast = std::clamp(j.value("textContrast", instance().textContrast()), 0.2f, 1.0f);
        bool anyLoaded = false;
        if (j.contains("tokenArray") && j["tokenArray"].is_array() && j["tokenArray"].size() == kTokenCount) {
            for (size_t i = 0; i < kTokenCount; ++i)
                if (j["tokenArray"][i].is_number_unsigned() || j["tokenArray"][i].is_number_integer())
                    outTokens[i] = j["tokenArray"][i].get<uint32_t>();
            anyLoaded = true;
        }
        if (j.contains("tokens") && j["tokens"].is_object()) {
            const auto& tm = j["tokens"];
            for (size_t i = 0; i < kTokenCount; ++i) {
                if (!tm.contains(kTokenNames[i])) continue;
                const auto& v = tm[kTokenNames[i]];
                if (v.is_string()) {
                    auto hex = juce::String(v.get<std::string>()).trim().trimCharactersAtStart("#");
                    if (hex.length() == 6) hex = "ff" + hex;
                    if (hex.length() == 8) {
                        outTokens[i] = static_cast<uint32_t>(hex.getHexValue32());
                        anyLoaded = true;
                    }
                } else if (v.is_number_unsigned() || v.is_number_integer()) {
                    outTokens[i] = v.get<uint32_t>();
                    anyLoaded = true;
                }
            }
        }
        return anyLoaded;
    }

private:
    StudioTheme() : tokens_(factoryDefaults()) {}

    std::array<uint32_t, kTokenCount> tokens_;
    float textContrast_ = 1.0f;
    float fontScale_ = 1.0f;
    bool highContrast_ = false;
    uint64_t revision_ = 1;
};

} // namespace plugit::editor
