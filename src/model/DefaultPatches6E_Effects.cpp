#include "plugit/model/ShowcasePanelBuilder.h"

namespace plugit::model::detail {

namespace {

struct FxRecipe {
    const char* id;
    const char* name;
    const char* desc;
    const char* pluginName;
    const char* code;
    SceneSkinPreset skin;
    const char* shader;
    uint32_t bg;
    uint32_t accent;
    const char* node1;
    const char* node2;
    const char* node3;
    const char* p1; float p1v; const char* l1;
    const char* p2; float p2v; const char* l2;
    const char* p3; float p3v; const char* l3;
    const char* p4; float p4v; const char* l4;
    const char* p5; float p5v; const char* l5;
    bool withFileDrop;
};

constexpr FxRecipe kEffects[] = {
    {"cathedral_convolver", "Cathedral IR Convolver", "Partitioned FFT convolution reverb + lush FDN space tail", "CathConvolver", "CTCV",
     SceneSkinPreset::GlassLight, "nacre_pearl_waves", 0xffe4ecf2u, 0xff0284c7u,
     "fx.convolver", "fx.fdn_reverb", "flt.tilt_eq",
     "preDelayMs", 24.0f, "PRE-DLY", "damp", 0.35f, "DAMP", "mix", 0.42f, "IR MIX", "size", 0.84f, "FDN SIZE", "mix", 0.30f, "FDN MIX", true},
    {"spring_dub_tank", "Spring Tank Dub Echo", "Mechanical dual-spring reverb + BBD dub delay + tilt tone", "SpringDub", "SPDB",
     SceneSkinPreset::Rhythm808Analog, "solstice_warm_brass", 0xff1c1714u, 0xfff59e0bu,
     "fx.bbd_delay", "fx.spring_reverb", "flt.tilt_eq",
     "timeMs", 310.0f, "DUB MS", "feedback", 0.56f, "DUB FDBK", "mix", 0.38f, "DUB MIX", "tension", 0.45f, "TENSION", "mix", 0.44f, "SPRING", false},
    {"plate_studio_140", "Studio Plate 140 Vocal", "Vintage steel plate reverb with 4-band EQ & stereo width", "Plate140", "P140",
     SceneSkinPreset::ObsidianCyan, "obsidian_prism_glow", 0xff0c111eu, 0xff38bdf8u,
     "flt.parametric_eq4", "fx.plate_reverb", "flt.stereo_width",
     "g1", -1.5f, "LOW CUT", "g3", 2.0f, "PRESENCE", "size", 0.78f, "PLATE SZ", "decay", 0.72f, "DECAY", "mix", 0.40f, "PLATE MIX", false},
    {"tape_echo_space201", "Space Echo 201 Tape", "Multi-head fluttering tape echo + spring reverb tank", "SpaceEcho201", "SE21",
     SceneSkinPreset::Rhythm808Analog, "velvet_waveform", 0xff1a1512u, 0xff10b981u,
     "fx.tape_echo", "fx.spring_reverb", "fx.tape_sat",
     "timeMs", 360.0f, "TAPE MS", "feedback", 0.48f, "REPEAT", "modDepth", 0.42f, "FLUTTER", "mix", 0.38f, "ECHO MIX", "drive", 1.8f, "PREAMP", false},
    {"bbd_ensemble_chorus", "BBD Ensemble Dimension", "Analog bucket-brigade stereo dimension chorus & widener", "BbdDimension", "BBDD",
     SceneSkinPreset::RadioDeepNavy, "crimson_silk_ribbons", 0xff0f1426u, 0xfff472b6u,
     "fx.bbd_delay", "fx.chorus", "flt.stereo_width",
     "timeMs", 14.0f, "BBD MS", "modDepth", 0.55f, "MOD DPTH", "mix", 0.46f, "BBD MIX", "rateHz", 0.65f, "CHO RATE", "width", 1.35f, "WIDTH", false},
    {"ott_punch_comp", "OTT 3-Band Slam Rack", "Upward/downward multiband OTT compressor with saturator & ceiling", "OttSlam", "OTTS",
     SceneSkinPreset::ObsidianCyan, "cyber_hex_mesh", 0xff0b101cu, 0xff22d3eeu,
     "fx.ott_multiband", "fx.saturator", "fx.brickwall_limiter",
     "depth", 0.65f, "OTT DEPTH", "low", 0.58f, "LOW", "mid", 0.62f, "MID", "high", 0.68f, "HIGH", "drive", 1.6f, "DRIVE", false},
    {"tube_master_bus", "Tube Warmth Master Bus", "Vacuum tube sag stage + reel tape saturation + tilt equalizer", "TubeMaster", "TBMB",
     SceneSkinPreset::Rhythm808Analog, "analog_meter_bloom", 0xff1b1512u, 0xfffbbf24u,
     "fx.tube_amp", "fx.tape_sat", "flt.tilt_eq",
     "pregain", 1.8f, "TUBE GAIN", "sag", 0.42f, "SAG", "tone", 0.55f, "TONE", "drive", 1.9f, "TAPE DRV", "tiltDb", 0.8f, "TILT dB", false},
    {"transient_drum_glue", "Transient & Glue Bus", "Punchy attack/sustain shaper feeding VCA glue compressor", "TransientGlue", "TRGL",
     SceneSkinPreset::ObsidianCyan, "seismic_wireframe", 0xff0e131eu, 0xfff97316u,
     "fx.transient_shaper", "fx.compressor", "fx.brickwall_limiter",
     "attack", 0.38f, "ATTACK", "sustain", -0.15f, "SUSTAIN", "threshDb", -16.0f, "THRESH", "ratio", 4.0f, "RATIO", "makeupDb", 2.5f, "MAKEUP", false},
    {"lofi_vinyl_decay", "Lo-Fi Vinyl Tape Damage", "Wow/flutter, hiss, 12-bit crusher & Sallen-Key tone", "LofiVinyl", "LFVN",
     SceneSkinPreset::RadioDeepNavy, "radio_horizon_scan", 0xff101828u, 0xffa78bfau,
     "fx.tape_damage", "fx.bitcrusher_pro", "flt.sallen_key",
     "wow", 0.44f, "WOW/FLUT", "hiss", 0.28f, "VINYL HIS", "damage", 0.35f, "AGE", "bits", 12.0f, "BITS", "cutoffHz", 4800.0f, "LO-FI CUT", false},
    {"vocoder_16_robot", "16-Band Carrier Vocoder", "Formant-tracked 16-band vocoder with stereo ensemble chorus", "Vocoder16", "VC16",
     SceneSkinPreset::ObsidianCyan, "hologram_scanlines", 0xff090f1cu, 0xff34d399u,
     "fx.vocoder_16", "fx.chorus", "fx.compressor",
     "formantShift", 0.15f, "FORMANT", "q", 6.5f, "BAND Q", "releaseMs", 45.0f, "RELEASE", "mix", 0.85f, "VOC MIX", "rateHz", 0.9f, "CHORUS", false},
    {"spectral_freeze_drone", "Spectral Freeze Cloud FX", "Infinite FFT spectrum freezer feeding shimmer reverb", "SpecFreeze", "SPFR",
     SceneSkinPreset::ObsidianCyan, "deep_bioluminescence", 0xff091120u, 0xff22d3eeu,
     "fx.spectral_freeze_pro", "fx.shimmer_reverb", "flt.stereo_width",
     "paramA", 0.55f, "SMEAR", "paramB", 0.42f, "DRIFT", "mix", 0.62f, "FREEZE", "shimmer", 0.52f, "SHIMMER", "width", 1.4f, "WIDTH", false},
    {"mastering_lufs_limiter", "Broadcast LUFS Limiter", "4-band EQ, multiband compression & brickwall true-peak limiter", "MasterLimiter", "MSLM",
     SceneSkinPreset::ObsidianCyan, "magnetic_flux_field", 0xff0d121du, 0xff38bdf8u,
     "flt.parametric_eq4", "fx.multiband_comp", "fx.brickwall_limiter",
     "g1", 0.5f, "LOW dB", "g4", 1.2f, "AIR dB", "threshDb", -14.0f, "MB THR", "gainDb", 2.0f, "DRIVE dB", "ceilingDb", -1.0f, "CEILING", false},
};

} // namespace

void appendEffectEntries(std::vector<FactoryPresetEntry>& out)
{
    for (const auto& f : kEffects)
        out.push_back(FactoryPresetEntry{f.id, f.name, "Studio FX & Mastering (6E)", f.desc});
}

bool loadEffectShowcasePreset(PatchDocument& doc, const std::string& id, const nodes::NodeRegistry& reg)
{
    for (const auto& f : kEffects) {
        if (id != f.id) continue;

        ShowcasePanelBuilder b(doc, reg);
        b.configureDocument(
            f.id, f.name, "Studio FX & Mastering (6E)", f.desc, f.pluginName, f.code,
            false, false, false, false, f.skin, f.shader, f.bg, f.accent, 980.0f, 540.0f);

        const uint64_t in = b.addNode("core.audio_in", 40.0f, 140.0f);
        const uint64_t n1 = b.addNode(f.node1, 240.0f, 140.0f);
        const uint64_t n2 = b.addNode(f.node2, 460.0f, 140.0f);
        const uint64_t n3 = b.addNode(f.node3, 680.0f, 140.0f);
        const uint64_t lufs = b.addNode("ana.lufs_meter", 880.0f, 140.0f);
        const uint64_t tap = b.addNode("util.scope_tap", 1070.0f, 140.0f);
        const uint64_t out = b.addNode("core.audio_out", 1260.0f, 140.0f);

        b.wireSignal(core::SignalType::Audio, in, n1, true);
        b.wireSignal(core::SignalType::Audio, n1, n2, true);
        b.wireSignal(core::SignalType::Audio, n2, n3, true);
        b.wireSignal(core::SignalType::Audio, n3, lufs, true);
        b.wireSignal(core::SignalType::Audio, lufs, tap, true);
        b.wireSignal(core::SignalType::Audio, tap, out, true);

        auto pickTarget = [&](const char* param, float val) -> uint64_t {
            if (b.setParam(n1, param, val)) return n1;
            if (b.setParam(n2, param, val)) return n2;
            b.setParam(n3, param, val);
            return n3;
        };

        const uint64_t t1 = pickTarget(f.p1, f.p1v);
        const uint64_t t2 = pickTarget(f.p2, f.p2v);
        const uint64_t t3 = pickTarget(f.p3, f.p3v);
        const uint64_t t4 = pickTarget(f.p4, f.p4v);
        const uint64_t t5 = pickTarget(f.p5, f.p5v);

        b.addPresetManager(18.0f, 10.0f, 250.0f, 32.0f);
        b.addDiceButton(276.0f, 10.0f, 76.0f, 32.0f);
        b.addStatesAndMorpher(360.0f, 10.0f, 340.0f, 32.0f, true);
        b.addLabel(712.0f, 12.0f, 248.0f, 28.0f, f.name, 13.0f);

        b.addSectionPlate(18.0f, 52.0f, 376.0f, 248.0f, "PROCESSOR CONTROLS");
        const uint64_t k1 = b.addKnob(34.0f, 84.0f, 96.0f, 98.0f, f.l1, t1, f.p1, 0.0f, 1.0f, f.p1v);
        const uint64_t k2 = b.addKnob(152.0f, 84.0f, 96.0f, 98.0f, f.l2, t2, f.p2, 0.0f, 1.0f, f.p2v);
        const uint64_t k3 = b.addKnob(270.0f, 84.0f, 96.0f, 98.0f, f.l3, t3, f.p3, 0.0f, 1.0f, f.p3v);
        const uint64_t k4 = b.addKnob(34.0f, 194.0f, 96.0f, 98.0f, f.l4, t4, f.p4, 0.0f, 1.0f, f.p4v);
        const uint64_t k5 = b.addKnob(152.0f, 194.0f, 96.0f, 98.0f, f.l5, t5, f.p5, 0.0f, 1.0f, f.p5v);
        const uint64_t k6 = b.addKnob(270.0f, 194.0f, 96.0f, 98.0f, "OUTPUT", out, "gain", 0.0f, 1.5f, 0.95f);

        b.addSectionPlate(408.0f, 52.0f, 206.0f, 248.0f, f.withFileDrop ? "CONVOLUTION IR" : "MACRO PAD");
        if (f.withFileDrop)
            b.addFileDrop(420.0f, 86.0f, 182.0f, 198.0f, n1, "DROP CONVOLUTION IR (.WAV)");
        else
            b.addXyPad(420.0f, 86.0f, 182.0f, 198.0f, "EFFECT XY MACRO", t1, f.p1, t3, f.p3);

        b.addSectionPlate(628.0f, 52.0f, 334.0f, 248.0f, "SPECTRUM & METERING");
        b.addSpectrum(644.0f, 84.0f, 244.0f, 200.0f, "PROCESSED SPECTRUM");
        b.addLevelMeter(898.0f, 84.0f, 48.0f, 200.0f, "OUT");

        b.addSectionPlate(18.0f, 314.0f, 944.0f, 212.0f, "TIME-DOMAIN WAVEFORM");
        b.addScope(34.0f, 344.0f, 912.0f, 166.0f, tap, "SIGNAL ENVELOPE & DYNAMICS");

        b.generateFourBalancedStates({k1, k2, k3, k4, k5, k6});
        return true;
    }
    return false;
}

} // namespace plugit::model::detail
