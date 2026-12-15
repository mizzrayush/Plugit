#include "plugit/model/FactoryPresetCapture.h"
#include "plugit/model/ShowcasePanelBuilder.h"

namespace plugit::model::detail {

std::string solarisBackgroundGlsl();
std::string solarisCoronaOrbGlsl();

namespace {

uint64_t addSolarisSection(
    PatchDocument& doc,
    float x,
    float y,
    float w,
    float h,
    std::string title,
    uint32_t accentCol,
    uint32_t fillCol)
{
    SceneWidgetModel card;
    card.id = doc.allocateId();
    card.kind = SceneWidgetKind::Shape;
    card.label = title.empty() ? "Card" : title;
    card.shapeType = 0;
    card.x = x;
    card.y = y;
    card.w = w;
    card.h = h;
    card.cornerRadius = 12.0f;
    card.strokeWidth = 1.15f;
    card.bgColor = fillCol;
    card.accentColor = accentCol;
    card.locked = true;
    doc.addSceneWidget(std::move(card), false);

    if (!title.empty()) {
        SceneWidgetModel lbl;
        lbl.id = doc.allocateId();
        lbl.kind = SceneWidgetKind::Label;
        lbl.label = std::move(title);
        lbl.x = x + 12.0f;
        lbl.y = y + 6.0f;
        lbl.w = w - 24.0f;
        lbl.h = 18.0f;
        lbl.fontSize = 10.5f;
        lbl.textColor = accentCol;
        lbl.bgColor = 0x00000000u;
        lbl.locked = true;
        doc.addSceneWidget(std::move(lbl), false);
    }
    return doc.scene().widgets.back().id;
}

uint64_t addSolarisKnob(
    ShowcasePanelBuilder& b,
    PatchDocument& doc,
    float x,
    float y,
    std::string label,
    uint64_t nodeId,
    std::string paramName,
    std::string exposedId,
    float minV,
    float maxV,
    float defV,
    float skew,
    std::string unit,
    std::string style,
    uint32_t accentCol)
{
    const uint64_t id = b.addKnob(
        x, y, 72.0f, 114.0f, label, nodeId, paramName,
        minV, maxV, defV, skew, unit, label + " modulation control", -1, -1, true);
    if (auto* w = doc.scene().findWidget(id)) {
        w->accentColor = accentCol;
        w->widgetStyle = std::move(style);
        w->binding.exposedParamId = std::move(exposedId);
    }
    return id;
}

struct SolarisVoiceIds {
    uint64_t wtId = 0;
    uint64_t fmId = 0;
    uint64_t subId = 0;
    uint64_t vowelId = 0;
    uint64_t svfId = 0;
    uint64_t envId = 0;
    uint64_t chorusId = 0;
    uint64_t cloudId = 0;
    uint64_t delayId = 0;
    uint64_t tapeId = 0;
    uint64_t shimId = 0;
    uint64_t outId = 0;
};

struct SolarisSnapshotSpec {
    const char* name;
    const char* category;
    float wtMorph;
    float fmIndex;
    float vowel;
    float cutoffHz;
    float cloudMix;
    float cloudDensity;
    float cloudPitch;
    float delayMix;
    float attack;
    float release;
    float shimmer;
    float reverbMix;
};

void applySnapshotParams(PatchDocument& doc, const SolarisVoiceIds& v, const SolarisSnapshotSpec& s)
{
    doc.setNodeParam(v.wtId, "morph", s.wtMorph, false);
    doc.setNodeParam(v.fmId, "index", s.fmIndex, false);
    doc.setNodeParam(v.vowelId, "vowel", s.vowel, false);
    doc.setNodeParam(v.svfId, "cutoffHz", s.cutoffHz, false);
    doc.setNodeParam(v.cloudId, "mix", s.cloudMix, false);
    doc.setNodeParam(v.cloudId, "density", s.cloudDensity, false);
    doc.setNodeParam(v.cloudId, "pitch", s.cloudPitch, false);
    doc.setNodeParam(v.delayId, "mix", s.delayMix, false);
    doc.setNodeParam(v.envId, "attack", s.attack, false);
    doc.setNodeParam(v.envId, "release", s.release, false);
    doc.setNodeParam(v.shimId, "shimmer", s.shimmer, false);
    doc.setNodeParam(v.shimId, "mix", s.reverbMix, false);
}

} // namespace

bool loadSolarisCloudShowcase(PatchDocument& doc, const std::string& presetId, const nodes::NodeRegistry& reg)
{
    if (presetId != "solaris_bioluminescent_cloud")
        return false;

    ShowcasePanelBuilder b(doc, reg);
    b.configureDocument(
        "plugit_solaris_bioluminescent_cloud",
        "SOLARIS — Bioluminescent Cloud",
        "Synth",
        "instrument",
        "SolarisCloud",
        "Sola",
        true,
        true,
        false,
        false,
        SceneSkinPreset::ObsidianCyan,
        "custom",
        0xff050912u,
        0xff2dd4bfu,
        1040.0f,
        600.0f);

    auto& sc = doc.scene();
    sc.useWebViewUi = false;
    sc.gpuShaderEnabled = true;
    sc.shaderPresetId = "custom";
    sc.customFragmentShader = solarisBackgroundGlsl();
    sc.layoutStyle = "frameless_shader";
    sc.showSectionPlates = false;
    sc.headerStyle = "none";
    sc.borderRadiusPx = 12.0f;
    sc.borderOpacity = 0.22f;
    sc.knobStyle = "luminous_arc";
    sc.keyboardStyle = "frosted_scale";
    sc.meterStyle = "seg_led";
    sc.plateColor = 0x9208101cu;
    sc.textColor = 0xfff0f6fcu;
    sc.activeDevicePresetName = "Bioluminescent Choir";
    sc.activeDevicePresetCategory = "Synth";

    // Top-level 16-voice stereo granular cloud & shimmer synth graph
    SolarisVoiceIds v{};
    const uint64_t midiId = b.addNode("core.midi_in", 40.0f, 180.0f, "MIDI In");
    const uint64_t polyId = b.addNode("core.poly_container", 260.0f, 160.0f, "Prism Choir (16v)");
    v.chorusId = b.addNode("fx.chorus", 500.0f, 160.0f, "Tidal Chorus");
    v.cloudId  = b.addNode("fx.granular_clouds", 730.0f, 160.0f, "Biolum Cloud");
    v.delayId  = b.addNode("fx.ping_pong_delay", 970.0f, 160.0f, "Solar Echo");
    v.tapeId   = b.addNode("fx.tape_sat", 1200.0f, 160.0f, "Warm Glow");
    v.shimId   = b.addNode("fx.shimmer_reverb", 1430.0f, 160.0f, "Deep Halo");
    const uint64_t tapId = b.addNode("util.scope_tap", 1660.0f, 160.0f, "Spectral Tap");
    v.outId    = b.addNode("core.audio_out", 1890.0f, 160.0f, "Master Out");

    b.setParam(polyId, "voices", 16.0f);
    b.setParam(polyId, "gain", 0.80f);
    b.setParam(v.chorusId, "rateHz", 0.42f);
    b.setParam(v.chorusId, "depthMs", 6.2f);
    b.setParam(v.chorusId, "mix", 0.40f);

    b.setParam(v.cloudId, "position", 0.38f);
    b.setParam(v.cloudId, "sizeSec", 0.16f);
    b.setParam(v.cloudId, "density", 28.0f);
    b.setParam(v.cloudId, "pitch", 12.0f);
    b.setParam(v.cloudId, "spread", 0.78f);
    b.setParam(v.cloudId, "mix", 0.48f);

    b.setParam(v.delayId, "timeMs", 410.0f);
    b.setParam(v.delayId, "feedback", 0.44f);
    b.setParam(v.delayId, "mix", 0.30f);

    b.setParam(v.tapeId, "drive", 1.45f);
    b.setParam(v.tapeId, "bias", 0.14f);
    b.setParam(v.tapeId, "hfRolloff", 0.24f);
    b.setParam(v.tapeId, "mix", 0.40f);

    b.setParam(v.shimId, "decay", 0.88f);
    b.setParam(v.shimId, "shimmer", 0.56f);
    b.setParam(v.shimId, "toneHz", 7800.0f);
    b.setParam(v.shimId, "mix", 0.52f);
    b.setParam(v.outId, "gain", 0.84f);

    doc.addCable(core::SignalType::Midi, midiId, 0, polyId, 0, false);
    b.wireSignal(core::SignalType::Audio, polyId, v.chorusId, true);
    b.wireSignal(core::SignalType::Audio, v.chorusId, v.cloudId, true);
    b.wireSignal(core::SignalType::Audio, v.cloudId, v.delayId, true);
    b.wireSignal(core::SignalType::Audio, v.delayId, v.tapeId, true);
    b.wireSignal(core::SignalType::Audio, v.tapeId, v.shimId, true);
    b.wireSignal(core::SignalType::Audio, v.shimId, tapId, true);
    b.wireSignal(core::SignalType::Audio, tapId, v.outId, true);

    // 16-Voice polyphonic Wavetable + Crystal FM + Formant Vowel + ZDF SVF engine
    if (auto* polyNode = doc.findNode(polyId); polyNode && polyNode->subgraph) {
        auto& sg = *polyNode->subgraph;
        sg.clear(false);
        const uint64_t vInfo = sg.addNode(reg, "poly.voice_info", 40.0f, 180.0f, false);
        v.wtId    = sg.addNode(reg, "osc.wavetable", 280.0f, 40.0f, false);
        v.fmId    = sg.addNode(reg, "osc.fm2", 280.0f, 180.0f, false);
        v.subId   = sg.addNode(reg, "osc.sub", 280.0f, 320.0f, false);
        v.envId   = sg.addNode(reg, "mod.adsr", 280.0f, 460.0f, false);
        v.vowelId = sg.addNode(reg, "flt.vowel", 540.0f, 100.0f, false);
        v.svfId   = sg.addNode(reg, "flt.svf", 760.0f, 180.0f, false);
        const uint64_t vcaId = sg.addNode(reg, "util.gain", 980.0f, 180.0f, false);
        const uint64_t pOut  = sg.addNode(reg, "poly.audio_out", 1200.0f, 180.0f, false);

        sg.setNodeParam(v.wtId, "morph", 0.46f, false);
        sg.setNodeParam(v.wtId, "level", 0.72f, false);
        sg.setNodeParam(v.fmId, "ratio", 3.0f, false);
        sg.setNodeParam(v.fmId, "index", 1.60f, false);
        sg.setNodeParam(v.fmId, "feedback", 0.16f, false);
        sg.setNodeParam(v.fmId, "level", 0.34f, false);
        sg.setNodeParam(v.subId, "octavesDown", 1.0f, false);
        sg.setNodeParam(v.subId, "squareMix", 0.18f, false);
        sg.setNodeParam(v.subId, "level", 0.30f, false);

        sg.setNodeParam(v.envId, "attack", 0.38f, false);
        sg.setNodeParam(v.envId, "decay", 0.90f, false);
        sg.setNodeParam(v.envId, "sustain", 0.78f, false);
        sg.setNodeParam(v.envId, "release", 1.65f, false);

        sg.setNodeParam(v.vowelId, "vowel", 0.36f, false);
        sg.setNodeParam(v.vowelId, "resonance", 0.78f, false);
        sg.setNodeParam(v.svfId, "mode", 0.0f, false);
        sg.setNodeParam(v.svfId, "cutoffHz", 3200.0f, false);
        sg.setNodeParam(v.svfId, "resonance", 0.28f, false);
        sg.setNodeParam(vcaId, "gain", 0.0f, false); // Envelope-gated -> silent at idle

        sg.addCable(core::SignalType::CV, vInfo, 0, v.wtId, 0, false);
        sg.addCable(core::SignalType::CV, vInfo, 0, v.fmId, 0, false);
        sg.addCable(core::SignalType::CV, vInfo, 0, v.subId, 0, false);
        sg.addCable(core::SignalType::CV, vInfo, 2, v.envId, 0, false);

        sg.addCable(core::SignalType::Audio, v.wtId, 0, v.vowelId, 0, false);
        sg.addCable(core::SignalType::Audio, v.vowelId, 0, v.svfId, 0, false);
        sg.addCable(core::SignalType::Audio, v.fmId, 0, v.svfId, 0, false);
        sg.addCable(core::SignalType::Audio, v.subId, 0, v.svfId, 0, false);
        sg.addCable(core::SignalType::CV, v.envId, 0, v.svfId, 1, false);

        sg.addCable(core::SignalType::Audio, v.svfId, 0, vcaId, 0, false);
        sg.addCable(core::SignalType::CV, v.envId, 0, vcaId, 1, false);
        sg.addCable(core::SignalType::Audio, vcaId, 0, pOut, 0, false);
        sg.addCable(core::SignalType::Audio, vcaId, 0, pOut, 1, false);
    }

    // Bind u_param0..u_param7 to live DSP nodes for audio+parameter-reactive GLSL shaders
    sc.shaderUniformBindings = {
        {0, v.vowelId, "vowel",     0.0f,   1.0f,     1.0f},
        {1, v.cloudId, "mix",       0.0f,   1.0f,     1.0f},
        {2, v.shimId,  "shimmer",   0.0f,   0.9f,     1.0f},
        {3, v.svfId,   "cutoffHz",  20.0f,  20000.0f, 0.35f},
        {4, v.wtId,    "morph",     0.0f,   1.0f,     1.0f},
        {5, v.cloudId, "density",   2.0f,   65.0f,    0.6f},
        {6, v.cloudId, "pitch",     -24.0f, 24.0f,    1.0f},
        {7, v.envId,   "release",   0.001f, 8.0f,     0.4f}
    };

    // Header Bar (y = 12..54)
    addSolarisSection(doc, 16.0f, 12.0f, 1008.0f, 42.0f, "", 0xff2dd4bfu, 0xb808111eu);
    {
        SceneWidgetModel title;
        title.id = doc.allocateId();
        title.kind = SceneWidgetKind::Label;
        title.label = "S O L A R I S";
        title.x = 28.0f; title.y = 16.0f; title.w = 126.0f; title.h = 34.0f;
        title.fontSize = 16.5f;
        title.textColor = 0xfff8fafcu;
        title.bgColor = 0x00000000u;
        title.locked = true;
        doc.addSceneWidget(std::move(title), false);

        SceneWidgetModel badge;
        badge.id = doc.allocateId();
        badge.kind = SceneWidgetKind::Label;
        badge.label = "BIOLUMINESCENT CLOUD";
        badge.x = 156.0f; badge.y = 21.0f; badge.w = 164.0f; badge.h = 24.0f;
        badge.fontSize = 10.0f;
        badge.textColor = 0xff2dd4bfu;
        badge.bgColor = 0x262dd4bfu;
        badge.cornerRadius = 8.0f;
        badge.locked = true;
        doc.addSceneWidget(std::move(badge), false);
    }
    b.addPresetManager(330.0f, 18.0f, 316.0f, 30.0f);
    b.addDiceButton(656.0f, 18.0f, 34.0f, 30.0f, "Morph Random Soundscape");
    {
        SceneWidgetModel chords;
        chords.id = doc.allocateId();
        chords.kind = SceneWidgetKind::ChordStrip;
        chords.label = "CHORD";
        chords.itemsList = "Cmaj9|Am9|Fmaj9|Dm9|Em9|G6/9";
        chords.x = 700.0f; chords.y = 18.0f; chords.w = 312.0f; chords.h = 30.0f;
        chords.accentColor = 0xfff59e0bu;
        chords.bgColor = 0x900b1526u;
        doc.addSceneWidget(std::move(chords), false);
    }

    // Hero Row (y = 66..312): 3D Raymarched GLSL Stage + 2D Morph Pad + Live Spectral Analyzer
    addSolarisSection(doc, 16.0f, 66.0f, 404.0f, 246.0f, "BIOLUMINESCENT CORE  (DRAG VOWEL X / CLOUD Y)", 0xff2dd4bfu, 0xa8070f1bu);
    {
        SceneWidgetModel vp;
        vp.id = doc.allocateId();
        vp.kind = SceneWidgetKind::ShaderViewport;
        vp.label = "Solaris Core";
        vp.x = 24.0f; vp.y = 96.0f; vp.w = 388.0f; vp.h = 208.0f;
        vp.cornerRadius = 10.0f;
        vp.accentColor = 0xff2dd4bfu;
        vp.shaderPresetId = "custom";
        vp.customFragmentShader = solarisCoronaOrbGlsl();
        vp.binding = {vp.id, v.vowelId, "vowel", "vowel", "Formant Vowel", -1, 0.0f, 1.0f, 0.36f, 1.0f, ""};
        vp.bindingY = {vp.id, v.cloudId, "mix", "cloud_mix", "Cloud Mix", -1, 0.0f, 1.0f, 0.48f, 1.0f, ""};
        doc.addSceneWidget(std::move(vp), false);
    }

    addSolarisSection(doc, 432.0f, 66.0f, 264.0f, 246.0f, "CONSTELLATION MORPH PAD", 0xfff59e0bu, 0xa8070f1bu);
    {
        SceneWidgetModel morphPad;
        morphPad.id = doc.allocateId();
        morphPad.kind = SceneWidgetKind::StateMorpher;
        morphPad.label = "Constellation Morph";
        morphPad.x = 444.0f; morphPad.y = 96.0f; morphPad.w = 240.0f; morphPad.h = 164.0f;
        morphPad.accentColor = 0xfff59e0bu;
        morphPad.bgColor = 0x900b1322u;
        morphPad.cornerRadius = 10.0f;
        doc.addSceneWidget(std::move(morphPad), false);

        SceneWidgetModel statesBar;
        statesBar.id = doc.allocateId();
        statesBar.kind = SceneWidgetKind::States;
        statesBar.label = "Snapshot";
        statesBar.x = 444.0f; statesBar.y = 268.0f; statesBar.w = 240.0f; statesBar.h = 34.0f;
        statesBar.accentColor = 0xfff59e0bu;
        statesBar.bgColor = 0x900b1322u;
        doc.addSceneWidget(std::move(statesBar), false);
    }

    addSolarisSection(doc, 708.0f, 66.0f, 316.0f, 246.0f, "HARMONIC FIELD & OUT", 0xfff472b6u, 0xa8070f1bu);
    b.addSpectrum(720.0f, 96.0f, 256.0f, 114.0f, "SPECTRUM 64-BIN");
    b.addScope(720.0f, 218.0f, 256.0f, 86.0f, tapId, "STEREO WAVE");
    if (const uint64_t mId = b.addLevelMeter(986.0f, 96.0f, 26.0f, 208.0f, "OUT")) {
        if (auto* w = doc.scene().findWidget(mId)) {
            w->scopeNodeId = tapId;
            w->widgetStyle = "seg_led";
            w->accentColor = 0xff2dd4bfu;
        }
    }

    // 3 Translucent Control Decks (y = 324..484)
    addSolarisSection(doc, 16.0f, 324.0f, 328.0f, 160.0f, "GLASS & FORMANT", 0xff2dd4bfu, 0xa808111du);
    addSolarisKnob(b, doc, 26.0f,  358.0f, "Glass Morph", v.wtId,    "morph",    "wt_morph",  0.0f,  1.0f,     0.46f,   1.0f,  "",   "luminous_arc",    0xff2dd4bfu);
    addSolarisKnob(b, doc, 106.0f, 358.0f, "Prism FM",    v.fmId,    "index",    "fm_index",  0.0f,  8.0f,     1.60f,   0.5f,  "",   "luminous_arc",    0xff38bdf8u);
    addSolarisKnob(b, doc, 186.0f, 358.0f, "Vowel A-U",   v.vowelId, "vowel",    "vowel",     0.0f,  1.0f,     0.36f,   1.0f,  "",   "led_ring_dotted", 0xff2dd4bfu);
    addSolarisKnob(b, doc, 266.0f, 358.0f, "ZDF Cutoff",  v.svfId,   "cutoffHz", "cutoff",    20.0f, 20000.0f, 3200.0f, 0.35f, "Hz", "luminous_arc",    0xff38bdf8u);

    addSolarisSection(doc, 356.0f, 324.0f, 328.0f, 160.0f, "GRANULAR CLOUD", 0xfff59e0bu, 0xa808111du);
    addSolarisKnob(b, doc, 366.0f, 358.0f, "Cloud Mix",   v.cloudId, "mix",      "cloud_mix", 0.0f,  1.0f,     0.48f,   1.0f,  "",   "luminous_arc",    0xfff59e0bu);
    addSolarisKnob(b, doc, 446.0f, 358.0f, "Density",     v.cloudId, "density",  "density",   2.0f,  65.0f,    28.0f,   0.6f,  "Hz", "led_ring_dotted", 0xfffbbf24u);
    addSolarisKnob(b, doc, 526.0f, 358.0f, "Grain Pitch", v.cloudId, "pitch",    "g_pitch",   -24.0f, 24.0f,   12.0f,   1.0f,  "st", "luminous_arc",    0xfff59e0bu);
    addSolarisKnob(b, doc, 606.0f, 358.0f, "Solar Echo",  v.delayId, "mix",      "delay_mix", 0.0f,  1.0f,     0.30f,   1.0f,  "",   "luminous_arc",    0xfffbbf24u);

    addSolarisSection(doc, 696.0f, 324.0f, 328.0f, 160.0f, "ENVELOPE & HALO", 0xfff472b6u, 0xa808111du);
    addSolarisKnob(b, doc, 706.0f, 358.0f, "Bloom Att",   v.envId,   "attack",   "attack",    0.001f, 5.0f,    0.38f,   0.4f,  "s",  "luminous_arc",    0xfff472b6u);
    addSolarisKnob(b, doc, 786.0f, 358.0f, "Tail Rel",    v.envId,   "release",  "release",   0.001f, 8.0f,    1.65f,   0.4f,  "s",  "luminous_arc",    0xfff472b6u);
    addSolarisKnob(b, doc, 866.0f, 358.0f, "Shimmer",     v.shimId,  "shimmer",  "shimmer",   0.0f,  0.9f,     0.56f,   1.0f,  "",   "led_ring_dotted", 0xffe879f9u);
    addSolarisKnob(b, doc, 946.0f, 358.0f, "Halo Space",  v.shimId,  "mix",      "rev_mix",   0.0f,  1.0f,     0.52f,   1.0f,  "",   "luminous_arc",    0xffe879f9u);

    // Bottom Translucent Frosted Keyboard (y = 496..588)
    addSolarisSection(doc, 16.0f, 496.0f, 1008.0f, 92.0f, "", 0xff2dd4bfu, 0xa8060d18u);
    if (const uint64_t kbId = b.addKeyboard(24.0f, 504.0f, 992.0f, 76.0f)) {
        if (auto* kb = doc.scene().findWidget(kbId)) {
            kb->widgetStyle = "frosted_scale";
            kb->accentColor = 0xff2dd4bfu;
        }
    }

    // 6 Morphable Soundscapes + 8 Exportable Factory Bank Presets
    static constexpr SolarisSnapshotSpec kBankPresets[8] = {
        {"Bioluminescent Choir", "Pads",    0.46f, 1.60f, 0.36f, 3200.0f, 0.48f, 28.0f,  12.0f, 0.30f, 0.38f, 1.65f, 0.56f, 0.52f},
        {"Liquid Glass Harp",    "Keys",    0.18f, 2.40f, 0.14f, 6400.0f, 0.32f, 42.0f,  12.0f, 0.36f, 0.008f,0.95f, 0.44f, 0.42f},
        {"Abyssal Cloud Drift",  "Ambient", 0.78f, 0.90f, 0.68f, 1650.0f, 0.72f, 18.0f,   7.0f, 0.46f, 0.72f, 3.20f, 0.74f, 0.68f},
        {"Solar Cathedral",      "Pads",    0.64f, 3.10f, 0.52f, 4800.0f, 0.54f, 36.0f,  12.0f, 0.38f, 0.44f, 2.40f, 0.80f, 0.64f},
        {"Coral Shimmer Bell",   "Pluck",   0.12f, 3.80f, 0.22f, 8200.0f, 0.40f, 52.0f,  24.0f, 0.42f, 0.005f,1.15f, 0.68f, 0.46f},
        {"Deep Ocean Pad",       "Bass",    0.88f, 0.65f, 0.84f, 920.0f,  0.34f, 12.0f, -12.0f, 0.24f, 0.55f, 2.10f, 0.28f, 0.40f},
        {"Aurora Breath Organ",  "Keys",    0.52f, 1.25f, 0.44f, 4100.0f, 0.44f, 30.0f,   0.0f, 0.28f, 0.06f, 1.25f, 0.48f, 0.48f},
        {"Celestial Sub Octaves","Ambient", 0.70f, 2.10f, 0.62f, 2300.0f, 0.64f, 22.0f,  12.0f, 0.50f, 0.90f, 3.80f, 0.82f, 0.72f}
    };

    FactoryPresetBank exportBank;
    for (int i = 0; i < 8; ++i) {
        applySnapshotParams(doc, v, kBankPresets[i]);
        if (i < 6)
            doc.captureStatesSnapshot(kBankPresets[i].name, false);

        FactoryPresetSpec spec;
        spec.id = "solaris_" + std::to_string(i + 1);
        spec.name = kBankPresets[i].name;
        spec.category = kBankPresets[i].category;
        spec.author = "Plugit Factory";
        spec.isDefault = (i == 0);
        spec.includeInExport = true;
        (void)captureFactoryPreset(doc, spec);
        (void)exportBank.addPreset(std::move(spec));
    }
    doc.recallStatesSnapshot(0, false);
    (void)exportBank.setDefaultPresetIndex(0);
    doc.setExportFactoryBank(std::move(exportBank), false);

    return true;
}

} // namespace plugit::model::detail
