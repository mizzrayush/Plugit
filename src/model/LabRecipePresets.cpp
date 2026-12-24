#include "plugit/model/LabEngine.h"
#include <algorithm>
#include <cctype>

namespace plugit::model {

namespace {

std::string lowerPresetStr(std::string_view s)
{
    std::string out;
    out.reserve(s.size());
    for (char c : s)
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

LabRecipe makeInstPreset(
    LabVoiceArchitecture arch, LabVoicing v, LabVoicesChoice vc, LabGlideChoice gl, LabSourceType src,
    std::vector<std::string> flav, int ic, std::vector<std::string> fx, int fc,
    int creat, LabPanelTheme th, uint32_t seed)
{
    LabRecipe r;
    r.mode = LabMode::Instrument;
    r.architecture = arch;
    r.voicing = v;
    r.voices = vc;
    r.glide = gl;
    r.source = src;
    r.instrumentFlavourTags = std::move(flav);
    r.instrumentComplexity = ic;
    r.fxTags = std::move(fx);
    r.fxComplexity = fc;
    r.creativity = creat;
    r.panelTheme = th;
    r.seed = seed;
    return r;
}

LabRecipe makeFxPreset(
    std::vector<std::string> fx, std::vector<std::string> explicitStages, int fc, bool wrapSub, int creat, LabPanelTheme th, uint32_t seed)
{
    LabRecipe r;
    r.mode = LabMode::FxChain;
    r.fxTags = std::move(fx);
    r.explicitFxStageIds = std::move(explicitStages);
    r.fxComplexity = fc;
    r.wrapFxInSubgraph = wrapSub;
    r.creativity = creat;
    r.panelTheme = th;
    r.seed = seed;
    return r;
}

} // namespace

const std::vector<LabRecipePresetInfo>& LabGenerator::builtInPresets()
{
    static const std::vector<LabRecipePresetInfo> kPresets = {
        {"warm_analog_keys", "Warm Analog Keys", "Instrument",
         "8-voice PolyBLEP + Moog ladder keys w/ tape saturation, stereo chorus & reverb.",
         makeInstPreset(LabVoiceArchitecture::Keys, LabVoicing::Poly, LabVoicesChoice::V8, LabGlideChoice::Off, LabSourceType::Subtractive,
                        {"Keys", "Warm"}, 56, {"Drive", "Motion", "Space"}, 52, 62, LabPanelTheme::Night, 1101)},

        {"dx_crystal_bell", "DX Crystal Bell", "Instrument",
         "Glassy 2-Op FM harmonic chime w/ shimmer tank and ping-pong delay.",
         makeInstPreset(LabVoiceArchitecture::Pluck, LabVoicing::Poly, LabVoicesChoice::V8, LabGlideChoice::Off, LabSourceType::Fm,
                        {"Glassy", "Bright"}, 64, {"Space", "Motion"}, 60, 74, LabPanelTheme::Day, 2203)},

        {"acid_303_mono", "Acid 303 Mono Bass", "Instrument",
         "Monophonic diode-ladder bassline w/ portamento glide, sub osc and analog tape drive.",
         makeInstPreset(LabVoiceArchitecture::Bass, LabVoicing::Mono, LabVoicesChoice::V2, LabGlideChoice::On, LabSourceType::Subtractive,
                        {"Bass", "Gritty"}, 68, {"Drive", "Dynamics"}, 54, 58, LabPanelTheme::Night, 3307)},

        {"arena_supersaw", "Arena Supersaw Lead", "Instrument",
         "Stacked unison lead w/ hard sync/wavefold, OTT glue, wide chorus and concert reverb.",
         makeInstPreset(LabVoiceArchitecture::Lead, LabVoicing::Mono, LabVoicesChoice::V16, LabGlideChoice::On, LabSourceType::Supersaw,
                        {"Lead", "Electric"}, 82, {"Motion", "Dynamics", "Space"}, 74, 80, LabPanelTheme::Night, 4409)},

        {"karplus_harp_pluck", "Karplus Acoustic Pluck", "Instrument",
         "Physical waveguide plucked strings w/ exponential trig env and ping-pong delay.",
         makeInstPreset(LabVoiceArchitecture::Pluck, LabVoicing::Poly, LabVoicesChoice::V8, LabGlideChoice::Off, LabSourceType::Pluck,
                        {"Pluck", "Woody"}, 50, {"Tone", "Space"}, 48, 66, LabPanelTheme::Day, 5501)},

        {"additive_choir_pad", "100-Partial Choir Pad", "Instrument",
         "Lush harmonic additive morph pad w/ MSEG + dual LFO filter sweep & shimmer space.",
         makeInstPreset(LabVoiceArchitecture::Pad, LabVoicing::Poly, LabVoicesChoice::V8, LabGlideChoice::On, LabSourceType::Additive,
                        {"Pad", "Lush"}, 78, {"Motion", "Space"}, 72, 86, LabPanelTheme::Night, 6607)},

        {"wavetable_glass_evo", "Wavetable Neon Weird", "Instrument",
         "Modulated wavetable & chaos Lorenz oscillator w/ frequency shift & random drift.",
         makeInstPreset(LabVoiceArchitecture::Weird, LabVoicing::Poly, LabVoicesChoice::V8, LabGlideChoice::Auto, LabSourceType::Wavetable,
                        {"Weird", "Airy"}, 70, {"Transform", "Space"}, 64, 88, LabPanelTheme::Night, 7703)},

        {"tape_lofi_strip", "Tape Lo-Fi Mastering Strip", "FX Chain",
         "Warm hysteresis tape saturation, tape damage, gentle compressor glue & vintage tilt EQ.",
         makeFxPreset({"Tone", "Drive", "Dynamics"}, {"flt.tilt_eq", "fx.tape_damage", "fx.tape_sat", "fx.compressor"}, 58, false, 60, LabPanelTheme::Day, 8801)},

        {"dub_echo_rack", "Dub Echo Stereo Rack", "FX Chain",
         "Wrapped subgraph FX strip combining tape drive, ping-pong echo & deep FDN reverb.",
         makeFxPreset({"Drive", "Space"}, {"fx.tape_sat", "fx.ping_pong_delay", "fx.fdn_reverb"}, 72, true, 68, LabPanelTheme::Night, 9907)},

        {"dream_shimmer_wash", "Dream Shimmer Wash", "FX Chain",
         "Lush multi-stage chorus -> shimmer FDN wash -> high-air tilt shelf.",
         makeFxPreset({"Motion", "Space", "Tone"}, {"fx.comb_chorus", "fx.shimmer_fdn", "flt.tilt_eq"}, 84, false, 84, LabPanelTheme::Night, 10103)},

        {"multiband_glue_bus", "Bus Punch & Glue", "FX Chain",
         "Clean dynamics tightening with VCA compressor, tilt tone and warm tape saturation.",
         makeFxPreset({"Dynamics", "Drive", "Tone"}, {"fx.transient_shaper", "fx.compressor", "flt.tilt_eq", "fx.tape_sat"}, 52, false, 50, LabPanelTheme::Day, 11213)},

        {"spectral_crush_fx", "Bitcrush Spectral Warp", "FX Chain",
         "Wrapped industrial texture chain pairing bitcrusher, freq shifter & shimmer weirdness.",
         makeFxPreset({"Transform", "Weird", "Space"}, {"fx.bitcrusher_pro", "fx.freq_shifter", "fx.shimmer_fdn"}, 88, true, 90, LabPanelTheme::Night, 12301)},

        {"analog_808_kit", "Analog 808 Drum Kit", "Drum Kit",
         "Punchy analog kick, snare, metallic hi-hat & drum grid with tape saturation bus.",
         [] {
             LabRecipe r;
             r.mode = LabMode::DrumKit;
             r.instrumentFlavourTags = {"Punchy", "Warm"};
             r.instrumentComplexity = 65;
             r.fxTags = {"Drive", "Dynamics"};
             r.fxComplexity = 50;
             r.autoPlayClock = true;
             r.panelSkin = LabPanelSkinChoice::Rhythm808Analog;
             r.panelLayout = LabPanelLayoutChoice::BoxedRack;
             r.creativity = 68;
             r.seed = 13103;
             return r;
         }()},

        {"industrial_modal_drums", "Industrial Modal Drums", "Drum Kit",
         "Metallic modal resonator drums driven by clocked grid through transient & drive bus.",
         [] {
             LabRecipe r;
             r.mode = LabMode::DrumKit;
             r.instrumentFlavourTags = {"Metallic", "Gritty"};
             r.instrumentComplexity = 82;
             r.fxTags = {"Drive", "Space"};
             r.fxComplexity = 68;
             r.autoPlayClock = true;
             r.panelSkin = LabPanelSkinChoice::RadioDeepNavy;
             r.panelLayout = LabPanelLayoutChoice::SplitCockpit;
             r.creativity = 80;
             r.seed = 14207;
             return r;
         }()},

        {"euclidean_arp_engine", "Euclidean Arp Engine", "MIDI FX",
         "Rhythmic Euclidean MIDI generator + chord voicings + scale lock with audition synth.",
         [] {
             LabRecipe r;
             r.mode = LabMode::MidiFx;
             r.instrumentFlavourTags = {"Bright", "Electric"};
             r.instrumentComplexity = 64;
             r.panelSkin = LabPanelSkinChoice::ObsidianCyan;
             r.panelLayout = LabPanelLayoutChoice::SplitCockpit;
             r.creativity = 70;
             r.seed = 15313;
             return r;
         }()},

        {"turing_scale_polyrhythm", "Turing Scale Polyrhythm", "MIDI FX",
         "Shift-register Turing melody generator with chord harmonizer, strum & swing feel.",
         [] {
             LabRecipe r;
             r.mode = LabMode::MidiFx;
             r.instrumentFlavourTags = {"Weird", "Airy"};
             r.instrumentComplexity = 84;
             r.panelSkin = LabPanelSkinChoice::NacrePearl;
             r.panelLayout = LabPanelLayoutChoice::BoxedRack;
             r.creativity = 84;
             r.seed = 16411;
             return r;
         }()},

        {"ethereal_cloud_synth", "Ethereal Cloud Synth", "Granular",
         "32-voice granular cloud oscillator into Oberheim SEM, clouds FX & shimmer FDN.",
         [] {
             LabRecipe r;
             r.mode = LabMode::Granular;
             r.voices = LabVoicesChoice::V32;
             r.filterFamily = LabFilterFamily::OberheimSem;
             r.modSource = LabModSource::Lfo;
             r.instrumentFlavourTags = {"Dreamy", "Lush"};
             r.instrumentComplexity = 72;
             r.fxComplexity = 72;
             r.panelSkin = LabPanelSkinChoice::NacrePearl;
             r.panelLayout = LabPanelLayoutChoice::SplitCockpit;
             r.creativity = 86;
             r.seed = 17519;
             return r;
         }()},

        {"spectral_freeze_drone", "Spectral Freeze Drone", "Granular",
         "Evolving granular pad through spectral morph, clouds & deep shimmer space.",
         [] {
             LabRecipe r;
             r.mode = LabMode::Granular;
             r.voices = LabVoicesChoice::V16;
             r.filterFamily = LabFilterFamily::Svf;
             r.modSource = LabModSource::ChaosLorenz;
             r.instrumentFlavourTags = {"Airy", "Glassy"};
             r.instrumentComplexity = 88;
             r.fxComplexity = 80;
             r.panelSkin = LabPanelSkinChoice::RadioDeepNavy;
             r.panelLayout = LabPanelLayoutChoice::SplitCockpit;
             r.creativity = 90;
             r.seed = 18617;
             return r;
         }()},

        {"pro_mastering_chain", "Pro Mastering Chain", "Mastering",
         "24-band dynamic EQ, 3-band Linkwitz-Riley compressor, stereo enhancer & brickwall limiter.",
         [] {
             LabRecipe r;
             r.mode = LabMode::Mastering;
             r.fxTags = {"Tone", "Dynamics", "Space"};
             r.fxComplexity = 66;
             r.panelSkin = LabPanelSkinChoice::ObsidianCyan;
             r.panelLayout = LabPanelLayoutChoice::SplitCockpit;
             r.creativity = 52;
             r.seed = 19709;
             return r;
         }()},

        {"loudness_multiband_bus", "Loudness Multiband Bus", "Mastering",
         "Linear-phase EQ into multiband glue, soft clipping tape warmth & true-peak limiter.",
         [] {
             LabRecipe r;
             r.mode = LabMode::Mastering;
             r.fxTags = {"Tone", "Drive", "Dynamics"};
             r.fxComplexity = 86;
             r.panelSkin = LabPanelSkinChoice::GlassLight;
             r.panelTheme = LabPanelTheme::Day;
             r.panelLayout = LabPanelLayoutChoice::BoxedRack;
             r.creativity = 46;
             r.seed = 20803;
             return r;
         }()},

        {"zdf_waveguide_resonator", "ZDF Waveguide Resonator", "ZDF / Datit",
         "True 1-sample (z^-1) feedback subgraph resonator excited by poly pluck voices.",
         [] {
             LabRecipe r;
             r.mode = LabMode::ZdfPhysical;
             r.source = LabSourceType::Pluck;
             r.instrumentFlavourTags = {"Woody", "Organic"};
             r.instrumentComplexity = 46; // Even seed & lower complexity picks ZDF subgraph
             r.fxComplexity = 56;
             r.panelSkin = LabPanelSkinChoice::Rhythm808Analog;
             r.panelLayout = LabPanelLayoutChoice::SplitCockpit;
             r.creativity = 72;
             r.seed = 21912;
             return r;
         }()},

        {"datit_wavefold_synth", "Datit Wavefold Synth", "ZDF / Datit",
         "Poly synth routed into a custom compiled Datit VM bytecode wavefolder & tone core.",
         [] {
             LabRecipe r;
             r.mode = LabMode::ZdfPhysical;
             r.source = LabSourceType::WestCoast;
             r.instrumentFlavourTags = {"Razor", "Electric"};
             r.instrumentComplexity = 78; // Picks custom Datit VM DSP rig
             r.fxComplexity = 62;
             r.panelSkin = LabPanelSkinChoice::ObsidianCyan;
             r.panelLayout = LabPanelLayoutChoice::SplitCockpit;
             r.creativity = 82;
             r.seed = 22993;
             return r;
         }()}
    };
    return kPresets;
}

bool LabGenerator::tryFindPreset(std::string_view idOrName, LabRecipePresetInfo& out)
{
    const std::string q = lowerPresetStr(idOrName);
    for (const auto& p : builtInPresets()) {
        if (lowerPresetStr(p.id) == q || lowerPresetStr(p.name) == q) {
            out = p;
            return true;
        }
    }
    for (const auto& p : builtInPresets()) {
        if (lowerPresetStr(p.name).find(q) != std::string::npos || lowerPresetStr(p.id).find(q) != std::string::npos) {
            out = p;
            return true;
        }
    }
    return false;
}

} // namespace plugit::model
