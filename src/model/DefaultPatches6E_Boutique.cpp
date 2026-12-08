#include "plugit/model/ShowcasePanelBuilder.h"
#include "plugit/model/LookLibraryStore.h"

namespace plugit::model::detail {

namespace {

void applyFactoryLookTokens(PatchDocument& doc, const char* lookId)
{
    LookPackEntry e;
    e.id = lookId;
    e.lookJson = LookLibraryStore::makeFactoryLookJson(lookId);
    LookLibraryStore::applyLookEntryToDocument(doc, e, false);
}

void buildPolyLayerSynthGraph(
    PatchDocument& doc,
    const nodes::NodeRegistry& reg,
    uint64_t polyId,
    std::string_view oscType,
    std::string_view fltType,
    float cutoffHz,
    float res,
    float attack,
    float decay,
    float sustain,
    float release,
    uint64_t& outOsc,
    uint64_t& outFlt,
    uint64_t& outEnv)
{
    auto* polyNode = doc.findNode(polyId);
    if (!polyNode || !polyNode->subgraph)
        return;
    auto& sg = *polyNode->subgraph;
    sg.clear(false);
    const uint64_t vInfo = sg.addNode(reg, "poly.voice_info", 40.0f, 150.0f, false);
    const uint64_t osc = sg.addNode(reg, std::string(oscType), 250.0f, 90.0f, false);
    const uint64_t env = sg.addNode(reg, "mod.adsr", 250.0f, 320.0f, false);
    const uint64_t flt = sg.addNode(reg, std::string(fltType), 480.0f, 120.0f, false);
    const uint64_t vca = sg.addNode(reg, "util.gain", 690.0f, 150.0f, false);
    const uint64_t pOut = sg.addNode(reg, "poly.audio_out", 900.0f, 150.0f, false);

    sg.setNodeParam(env, "attack", attack, false);
    sg.setNodeParam(env, "decay", decay, false);
    sg.setNodeParam(env, "sustain", sustain, false);
    sg.setNodeParam(env, "release", release, false);
    sg.setNodeParam(flt, "cutoffHz", cutoffHz, false);
    sg.setNodeParam(flt, "resonance", res, false);
    sg.setNodeParam(vca, "gain", 0.0f, false);

    sg.addCable(core::SignalType::CV, vInfo, 0, osc, 0, false);
    sg.addCable(core::SignalType::CV, vInfo, 2, env, 0, false);
    sg.addCable(core::SignalType::Audio, osc, 0, flt, 0, false);
    sg.addCable(core::SignalType::CV, env, 0, flt, 1, false);
    sg.addCable(core::SignalType::Audio, flt, 0, vca, 0, false);
    sg.addCable(core::SignalType::CV, env, 0, vca, 1, false);
    sg.addCable(core::SignalType::Audio, vca, 0, pOut, 0, false);
    sg.addCable(core::SignalType::Audio, vca, 0, pOut, 1, false);

    outOsc = osc;
    outFlt = flt;
    outEnv = env;
}

} // namespace

bool loadBoutiqueShowcasePreset(PatchDocument& doc, const std::string& id, const nodes::NodeRegistry& reg)
{
    if (id == "aurora_prism_keys") {
        ShowcasePanelBuilder b(doc, reg);
        b.configureDocument(
            "plugit_6e_aurora_prism_keys", "Aurora Prism Keys", "Flagship Showcases",
            "Frameless Pastel Shimmer Poly Synth", "AuroraPrismKeys", "AURP",
            true, true, false, false,
            SceneSkinPreset::GlassLight, "aurora_ribbons", 0xffe4d8f2u, 0xffb388ebu, 980.0f, 560.0f);
        applyFactoryLookTokens(doc, "aurora_silk");

        const uint64_t midiIn = b.addNode("core.midi_in", 40.0f, 140.0f);
        const uint64_t polyId = b.addNode("core.poly_container", 220.0f, 140.0f);
        const uint64_t chorus = b.addNode("fx.chorus", 450.0f, 140.0f);
        const uint64_t shim = b.addNode("fx.shimmer_reverb", 680.0f, 140.0f);
        const uint64_t tap = b.addNode("util.scope_tap", 910.0f, 140.0f);
        const uint64_t out = b.addNode("core.audio_out", 1120.0f, 140.0f);

        uint64_t pOsc = 0, pFlt = 0, pEnv = 0;
        buildPolyLayerSynthGraph(
            doc, reg, polyId, "osc.wavetable", "flt.sallen_key",
            2800.0f, 0.28f, 0.04f, 0.45f, 0.72f, 1.15f, pOsc, pFlt, pEnv);
        b.setParam(pOsc, "morph", 0.42f);
        b.setParam(chorus, "rateHz", 0.55f);
        b.setParam(chorus, "depthMs", 5.2f);
        b.setParam(chorus, "mix", 0.42f);
        b.setParam(shim, "decay", 0.86f);
        b.setParam(shim, "shimmer", 0.54f);
        b.setParam(shim, "mix", 0.46f);

        b.wireSignal(core::SignalType::Midi, midiIn, polyId, false);
        b.wireSignal(core::SignalType::Audio, polyId, chorus, true);
        b.wireSignal(core::SignalType::Audio, chorus, shim, true);
        b.wireSignal(core::SignalType::Audio, shim, tap, true);
        b.wireSignal(core::SignalType::Audio, tap, out, true);

        doc.scene().shaderUniformBindings = {
            {0u, shim, "mix", 0.0f, 1.0f, 1.0f},
            {1u, chorus, "mix", 0.0f, 1.0f, 1.0f},
            {2u, pFlt, "cutoffHz", 120.0f, 16000.0f, 0.4f},
        };

        b.addPresetManager(24.0f, 12.0f, 240.0f, 32.0f);
        b.addDiceButton(274.0f, 12.0f, 72.0f, 32.0f);
        b.addStatesAndMorpher(356.0f, 12.0f, 320.0f, 32.0f, true);
        b.addLabel(690.0f, 12.0f, 266.0f, 32.0f, "A U R O R A  //  P R I S M  K E Y S", 12.5f);

        const uint64_t k1 = b.addKnob(34.0f, 80.0f, 102.0f, 102.0f, "WAVE MORPH", pOsc, "morph", 0.0f, 1.0f, 0.42f);
        const uint64_t k2 = b.addKnob(154.0f, 80.0f, 102.0f, 102.0f, "CHORUS RATE", chorus, "rateHz", 0.05f, 8.0f, 0.55f, 0.5f, "Hz");
        const uint64_t k3 = b.addKnob(34.0f, 198.0f, 102.0f, 102.0f, "CUTOFF", pFlt, "cutoffHz", 120.0f, 16000.0f, 2800.0f, 0.4f, "Hz");
        const uint64_t k4 = b.addKnob(154.0f, 198.0f, 102.0f, 102.0f, "RESONANCE", pFlt, "resonance", 0.0f, 0.95f, 0.28f);

        b.addShaderOrb(286.0f, 66.0f, 408.0f, 246.0f, "PRISM FILTER x SHIMMER", pFlt, "cutoffHz", shim, "shimmer");

        const uint64_t k5 = b.addKnob(724.0f, 80.0f, 102.0f, 102.0f, "CHORUS MIX", chorus, "mix", 0.0f, 1.0f, 0.42f);
        const uint64_t k6 = b.addKnob(844.0f, 80.0f, 102.0f, 102.0f, "SHIMMER", shim, "shimmer", 0.0f, 0.9f, 0.54f);
        const uint64_t k7 = b.addKnob(724.0f, 198.0f, 102.0f, 102.0f, "SPACE MIX", shim, "mix", 0.0f, 1.0f, 0.46f);
        const uint64_t k8 = b.addKnob(844.0f, 198.0f, 102.0f, 102.0f, "MASTER", out, "gain", 0.0f, 1.5f, 0.92f);

        b.addSlider(34.0f, 330.0f, 180.0f, 44.0f, false, "ATTACK", pEnv, "attack", 0.002f, 2.0f, 0.04f);
        b.addSlider(34.0f, 384.0f, 180.0f, 44.0f, false, "RELEASE", pEnv, "release", 0.02f, 4.0f, 1.15f);
        b.addSpectrum(228.0f, 328.0f, 224.0f, 100.0f, "HARMONIC HALO");
        b.addScope(464.0f, 328.0f, 350.0f, 100.0f, tap, "AURORA WAVEFORM");
        b.addLevelMeter(826.0f, 328.0f, 120.0f, 100.0f, "OUT");
        b.addKeyboard(34.0f, 444.0f, 912.0f, 98.0f);

        b.generateFourBalancedStates({k1, k2, k3, k4, k5, k6, k7, k8});
        return true;
    }

    if (id == "pixel_raid_8bit") {
        ShowcasePanelBuilder b(doc, reg);
        b.configureDocument(
            "plugit_6e_pixel_raid_8bit", "PIXEL RAID 8-Bit", "Flagship Showcases",
            "8-Bit Retro Chiptune Synth Console", "PixelRaid8Bit", "PXRD",
            true, true, false, false,
            SceneSkinPreset::ObsidianCyan, "pixel_starfield", 0xff0d0c24u, 0xff6ee7ffu, 980.0f, 560.0f);
        applyFactoryLookTokens(doc, "pixel_raid_8bit");

        const uint64_t midiIn = b.addNode("core.midi_in", 40.0f, 140.0f);
        const uint64_t polyId = b.addNode("core.poly_container", 220.0f, 140.0f);
        const uint64_t crush = b.addNode("fx.bitcrusher_pro", 450.0f, 140.0f);
        const uint64_t echo = b.addNode("fx.tape_echo", 680.0f, 140.0f);
        const uint64_t tap = b.addNode("util.scope_tap", 910.0f, 140.0f);
        const uint64_t out = b.addNode("core.audio_out", 1120.0f, 140.0f);

        uint64_t pOsc = 0, pFlt = 0, pEnv = 0;
        buildPolyLayerSynthGraph(
            doc, reg, polyId, "osc.pwm_dual", "flt.svf",
            6400.0f, 0.25f, 0.005f, 0.18f, 0.42f, 0.14f, pOsc, pFlt, pEnv);
        b.setParam(pOsc, "pw", 0.25f);
        b.setParam(pOsc, "detuneCents", 9.0f);
        b.setParam(crush, "bits", 8.0f);
        b.setParam(crush, "downsample", 4.0f);
        b.setParam(crush, "mix", 0.48f);
        b.setParam(echo, "timeMs", 180.0f);
        b.setParam(echo, "feedback", 0.28f);
        b.setParam(echo, "mix", 0.24f);

        b.wireSignal(core::SignalType::Midi, midiIn, polyId, false);
        b.wireSignal(core::SignalType::Audio, polyId, crush, true);
        b.wireSignal(core::SignalType::Audio, crush, echo, true);
        b.wireSignal(core::SignalType::Audio, echo, tap, true);
        b.wireSignal(core::SignalType::Audio, tap, out, true);

        doc.scene().shaderUniformBindings = {
            {0u, crush, "mix", 0.0f, 1.0f, 1.0f},
            {1u, pFlt, "cutoffHz", 120.0f, 16000.0f, 0.4f},
        };

        b.addPresetManager(18.0f, 12.0f, 240.0f, 32.0f);
        b.addDiceButton(266.0f, 12.0f, 74.0f, 32.0f);
        b.addStatesAndMorpher(348.0f, 12.0f, 320.0f, 32.0f, true);
        b.addLabel(680.0f, 12.0f, 282.0f, 32.0f, "P I X E L   R A I D   8 - B I T", 15.0f);

        b.addScope(18.0f, 54.0f, 718.0f, 96.0f, tap, "CHIP WAVEFORM");
        b.addShaderOrb(748.0f, 54.0f, 214.0f, 96.0f, "BIT x ECHO", crush, "bits", echo, "feedback");

        b.addSectionPlate(18.0f, 160.0f, 464.0f, 178.0f, "OSCILLATORS & TONE", 0xeb0b1026u);
        const uint64_t k1 = b.addSlider(32.0f, 188.0f, 96.0f, 140.0f, true, "PULSE A", pOsc, "pw", 0.1f, 0.9f, 0.25f);
        const uint64_t k2 = b.addSlider(142.0f, 188.0f, 96.0f, 140.0f, true, "DETUNE", pOsc, "detuneCents", -50.0f, 50.0f, 9.0f);
        const uint64_t k3 = b.addSlider(252.0f, 188.0f, 96.0f, 140.0f, true, "CUTOFF", pFlt, "cutoffHz", 120.0f, 16000.0f, 6400.0f);
        const uint64_t k4 = b.addSlider(362.0f, 188.0f, 96.0f, 140.0f, true, "RES", pFlt, "resonance", 0.0f, 0.95f, 0.25f);

        b.addSectionPlate(496.0f, 160.0f, 466.0f, 178.0f, "ENVELOPE", 0xeb0b1026u);
        const uint64_t k5 = b.addSlider(512.0f, 188.0f, 96.0f, 140.0f, true, "ATTACK", pEnv, "attack", 0.002f, 2.0f, 0.005f);
        const uint64_t k6 = b.addSlider(624.0f, 188.0f, 96.0f, 140.0f, true, "DECAY", pEnv, "decay", 0.01f, 2.0f, 0.18f);
        const uint64_t k7 = b.addSlider(736.0f, 188.0f, 96.0f, 140.0f, true, "SUSTAIN", pEnv, "sustain", 0.0f, 1.0f, 0.42f);
        const uint64_t k8 = b.addSlider(848.0f, 188.0f, 96.0f, 140.0f, true, "RELEASE", pEnv, "release", 0.01f, 2.5f, 0.14f);

        b.addSectionPlate(18.0f, 348.0f, 944.0f, 114.0f, "CRUSH, CHIP FX & OUTPUT", 0xeb0b1026u);
        b.addSlider(32.0f, 374.0f, 108.0f, 82.0f, true, "BITS", crush, "bits", 1.0f, 24.0f, 8.0f);
        b.addSlider(152.0f, 374.0f, 108.0f, 82.0f, true, "RATE HOLD", crush, "downsample", 1.0f, 64.0f, 4.0f);
        b.addSlider(272.0f, 374.0f, 108.0f, 82.0f, true, "CRUSH MIX", crush, "mix", 0.0f, 1.0f, 0.48f);
        b.addSlider(392.0f, 374.0f, 108.0f, 82.0f, true, "ECHO MS", echo, "timeMs", 20.0f, 1000.0f, 180.0f);
        b.addSlider(512.0f, 374.0f, 108.0f, 82.0f, true, "FEEDBACK", echo, "feedback", 0.0f, 0.95f, 0.28f);
        b.addSlider(632.0f, 374.0f, 108.0f, 82.0f, true, "ECHO MIX", echo, "mix", 0.0f, 1.0f, 0.24f);
        b.addSlider(752.0f, 374.0f, 108.0f, 82.0f, true, "VOLUME", out, "gain", 0.0f, 1.5f, 0.95f);
        b.addLevelMeter(872.0f, 374.0f, 76.0f, 82.0f, "OUT");

        b.addKeyboard(18.0f, 472.0f, 944.0f, 76.0f);

        b.generateFourBalancedStates({k1, k2, k3, k4, k5, k6, k7, k8});
        return true;
    }

    return false;
}

} // namespace plugit::model::detail
