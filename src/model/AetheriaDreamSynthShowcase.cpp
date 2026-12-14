#include "plugit/model/ShowcasePanelBuilder.h"

namespace plugit::model::detail {

std::string aetheriaWebUiHtml();
std::string aetheriaWebUiCss();
std::string aetheriaWebUiJs();

namespace {

void addAetheriaBoundKnob(
    PatchDocument& doc,
    uint64_t nodeId,
    std::string paramName,
    std::string exposedId,
    std::string label,
    int32_t slot,
    float x,
    float y,
    float minV,
    float maxV,
    float defV,
    float skew,
    std::string unit,
    uint32_t accentCol)
{
    SceneWidgetModel w;
    w.id = doc.allocateId();
    w.kind = SceneWidgetKind::RotaryKnob;
    w.label = std::move(label);
    w.x = x;
    w.y = y;
    w.w = 78.0f;
    w.h = 92.0f;
    w.accentColor = accentCol;
    w.widgetStyle = "luminous_arc";
    w.binding = {
        w.id,
        nodeId,
        std::move(paramName),
        std::move(exposedId),
        w.label,
        slot,
        minV,
        maxV,
        defV,
        skew,
        std::move(unit)
    };
    doc.addSceneWidget(std::move(w), false);
}

} // namespace

bool loadAetheriaDreamSynthShowcase(PatchDocument& doc, const std::string& presetId, const nodes::NodeRegistry& reg)
{
    if (presetId != "aetheria_dream_synth")
        return false;

    ShowcasePanelBuilder b(doc, reg);
    b.configureDocument(
        "plugit_aetheria_dream_synth",
        "AETHERIA — Dream Synth",
        "Synth",
        "instrument",
        "AetheriaDreamSynth",
        "Aeth",
        true,
        true,
        false,
        false,
        SceneSkinPreset::ObsidianCyan,
        "aurora_ribbon",
        0xff060811u,
        0xff38bdf8u,
        1120.0f,
        680.0f);

    // Enable hardware-accelerated WebView2 UI paired with live 3D Prism + Spectral Filter
    auto& sc = doc.scene();
    sc.useWebViewUi = true;
    sc.gpuShaderEnabled = false;
    sc.webUiHtml = aetheriaWebUiHtml();
    sc.webUiCss = aetheriaWebUiCss();
    sc.webUiJs = aetheriaWebUiJs();

    // Top-level 16-voice stereo Dream Synth rack
    const uint64_t midiId = b.addNode("core.midi_in", 40.0f, 180.0f, "MIDI In");
    const uint64_t polyId = b.addNode("core.poly_container", 260.0f, 160.0f, "Dream Voices (16v)");
    const uint64_t choId  = b.addNode("fx.chorus", 500.0f, 160.0f, "Ensemble Chorus");
    const uint64_t dlyId  = b.addNode("fx.ping_pong_delay", 730.0f, 160.0f, "Nebula Echo");
    const uint64_t satId  = b.addNode("fx.tape_sat", 960.0f, 160.0f, "Tape Warmth");
    const uint64_t shmId  = b.addNode("fx.shimmer_reverb", 1190.0f, 160.0f, "Shimmer Space");
    const uint64_t tapId  = b.addNode("util.scope_tap", 1420.0f, 160.0f, "Spectral Tap");
    const uint64_t outId  = b.addNode("core.audio_out", 1650.0f, 160.0f, "Master Out");

    b.setParam(polyId, "voices", 16.0f);
    b.setParam(polyId, "gain", 0.78f);

    b.setParam(choId, "rateHz", 0.55f);
    b.setParam(choId, "depthMs", 5.8f);
    b.setParam(choId, "mix", 0.42f);

    b.setParam(dlyId, "timeMs", 380.0f);
    b.setParam(dlyId, "feedback", 0.46f);
    b.setParam(dlyId, "mix", 0.32f);

    b.setParam(satId, "drive", 1.60f);
    b.setParam(satId, "bias", 0.18f);
    b.setParam(satId, "hfRolloff", 0.28f);
    b.setParam(satId, "mix", 0.45f);

    b.setParam(shmId, "decay", 0.86f);
    b.setParam(shmId, "shimmer", 0.52f);
    b.setParam(shmId, "toneHz", 7200.0f);
    b.setParam(shmId, "mix", 0.48f);

    b.setParam(outId, "gain", 0.82f);

    doc.addCable(core::SignalType::Midi, midiId, 0, polyId, 0, false);
    doc.addCable(core::SignalType::Audio, polyId, 0, choId, 0, false);
    doc.addCable(core::SignalType::Audio, polyId, 1, choId, 1, false);
    doc.addCable(core::SignalType::Audio, choId, 0, dlyId, 0, false);
    doc.addCable(core::SignalType::Audio, choId, 1, dlyId, 1, false);
    doc.addCable(core::SignalType::Audio, dlyId, 0, satId, 0, false);
    doc.addCable(core::SignalType::Audio, dlyId, 1, satId, 1, false);
    doc.addCable(core::SignalType::Audio, satId, 0, shmId, 0, false);
    doc.addCable(core::SignalType::Audio, satId, 1, shmId, 1, false);
    doc.addCable(core::SignalType::Audio, shmId, 0, tapId, 0, false);
    doc.addCable(core::SignalType::Audio, shmId, 1, tapId, 1, false);
    doc.addCable(core::SignalType::Audio, tapId, 0, outId, 0, false);
    doc.addCable(core::SignalType::Audio, tapId, 1, outId, 1, false);

    // 16-Voice polyphonic DSP voice architecture
    auto* polyNode = doc.findNode(polyId);
    uint64_t sawId = 0, fmId = 0, subId = 0, fltId = 0, envId = 0;
    if (polyNode && polyNode->subgraph) {
        auto& sg = *polyNode->subgraph;
        sg.clear(false);
        const uint64_t vInfo = sg.addNode(reg, "poly.voice_info", 40.0f, 180.0f, false);
        sawId = sg.addNode(reg, "osc.supersaw", 290.0f, 50.0f, false);
        fmId  = sg.addNode(reg, "osc.fm2", 290.0f, 190.0f, false);
        subId = sg.addNode(reg, "osc.sub", 290.0f, 330.0f, false);
        envId = sg.addNode(reg, "mod.adsr", 290.0f, 470.0f, false);
        fltId = sg.addNode(reg, "flt.svf", 570.0f, 170.0f, false);
        const uint64_t vcaId = sg.addNode(reg, "util.gain", 810.0f, 180.0f, false);
        const uint64_t pOut  = sg.addNode(reg, "poly.audio_out", 1040.0f, 180.0f, false);

        sg.setNodeParam(sawId, "detune", 0.38f, false);
        sg.setNodeParam(sawId, "spread", 0.72f, false);
        sg.setNodeParam(sawId, "level", 0.68f, false);

        sg.setNodeParam(fmId, "ratio", 2.0f, false);
        sg.setNodeParam(fmId, "index", 1.40f, false);
        sg.setNodeParam(fmId, "feedback", 0.14f, false);
        sg.setNodeParam(fmId, "level", 0.36f, false);

        sg.setNodeParam(subId, "octavesDown", 1.0f, false);
        sg.setNodeParam(subId, "squareMix", 0.25f, false);
        sg.setNodeParam(subId, "level", 0.32f, false);

        sg.setNodeParam(envId, "attack", 0.35f, false);
        sg.setNodeParam(envId, "decay", 0.85f, false);
        sg.setNodeParam(envId, "sustain", 0.78f, false);
        sg.setNodeParam(envId, "release", 1.45f, false);

        sg.setNodeParam(fltId, "mode", 0.0f, false); // ZDF LP12
        sg.setNodeParam(fltId, "cutoffHz", 2600.0f, false);
        sg.setNodeParam(fltId, "resonance", 0.24f, false);

        sg.setNodeParam(vcaId, "gain", 0.0f, false); // Strictly envelope-gated -> silent at idle

        sg.addCable(core::SignalType::CV, vInfo, 0, sawId, 0, false);
        sg.addCable(core::SignalType::CV, vInfo, 0, fmId, 0, false);
        sg.addCable(core::SignalType::CV, vInfo, 0, subId, 0, false);
        sg.addCable(core::SignalType::CV, vInfo, 2, envId, 0, false);

        sg.addCable(core::SignalType::Audio, sawId, 0, fltId, 0, false);
        sg.addCable(core::SignalType::Audio, fmId, 0, fltId, 0, false);
        sg.addCable(core::SignalType::Audio, subId, 0, fltId, 0, false);
        sg.addCable(core::SignalType::CV, envId, 0, fltId, 1, false);

        sg.addCable(core::SignalType::Audio, fltId, 0, vcaId, 0, false);
        sg.addCable(core::SignalType::CV, envId, 0, vcaId, 1, false);
        sg.addCable(core::SignalType::Audio, vcaId, 0, pOut, 0, false);
        sg.addCable(core::SignalType::Audio, vcaId, 0, pOut, 1, false);
    }

    // Bind all 18 parameters cleanly (1:1 IDs synced with WebView2 UI & DAW automation slots)
    addAetheriaBoundKnob(doc, sawId, "detune",    "detune",       "Detune",     0,  28.0f,  290.0f, 0.0f,  1.0f,     0.38f, 1.0f,  "",   0xffa855f7u);
    addAetheriaBoundKnob(doc, sawId, "level",     "saw_lvl",      "Saw Mix",    1,  112.0f, 290.0f, 0.0f,  1.0f,     0.68f, 1.0f,  "",   0xffa855f7u);
    addAetheriaBoundKnob(doc, fmId,  "index",     "fm_index",     "Crystal FM", 2,  196.0f, 290.0f, 0.0f,  8.0f,     1.40f, 0.5f,  "",   0xffc084fcu);
    addAetheriaBoundKnob(doc, fmId,  "ratio",     "fm_ratio",     "FM Ratio",   3,  280.0f, 290.0f, 0.25f, 12.0f,    2.0f,  0.5f,  "x",  0xffc084fcu);
    addAetheriaBoundKnob(doc, fmId,  "level",     "fm_lvl",       "FM Mix",     4,  364.0f, 290.0f, 0.0f,  1.0f,     0.36f, 1.0f,  "",   0xff818cf8u);
    addAetheriaBoundKnob(doc, subId, "level",     "sub_lvl",      "Sub",        5,  448.0f, 290.0f, 0.0f,  1.0f,     0.32f, 1.0f,  "",   0xff818cf8u);

    addAetheriaBoundKnob(doc, fltId, "cutoffHz",  "cutoff",       "Cutoff",     6,  28.0f,  395.0f, 20.0f, 20000.0f, 2600.0f, 0.35f, "Hz", 0xff38bdf8u);
    addAetheriaBoundKnob(doc, fltId, "resonance", "res",          "Resonance",  7,  112.0f, 395.0f, 0.0f,  0.98f,    0.24f, 1.0f,  "",   0xff38bdf8u);
    addAetheriaBoundKnob(doc, envId, "attack",    "attack",       "Attack",     8,  196.0f, 395.0f, 0.001f, 5.0f,    0.35f, 0.4f,  "s",  0xff38bdf8u);
    addAetheriaBoundKnob(doc, envId, "release",   "release",      "Release",    9,  280.0f, 395.0f, 0.001f, 8.0f,    1.45f, 0.4f,  "s",  0xff38bdf8u);
    addAetheriaBoundKnob(doc, choId, "mix",       "chorus_mix",   "Ensemble",   10, 364.0f, 395.0f, 0.0f,  1.0f,     0.42f, 1.0f,  "",   0xff22d3eeu);
    addAetheriaBoundKnob(doc, satId, "drive",     "tape_drive",   "Tape Warm",  11, 448.0f, 395.0f, 0.5f,  8.0f,     1.60f, 1.0f,  "x",  0xff22d3eeu);

    addAetheriaBoundKnob(doc, shmId, "shimmer",   "shimmer",      "Shimmer",    12, 560.0f, 290.0f, 0.0f,  0.9f,     0.52f, 1.0f,  "",   0xfff472b6u);
    addAetheriaBoundKnob(doc, shmId, "mix",       "reverb_mix",   "Space Mix",  13, 644.0f, 290.0f, 0.0f,  1.0f,     0.48f, 1.0f,  "",   0xfff472b6u);
    addAetheriaBoundKnob(doc, shmId, "decay",     "reverb_decay", "Decay",      14, 728.0f, 290.0f, 0.2f,  0.96f,    0.86f, 1.0f,  "",   0xffe879f9u);
    addAetheriaBoundKnob(doc, dlyId, "mix",       "delay_mix",    "Echo Mix",   15, 812.0f, 290.0f, 0.0f,  1.0f,     0.32f, 1.0f,  "",   0xffc084fcu);
    addAetheriaBoundKnob(doc, dlyId, "feedback",  "delay_fb",     "Feedback",   16, 896.0f, 290.0f, 0.0f,  0.92f,    0.46f, 1.0f,  "",   0xffc084fcu);
    addAetheriaBoundKnob(doc, outId, "gain",      "master",       "Output",     17, 980.0f, 290.0f, 0.0f,  2.0f,     0.82f, 1.0f,  "",   0xff38bdf8u);

    return true;
}

} // namespace plugit::model::detail
