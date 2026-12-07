#include "plugit/model/FactoryModuleLibrary6B.h"
#include <algorithm>

namespace plugit::model {

void appendFactorySpecsPart2(std::vector<FactoryModuleSpec>& out);
void appendFactorySpecsPart3(std::vector<FactoryModuleSpec>& out);
PackagedModuleEntry buildFactoryModuleEntryImpl(const FactoryModuleSpec& spec, const nodes::NodeRegistry& registry);
std::vector<ModulePresetArchive> buildFactoryPresetsImpl(const FactoryModuleSpec& spec, const nodes::NodeRegistry& registry);

const std::vector<FactoryModuleSpec>& FactoryModuleLibrary6B::allSpecs()
{
    static const std::vector<FactoryModuleSpec> kSpecs = []() {
        std::vector<FactoryModuleSpec> v;
        v.reserve(64);

        auto add = [&](const char* id, const char* name, const char* cat, const char* desc,
                       const char* pri, const char* sec, std::vector<std::string> tags, bool rack,
                       const char* packId, const char* packName, int hp, uint32_t col, const char* glyph) {
            v.push_back(FactoryModuleSpec{id, name, cat, desc, pri, sec, std::move(tags), rack, packId, packName, hp, col, glyph});
        };

        // Pack 1 (1..8): Synths & Vintage Keys
        add("fac_poly_sub", "Poly Subtractive Voice", "Poly Synths",
            "32-voice polyphonic subtractive voice with ZDF ladder filter & stereo unison.",
            "osc.basic", "flt.moog_ladder_nl", {"rack", "synth", "poly"}, true,
            "pack_synths", "Synths and Vintage Keys", 16, 0xff22d3eeu, "SYN");
        add("fac_dual_supersaw", "Dual Osc Supersaw", "Poly Synths",
            "Detuned 7-voice stereo supersaw + sub oscillator feeding nonlinear ladder filter.",
            "osc.supersaw", "flt.moog_ladder_nl", {"rack", "synth", "supersaw", "poly"}, true,
            "pack_synths", "Synths and Vintage Keys", 16, 0xff38bdf8u, "SAW");
        add("fac_dx4_bell", "4-Op FM Bell", "Poly Synths",
            "Expressive 4-operator FM bell and mallet voice with stereo chorus.",
            "inst.fm4_dx", "fx.chorus", {"rack", "synth", "fm"}, true,
            "pack_synths", "Synths and Vintage Keys", 14, 0xffa78bfau, "FM4");
        add("fac_additive_choir", "100-Partial Choir Pad", "Poly Synths",
            "Harmonic additive pad voice sculpted by tilt shelf and formant filters.",
            "inst.additive", "flt.formant_vowel", {"rack", "pad", "additive"}, true,
            "pack_synths", "Synths and Vintage Keys", 16, 0xff8b5cf6u, "ADD");
        add("fac_solina_strings", "Solina BBD String Engine", "Vintage Synths",
            "6-oscillator ensemble string machine swirled through bucket-brigade chorus.",
            "inst.string_ensemble", "fx.bbd_delay", {"rack", "strings", "vintage"}, true,
            "pack_synths", "Synths and Vintage Keys", 16, 0xfff59e0bu, "STR");
        add("fac_analog_brass", "Analog Brass Voice", "Vintage Synths",
            "Dual-saw brass macro voice paired with nonlinear Oberheim SEM sweep.",
            "inst.analog_brass", "flt.oberheim_sem", {"rack", "brass", "analog"}, true,
            "pack_synths", "Synths and Vintage Keys", 14, 0xfffb923cu, "BRS");
        add("fac_b3_rotary", "B3 Tonewheel + Rotary", "Organs & Keys",
            "9-drawbar Hammond tonewheel emulator driving Doppler horn & drum rotary.",
            "inst.organ_drawbar", "fx.rotary_speaker", {"rack", "organ", "rotary"}, true,
            "pack_synths", "Synths and Vintage Keys", 18, 0xffd97706u, "ORG");
        add("fac_wavetable_morph", "Wavetable Morph Pad", "Poly Synths",
            "Bandlimited spectral-frame wavetable engine sweeping analog Sallen-Key LPF.",
            "osc.wavetable", "flt.sallen_key", {"rack", "wavetable", "pad"}, true,
            "pack_synths", "Synths and Vintage Keys", 16, 0xff06b6d4u, "WTB");

        // Pack 2 (9..16): Physical, West-Coast & Drums
        add("fac_karplus_harp", "Karplus Acoustic Harp", "Physical Models",
            "Thiran-tuned waveguide plucked string with sympathetic body resonance.",
            "inst.karplus_pro", "fx.plate_reverb", {"rack", "pluck", "physical"}, true,
            "pack_physical_drums", "Physical West-Coast and Drums", 14, 0xff10b981u, "HRP");
        add("fac_modal_marimba", "Modal Marimba Voice", "Physical Models",
            "12-mode damped mallet bar synthesizer feeding lush concert FDN reverb.",
            "inst.modal_perc", "fx.fdn_reverb", {"rack", "percussion", "physical"}, true,
            "pack_physical_drums", "Physical West-Coast and Drums", 14, 0xff34d399u, "MRM");
        add("fac_buchla_lpg", "West-Coast Buchla LPG Pluck", "West-Coast",
            "Multi-stage wavefolder driven into organic vactrol lowpass gate plucks.",
            "flt.lpg_vactrol", "fx.wavefolder_pro", {"rack", "westcoast", "lpg"}, true,
            "pack_physical_drums", "Physical West-Coast and Drums", 16, 0xfffbbf24u, "LPG");
        add("fac_drum_909", "909/808 Analog Drum Kit", "Drums",
            "Synthesized analog kick and snare percussion voice bank.",
            "inst.drum_kick", "inst.drum_snare", {"rack", "drums", "909"}, true,
            "pack_physical_drums", "Physical West-Coast and Drums", 16, 0xfff43f5eu, "909");
        add("fac_drum_808_hihat", "808 Kick & Metallic Hats", "Drums",
            "Sub-tuned analog kick paired with 6-oscillator metallic closed/open hi-hat bank.",
            "inst.drum_kick", "inst.drum_hihat", {"rack", "drums", "808"}, true,
            "pack_physical_drums", "Physical West-Coast and Drums", 14, 0xfffb7185u, "808");
        add("fac_granular_keys", "Granular Shimmer Engine", "Physical Models",
            "Polyphonic grain-cloud oscillator cascaded into octave shimmer tank.",
            "osc.granular", "fx.shimmer_fdn", {"rack", "granular", "ambient"}, true,
            "pack_physical_drums", "Physical West-Coast and Drums", 16, 0xff2dd4bfu, "GRN");
        add("fac_pwm_lead", "Dual PWM Acid Lead", "Poly Synths",
            "Differential anti-aliased dual PWM oscillator driving screaming MS-20 filter.",
            "osc.pwm_dual", "flt.korg35_ms20", {"rack", "pwm", "lead"}, true,
            "pack_physical_drums", "Physical West-Coast and Drums", 14, 0xffc084fcu, "PWM");
        add("fac_fm2_plucker", "2-Op FM Pluck Echo", "Poly Synths",
            "Fast exponential-index 2-op FM plucker paired with stereo ping-pong delay.",
            "osc.fm2", "fx.delay", {"rack", "fm", "pluck"}, true,
            "pack_physical_drums", "Physical West-Coast and Drums", 12, 0xff60a5fau, "FM2");

        appendFactorySpecsPart2(v);
        appendFactorySpecsPart3(v);
        return v;
    }();
    return kSpecs;
}

const FactoryModuleSpec* FactoryModuleLibrary6B::findSpec(std::string_view specId)
{
    for (const auto& s : allSpecs()) {
        if (s.id == specId) return &s;
    }
    return nullptr;
}

const FactoryPackSpec* FactoryModuleLibrary6B::findPack(std::string_view packId)
{
    for (const auto& p : allPacks()) {
        if (p.packId == packId) return &p;
    }
    return nullptr;
}

PackagedModuleEntry FactoryModuleLibrary6B::buildModuleEntry(
    std::string_view specId,
    const nodes::NodeRegistry& registry)
{
    const auto* spec = findSpec(specId);
    if (!spec) return {};
    return buildFactoryModuleEntryImpl(*spec, registry);
}

std::vector<ModulePresetArchive> FactoryModuleLibrary6B::factoryPresetsForSpec(
    std::string_view specId,
    const nodes::NodeRegistry& registry)
{
    const auto* spec = findSpec(specId);
    if (!spec) return {};
    return buildFactoryPresetsImpl(*spec, registry);
}

} // namespace plugit::model
