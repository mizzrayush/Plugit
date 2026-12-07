#include "plugit/model/ShowcasePanelBuilder.h"
#include <nlohmann/json.hpp>
#include <fstream>

namespace plugit::model {

void ShowcasePanelBuilder::applySolsticeLookTheme(SceneModel& sc, int variant)
{
    if (variant == 1) { // Warm Hardware
        sc.skin = SceneSkinPreset::Rhythm808Analog;
        sc.shaderPresetId = "solstice_warm_brass";
        sc.backgroundColor = 0xff1c1815u;
        sc.accentColor = 0xfff59e0bu;
        sc.knobsColor = 0xffe2b675u;
        sc.lookMode = "hardware";
        sc.knobStyle = "brushed_cap";
        sc.meterStyle = "needle_vu";
        sc.hasWoodCheeks = true;
        sc.uppercaseLabels = true;
        for (auto& w : sc.widgets) {
            w.accentColor = 0xfff59e0bu;
            w.textColor = 0xfffef3c7u;
            w.bgColor = (w.kind == SceneWidgetKind::Shape) ? 0xb4261f1au : 0xff1e1915u;
        }
    } else if (variant == 2) { // Light & Flat
        sc.skin = SceneSkinPreset::GlassLight;
        sc.shaderPresetId = "solstice_light_porcelain";
        sc.backgroundColor = 0xffe6edf2u;
        sc.accentColor = 0xff0d9488u;
        sc.knobsColor = 0xff0d9488u;
        sc.lookMode = "Day";
        sc.knobStyle = "minimal";
        sc.meterStyle = "bar";
        sc.hasWoodCheeks = false;
        sc.uppercaseLabels = false;
        for (auto& w : sc.widgets) {
            w.accentColor = 0xff0d9488u;
            w.textColor = 0xff0f172au;
            w.bgColor = (w.kind == SceneWidgetKind::Shape) ? 0xd0ffffffu : 0xe8f1f5f9u;
        }
    } else { // Dark Studio
        sc.skin = SceneSkinPreset::ObsidianCyan;
        sc.shaderPresetId = "solstice_dark_aura";
        sc.backgroundColor = 0xff0c1018u;
        sc.accentColor = 0xff38bdf8u;
        sc.knobsColor = 0xff38bdf8u;
        sc.lookMode = "Night";
        sc.knobStyle = "standard";
        sc.meterStyle = "bar";
        sc.hasWoodCheeks = false;
        sc.uppercaseLabels = false;
    }
}

std::string ShowcasePanelBuilder::buildSolsticePluglookJson(int variant)
{
    SceneModel dummy;
    applySolsticeLookTheme(dummy, variant);
    nlohmann::json j{
        {"format", "plugit.pluglook.v1"},
        {"variantName", variant == 1 ? "Solstice Warm Hardware" : (variant == 2 ? "Solstice Light & Flat" : "Solstice Dark Studio")},
        {"skin", skinPresetToStr(dummy.skin)},
        {"shaderPresetId", dummy.shaderPresetId},
        {"backgroundColor", dummy.backgroundColor},
        {"accentColor", dummy.accentColor},
        {"knobsColor", dummy.knobsColor},
        {"lookMode", dummy.lookMode},
        {"knobStyle", dummy.knobStyle},
        {"meterStyle", dummy.meterStyle},
        {"hasWoodCheeks", dummy.hasWoodCheeks},
        {"uppercaseLabels", dummy.uppercaseLabels}
    };
    return j.dump(2);
}

bool ShowcasePanelBuilder::exportSolsticePluglookThemes(const std::filesystem::path& themesDir)
{
    std::error_code ec;
    std::filesystem::create_directories(themesDir, ec);
    static constexpr const char* kFiles[3] = {
        "SolsticeDarkStudio.pluglook",
        "SolsticeWarmHardware.pluglook",
        "SolsticeLightFlat.pluglook"
    };
    for (int i = 0; i < 3; ++i) {
        std::ofstream ofs(themesDir / kFiles[i], std::ios::binary | std::ios::trunc);
        if (!ofs) return false;
        ofs << buildSolsticePluglookJson(i);
        if (!ofs.good()) return false;
    }
    return true;
}

} // namespace plugit::model
