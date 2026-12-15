#include "plugit/model/FactoryPresetCapture.h"
#include "plugit/model/ShowcasePanelBuilder.h"

namespace plugit::model::detail {

std::string melodyaBackgroundGlsl();

namespace {

uint64_t addMelodyaCard(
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
    card.label = title.empty() ? "MelodyaCard" : title;
    card.shapeType = 0;
    card.x = x; card.y = y; card.w = w; card.h = h;
    card.cornerRadius = 11.0f;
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
        lbl.x = x + 12.0f; lbl.y = y + 6.0f; lbl.w = w - 24.0f; lbl.h = 18.0f;
        lbl.fontSize = 10.5f;
        lbl.textColor = accentCol;
        lbl.bgColor = 0x00000000u;
        lbl.locked = true;
        doc.addSceneWidget(std::move(lbl), false);
    }
    return doc.scene().widgets.back().id;
}

uint64_t addMelodyaKnob(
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
        x, y, 70.0f, 108.0f, label, nodeId, paramName,
        minV, maxV, defV, skew, unit, label + " control", -1, -1, true);
    if (auto* w = doc.scene().findWidget(id)) {
        w->accentColor = accentCol;
        w->widgetStyle = std::move(style);
        w->binding.exposedParamId = std::move(exposedId);
    }
    return id;
}

} // namespace

bool loadAraVocalStudioShowcase(PatchDocument& doc, const std::string& presetId, const nodes::NodeRegistry& reg)
{
    if (presetId != "ara2_vocal_studio")
        return false;

    ShowcasePanelBuilder b(doc, reg);
    b.configureDocument(
        "plugit_ara2_vocal_studio",
        "MELODYA — ARA2 Vocal & Warp Studio",
        "Vocal / ARA2",
        "effect",
        "MelodyaAraStudio",
        "MldA",
        false,
        false,
        false,
        false,
        SceneSkinPreset::ObsidianCyan,
        "custom",
        0xff060812u,
        0xff38bdf8u,
        1060.0f,
        620.0f);

    auto& ec = doc.exportConfig();
    ec.isSynth = false;
    ec.needsMidiInput = false;
    ec.enableAra2 = true;
    ec.araFactoryId = "com.plugit.melodya.ara2.factory";
    ec.araDocumentArchiveId = "com.plugit.melodya.ara2.archive";

    auto& sc = doc.scene();
    sc.useWebViewUi = false;
    sc.gpuShaderEnabled = true;
    sc.shaderPresetId = "custom";
    sc.customFragmentShader = melodyaBackgroundGlsl();
    sc.layoutStyle = "frameless_shader";
    sc.showSectionPlates = false;
    sc.headerStyle = "none";
    sc.borderRadiusPx = 11.0f;
    sc.borderOpacity = 0.22f;
    sc.knobStyle = "luminous_arc";
    sc.meterStyle = "seg_led";
    sc.activeDevicePresetName = "Studio Clean Tune";
    sc.activeDevicePresetCategory = "Vocal";

    // Top-level ARA2 Vocal & Time-Warp processing rack
    const uint64_t inId     = b.addNode("core.audio_in", 40.0f, 180.0f, "Host Audio In");
    const uint64_t readerId = b.addNode("ara.clip_reader", 260.0f, 160.0f, "ARA2 Clip Source");
    const uint64_t pitchId  = b.addNode("ara.pitch_editor", 520.0f, 160.0f, "Pitch & Formant");
    const uint64_t timeId   = b.addNode("ara.time_align", 780.0f, 160.0f, "Time Warp Align");
    const uint64_t harmId   = b.addNode("ara.harmony_gen", 920.0f, 160.0f, "ARA2 Harmony Choir");
    const uint64_t revId    = b.addNode("fx.shimmer_reverb", 1120.0f, 160.0f, "Vocal Halo");
    const uint64_t tapId    = b.addNode("util.scope_tap", 1290.0f, 160.0f, "Output Tap");
    const uint64_t outId    = b.addNode("core.audio_out", 1520.0f, 160.0f, "Master Out");

    b.setParam(readerId, "gainDb", 0.0f);
    b.setParam(readerId, "playbackSpeed", 1.0f);
    b.setParam(readerId, "followHost", 1.0f);
    b.setParam(readerId, "loopEnable", 1.0f);
    b.setParam(readerId, "passthroughMix", 0.20f);

    b.setParam(pitchId, "snapAmount", 0.80f);
    b.setParam(pitchId, "driftFlatten", 0.45f);
    b.setParam(pitchId, "formantShift", 0.0f);
    b.setParam(pitchId, "transposeSemis", 0.0f);
    b.setParam(pitchId, "scaleRoot", 0.0f);
    b.setParam(pitchId, "scaleType", 1.0f);
    b.setParam(pitchId, "preserveFormant", 1.0f);
    b.setParam(pitchId, "mix", 1.0f);

    b.setParam(timeId, "tightness", 0.65f);
    b.setParam(timeId, "swingAmount", 0.0f);
    b.setParam(timeId, "stretchFactor", 1.0f);
    b.setParam(timeId, "mix", 1.0f);

    b.setParam(harmId, "voicing", 3.0f); // Triad by default (subtle mix)
    b.setParam(harmId, "wetMix", 0.0f);
    b.setParam(harmId, "stereoWidth", 0.78f);
    b.setParam(harmId, "formantTrack", 0.85f);
    b.setParam(harmId, "followChords", 1.0f);

    b.setParam(revId, "decay", 0.72f);
    b.setParam(revId, "shimmer", 0.24f);
    b.setParam(revId, "toneHz", 7500.0f);
    b.setParam(revId, "mix", 0.18f);
    b.setParam(outId, "gain", 0.90f);

    b.wireSignal(core::SignalType::Audio, inId, readerId, true);
    b.wireSignal(core::SignalType::Audio, readerId, pitchId, true);
    b.wireSignal(core::SignalType::Audio, pitchId, timeId, true);
    b.wireSignal(core::SignalType::Audio, timeId, harmId, true);
    b.wireSignal(core::SignalType::Audio, harmId, revId, true);
    b.wireSignal(core::SignalType::Audio, revId, tapId, true);
    b.wireSignal(core::SignalType::Audio, tapId, outId, true);

    sc.shaderUniformBindings = {
        {0, pitchId, "snapAmount",    0.0f,   1.0f,  1.0f},
        {1, pitchId, "formantShift",  -12.0f, 12.0f, 1.0f},
        {2, timeId,  "tightness",     0.0f,   1.0f,  1.0f},
        {3, revId,   "mix",           0.0f,   1.0f,  1.0f},
    };

    // Header (y = 12..54)
    addMelodyaCard(doc, 16.0f, 12.0f, 1028.0f, 42.0f, "", 0xff38bdf8u, 0xb808111eu);
    {
        SceneWidgetModel title;
        title.id = doc.allocateId();
        title.kind = SceneWidgetKind::Label;
        title.label = "M E L O D Y A";
        title.x = 28.0f; title.y = 16.0f; title.w = 152.0f; title.h = 34.0f;
        title.fontSize = 16.0f; title.textColor = 0xfff8fafcu; title.bgColor = 0x00000000u; title.locked = true;
        doc.addSceneWidget(std::move(title), false);

        SceneWidgetModel badge;
        badge.id = doc.allocateId();
        badge.kind = SceneWidgetKind::Label;
        badge.label = "ARA2 VOCAL & WARP STUDIO";
        badge.x = 182.0f; badge.y = 21.0f; badge.w = 186.0f; badge.h = 24.0f;
        badge.fontSize = 10.0f; badge.textColor = 0xff38bdf8u; badge.bgColor = 0x2638bdf8u;
        badge.cornerRadius = 8.0f; badge.locked = true;
        doc.addSceneWidget(std::move(badge), false);
    }
    b.addPresetManager(380.0f, 18.0f, 340.0f, 30.0f);
    b.addDiceButton(730.0f, 18.0f, 34.0f, 30.0f, "Randomize Vocal Style");
    {
        SceneWidgetModel playTog;
        playTog.id = doc.allocateId();
        playTog.kind = SceneWidgetKind::ToggleButton;
        playTog.label = "AUDITION CLIP";
        playTog.x = 774.0f; playTog.y = 18.0f; playTog.w = 126.0f; playTog.h = 30.0f;
        playTog.accentColor = 0xff34d399u;
        playTog.binding = {playTog.id, readerId, "auditionPlay", "audition_play", "Audition", -1, 0.0f, 1.0f, 0.0f, 1.0f, ""};
        doc.addSceneWidget(std::move(playTog), false);

        SceneWidgetModel thruMix;
        thruMix.id = doc.allocateId();
        thruMix.kind = SceneWidgetKind::HorizontalSlider;
        thruMix.label = "THRU MIX";
        thruMix.x = 910.0f; thruMix.y = 18.0f; thruMix.w = 122.0f; thruMix.h = 30.0f;
        thruMix.accentColor = 0xfff59e0bu;
        thruMix.binding = {thruMix.id, readerId, "passthroughMix", "thru_mix", "Thru Mix", -1, 0.0f, 1.0f, 0.20f, 1.0f, ""};
        doc.addSceneWidget(std::move(thruMix), false);
    }

    // Centerpiece Interactive ARA2 Pitch & Warp Timeline (y = 66..414)
    addMelodyaCard(doc, 16.0f, 66.0f, 756.0f, 348.0f, "ARA2 TIMELINE  (DRAG BLOB PITCH / SHIFT=CENTS / ALT=FORMANT / R-CLICK MENU)", 0xff38bdf8u, 0xb0070e1au);
    {
        SceneWidgetModel tl;
        tl.id = doc.allocateId();
        tl.kind = SceneWidgetKind::AraTimelineEditor;
        tl.label = "ARA2 Vocal Timeline";
        tl.x = 24.0f; tl.y = 94.0f; tl.w = 740.0f; tl.h = 312.0f;
        tl.cornerRadius = 9.0f;
        tl.accentColor = 0xff38bdf8u;
        tl.bgColor = 0xff090f1cu;
        tl.scopeNodeId = readerId;
        tl.binding = {tl.id, pitchId, "snapAmount", "snap_amt", "Scale Snap", -1, 0.0f, 1.0f, 0.80f, 1.0f, ""};
        doc.addSceneWidget(std::move(tl), false);
    }

    // Right Telemetry Column (x = 784..1044, y = 66..414)
    addMelodyaCard(doc, 784.0f, 66.0f, 260.0f, 348.0f, "VOCAL FIELD & METER", 0xfff59e0bu, 0xb0070e1au);
    b.addSpectrum(796.0f, 96.0f, 200.0f, 152.0f, "HARMONIC SPECTRUM");
    b.addScope(796.0f, 256.0f, 200.0f, 146.0f, tapId, "OUTPUT WAVE");
    if (const uint64_t mId = b.addLevelMeter(1004.0f, 96.0f, 28.0f, 306.0f, "OUT")) {
        if (auto* w = doc.scene().findWidget(mId)) {
            w->scopeNodeId = tapId;
            w->widgetStyle = "seg_led";
            w->accentColor = 0xff38bdf8u;
        }
    }

    // Bottom Vocal Pitch / Formant / Warp Deck (y = 426..606)
    addMelodyaCard(doc, 16.0f, 426.0f, 1028.0f, 180.0f, "PITCH CORRECTION, FORMANT & TIME WARP", 0xff38bdf8u, 0xb008111du);
    addMelodyaKnob(b, doc, 28.0f,  462.0f, "Scale Snap",   pitchId,  "snapAmount",     "snap_amt",     0.0f,  1.0f,   0.80f, 1.0f, "",   "luminous_arc",    0xff38bdf8u);
    addMelodyaKnob(b, doc, 126.0f, 462.0f, "Drift Flat",   pitchId,  "driftFlatten",   "drift_flat",   0.0f,  1.0f,   0.45f, 1.0f, "",   "led_ring_dotted", 0xff38bdf8u);
    addMelodyaKnob(b, doc, 224.0f, 462.0f, "Formant",      pitchId,  "formantShift",   "formant",      -12.0f, 12.0f, 0.0f,  1.0f, "st", "luminous_arc",    0xfff59e0bu);
    addMelodyaKnob(b, doc, 322.0f, 462.0f, "Transpose",    pitchId,  "transposeSemis", "transpose",    -24.0f, 24.0f, 0.0f,  1.0f, "st", "luminous_arc",    0xfff59e0bu);
    addMelodyaKnob(b, doc, 420.0f, 462.0f, "Time Align",   timeId,   "tightness",      "time_align",   0.0f,  1.0f,   0.65f, 1.0f, "",   "luminous_arc",    0xff2dd4bfu);
    addMelodyaKnob(b, doc, 518.0f, 462.0f, "Time Scale",   timeId,   "stretchFactor",  "time_scale",   0.5f,  2.0f,   1.0f,  0.7f, "x",  "led_ring_dotted", 0xff2dd4bfu);
    addMelodyaKnob(b, doc, 616.0f, 462.0f, "Swing",        timeId,   "swingAmount",    "swing",        -0.5f, 0.5f,   0.0f,  1.0f, "",   "luminous_arc",    0xff2dd4bfu);
    addMelodyaKnob(b, doc, 714.0f, 462.0f, "Harmony",      harmId,   "wetMix",         "harmony_mix",  0.0f,  1.0f,   0.0f,  1.0f, "",   "luminous_arc",    0xffa78bfau);
    addMelodyaKnob(b, doc, 812.0f, 462.0f, "Halo Space",   revId,    "mix",            "halo_mix",     0.0f,  1.0f,   0.18f, 1.0f, "",   "led_ring_dotted", 0xfff472b6u);
    addMelodyaKnob(b, doc, 910.0f, 462.0f, "Output",       outId,    "gain",           "master_gain",  0.0f,  2.0f,   0.90f, 1.0f, "",   "luminous_arc",    0xff34d399u);

    // 6 Exportable Vocal & Time-Warp Factory Presets
    struct VocalPreset {
        const char* name;
        const char* cat;
        float snap, drift, formant, trans, tight, harmMode, harmMix, revMix, revShim;
    };
    static constexpr VocalPreset kPresets[6] = {
        {"Studio Clean Tune",    "Vocal",   0.80f, 0.45f,  0.0f,  0.0f, 0.65f, 3.0f, 0.00f, 0.18f, 0.24f},
        {"Hard Pop Lock",        "Pop",     1.00f, 0.92f,  0.5f,  0.0f, 0.85f, 1.0f, 0.18f, 0.22f, 0.30f},
        {"Deep Formant Choir",   "Harmony", 0.85f, 0.55f, -4.5f,  0.0f, 0.70f, 5.0f, 0.58f, 0.42f, 0.62f},
        {"Airy Angel Octave Up", "Ambient", 0.90f, 0.70f,  3.5f, 12.0f, 0.60f, 4.0f, 0.42f, 0.55f, 0.78f},
        {"Natural Double Align", "Dub",     0.25f, 0.15f,  0.0f,  0.0f, 0.95f, 1.0f, 0.12f, 0.10f, 0.10f},
        {"Dreamy Tape Vocal",    "Lofi",    0.65f, 0.30f, -1.8f,  0.0f, 0.40f, 6.0f, 0.32f, 0.48f, 0.45f}
    };

    FactoryPresetBank bank;
    for (int i = 0; i < 6; ++i) {
        doc.setNodeParam(pitchId, "snapAmount", kPresets[i].snap, false);
        doc.setNodeParam(pitchId, "driftFlatten", kPresets[i].drift, false);
        doc.setNodeParam(pitchId, "formantShift", kPresets[i].formant, false);
        doc.setNodeParam(pitchId, "transposeSemis", kPresets[i].trans, false);
        doc.setNodeParam(timeId,  "tightness", kPresets[i].tight, false);
        doc.setNodeParam(harmId,  "voicing", kPresets[i].harmMode, false);
        doc.setNodeParam(harmId,  "wetMix", kPresets[i].harmMix, false);
        doc.setNodeParam(revId,   "mix", kPresets[i].revMix, false);
        doc.setNodeParam(revId,   "shimmer", kPresets[i].revShim, false);

        FactoryPresetSpec spec;
        spec.id = "melodya_" + std::to_string(i + 1);
        spec.name = kPresets[i].name;
        spec.category = kPresets[i].cat;
        spec.author = "Plugit Factory";
        spec.isDefault = (i == 0);
        spec.includeInExport = true;
        (void)captureFactoryPreset(doc, spec);
        (void)bank.addPreset(std::move(spec));
    }
    (void)applyFactoryPreset(bank.presets()[0], doc);
    (void)bank.setDefaultPresetIndex(0);
    doc.setExportFactoryBank(std::move(bank), false);

    return true;
}

} // namespace plugit::model::detail
