#include "plugit/model/LookLibraryStore.h"
#include "plugit/model/ShowcasePanelBuilder.h"
#include <algorithm>
#include <cctype>
#include <fstream>

namespace plugit::model {
namespace {

std::string sanitizeLookFilename(const std::string& name)
{
    std::string out;
    for (unsigned char c : name) {
        if (std::isalnum(c)) out.push_back(static_cast<char>(c));
        else if (c == ' ' || c == '-' || c == '_') out.push_back('_');
    }
    if (out.empty()) out = "CustomLook";
    return out;
}

nlohmann::json baseV2FromScene(const SceneModel& sc, std::string name, std::string category, std::string desc)
{
    return {
        {"format", "plugit.pluglook.v2"},
        {"pluglookVersion", 2},
        {"lookName", std::move(name)},
        {"lookCategory", std::move(category)},
        {"lookDescription", std::move(desc)},
        {"backgroundColor", sc.backgroundColor},
        {"accentColor", sc.accentColor},
        {"skin", skinPresetToStr(sc.skin)},
        {"shaderPresetId", sc.shaderPresetId},
        {"customFragmentShader", sc.customFragmentShader},
        {"gpuShaderEnabled", sc.gpuShaderEnabled},
        {"cableAlpha", sc.cableAlpha},
        {"fontName", sc.fontName},
        {"customFontName", sc.customFontName},
        {"customFontDataBase64", sc.customFontDataBase64},
        {"lookMode", sc.lookMode},
        {"layoutStyle", sc.layoutStyle},
        {"showSectionPlates", sc.showSectionPlates},
        {"borderRadiusPx", sc.borderRadiusPx},
        {"headerStyle", sc.headerStyle},
        {"borderOpacity", sc.borderOpacity},
        {"letterTracking", sc.letterTracking},
        {"knobStyle", sc.knobStyle},
        {"sliderStyle", sc.sliderStyle},
        {"toggleStyle", sc.toggleStyle},
        {"keyboardStyle", sc.keyboardStyle},
        {"meterStyle", sc.meterStyle},
        {"dockPosition", sc.dockPosition},
        {"dockSizePx", sc.dockSizePx},
        {"dockColor", sc.dockColor},
        {"plateColor", sc.plateColor},
        {"textColor", sc.textColor},
        {"knobsColor", sc.knobsColor},
        {"hasWoodCheeks", sc.hasWoodCheeks},
        {"noSectionBadges", sc.noSectionBadges},
        {"singleAccentOnly", sc.singleAccentOnly},
        {"uppercaseLabels", sc.uppercaseLabels},
    };
}

} // namespace

nlohmann::json LookLibraryStore::makeFactoryLookJson(const std::string& id)
{
    SceneModel sc;
    if (id == "aurora_silk") {
        sc.skin = SceneSkinPreset::GlassLight;
        sc.lookMode = "Glass";
        sc.layoutStyle = "frameless_shader";
        sc.showSectionPlates = false;
        sc.borderRadiusPx = 16.0f;
        sc.headerStyle = "minimal_pill";
        sc.borderOpacity = 0.14f;
        sc.letterTracking = 0.16f;
        sc.fontName = "PlugitDisplay";
        sc.shaderPresetId = "aurora_ribbons";
        sc.gpuShaderEnabled = true;
        sc.backgroundColor = 0xffe4d8f2u;
        sc.accentColor = 0xffb388ebu;
        sc.knobsColor = 0xff9362d9u;
        sc.plateColor = 0x55ffffffu;
        sc.textColor = 0xff3b3248u;
        sc.knobStyle = "ceramic_3d";
        sc.sliderStyle = "hairline";
        sc.toggleStyle = "pill_switch";
        sc.keyboardStyle = "frosted_scale";
        sc.meterStyle = "bar";
        sc.noSectionBadges = true;
        sc.uppercaseLabels = true;
        return baseV2FromScene(sc, "Aurora Silk", "Atmospheric",
                               "Frameless pastel gradient + silky GLSL ribbon field & 3D ceramic knobs");
    }
    if (id == "pixel_raid_8bit") {
        sc.skin = SceneSkinPreset::ObsidianCyan;
        sc.lookMode = "Flat";
        sc.layoutStyle = "pixel_flat";
        sc.showSectionPlates = true;
        sc.borderRadiusPx = 0.0f;
        sc.headerStyle = "minimal_pill";
        sc.borderOpacity = 0.85f;
        sc.letterTracking = 0.08f;
        sc.fontName = "PlugitPixel";
        sc.shaderPresetId = "pixel_starfield";
        sc.gpuShaderEnabled = true;
        sc.backgroundColor = 0xff0d0c24u;
        sc.accentColor = 0xff6ee7ffu;
        sc.knobsColor = 0xffff5ea8u;
        sc.plateColor = 0xeb0b1026u;
        sc.textColor = 0xfff8fafcu;
        sc.knobStyle = "minimal";
        sc.sliderStyle = "segmented_bar";
        sc.toggleStyle = "pixel_btn";
        sc.keyboardStyle = "pixel_flat";
        sc.meterStyle = "seg_led";
        sc.uppercaseLabels = true;
        return baseV2FromScene(sc, "Pixel Raid 8-Bit", "Retro Console",
                               "0px sharp corners, bitmap pixel typeface, stacked bar sliders & starfield");
    }
    if (id == "stillwater_caustics") {
        sc.skin = SceneSkinPreset::NacrePearl;
        sc.lookMode = "software";
        sc.layoutStyle = "frameless_shader";
        sc.showSectionPlates = false;
        sc.borderRadiusPx = 12.0f;
        sc.headerStyle = "minimal_pill";
        sc.borderOpacity = 0.14f;
        sc.letterTracking = 0.18f;
        sc.fontName = "PlugitDisplay";
        sc.shaderPresetId = "stillwater_caustics";
        sc.gpuShaderEnabled = true;
        sc.backgroundColor = 0xff09171bu;
        sc.accentColor = 0xff7ae3d3u;
        sc.knobsColor = 0xff9ef0e4u;
        sc.plateColor = 0xc8091015u;
        sc.textColor = 0xffe6f4f1u;
        sc.knobStyle = "ceramic_3d";
        sc.sliderStyle = "hairline";
        sc.toggleStyle = "pill_switch";
        sc.keyboardStyle = "mini_scale";
        sc.dockPosition = "bottom";
        sc.dockSizePx = 104.0f;
        sc.dockColor = 0xd8050b0eu;
        sc.noSectionBadges = true;
        return baseV2FromScene(sc, "Stillwater Caustics", "Atmospheric",
                               "Full-viewport water ripple caustics shader with dark bottom hairline dock");
    }
    if (id == "radio_cockpit") {
        sc.skin = SceneSkinPreset::RadioDeepNavy;
        sc.lookMode = "vector";
        sc.layoutStyle = "split_cockpit";
        sc.showSectionPlates = true;
        sc.borderRadiusPx = 6.0f;
        sc.headerStyle = "minimal_pill";
        sc.borderOpacity = 0.18f;
        sc.letterTracking = 0.10f;
        sc.fontName = "PlugitSans";
        sc.shaderPresetId = "radio_cosmos";
        sc.gpuShaderEnabled = true;
        sc.backgroundColor = 0xff081421u;
        sc.accentColor = 0xff38bdf8u;
        sc.knobsColor = 0xff7dd3fcu;
        sc.plateColor = 0xd40c1a2au;
        sc.textColor = 0xffe2f1ffu;
        sc.knobStyle = "minimal";
        sc.sliderStyle = "fader_cap";
        sc.toggleStyle = "pill_switch";
        sc.keyboardStyle = "frosted_scale";
        sc.dockPosition = "left";
        sc.dockSizePx = 152.0f;
        sc.dockColor = 0xffeef3f7u;
        sc.uppercaseLabels = true;
        return baseV2FromScene(sc, "Radio Deep Cockpit", "Workstation",
                               "High-contrast crisp light sidebar over deep navy modular cockpit");
    }
    if (id == "solstice_warm") {
        ShowcasePanelBuilder::applySolsticeLookTheme(sc, 1);
        sc.plateColor = 0xb81a1512u;
        sc.textColor = 0xfff5e9d4u;
        sc.layoutStyle = "boxed_rack";
        return baseV2FromScene(sc, "Solstice Warm Hardware", "Hardware",
                               "Analog mahogany cheeks, brushed brass accents & VU needle warmth");
    }
    if (id == "solstice_light") {
        ShowcasePanelBuilder::applySolsticeLookTheme(sc, 2);
        sc.plateColor = 0xb8ffffffu;
        sc.textColor = 0xff0f172au;
        sc.layoutStyle = "frameless_shader";
        sc.showSectionPlates = false;
        sc.borderOpacity = 0.15f;
        return baseV2FromScene(sc, "Solstice Light & Flat", "Minimal",
                               "Bright studio daytime vector surface with teal accents");
    }
    if (id == "rhythm_808") {
        sc.skin = SceneSkinPreset::Rhythm808Analog;
        sc.lookMode = "hardware";
        sc.layoutStyle = "boxed_rack";
        sc.borderRadiusPx = 6.0f;
        sc.headerStyle = "studio_full";
        sc.fontName = "PlugitSans";
        sc.shaderPresetId = "minimal_matte";
        sc.backgroundColor = 0xff1e201du;
        sc.accentColor = 0xffe07b42u;
        sc.knobsColor = 0xffe07b42u;
        sc.plateColor = 0xca222420u;
        sc.textColor = 0xffe5decdu;
        sc.knobStyle = "hardware_dial";
        sc.sliderStyle = "fader_cap";
        sc.hasWoodCheeks = true;
        sc.uppercaseLabels = true;
        return baseV2FromScene(sc, "Rhythm 808 Hardware", "Hardware",
                               "Vintage cream caps, dark olive brushed faceplate & wood cheeks");
    }

    ShowcasePanelBuilder::applySolsticeLookTheme(sc, 0);
    sc.plateColor = 0xa8121926u;
    sc.textColor = 0xfff0f6fcu;
    return baseV2FromScene(sc, "Obsidian Cyan Studio", "Studio",
                           "Default Plugit obsidian glass studio theme");
}

std::vector<LookPackEntry> LookLibraryStore::builtinFactoryLooks()
{
    static constexpr struct {
        const char* id;
        const char* name;
        const char* cat;
        const char* desc;
    } kItems[] = {
        {"aurora_silk", "Aurora Silk", "Atmospheric", "Frameless pastel gradient, silk ribbon shader & 3D ceramic knobs"},
        {"pixel_raid_8bit", "Pixel Raid 8-Bit", "Retro Console", "0px corners, bitmap pixel font & segmented bar sliders"},
        {"stillwater_caustics", "Stillwater Caustics", "Atmospheric", "Full-viewport water ripple shader with bottom hairline dock"},
        {"radio_cockpit", "Radio Deep Cockpit", "Workstation", "Contrasting light left rail + deep navy modular cockpit"},
        {"solstice_warm", "Solstice Warm Hardware", "Hardware", "Warm brushed analog hardware with wood cheeks"},
        {"solstice_light", "Solstice Light & Flat", "Minimal", "Clean daytime glass flat surface"},
        {"rhythm_808", "Rhythm 808 Hardware", "Hardware", "Cream dials, warm orange accents & vintage chassis"},
        {"obsidian_cyan", "Obsidian Cyan Studio", "Studio", "Default Plugit glass cockpit look"},
    };
    std::vector<LookPackEntry> out;
    out.reserve(std::size(kItems));
    for (const auto& it : kItems) {
        LookPackEntry e;
        e.id = it.id;
        e.name = it.name;
        e.category = it.cat;
        e.description = it.desc;
        e.isFactory = true;
        e.lookJson = makeFactoryLookJson(it.id);
        out.push_back(std::move(e));
    }
    return out;
}

std::vector<LookPackEntry> LookLibraryStore::collectAllLooks(const std::filesystem::path& userLooksDir)
{
    auto out = builtinFactoryLooks();
    std::error_code ec;
    if (userLooksDir.empty() || !std::filesystem::exists(userLooksDir, ec))
        return out;

    for (const auto& entry : std::filesystem::directory_iterator(userLooksDir, ec)) {
        if (!entry.is_regular_file())
            continue;
        if (entry.path().extension() != ".pluglook")
            continue;
        std::ifstream ifs(entry.path(), std::ios::binary);
        if (!ifs)
            continue;
        try {
            nlohmann::json j = nlohmann::json::parse(ifs);
            if (!j.is_object())
                continue;
            LookPackEntry lp;
            lp.id = "user_" + entry.path().stem().string();
            lp.name = j.value("lookName", j.value("variantName", entry.path().stem().string()));
            lp.category = j.value("lookCategory", "User Looks");
            lp.description = j.value("lookDescription", "Saved custom .pluglook pack");
            lp.isFactory = false;
            lp.filePath = entry.path();
            lp.lookJson = std::move(j);
            out.push_back(std::move(lp));
        } catch (...) {
        }
    }
    return out;
}

bool LookLibraryStore::saveUserLook(const std::filesystem::path& userLooksDir,
                                    const std::string& name,
                                    const std::string& category,
                                    const std::string& description,
                                    const PatchDocument& doc,
                                    std::filesystem::path* savedPathOut)
{
    if (userLooksDir.empty())
        return false;
    std::error_code ec;
    std::filesystem::create_directories(userLooksDir, ec);
    if (ec)
        return false;

    nlohmann::json j = doc.exportLookBundleJson();
    j["lookName"] = name.empty() ? "Custom Look" : name;
    j["lookCategory"] = category.empty() ? "User Looks" : category;
    j["lookDescription"] = description.empty() ? "Custom theme created in Plugit Look Studio" : description;

    const auto outPath = userLooksDir / (sanitizeLookFilename(name) + ".pluglook");
    std::ofstream ofs(outPath, std::ios::binary | std::ios::trunc);
    if (!ofs)
        return false;
    ofs << j.dump(2);
    if (!ofs.good())
        return false;
    if (savedPathOut)
        *savedPathOut = outPath;
    return true;
}

bool LookLibraryStore::applyLookEntryToDocument(PatchDocument& doc, const LookPackEntry& entry, bool recordUndo)
{
    return doc.applyLookBundleJson(entry.lookJson, recordUndo);
}

} // namespace plugit::model
