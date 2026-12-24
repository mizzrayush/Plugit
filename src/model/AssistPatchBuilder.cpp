#include "plugit/model/AssistEngine.h"
#include "plugit/model/LabEngine.h"
#include "LabInternal.h"
#include "PatchBuilderHelper.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace plugit::model {

namespace {

bool icontainsAssist(std::string_view hay, std::string_view needle) noexcept
{
    return std::search(hay.begin(), hay.end(), needle.begin(), needle.end(),
        [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); }) != hay.end();
}

LabSourceType mapTopologyToLabSource(std::string_view topo) noexcept
{
    if (topo == "FM")         return LabSourceType::Fm;
    if (topo == "Supersaw")   return LabSourceType::Supersaw;
    if (topo == "Wavetable")  return LabSourceType::Wavetable;
    if (topo == "Additive")   return LabSourceType::Additive;
    if (topo == "West Coast") return LabSourceType::WestCoast;
    if (topo == "Formant")    return LabSourceType::Formant;
    return LabSourceType::Subtractive;
}

std::string mapStageToNodeType(std::string_view stage)
{
    if (stage == "Filter")           return "flt.moog_ladder_nl";
    if (stage == "Drive")            return "fx.tape_sat";
    if (stage == "Bitcrush")         return "fx.bitcrusher_pro";
    if (stage == "Fold")             return "fx.wavefolder_pro";
    if (stage == "Transient Shaper") return "fx.transient_shaper";
    if (stage == "Compressor")       return "fx.compressor";
    if (stage == "OTT")              return "fx.ott_multiband";
    if (stage == "Chorus")           return "fx.chorus";
    if (stage == "Unison")           return "fx.comb_chorus";
    if (stage == "Flanger")          return "fx.flanger";
    if (stage == "Phaser")           return "fx.phaser";
    if (stage == "Tremolo")          return "fx.tremolo";
    if (stage == "Vibrato")          return "fx.phaser_allpass";
    if (stage == "Wow & Flutter")    return "fx.tape_damage";
    if (stage == "Tape Damage")      return "fx.tape_damage";
    if (stage == "Pitch Shift")      return "fx.freq_shifter";
    if (stage == "Echo")             return "fx.delay";
    if (stage == "Two Reverbs")      return "fx.fdn_reverb";
    if (stage == "Stereo Width")     return "fx.stereo_enhancer";
    if (stage == "Limiter")          return "sys.safety_limiter";
    return "fx.chorus";
}

void applyStyleToDocument(
    PatchDocument& doc,
    const AssistParsedIntent& intent,
    const AssistExecutionOptions& options)
{
    uint32_t bg = doc.scene().backgroundColor;
    uint32_t plate = 0xff161d28u;
    uint32_t acc = doc.scene().accentColor;
    uint32_t txt = 0xffe6edf3u;

    if (options.applyStyle && (options.activeStyle.styleFileFound || options.activeStyle.referenceAnalysis.valid)) {
        bg = options.activeStyle.backgroundColor;
        plate = options.activeStyle.platesColor;
        acc = options.activeStyle.lightColor;
        txt = options.activeStyle.textColor;
    }
    if (intent.hasRequestedColors) {
        bg = intent.requestedPanelBgArgb;
        acc = intent.requestedAccentArgb;
        const bool light = (((bg >> 16) & 0xffu) + ((bg >> 8) & 0xffu) + (bg & 0xffu)) > 480;
        plate = light ? 0xfff8fafcu : 0xff141f2bu;
        txt = light ? 0xff0f172au : 0xffeef2f6u;
    }

    auto& sc = doc.scene();
    sc.backgroundColor = bg;
    sc.accentColor = acc;
    if (options.applyStyle && (options.activeStyle.styleFileFound || options.activeStyle.referenceAnalysis.valid)) {
        sc.fontName = options.activeStyle.fontName.empty() ? "Inter" : options.activeStyle.fontName;
        sc.lookMode = options.activeStyle.lookMode;
        sc.knobStyle = options.activeStyle.knobStyle;
        sc.meterStyle = options.activeStyle.meterStyle;
        sc.knobsColor = options.activeStyle.knobsColor;
        sc.hasWoodCheeks = options.activeStyle.hasWoodCheeks;
        sc.noSectionBadges = options.activeStyle.noSectionBadges;
        sc.singleAccentOnly = options.activeStyle.singleAccentOnly;
        sc.uppercaseLabels = options.activeStyle.uppercaseLabels;
    }

    const bool filterComponent = !intent.restyleTargetComponent.empty();
    for (auto& w : sc.widgets) {
        if (filterComponent) {
            const bool isKnob = (w.kind == SceneWidgetKind::RotaryKnob);
            const bool isSlider = (w.kind == SceneWidgetKind::VerticalSlider || w.kind == SceneWidgetKind::HorizontalSlider);
            const bool isMeter = (w.kind == SceneWidgetKind::LevelMeter);
            const bool isDisplay = (w.kind == SceneWidgetKind::ScopeDisplay || w.kind == SceneWidgetKind::ShaderOrb
                || w.kind == SceneWidgetKind::EnvelopeView);
            const bool isPlate = (w.kind == SceneWidgetKind::Shape);
            const bool isKeys = (w.kind == SceneWidgetKind::Keyboard);
            if (intent.restyleTargetComponent == "knob" && !isKnob) continue;
            if (intent.restyleTargetComponent == "slider" && !isSlider) continue;
            if (intent.restyleTargetComponent == "meter" && !isMeter) continue;
            if (intent.restyleTargetComponent == "display" && !isDisplay) continue;
            if (intent.restyleTargetComponent == "plate" && !isPlate) continue;
            if (intent.restyleTargetComponent == "keyboard" && !isKeys) continue;
        }
        w.accentColor = acc;
        if (w.kind == SceneWidgetKind::Shape)
            w.bgColor = plate;
        else
            w.bgColor = bg;
        w.textColor = txt;
        if (options.effort == AssistEffortTier::Crafted && options.activeStyle.referenceAnalysis.valid) {
            const float sheen = options.activeStyle.referenceAnalysis.materialMetallicity;
            w.cornerRadius = std::clamp(6.0f + sheen * 10.0f, 4.0f, 16.0f);
        }
    }

    if (options.effort == AssistEffortTier::Crafted && sc.lookMode != "Day" && sc.lookMode != "Flat") {
        sc.gpuShaderEnabled = true;
        if (sc.shaderPresetId.empty())
            sc.shaderPresetId = "obsidian_grid";
    } else if (options.effort == AssistEffortTier::Quick) {
        sc.gpuShaderEnabled = false;
    }
}

template <typename Fn>
void mutateAllDocNodes(PatchDocument& doc, Fn&& fn)
{
    std::vector<uint64_t> ids;
    ids.reserve(doc.nodes().size());
    for (const auto& n : doc.nodes())
        ids.push_back(n.id);
    for (const uint64_t id : ids) {
        if (auto* nm = doc.findNode(id)) {
            fn(doc, *nm);
            if (nm->subgraph)
                mutateAllDocNodes(*nm->subgraph, fn);
        }
    }
}

void buildCraftedStatesAndExtras(
    PatchDocument& doc,
    const AssistParsedIntent& intent,
    const AssistExecutionOptions& options,
    const nodes::NodeRegistry& registry)
{
    if (options.applyStyle && options.activeStyle.preferLimiter && registry.find("sys.safety_limiter") != nullptr) {
        bool hasLim = false;
        uint64_t outId = 0;
        for (const auto& n : doc.nodes()) {
            if (n.typeId == "sys.safety_limiter") hasLim = true;
            if (n.typeId == "core.audio_out") outId = n.id;
        }
        if (!hasLim && outId != 0) {
            uint64_t upSrc = 0;
            for (const auto& c : doc.cables()) {
                if (c.dstNodeId == outId && c.signalType == core::SignalType::Audio) { upSrc = c.srcNodeId; break; }
            }
            if (upSrc != 0) {
                const auto cabs = doc.cables();
                for (const auto& c : cabs)
                    if (c.srcNodeId == upSrc && c.dstNodeId == outId && c.signalType == core::SignalType::Audio)
                        doc.removeCable(c.id, false);
                const uint64_t limId = doc.addNode(registry, "sys.safety_limiter", 980.0f, 90.0f, false);
                doc.setNodeParam(limId, "level", 0.94f, false);
                detail::connectAudioPair(doc, registry, upSrc, limId);
                detail::connectAudioPair(doc, registry, limId, outId);
            }
        }
    }

    if (intent.autoPlayClock && options.effort != AssistEffortTier::Quick) {
        // Wire real master_clock -> step_seq16 -> poly_module cleanly!
        uint64_t polyOrMidiDst = 0;
        bool alreadyHasSeq = false;
        for (const auto& n : doc.nodes()) {
            if (n.typeId == "mod.poly_module" || n.typeId == "core.poly_container") polyOrMidiDst = n.id;
            if (n.typeId == "seq.step_seq16") alreadyHasSeq = true;
        }
        if (polyOrMidiDst != 0 && !alreadyHasSeq && registry.find("seq.master_clock") != nullptr) {
            const uint64_t clkId = doc.addNode(registry, "seq.master_clock", 30.0f, 290.0f, false);
            doc.setNodeParam(clkId, "bpmOrRatio", 112.0f, false);
            const uint64_t seqId = doc.addNode(registry, "seq.step_seq16", 190.0f, 290.0f, false);
            detail::connectNodes(doc, registry, clkId, "trigOut", core::SignalType::CV, seqId, "clockIn");
            detail::connectNodes(doc, registry, seqId, "midiOut", core::SignalType::Midi, polyOrMidiDst, "midiIn");
        }
    }

    if (options.effort == AssistEffortTier::Crafted) {
        // Add live ShaderOrb display & 3 genuinely distinct recallable States on Crafted patches!
        if (intent.wantSceneShaderOr3D || intent.action == AssistActionIntent::CreateInstrument) {
            bool hasOrb = false;
            for (const auto& w : doc.scene().widgets) {
                if (w.kind == SceneWidgetKind::ShaderOrb) { hasOrb = true; break; }
            }
            if (!hasOrb) {
                SceneWidgetModel orb;
                orb.id = doc.allocateId();
                orb.kind = SceneWidgetKind::ShaderOrb;
                orb.label = "Resonance Orb";
                orb.x = 580.0f;
                orb.y = doc.scene().height - 110.0f;
                orb.w = 96.0f;
                orb.h = 96.0f;
                orb.accentColor = doc.scene().accentColor;
                orb.bgColor = doc.scene().backgroundColor;
                orb.binding.dawSlotIndex = -1;
                doc.addSceneWidget(std::move(orb), false);
            }
        }
        if (doc.scene().states.empty()) {
            doc.captureStatesSnapshot("Init Perform", false);

            mutateAllDocNodes(doc, [](PatchDocument& d, NodeModel& n) {
                if (n.typeId.rfind("flt.", 0) == 0 && n.params.contains("cutoffHz"))
                    d.setNodeParam(n.id, "cutoffHz", std::clamp(n.params.at("cutoffHz") * 1.48f, 120.0f, 16000.0f), false);
                if (n.typeId.rfind("fx.", 0) == 0 && n.params.contains("drive"))
                    d.setNodeParam(n.id, "drive", std::clamp(n.params.at("drive") * 1.35f + 0.3f, 0.5f, 8.0f), false);
                if (n.typeId.rfind("fx.", 0) == 0 && n.params.contains("mix"))
                    d.setNodeParam(n.id, "mix", std::clamp(n.params.at("mix") + 0.12f, 0.0f, 1.0f), false);
            });
            doc.captureStatesSnapshot("Bright Boost", false);

            doc.recallStatesSnapshot(0, false);
            mutateAllDocNodes(doc, [](PatchDocument& d, NodeModel& n) {
                if (n.typeId.rfind("flt.", 0) == 0 && n.params.contains("cutoffHz"))
                    d.setNodeParam(n.id, "cutoffHz", std::clamp(n.params.at("cutoffHz") * 0.58f, 80.0f, 12000.0f), false);
                if (n.typeId == "mod.adsr" && n.params.contains("release"))
                    d.setNodeParam(n.id, "release", std::clamp(n.params.at("release") * 1.65f + 0.18f, 0.02f, 6.0f), false);
                if (n.typeId.rfind("fx.", 0) == 0 && n.params.contains("mix"))
                    d.setNodeParam(n.id, "mix", std::clamp(n.params.at("mix") + 0.24f, 0.0f, 1.0f), false);
            });
            doc.captureStatesSnapshot("Deep Wash", false);
            doc.recallStatesSnapshot(0, false);
        }
    }
}

} // namespace

AssistTurnRecord AssistEngine::executeOffline(
    PatchDocument& targetDoc,
    std::string_view prompt,
    const AssistExecutionOptions& options,
    const nodes::NodeRegistry& registry)
{
    const auto t0 = std::chrono::steady_clock::now();
    AssistTurnRecord rec;
    rec.userPrompt = std::string(prompt);
    rec.effort = options.effort;
    rec.activeStyleName = (options.applyStyle && !options.activeStyle.folderName.empty())
        ? options.activeStyle.folderName : "Default Studio";
    rec.parsed = parsePrompt(prompt, &targetDoc);

    // Clone work buffer for Dry-Run Diff Preview or Atomic Commit
    PatchDocument beforeClone;
    beforeClone.fromJson(targetDoc.toJson(), registry);

    PatchDocument workDoc;
    workDoc.fromJson(targetDoc.toJson(), registry);

    const bool lockUiForBackend = (options.scope == AssistEditScope::BackendDspOnly);
    const nlohmann::json preservedScene = lockUiForBackend
        ? beforeClone.toJson().value("scene", nlohmann::json::object())
        : nlohmann::json{};

    if (options.scope == AssistEditScope::UiAndShaderOnly || rec.parsed.action == AssistActionIntent::RestylePanel) {
        if (!lockUiForBackend)
            applyStyleToDocument(workDoc, rec.parsed, options);
    } else if (rec.parsed.action == AssistActionIntent::ValidateAndRepair) {
        rec.validation = PatchValidator::validateAndRepair(workDoc, registry, true, 3);
    } else if (rec.parsed.action == AssistActionIntent::SceneOrGame) {
        detail::buildSceneOrGamePatch(workDoc, rec.parsed, options, registry);
    } else if (rec.parsed.action == AssistActionIntent::CreateDatitDsp) {
        detail::buildDatitDspPatch(workDoc, rec.parsed, options, registry);
        if (!lockUiForBackend)
            applyStyleToDocument(workDoc, rec.parsed, options);
    } else if (rec.parsed.action == AssistActionIntent::SurgicalEdit) {
        std::vector<std::string> appliedActions;
        applySurgicalDelta(workDoc, rec.parsed, options, registry, appliedActions);
        for (const auto& act : appliedActions)
            rec.diff.highlights.push_back(act);
        if (!lockUiForBackend && (rec.parsed.hasRequestedColors || options.applyStyle))
            applyStyleToDocument(workDoc, rec.parsed, options);
    } else {
        // Full Creation (CreateInstrument, CreateFxChain, SceneOrGame) via LabRecipe + Assist Stages + Style + Validation!
        LabRecipe recipe;
        recipe.mode = (rec.parsed.action == AssistActionIntent::CreateFxChain) ? LabMode::FxChain : LabMode::Instrument;
        recipe.source = mapTopologyToLabSource(rec.parsed.synthTopology);
        recipe.voicing = rec.parsed.mono ? LabVoicing::Mono : LabVoicing::Poly;
        recipe.voices = (rec.parsed.voices >= 16) ? LabVoicesChoice::V16
            : (rec.parsed.voices <= 2 ? LabVoicesChoice::V2 : (rec.parsed.voices <= 4 ? LabVoicesChoice::V4 : LabVoicesChoice::V8));
        recipe.instrumentFlavourTags = {rec.parsed.voiceShape};
        recipe.instrumentComplexity = (options.effort == AssistEffortTier::Quick) ? 24
            : (options.effort == AssistEffortTier::Standard ? 58 : 88);
        recipe.fxComplexity = (options.effort == AssistEffortTier::Quick) ? 18 : recipe.instrumentComplexity;
        recipe.wrapFxInSubgraph = rec.parsed.targetFxSubgraph && (options.effort != AssistEffortTier::Quick);
        recipe.creativity = (options.effort == AssistEffortTier::Quick) ? 25
            : (options.effort == AssistEffortTier::Standard ? 60 : 90);
        recipe.autoPlayClock = rec.parsed.autoPlayClock && (options.effort != AssistEffortTier::Quick);
        recipe.velocityMod = (options.effort != AssistEffortTier::Quick);
        recipe.keyTrack = (options.effort == AssistEffortTier::Crafted);
        recipe.perNoteDrift = (options.effort == AssistEffortTier::Crafted);
        recipe.seed = options.seed != 0 ? options.seed : 0xA1157u;
        if (options.applyStyle && (options.activeStyle.styleFileFound
                || (options.effort == AssistEffortTier::Crafted && options.activeStyle.referenceAnalysis.valid))) {
            recipe.optionalStyle = &options.activeStyle;
            recipe.panelTheme = (options.activeStyle.lookMode == "Day" || options.activeStyle.lookMode == "Flat")
                ? LabPanelTheme::Day : LabPanelTheme::Night;
        }
        for (const auto& st : rec.parsed.requestedFxStages) {
            if (st == "Drive")        { recipe.fxTags.push_back("Drive"); recipe.explicitFxStageIds.push_back("fx.tape_sat"); }
            else if (st == "Fold")    { recipe.fxTags.push_back("Drive"); recipe.explicitFxStageIds.push_back("fx.wavefolder_pro"); }
            else if (st == "Bitcrush"){ recipe.fxTags.push_back("Drive"); recipe.explicitFxStageIds.push_back("fx.bitcrusher_pro"); }
            else if (st == "Echo")    { recipe.fxTags.push_back("Space"); recipe.explicitFxStageIds.push_back("fx.ping_pong_delay"); }
            else if (st == "Two Reverbs") {
                recipe.fxTags.push_back("Space");
                recipe.explicitFxStageIds.push_back(
                    icontainsAssist(rec.parsed.rawPrompt, "shimmer") ? "fx.shimmer_fdn" : "fx.fdn_reverb");
            }
            else if (st == "Chorus")  { recipe.fxTags.push_back("Motion"); recipe.explicitFxStageIds.push_back("fx.chorus"); }
            else if (st == "Phaser")  { recipe.fxTags.push_back("Motion"); recipe.explicitFxStageIds.push_back("fx.phaser_allpass"); }
            else if (st == "Flanger") { recipe.fxTags.push_back("Motion"); recipe.explicitFxStageIds.push_back("fx.flanger"); }
            else if (st == "Wow & Flutter" || st == "Tape Damage") { recipe.fxTags.push_back("Weird"); recipe.explicitFxStageIds.push_back("fx.tape_damage"); }
            else if (st == "Compressor") { recipe.fxTags.push_back("Dynamics"); recipe.explicitFxStageIds.push_back("fx.compressor"); }
            else if (st == "OTT")     { recipe.fxTags.push_back("Dynamics"); recipe.explicitFxStageIds.push_back("fx.ott_multiband"); }
            else if (st == "Limiter") { recipe.fxTags.push_back("Dynamics"); recipe.explicitFxStageIds.push_back("sys.safety_limiter"); }
            else if (st == "Filter")  { recipe.fxTags.push_back("Tone"); recipe.explicitFxStageIds.push_back("flt.moog_ladder_nl"); }
            else if (st == "Pitch Shift") { recipe.fxTags.push_back("Transform"); recipe.explicitFxStageIds.push_back("fx.freq_shifter"); }
        }
        LabGenerator::generate(workDoc, nullptr, 0, recipe, registry, false);
        workDoc.meta().name = rec.parsed.normalizedTitle;
        if (!lockUiForBackend) {
            workDoc.scene().panelTitle = rec.parsed.normalizedTitle;
            buildCraftedStatesAndExtras(workDoc, rec.parsed, options, registry);
            applyStyleToDocument(workDoc, rec.parsed, options);
        }
    }

    // Hard-preserve Scene/UI/shaders/WebView2 when DSP Backend mode is active, then auto-bind matching UI controls.
    if (lockUiForBackend && preservedScene.is_object()) {
        auto wJson = workDoc.toJson();
        wJson["scene"] = preservedScene;
        workDoc.fromJson(wJson, registry);

        auto lowerStr = [](std::string_view sv) {
            std::string s(sv);
            for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            return s;
        };
        auto stripAlnum = [&](std::string_view sv) {
            std::string s;
            for (char ch : sv) {
                if (std::isalnum(static_cast<unsigned char>(ch)))
                    s.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
            }
            return s;
        };

        std::vector<const NodeModel*> allNodes;
        auto collectNodes = [&](auto&& self, const PatchDocument& d) -> void {
            for (const auto& n : d.nodes()) {
                allNodes.push_back(&n);
                if (n.subgraph)
                    self(self, *n.subgraph);
            }
        };
        collectNodes(collectNodes, workDoc);

        for (auto& w : workDoc.scene().widgets) {
            const auto* existingTarget = (w.binding.targetNodeId != 0)
                ? workDoc.findNodeRecursive(w.binding.targetNodeId) : nullptr;
            const bool needsBind = (existingTarget == nullptr)
                || w.binding.targetParamName.empty()
                || !existingTarget->params.contains(w.binding.targetParamName);
            if (!needsBind)
                continue;
            const std::string wClean = stripAlnum(w.label);
            if (wClean.empty())
                continue;
            int bestScore = 0;
            uint64_t bestNode = 0;
            std::string bestParam;
            for (const auto* n : allNodes) {
                if (!n) continue;
                for (const auto& kv : n->params) {
                    const std::string pClean = stripAlnum(kv.first);
                    int score = 0;
                    if (pClean == wClean)
                        score = 100;
                    else if (!pClean.empty() && (pClean.find(wClean) != std::string::npos || wClean.find(pClean) != std::string::npos))
                        score = 60;
                    else if (wClean.find("pre") != std::string::npos && pClean.find("delay") != std::string::npos)
                        score = 45;
                    else if ((wClean.find("size") != std::string::npos || wClean.find("room") != std::string::npos)
                             && (pClean.find("room") != std::string::npos || pClean.find("size") != std::string::npos))
                        score = 50;
                    if (score > bestScore && lowerStr(n->typeId) != "core.audio_out") {
                        bestScore = score;
                        bestNode = n->id;
                        bestParam = kv.first;
                    }
                }
            }
            if (bestNode != 0 && !bestParam.empty()) {
                w.binding.targetNodeId = bestNode;
                w.binding.targetParamName = bestParam;
            }
        }
    }

    // Hard Sel-mode isolation lock for Deterministic offline edits
    if (options.restrictToSelection && (!options.selectedNodeIds.empty() || !options.selectedWidgetIds.empty())) {
        nlohmann::json beforeSnap = beforeClone.toJson();
        nlohmann::json workSnap = workDoc.toJson();
        if (!options.selectedWidgetIds.empty() && beforeSnap.contains("scene") && beforeSnap["scene"].is_object()) {
            const std::unordered_set<uint64_t> selW(options.selectedWidgetIds.begin(), options.selectedWidgetIds.end());
            std::unordered_map<uint64_t, nlohmann::json> updatedW;
            if (workSnap.contains("scene") && workSnap["scene"].contains("widgets") && workSnap["scene"]["widgets"].is_array()) {
                for (const auto& wj : workSnap["scene"]["widgets"]) {
                    if (wj.is_object() && wj.contains("id") && wj["id"].is_number_integer() && wj["id"].get<int64_t>() > 0)
                        updatedW[wj["id"].get<uint64_t>()] = wj;
                }
            }
            nlohmann::json mergedW = nlohmann::json::array();
            for (const auto& bw : beforeSnap["scene"]["widgets"]) {
                const uint64_t wid = (bw.is_object() && bw.contains("id") && bw["id"].is_number_integer() && bw["id"].get<int64_t>() > 0)
                    ? bw["id"].get<uint64_t>() : 0;
                if (wid != 0 && selW.contains(wid)) {
                    if (const auto it = updatedW.find(wid); it != updatedW.end()) mergedW.push_back(it->second);
                    else mergedW.push_back(bw);
                } else {
                    mergedW.push_back(bw);
                }
            }
            workSnap["scene"]["widgets"] = std::move(mergedW);
            if (options.selectedNodeIds.empty())
                workSnap["graph"] = beforeSnap["graph"];
        }
        if (!options.selectedNodeIds.empty() && beforeSnap.contains("graph") && beforeSnap["graph"].is_object()) {
            const std::unordered_set<uint64_t> selN(options.selectedNodeIds.begin(), options.selectedNodeIds.end());
            std::unordered_map<uint64_t, nlohmann::json> updatedN;
            if (workSnap.contains("graph") && workSnap["graph"].contains("nodes") && workSnap["graph"]["nodes"].is_array()) {
                for (const auto& nj : workSnap["graph"]["nodes"]) {
                    if (nj.is_object() && nj.contains("id") && nj["id"].is_number_integer() && nj["id"].get<int64_t>() > 0)
                        updatedN[nj["id"].get<uint64_t>()] = nj;
                }
            }
            nlohmann::json mergedN = nlohmann::json::array();
            for (const auto& bn : beforeSnap["graph"]["nodes"]) {
                const uint64_t nid = (bn.is_object() && bn.contains("id") && bn["id"].is_number_integer() && bn["id"].get<int64_t>() > 0)
                    ? bn["id"].get<uint64_t>() : 0;
                if (nid != 0 && selN.contains(nid)) {
                    if (const auto it = updatedN.find(nid); it != updatedN.end()) mergedN.push_back(it->second);
                    else mergedN.push_back(bn);
                } else {
                    mergedN.push_back(bn);
                }
            }
            workSnap["graph"]["nodes"] = std::move(mergedN);
            if (options.selectedWidgetIds.empty())
                workSnap["scene"] = beforeSnap["scene"];
        }
        workDoc.fromJson(workSnap, registry);
    }

    // Iterative PatchValidator + Auto-Repair Loop (Spec 6.80)
    const uint32_t maxPasses = (options.effort == AssistEffortTier::Crafted) ? 3u
        : (options.effort == AssistEffortTier::Quick ? 1u : 2u);
    rec.validation = PatchValidator::validateAndRepair(workDoc, registry, true, maxPasses);
    rec.diff = computeDiffSummary(beforeClone, workDoc, registry);

    if (!options.dryRunDiffOnly) {
        if (options.recordUndo)
            targetDoc.commitHistoryCheckpoint("Assist: " + rec.parsed.normalizedTitle);
        targetDoc.fromJson(workDoc.toJson(), registry);
        rec.appliedToDocument = true;
    }

    const auto t1 = std::chrono::steady_clock::now();
    rec.elapsedMs = std::chrono::duration<double, std::milli>(t1 - t0).count();

    std::ostringstream md;
    md << "**" << rec.parsed.normalizedTitle << "** ("
       << (options.effort == AssistEffortTier::Quick ? "Quick" : (options.effort == AssistEffortTier::Standard ? "Standard" : "Crafted"))
       << ") — +" << rec.diff.nodesAdded << " nodes, +" << rec.diff.cablesAdded
       << " cables, " << rec.diff.widgetsStyled << " styled widgets. Audio sanity: "
       << (rec.validation.sanity.nonSilent && rec.validation.sanity.finiteOutput ? "PASS" : "WARN")
       << " (RMS " << rec.validation.sanity.rmsLevel << ").";
    rec.summaryMarkdown = md.str();

    if (!options.dryRunDiffOnly) {
        AssistHistoryItem hi;
        hi.turnId = workDoc.assistHistory().size() + 1;
        hi.prompt = rec.userPrompt;
        hi.effort = static_cast<int>(rec.effort);
        hi.styleName = rec.activeStyleName;
        hi.summary = rec.summaryMarkdown;
        hi.diagnosticsCopy = rec.validation.toCopyableString();
        hi.rmsLevel = rec.validation.sanity.rmsLevel;
        hi.nodesAdded = rec.diff.nodesAdded;
        hi.cablesAdded = rec.diff.cablesAdded;
        hi.applied = true;
        hi.elapsedMs = rec.elapsedMs;
        workDoc.addAssistHistoryItem(std::move(hi));
        targetDoc.fromJson(workDoc.toJson(), registry);
    }
    return rec;
}

} // namespace plugit::model
