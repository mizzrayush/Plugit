#include "plugit/model/LabEngine.h"
#include <algorithm>
#include <random>
#include <unordered_set>

namespace plugit::model {

const std::vector<std::pair<std::string, std::string>>& LabGenerator::availableFxStages()
{
    static const std::vector<std::pair<std::string, std::string>> kStages = {
        {"flt.tilt_eq",          "Tilt EQ"},
        {"flt.svf",              "SVF Filter"},
        {"fx.tape_sat",          "Tape Sat"},
        {"fx.waveshaper_curve",  "Drive"},
        {"fx.bitcrusher_pro",    "Bitcrush"},
        {"fx.wavefolder_pro",    "Wavefold"},
        {"fx.chorus",            "Chorus"},
        {"fx.comb_chorus",       "Unison Chorus"},
        {"fx.phaser_allpass",    "Phaser"},
        {"fx.flanger",           "Flanger"},
        {"fx.tremolo",           "Tremolo"},
        {"fx.rotary_speaker",    "Vibrato / Rotary"},
        {"fx.tape_damage",       "Tape Damage"},
        {"fx.freq_shifter",      "Freq Shift"},
        {"fx.pitch_shifter_pro", "Pitch Shift"},
        {"flt.formant_vowel",    "Formant"},
        {"fx.ping_pong_delay",   "Ping-Pong Echo"},
        {"fx.delay",             "Delay"},
        {"fx.tape_echo",         "Tape Echo"},
        {"fx.plate_reverb",      "Plate Verb"},
        {"fx.fdn_reverb",        "FDN Reverb"},
        {"fx.shimmer_fdn",       "Shimmer FDN"},
        {"fx.compressor",        "Compressor"},
        {"fx.ott_multiband",     "OTT Multiband"},
        {"fx.transient_shaper",  "Transient Shaper"},
        {"fx.stereo_enhancer",   "Stereo Width"},
        {"sys.safety_limiter",   "Safety Limiter"},
    };
    return kStages;
}

LabRecipe LabGenerator::breedRecipes(const LabRecipe& a, const LabRecipe& b, uint32_t seed)
{
    const uint32_t s = (seed == 0u) ? 987654321u : seed;
    std::mt19937 rng(s);
    std::uniform_int_distribution<int> coin(0, 1);
    std::uniform_int_distribution<int> jitter(-8, 8);

    LabRecipe child = coin(rng) ? a : b;
    child.seed = ((s ^ 0x9E3779B1u) * 1664525u + 1013904223u) % 999998u + 1u;

    child.architecture = coin(rng) ? a.architecture : b.architecture;
    child.voicing = coin(rng) ? a.voicing : b.voicing;
    child.voices = coin(rng) ? a.voices : b.voices;
    child.glide = coin(rng) ? a.glide : b.glide;
    child.source = coin(rng) ? a.source : b.source;
    child.filterFamily = coin(rng) ? a.filterFamily : b.filterFamily;
    child.modSource = coin(rng) ? a.modSource : b.modSource;
    child.layerMode = coin(rng) ? a.layerMode : b.layerMode;
    child.blendFlavourTags = a.blendFlavourTags || b.blendFlavourTags;
    child.velocityMod = coin(rng) ? a.velocityMod : b.velocityMod;
    child.keyTrack = coin(rng) ? a.keyTrack : b.keyTrack;
    child.perNoteDrift = coin(rng) ? a.perNoteDrift : b.perNoteDrift;
    child.autoPlayClock = coin(rng) ? a.autoPlayClock : b.autoPlayClock;
    child.wrapFxInSubgraph = coin(rng) ? a.wrapFxInSubgraph : b.wrapFxInSubgraph;

    auto mergeTags = [&](const std::vector<std::string>& ta, const std::vector<std::string>& tb, size_t maxCount) {
        std::vector<std::string> out;
        std::unordered_set<std::string> seen;
        const size_t n = std::max(ta.size(), tb.size());
        for (size_t i = 0; i < n && out.size() < maxCount; ++i) {
            if (i < ta.size() && seen.insert(ta[i]).second) out.push_back(ta[i]);
            if (out.size() < maxCount && i < tb.size() && seen.insert(tb[i]).second) out.push_back(tb[i]);
        }
        return out;
    };

    child.instrumentFlavourTags = mergeTags(a.instrumentFlavourTags, b.instrumentFlavourTags, 4);
    child.fxTags = mergeTags(a.fxTags, b.fxTags, 4);
    child.explicitFxStageIds = mergeTags(a.explicitFxStageIds, b.explicitFxStageIds, 4);

    child.instrumentComplexity = std::clamp((a.instrumentComplexity + b.instrumentComplexity) / 2 + jitter(rng), 1, 100);
    child.fxComplexity = std::clamp((a.fxComplexity + b.fxComplexity) / 2 + jitter(rng), 1, 100);
    child.creativity = std::clamp((a.creativity + b.creativity) / 2 + jitter(rng), 1, 100);

    child.panelTheme = coin(rng) ? a.panelTheme : b.panelTheme;
    child.panelSkin = coin(rng) ? a.panelSkin : b.panelSkin;
    child.panelLayout = coin(rng) ? a.panelLayout : b.panelLayout;
    child.useWebViewSkin = coin(rng) ? a.useWebViewSkin : b.useWebViewSkin;
    child.sectionLocks = LabSectionLocks{};
    child.sectionSeeds = LabSectionSeeds{};
    child.optionalStyle = nullptr;
    return child;
}

nlohmann::json LabGenerator::recipeToJson(const LabRecipe& r)
{
    return nlohmann::json{
        {"mode", static_cast<int>(r.mode)},
        {"architecture", static_cast<int>(r.architecture)},
        {"voicing", static_cast<int>(r.voicing)},
        {"voices", static_cast<int>(r.voices)},
        {"glide", static_cast<int>(r.glide)},
        {"source", static_cast<int>(r.source)},
        {"filterFamily", static_cast<int>(r.filterFamily)},
        {"modSource", static_cast<int>(r.modSource)},
        {"layerMode", static_cast<int>(r.layerMode)},
        {"instrumentFlavourTags", r.instrumentFlavourTags},
        {"blendFlavourTags", r.blendFlavourTags},
        {"instrumentComplexity", r.instrumentComplexity},
        {"velocityMod", r.velocityMod},
        {"keyTrack", r.keyTrack},
        {"perNoteDrift", r.perNoteDrift},
        {"autoPlayClock", r.autoPlayClock},
        {"fxTags", r.fxTags},
        {"explicitFxStageIds", r.explicitFxStageIds},
        {"fxComplexity", r.fxComplexity},
        {"createNewPatch", r.createNewPatch},
        {"wrapFxInSubgraph", r.wrapFxInSubgraph},
        {"replaceSelectedSubgraph", r.replaceSelectedSubgraph},
        {"seed", r.seed},
        {"sectionLocks", {
            {"osc", r.sectionLocks.lockOsc},
            {"filter", r.sectionLocks.lockFilter},
            {"env", r.sectionLocks.lockEnv},
            {"mod", r.sectionLocks.lockMod},
            {"fx", r.sectionLocks.lockFx},
            {"panel", r.sectionLocks.lockPanel}
        }},
        {"sectionSeeds", {
            {"osc", r.sectionSeeds.oscSeed},
            {"filter", r.sectionSeeds.filterSeed},
            {"env", r.sectionSeeds.envSeed},
            {"mod", r.sectionSeeds.modSeed},
            {"fx", r.sectionSeeds.fxSeed},
            {"panel", r.sectionSeeds.panelSeed}
        }},
        {"generateFrontPanel", r.generateFrontPanel},
        {"creativity", r.creativity},
        {"panelTheme", static_cast<int>(r.panelTheme)},
        {"panelSkin", static_cast<int>(r.panelSkin)},
        {"panelLayout", static_cast<int>(r.panelLayout)},
        {"useWebViewSkin", r.useWebViewSkin}
    };
}

LabRecipe LabGenerator::recipeFromJson(const nlohmann::json& j)
{
    LabRecipe r;
    if (!j.is_object())
        return r;

    auto readVoices = [](int raw) noexcept -> LabVoicesChoice {
        switch (raw) {
        case 2:   return LabVoicesChoice::V2;
        case 4:   return LabVoicesChoice::V4;
        case 8:   return LabVoicesChoice::V8;
        case 16:  return LabVoicesChoice::V16;
        case 32:  return LabVoicesChoice::V32;
        case 64:  return LabVoicesChoice::V64;
        case 128: return LabVoicesChoice::V128;
        default:  return LabVoicesChoice::Auto;
        }
    };

    r.mode = static_cast<LabMode>(std::clamp(j.value("mode", 0), 0, 6));
    r.architecture = static_cast<LabVoiceArchitecture>(std::clamp(j.value("architecture", 0), 0, 6));
    r.voicing = static_cast<LabVoicing>(std::clamp(j.value("voicing", 0), 0, 2));
    r.voices = readVoices(j.value("voices", 0));
    r.glide = static_cast<LabGlideChoice>(std::clamp(j.value("glide", 0), 0, 2));
    r.source = static_cast<LabSourceType>(std::clamp(j.value("source", 0), 0, 8));
    r.filterFamily = static_cast<LabFilterFamily>(std::clamp(j.value("filterFamily", 0), 0, 8));
    r.modSource = static_cast<LabModSource>(std::clamp(j.value("modSource", 0), 0, 7));
    r.layerMode = static_cast<LabLayerMode>(std::clamp(j.value("layerMode", 0), 0, 4));
    r.blendFlavourTags = j.value("blendFlavourTags", true);
    r.instrumentComplexity = std::clamp(j.value("instrumentComplexity", 52), 1, 100);
    r.velocityMod = j.value("velocityMod", true);
    r.keyTrack = j.value("keyTrack", true);
    r.perNoteDrift = j.value("perNoteDrift", true);
    r.autoPlayClock = j.value("autoPlayClock", false);
    r.fxComplexity = std::clamp(j.value("fxComplexity", 48), 1, 100);
    r.createNewPatch = j.value("createNewPatch", true);
    r.wrapFxInSubgraph = j.value("wrapFxInSubgraph", false);
    r.replaceSelectedSubgraph = j.value("replaceSelectedSubgraph", false);
    r.seed = j.value("seed", 0u);
    r.generateFrontPanel = j.value("generateFrontPanel", true);
    r.creativity = std::clamp(j.value("creativity", 60), 1, 100);
    r.panelTheme = static_cast<LabPanelTheme>(std::clamp(j.value("panelTheme", 0), 0, 1));
    r.panelSkin = static_cast<LabPanelSkinChoice>(std::clamp(j.value("panelSkin", 0), 0, 5));
    r.panelLayout = static_cast<LabPanelLayoutChoice>(std::clamp(j.value("panelLayout", 0), 0, 4));
    r.useWebViewSkin = j.value("useWebViewSkin", false);

    auto readStrVec = [&](const char* key, std::vector<std::string>& dst) {
        dst.clear();
        if (j.contains(key) && j[key].is_array()) {
            for (const auto& item : j[key]) {
                if (item.is_string())
                    dst.push_back(item.get<std::string>());
            }
        }
    };
    readStrVec("instrumentFlavourTags", r.instrumentFlavourTags);
    readStrVec("fxTags", r.fxTags);
    readStrVec("explicitFxStageIds", r.explicitFxStageIds);

    if (j.contains("sectionLocks") && j["sectionLocks"].is_object()) {
        const auto& sl = j["sectionLocks"];
        r.sectionLocks.lockOsc = sl.value("osc", false);
        r.sectionLocks.lockFilter = sl.value("filter", false);
        r.sectionLocks.lockEnv = sl.value("env", false);
        r.sectionLocks.lockMod = sl.value("mod", false);
        r.sectionLocks.lockFx = sl.value("fx", false);
        r.sectionLocks.lockPanel = sl.value("panel", false);
    }
    if (j.contains("sectionSeeds") && j["sectionSeeds"].is_object()) {
        const auto& ss = j["sectionSeeds"];
        r.sectionSeeds.oscSeed = ss.value("osc", 0u);
        r.sectionSeeds.filterSeed = ss.value("filter", 0u);
        r.sectionSeeds.envSeed = ss.value("env", 0u);
        r.sectionSeeds.modSeed = ss.value("mod", 0u);
        r.sectionSeeds.fxSeed = ss.value("fx", 0u);
        r.sectionSeeds.panelSeed = ss.value("panel", 0u);
    }
    return r;
}

} // namespace plugit::model
