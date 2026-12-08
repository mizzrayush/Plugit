#include "plugit/model/ShowcasePanelBuilder.h"
#include "plugit/model/LookLibraryStore.h"

namespace plugit::model::detail {

bool loadHeroShowcasePart1(PatchDocument& doc, const std::string& id, const nodes::NodeRegistry& reg);
bool loadBoutiqueShowcasePreset(PatchDocument& doc, const std::string& id, const nodes::NodeRegistry& reg);
bool loadWorkstationShowcasePreset(PatchDocument& doc, const std::string& id, const nodes::NodeRegistry& reg);
bool loadCreativeShowcasePreset(PatchDocument& doc, const std::string& id, const nodes::NodeRegistry& reg);
bool loadSynthShowcasePreset(PatchDocument& doc, const std::string& id, const nodes::NodeRegistry& reg);
bool loadEffectShowcasePreset(PatchDocument& doc, const std::string& id, const nodes::NodeRegistry& reg);
bool loadSequencerShowcasePreset(PatchDocument& doc, const std::string& id, const nodes::NodeRegistry& reg);
bool loadModularUtilShowcasePreset(PatchDocument& doc, const std::string& id, const nodes::NodeRegistry& reg);

void appendWorkstationEntries(std::vector<FactoryPresetEntry>& out);
void appendCreativeEntries(std::vector<FactoryPresetEntry>& out);
void appendSynthEntries(std::vector<FactoryPresetEntry>& out);
void appendEffectEntries(std::vector<FactoryPresetEntry>& out);
void appendSequencerEntries(std::vector<FactoryPresetEntry>& out);
void appendModularUtilEntries(std::vector<FactoryPresetEntry>& out);

namespace {

bool buildSolsticeDualVariant(
    PatchDocument& doc,
    const std::string& id,
    const nodes::NodeRegistry& reg,
    int variant,
    std::string_view title,
    std::string_view pluginName,
    std::string_view pluginCode)
{
    ShowcasePanelBuilder b(doc, reg);
    b.configureDocument(
        id, title, "Flagship Synths", "Dual-Engine Hybrid Flagship",
        pluginName, pluginCode, true, true, false, false,
        SceneSkinPreset::ObsidianCyan, "solstice_dark_aura", 0xff0c1018u, 0xff38bdf8u, 980.0f, 580.0f);

    const uint64_t midiIn = b.addNode("core.midi_in", 40.0f, 150.0f);
    const uint64_t polyA = b.addNode("core.poly_container", 220.0f, 70.0f, "Layer A");
    const uint64_t polyB = b.addNode("core.poly_container", 220.0f, 250.0f, "Layer B");
    const uint64_t xfade = b.addNode("util.xfade", 450.0f, 150.0f);
    const uint64_t chorus = b.addNode("fx.chorus", 650.0f, 150.0f);
    const uint64_t delay = b.addNode("fx.ping_pong_delay", 840.0f, 150.0f);
    const uint64_t reverb = b.addNode("fx.fdn_reverb", 1030.0f, 150.0f);
    const uint64_t tap = b.addNode("util.scope_tap", 1220.0f, 150.0f);
    const uint64_t out = b.addNode("core.audio_out", 1410.0f, 150.0f);

    uint64_t oscA = 0, fltA = 0, envA = 0;
    if (auto* pa = doc.findNode(polyA); pa && pa->subgraph) {
        auto& sg = *pa->subgraph;
        sg.clear(false);
        const uint64_t v = sg.addNode(reg, "poly.voice_info", 40.0f, 130.0f, false);
        oscA = sg.addNode(reg, "osc.supersaw", 240.0f, 80.0f, false);
        envA = sg.addNode(reg, "mod.adsr", 240.0f, 280.0f, false);
        fltA = sg.addNode(reg, "flt.moog_ladder_nl", 460.0f, 110.0f, false);
        const uint64_t vca = sg.addNode(reg, "util.gain", 660.0f, 140.0f, false);
        const uint64_t po = sg.addNode(reg, "poly.audio_out", 860.0f, 140.0f, false);
        sg.setNodeParam(oscA, "detune", 0.28f, false);
        sg.setNodeParam(fltA, "cutoffHz", 2400.0f, false);
        sg.setNodeParam(fltA, "resonance", 0.34f, false);
        sg.setNodeParam(vca, "gain", 0.0f, false);
        sg.addCable(core::SignalType::CV, v, 0, oscA, 0, false);
        sg.addCable(core::SignalType::CV, v, 2, envA, 0, false);
        sg.addCable(core::SignalType::Audio, oscA, 0, fltA, 0, false);
        sg.addCable(core::SignalType::CV, envA, 0, fltA, 1, false);
        sg.addCable(core::SignalType::Audio, fltA, 0, vca, 0, false);
        sg.addCable(core::SignalType::CV, envA, 0, vca, 1, false);
        sg.addCable(core::SignalType::Audio, vca, 0, po, 0, false);
        sg.addCable(core::SignalType::Audio, vca, 0, po, 1, false);
    }

    uint64_t oscB = 0, fltB = 0, envB = 0;
    if (auto* pb = doc.findNode(polyB); pb && pb->subgraph) {
        auto& sg = *pb->subgraph;
        sg.clear(false);
        const uint64_t v = sg.addNode(reg, "poly.voice_info", 40.0f, 130.0f, false);
        oscB = sg.addNode(reg, "osc.wavetable", 240.0f, 80.0f, false);
        envB = sg.addNode(reg, "mod.adsr", 240.0f, 280.0f, false);
        fltB = sg.addNode(reg, "flt.oberheim_sem", 460.0f, 110.0f, false);
        const uint64_t vca = sg.addNode(reg, "util.gain", 660.0f, 140.0f, false);
        const uint64_t po = sg.addNode(reg, "poly.audio_out", 860.0f, 140.0f, false);
        sg.setNodeParam(oscB, "morph", 0.44f, false);
        sg.setNodeParam(fltB, "cutoffHz", 3200.0f, false);
        sg.setNodeParam(vca, "gain", 0.0f, false);
        sg.addCable(core::SignalType::CV, v, 0, oscB, 0, false);
        sg.addCable(core::SignalType::CV, v, 2, envB, 0, false);
        sg.addCable(core::SignalType::Audio, oscB, 0, fltB, 0, false);
        sg.addCable(core::SignalType::CV, envB, 0, fltB, 1, false);
        sg.addCable(core::SignalType::Audio, fltB, 0, vca, 0, false);
        sg.addCable(core::SignalType::CV, envB, 0, vca, 1, false);
        sg.addCable(core::SignalType::Audio, vca, 0, po, 0, false);
        sg.addCable(core::SignalType::Audio, vca, 0, po, 1, false);
    }

    b.setParam(xfade, "mix", 0.42f);
    b.setParam(chorus, "mix", 0.28f);
    b.setParam(delay, "timeMs", 320.0f);
    b.setParam(delay, "mix", 0.24f);
    b.setParam(reverb, "size", 0.72f);
    b.setParam(reverb, "mix", 0.30f);

    b.wireSignal(core::SignalType::Midi, midiIn, polyA, false);
    b.wireSignal(core::SignalType::Midi, midiIn, polyB, false);
    b.wirePort(core::SignalType::Audio, polyA, 0, xfade, 0);
    b.wirePort(core::SignalType::Audio, polyB, 0, xfade, 1);
    b.wireSignal(core::SignalType::Audio, xfade, chorus, true);
    b.wireSignal(core::SignalType::Audio, chorus, delay, true);
    b.wireSignal(core::SignalType::Audio, delay, reverb, true);
    b.wireSignal(core::SignalType::Audio, reverb, tap, true);
    b.wireSignal(core::SignalType::Audio, tap, out, true);

    b.addPresetManager(18.0f, 10.0f, 250.0f, 32.0f);
    b.addDiceButton(276.0f, 10.0f, 76.0f, 32.0f);
    b.addStatesAndMorpher(360.0f, 10.0f, 340.0f, 32.0f, true);
    b.addLabel(712.0f, 12.0f, 248.0f, 28.0f, title, 13.0f);

    b.addTabRack(18.0f, 52.0f, 944.0f, 28.0f, "SYNTH ENGINES|MOD & ENVELOPES|FX RACK", 0);

    // Page 0: Synth Engines
    b.addSectionPlate(18.0f, 88.0f, 464.0f, 244.0f, "LAYER A — SUPERSAW LADDER", 0xa8121926u, 0, 0);
    const uint64_t k1 = b.addKnob(32.0f, 118.0f, 84.0f, 90.0f, "DETUNE", oscA, "detune", 0.0f, 1.0f, 0.28f, 1.0f, "", "", 0, 0);
    const uint64_t k2 = b.addKnob(128.0f, 118.0f, 84.0f, 90.0f, "SPREAD", oscA, "spread", 0.0f, 1.0f, 0.7f, 1.0f, "", "", 0, 0);
    const uint64_t k3 = b.addKnob(224.0f, 118.0f, 84.0f, 90.0f, "CUTOFF A", fltA, "cutoffHz", 80.0f, 16000.0f, 2400.0f, 0.4f, "Hz", "", 0, 0);
    const uint64_t k4 = b.addKnob(320.0f, 118.0f, 84.0f, 90.0f, "RESO A", fltA, "resonance", 0.0f, 0.95f, 0.34f, 1.0f, "", "", 0, 0);
    b.addSlider(32.0f, 224.0f, 434.0f, 88.0f, false, "LAYER A <-> B BALANCE", xfade, "mix", 0.0f, 1.0f, 0.42f, "", 0, 0);

    b.addSectionPlate(498.0f, 88.0f, 464.0f, 244.0f, "LAYER B — WAVETABLE SEM", 0xa8121926u, 0, 0);
    const uint64_t k5 = b.addKnob(514.0f, 118.0f, 84.0f, 90.0f, "MORPH B", oscB, "morph", 0.0f, 1.0f, 0.44f, 1.0f, "", "", 0, 0);
    const uint64_t k6 = b.addKnob(610.0f, 118.0f, 84.0f, 90.0f, "CUTOFF B", fltB, "cutoffHz", 80.0f, 16000.0f, 3200.0f, 0.4f, "Hz", "", 0, 0);
    const uint64_t k7 = b.addKnob(706.0f, 118.0f, 84.0f, 90.0f, "SEM MODE", fltB, "morph", 0.0f, 1.0f, 0.2f, 1.0f, "", "", 0, 0);
    const uint64_t k8 = b.addKnob(802.0f, 118.0f, 84.0f, 90.0f, "MASTER", out, "gain", 0.0f, 1.5f, 0.90f, 1.0f, "", "", 0, 0);
    b.addSpectrum(514.0f, 224.0f, 434.0f, 88.0f, "DUAL ENGINE SPECTRUM");
    // NOTE: place Spectrum & Scope below tab pages so they are visible across all pages cleanly.
    doc.scene().widgets.back().tabGroupIndex = 0;
    doc.scene().widgets.back().tabPageIndex = 0;

    // Page 1: Mod & Envelopes
    b.addSectionPlate(18.0f, 88.0f, 464.0f, 244.0f, "LAYER A ENVELOPE", 0xa8121926u, 0, 1);
    b.addMseEditor(34.0f, 120.0f, 432.0f, 194.0f, envA, "LAYER A ADSR", 0, 1);
    b.addSectionPlate(498.0f, 88.0f, 464.0f, 244.0f, "LAYER B ENVELOPE", 0xa8121926u, 0, 1);
    b.addMseEditor(514.0f, 120.0f, 432.0f, 194.0f, envB, "LAYER B ADSR", 0, 1);

    // Page 2: FX Rack
    b.addSectionPlate(18.0f, 88.0f, 944.0f, 244.0f, "CHORUS, PING-PONG DELAY & FDN HALL", 0xa8121926u, 0, 2);
    b.addKnob(34.0f, 124.0f, 88.0f, 96.0f, "CHORUS", chorus, "mix", 0.0f, 1.0f, 0.28f, 1.0f, "", "", 0, 2);
    b.addKnob(136.0f, 124.0f, 88.0f, 96.0f, "CHO RATE", chorus, "rateHz", 0.05f, 6.0f, 0.8f, 1.0f, "Hz", "", 0, 2);
    b.addKnob(238.0f, 124.0f, 88.0f, 96.0f, "DLY TIME", delay, "timeMs", 20.0f, 1200.0f, 320.0f, 0.7f, "ms", "", 0, 2);
    b.addKnob(340.0f, 124.0f, 88.0f, 96.0f, "DLY FDBK", delay, "feedback", 0.0f, 0.92f, 0.38f, 1.0f, "", "", 0, 2);
    b.addKnob(442.0f, 124.0f, 88.0f, 96.0f, "DLY MIX", delay, "mix", 0.0f, 1.0f, 0.24f, 1.0f, "", "", 0, 2);
    b.addKnob(544.0f, 124.0f, 88.0f, 96.0f, "REV SIZE", reverb, "size", 0.1f, 1.0f, 0.72f, 1.0f, "", "", 0, 2);
    b.addKnob(646.0f, 124.0f, 88.0f, 96.0f, "REV MIX", reverb, "mix", 0.0f, 1.0f, 0.30f, 1.0f, "", "", 0, 2);
    b.addXyPad(750.0f, 120.0f, 196.0f, 190.0f, "SPACE x MIX", reverb, "size", delay, "mix", 0, 2);

    b.addSectionPlate(18.0f, 344.0f, 944.0f, 224.0f, "OUTPUT TELEMETRY & KEYBOARD");
    b.addScope(34.0f, 374.0f, 770.0f, 82.0f, tap, "SOLSTICE DUAL ENGINE SCOPE");
    b.addLevelMeter(816.0f, 374.0f, 130.0f, 82.0f, "OUT");
    b.addKeyboard(34.0f, 464.0f, 912.0f, 90.0f);

    b.generateFourBalancedStates({k1, k2, k3, k4, k5, k6, k7, k8});
    ShowcasePanelBuilder::applySolsticeLookTheme(doc.scene(), variant);
    return true;
}

} // namespace

void appendPhase6EShowcasePresets(std::vector<FactoryPresetEntry>& out)
{
    auto add = [&](const char* id, const char* name, const char* cat, const char* desc) {
        out.push_back(FactoryPresetEntry{id, name, cat, desc});
    };
    // 1-11: Hero & Boutique Flagships
    add("rhythm_808", "Rhythm 808", "Flagship Showcases", "Analog 808 drum machine with tape bus saturation & groove clock");
    add("nacre_reverb", "Nacre Reverb", "Flagship Showcases", "Pearlescent FDN + EMT plate shimmer reverb with macro orb");
    add("radio_ambient", "Radio Ambient", "Flagship Showcases", "Split-cockpit shortwave drift workstation with ChordStrip & step lanes");
    add("orbits_planetary", "Orbits Planetary", "Flagship Showcases", "Gravitational FM + SEM + Lorenz chaos planetary synth");
    add("pendulum_bells", "Pendulum Bells", "Flagship Showcases", "Physical modal & Karplus harmonic bell garden");
    add("pluja_storm", "Pluja Storm", "Flagship Showcases", "Frameless water caustics granular rainstorm processor");
    add("aurora_prism_keys", "Aurora Prism Keys", "Flagship Showcases", "Frameless pastel GLSL ribbon shimmer synth with 3D ceramic knobs");
    add("pixel_raid_8bit", "PIXEL RAID 8-Bit", "Flagship Showcases", "Retro pixel-art 8-bit chiptune console with segmented LED bars");
    add("solstice_dark", "Solstice Dual Synth (Dark)", "Flagship Showcases", "Dual-layer Supersaw + Wavetable flagship (Dark Studio look)");
    add("solstice_warm", "Solstice Dual Synth (Warm)", "Flagship Showcases", "Dual-layer Supersaw + Wavetable flagship (Warm Hardware look)");
    add("solstice_light", "Solstice Dual Synth (Light)", "Flagship Showcases", "Dual-layer Supersaw + Wavetable flagship (Light & Flat look)");

    appendWorkstationEntries(out);
    appendCreativeEntries(out);
    appendSynthEntries(out);
    appendEffectEntries(out);
    appendSequencerEntries(out);
    appendModularUtilEntries(out);
}

bool loadPhase6EShowcasePreset(PatchDocument& doc, const std::string& id, const nodes::NodeRegistry& reg)
{
    if (loadHeroShowcasePart1(doc, id, reg))
        return true;

    if (id == "pendulum_bells") {
        ShowcasePanelBuilder b(doc, reg);
        b.configureDocument(
            "plugit_6e_pendulum", "Pendulum Bells", "Physical Synths", "Resonant Mallet & Harmonic Pendulum",
            "PendulumBells", "PNDL", true, true, false, false,
            SceneSkinPreset::ObsidianCyan, "pendulum_phase_arcs", 0xff0d1220u, 0xffa78bfau, 980.0f, 560.0f);

        const uint64_t midiIn = b.addNode("core.midi_in", 40.0f, 150.0f);
        const uint64_t clk = b.addNode("seq.master_clock", 40.0f, 260.0f);
        const uint64_t arp = b.addNode("midi.arp_pro", 160.0f, 220.0f);
        const uint64_t noteCv = b.addNode("midi.note_to_cv", 240.0f, 150.0f);
        const uint64_t modal = b.addNode("inst.modal_perc", 360.0f, 90.0f);
        const uint64_t delay = b.addNode("fx.multitap_delay", 540.0f, 130.0f);
        const uint64_t shim = b.addNode("fx.shimmer_fdn", 740.0f, 130.0f);
        const uint64_t tap = b.addNode("util.scope_tap", 940.0f, 130.0f);
        const uint64_t out = b.addNode("core.audio_out", 1140.0f, 130.0f);

        b.setParam(modal, "decay", 2.2f);
        b.setParam(modal, "hardness", 0.58f);
        b.setParam(modal, "strikePos", 0.34f);
        b.setParam(delay, "baseMs", 240.0f);
        b.setParam(delay, "feedback", 0.44f);
        b.setParam(delay, "mix", 0.36f);
        b.setParam(shim, "mix", 0.42f);

        b.wireSignal(core::SignalType::Midi, midiIn, arp, false);
        b.wirePort(core::SignalType::CV, clk, 0, arp, 0);
        b.wireSignal(core::SignalType::Midi, arp, noteCv, false);
        b.wireSignal(core::SignalType::Midi, midiIn, noteCv, false);
        b.wirePort(core::SignalType::CV, noteCv, 0, modal, 0);
        b.wirePort(core::SignalType::CV, noteCv, 2, modal, 1);
        b.wireSignal(core::SignalType::Audio, modal, delay, true);
        b.wireSignal(core::SignalType::Audio, delay, shim, true);
        b.wireSignal(core::SignalType::Audio, shim, tap, true);
        b.wireSignal(core::SignalType::Audio, tap, out, true);

        b.addPresetManager(18.0f, 10.0f, 250.0f, 32.0f);
        b.addDiceButton(276.0f, 10.0f, 76.0f, 32.0f);
        b.addStatesAndMorpher(360.0f, 10.0f, 340.0f, 32.0f, true);
        b.addLabel(712.0f, 12.0f, 248.0f, 28.0f, "PENDULUM  //  MODAL HARMONICS", 13.0f);

        b.addSectionPlate(18.0f, 52.0f, 350.0f, 268.0f, "HARMONIC PENDULUM ORB");
        b.addShaderOrb(34.0f, 84.0f, 318.0f, 222.0f, "HARDNESS x DECAY", modal, "hardness", modal, "decay");

        b.addSectionPlate(382.0f, 52.0f, 580.0f, 268.0f, "MODAL BAR, MULTITAP & SHIMMER");
        const uint64_t k1 = b.addKnob(398.0f, 86.0f, 86.0f, 94.0f, "GEOMETRY", modal, "geometry", 0.0f, 1.0f, 0.4f);
        const uint64_t k2 = b.addKnob(498.0f, 86.0f, 86.0f, 94.0f, "RATIO", modal, "ratio", 0.5f, 4.0f, 1.0f);
        const uint64_t k3 = b.addKnob(598.0f, 86.0f, 86.0f, 94.0f, "STRIKE", modal, "strikePos", 0.05f, 0.95f, 0.34f);
        const uint64_t k4 = b.addKnob(698.0f, 86.0f, 86.0f, 94.0f, "ARP RATE", arp, "rateOrSteps", 1.0f, 16.0f, 4.0f);
        const uint64_t k5 = b.addKnob(798.0f, 86.0f, 86.0f, 94.0f, "TAP MS", delay, "baseMs", 40.0f, 800.0f, 240.0f, 0.7f, "ms");
        const uint64_t k6 = b.addKnob(398.0f, 198.0f, 86.0f, 94.0f, "DLY FDBK", delay, "feedback", 0.0f, 0.92f, 0.44f);
        const uint64_t k7 = b.addKnob(498.0f, 198.0f, 86.0f, 94.0f, "SHIM MIX", shim, "mix", 0.0f, 1.0f, 0.42f);
        const uint64_t k8 = b.addKnob(598.0f, 198.0f, 86.0f, 94.0f, "OUTPUT", out, "gain", 0.0f, 1.5f, 0.92f);
        b.addSpectrum(700.0f, 198.0f, 246.0f, 94.0f, "MODAL RESONANCE");

        b.addSectionPlate(18.0f, 334.0f, 944.0f, 214.0f, "SCOPE & KEYBOARD");
        b.addScope(34.0f, 364.0f, 780.0f, 80.0f, tap, "PENDULUM WAVE");
        b.addLevelMeter(826.0f, 364.0f, 120.0f, 80.0f, "OUT");
        b.addKeyboard(34.0f, 452.0f, 912.0f, 84.0f);

        b.generateFourBalancedStates({k1, k2, k3, k4, k5, k6, k7, k8});
        return true;
    }

    if (id == "pluja_storm") {
        ShowcasePanelBuilder b(doc, reg);
        b.configureDocument(
            "plugit_6e_pluja", "Pluja Storm", "Granular FX", "Granular Rain & Spectral Cloud",
            "PlujaStorm", "PLJA", false, false, false, false,
            SceneSkinPreset::NacrePearl, "stillwater_caustics", 0xff09171bu, 0xff7ae3d3u, 980.0f, 560.0f);
        {
            LookPackEntry e;
            e.id = "stillwater_caustics";
            e.lookJson = LookLibraryStore::makeFactoryLookJson("stillwater_caustics");
            LookLibraryStore::applyLookEntryToDocument(doc, e, false);
        }

        const uint64_t in = b.addNode("core.audio_in", 40.0f, 150.0f);
        const uint64_t clouds = b.addNode("fx.granular_clouds", 240.0f, 150.0f);
        const uint64_t blur = b.addNode("fx.spectral_blur", 460.0f, 150.0f);
        const uint64_t stretch = b.addNode("fx.paul_stretch", 680.0f, 150.0f);
        const uint64_t wid = b.addNode("flt.stereo_width", 900.0f, 150.0f);
        const uint64_t tap = b.addNode("util.scope_tap", 1100.0f, 150.0f);
        const uint64_t out = b.addNode("core.audio_out", 1300.0f, 150.0f);

        b.setParam(clouds, "density", 0.66f);
        b.setParam(clouds, "spread", 0.72f);
        b.setParam(clouds, "mix", 0.64f);
        b.setParam(blur, "mix", 0.35f);
        b.setParam(stretch, "mix", 0.25f);
        b.setParam(wid, "width", 1.38f);

        b.wireSignal(core::SignalType::Audio, in, clouds, true);
        b.wireSignal(core::SignalType::Audio, clouds, blur, true);
        b.wireSignal(core::SignalType::Audio, blur, stretch, true);
        b.wireSignal(core::SignalType::Audio, stretch, wid, true);
        b.wireSignal(core::SignalType::Audio, wid, tap, true);
        b.wireSignal(core::SignalType::Audio, tap, out, true);

        doc.scene().shaderUniformBindings = {
            {0u, clouds, "density", 0.0f, 1.0f, 1.0f},
            {1u, clouds, "spread", 0.0f, 1.0f, 1.0f},
            {2u, blur, "mix", 0.0f, 1.0f, 1.0f},
        };

        b.addPresetManager(18.0f, 12.0f, 240.0f, 32.0f);
        b.addDiceButton(266.0f, 12.0f, 76.0f, 32.0f);
        b.addStatesAndMorpher(350.0f, 12.0f, 340.0f, 32.0f, true);
        b.addLabel(704.0f, 14.0f, 258.0f, 28.0f, "P L U J A  //  S T I L L W A T E R", 12.5f);

        b.addShaderOrb(26.0f, 64.0f, 336.0f, 252.0f, "RAIN DENSITY x PITCH", clouds, "density", clouds, "pitch");

        const uint64_t k1 = b.addKnob(390.0f, 70.0f, 92.0f, 98.0f, "GRAIN SIZE", clouds, "sizeSec", 0.02f, 0.8f, 0.18f, 1.0f, "s");
        const uint64_t k2 = b.addKnob(496.0f, 70.0f, 92.0f, 98.0f, "POSITION", clouds, "position", 0.0f, 1.0f, 0.5f);
        const uint64_t k3 = b.addKnob(602.0f, 70.0f, 92.0f, 98.0f, "SPREAD", clouds, "spread", 0.0f, 1.0f, 0.72f);
        const uint64_t k4 = b.addKnob(708.0f, 70.0f, 92.0f, 98.0f, "CLOUD MIX", clouds, "mix", 0.0f, 1.0f, 0.64f);
        const uint64_t k5 = b.addKnob(814.0f, 70.0f, 92.0f, 98.0f, "BLUR MIX", blur, "mix", 0.0f, 1.0f, 0.35f);
        const uint64_t k6 = b.addKnob(390.0f, 192.0f, 92.0f, 98.0f, "STRETCH", stretch, "stretch", 1.0f, 8.0f, 2.5f);
        const uint64_t k7 = b.addKnob(496.0f, 192.0f, 92.0f, 98.0f, "STRETCH MIX", stretch, "mix", 0.0f, 1.0f, 0.25f);
        const uint64_t k8 = b.addKnob(602.0f, 192.0f, 92.0f, 98.0f, "WIDTH", wid, "width", 0.0f, 2.0f, 1.38f);
        b.addToggle(708.0f, 198.0f, 126.0f, 36.0f, "FREEZE CLOUD", clouds, "freeze");
        b.addToggle(708.0f, 246.0f, 126.0f, 36.0f, "FREEZE BLUR", blur, "freeze");
        b.addLevelMeter(848.0f, 192.0f, 110.0f, 98.0f, "OUT");

        b.addSpectrum(26.0f, 464.0f, 548.0f, 84.0f, "CLOUD SPECTRUM");
        b.addScope(590.0f, 464.0f, 368.0f, 84.0f, tap, "CAUSTIC ENVELOPE");

        b.generateFourBalancedStates({k1, k2, k3, k4, k5, k6, k7, k8});
        return true;
    }

    if (loadBoutiqueShowcasePreset(doc, id, reg)) return true;

    if (id == "solstice_dark")
        return buildSolsticeDualVariant(doc, id, reg, 0, "Solstice Dark", "SolsticeDark", "SLDK");
    if (id == "solstice_warm")
        return buildSolsticeDualVariant(doc, id, reg, 1, "Solstice Warm", "SolsticeWarm", "SLWM");
    if (id == "solstice_light")
        return buildSolsticeDualVariant(doc, id, reg, 2, "Solstice Light", "SolsticeLight", "SLLT");

    if (loadWorkstationShowcasePreset(doc, id, reg)) return true;
    if (loadCreativeShowcasePreset(doc, id, reg)) return true;
    if (loadSynthShowcasePreset(doc, id, reg)) return true;
    if (loadEffectShowcasePreset(doc, id, reg)) return true;
    if (loadSequencerShowcasePreset(doc, id, reg)) return true;
    if (loadModularUtilShowcasePreset(doc, id, reg)) return true;
    return false;
}

} // namespace plugit::model::detail
