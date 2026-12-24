#include "LabInternal.h"
#include "PatchBuilderHelper.h"
#include <algorithm>
#include <array>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace plugit::model::detail {

namespace {

bool isDisplayOrMetaNode(std::string_view t) noexcept
{
    return t == "core.midi_in" || t == "core.audio_in" || t == "util.scope_tap"
        || t == "poly.voice_info" || t == "poly.audio_in" || t == "poly.audio_out"
        || t == "util.gain" || t == "util.mixer4" || t == "math.arith"
        || t == "seq.master_clock" || t == "seq.step_seq16";
}

std::string classifyStageSection(std::string_view typeId, std::string_view label, bool inVoice)
{
    if (typeId.rfind("osc.", 0) == 0 || typeId.rfind("inst.", 0) == 0 || typeId == "mod.slew")
        return "Oscillator";
    if (typeId.rfind("flt.", 0) == 0)
        return "Filter";
    if (typeId == "mod.adsr" || typeId == "mod.trig_env")
        return "Amp Env";
    if (typeId.rfind("mod.", 0) == 0 || typeId == "math.attenuverter")
        return "Modulation";
    if (typeId == "core.audio_out" || typeId == "ui.widget_knob" || typeId == "util.xfade")
        return "Master";
    return inVoice ? "Voice" : ("FX: " + std::string(label.empty() ? typeId : label));
}

void scanExistingGraphParams(
    const PatchDocument& doc,
    const nodes::NodeRegistry& registry,
    bool inVoice,
    std::vector<LabKnobSpec>& outKnobs,
    uint64_t& outScopeTapId,
    uint64_t& outAmpAdsrId)
{
    for (const auto& n : doc.nodes()) {
        if (n.typeId == "util.scope_tap" && outScopeTapId == 0)
            outScopeTapId = n.id;
        if ((n.typeId == "mod.adsr" || n.typeId == "mod.trig_env") && outAmpAdsrId == 0)
            outAmpAdsrId = n.id;

        if (n.subgraph)
            scanExistingGraphParams(*n.subgraph, registry, (inVoice || n.typeId == "mod.poly_module"),
                                    outKnobs, outScopeTapId, outAmpAdsrId);

        if (isDisplayOrMetaNode(n.typeId) || n.typeId == "mod.poly_module" || n.typeId == "mod.subgraph")
            continue;

        const auto* m = registry.find(n.typeId);
        if (!m || m->parameters.empty()) continue;

        const std::string sec = classifyStageSection(n.typeId, n.label, inVoice);
        const size_t maxParams = (n.typeId == "mod.adsr") ? 4u : (inVoice ? 2u : 2u);
        size_t added = 0;
        for (const auto& p : m->parameters) {
            if (std::string_view(p.id) == "level" && n.typeId.rfind("osc.", 0) == 0) continue;
            if (std::string_view(p.id) == "fmAmount") continue;
            const float curV = n.params.contains(p.id) ? n.params.at(p.id) : p.defaultValue;
            outKnobs.push_back({n.id, n.typeId, p.id, p.displayName, sec, curV});
            if (++added >= maxParams) break;
        }
    }
}

bool containsSectionName(const std::vector<std::string>& order, std::string_view name) noexcept
{
    for (const auto& s : order)
        if (s == name) return true;
    return false;
}

bool isDynamicsFxType(std::string_view t) noexcept
{
    return t == "fx.compressor" || t == "fx.limiter" || t == "fx.multiband_comp"
        || t == "fx.brickwall_limiter" || t == "fx.sidechain_ducker"
        || t == "fx.expander" || t == "fx.upward_comp" || t == "fx.de_esser"
        || t == "fx.ott_multiband" || t == "fx.transient_shaper" || t == "sys.safety_limiter";
}

void findVisualTelemetryNodes(
    const PatchDocument& doc,
    bool inVoice,
    uint64_t& filterNodeIdOut,
    std::map<std::string, uint64_t>& dynNodeBySecOut)
{
    for (const auto& n : doc.nodes()) {
        if (n.typeId.rfind("flt.", 0) == 0 && filterNodeIdOut == 0)
            filterNodeIdOut = n.id;
        if (isDynamicsFxType(n.typeId)) {
            const std::string sec = classifyStageSection(n.typeId, n.label, inVoice);
            if (!dynNodeBySecOut.contains(sec))
                dynNodeBySecOut[sec] = n.id;
        }
        if (n.subgraph) {
            findVisualTelemetryNodes(*n.subgraph, (inVoice || n.typeId == "mod.poly_module"),
                                     filterNodeIdOut, dynNodeBySecOut);
        }
    }
}

} // namespace

void populateLabFrontPanel(
    PatchDocument& doc,
    const LabRecipe& recipe,
    const LabPlannedVoiceAndFx& plan,
    std::mt19937& rng,
    const nodes::NodeRegistry& registry,
    bool preserveValuesAndAmpEnv,
    bool appendMode)
{
    const float cr = std::clamp(static_cast<float>(recipe.creativity) / 100.0f, 0.0f, 1.0f);
    bool isDay = (recipe.panelTheme == LabPanelTheme::Day);

    uint32_t bg = isDay ? 0xffeef2f6u : 0xff0d121au;
    uint32_t plate = isDay ? 0xffdde5efu : 0xff161f2du;
    uint32_t txt = isDay ? 0xff0f172au : 0xffe6edf3u;
    uint32_t acc = isDay ? 0xff0284c7u : 0xff22d3eeu;

    auto& sc = doc.scene();
    sc.width = std::max(sc.width, 920.0f);
    sc.hasWoodCheeks = false;
    sc.bevelChrome = false;
    sc.cornerScrews = false;
    sc.knobStyle = "standard";
    sc.meterStyle = "bar";
    sc.showSectionPlates = true;
    sc.borderRadiusPx = 8.0f;
    sc.layoutStyle = "boxed_rack";
    sc.useWebViewUi = false;

    if (recipe.panelSkin != LabPanelSkinChoice::Auto) {
        switch (recipe.panelSkin) {
        case LabPanelSkinChoice::ObsidianCyan:
            sc.skin = SceneSkinPreset::ObsidianCyan;
            bg = 0xff0b1018u; plate = 0xff131c29u; txt = 0xffe6edf3u; acc = 0xff22d3eeu;
            sc.gpuShaderEnabled = true; sc.shaderPresetId = "obsidian_grid"; isDay = false;
            break;
        case LabPanelSkinChoice::Rhythm808Analog:
            sc.skin = SceneSkinPreset::Rhythm808Analog;
            bg = 0xff181412u; plate = 0xff251f1cu; txt = 0xfff8efe6u; acc = 0xfff97316u;
            sc.hasWoodCheeks = true; sc.knobStyle = "hardware_dial"; sc.meterStyle = "needle_vu";
            sc.gpuShaderEnabled = false; isDay = false;
            break;
        case LabPanelSkinChoice::NacrePearl:
            sc.skin = SceneSkinPreset::NacrePearl;
            bg = 0xff161b26u; plate = 0xff202838u; txt = 0xfff1f5f9u; acc = 0xffa78bfau;
            sc.knobStyle = "ceramic_3d"; sc.gpuShaderEnabled = true; sc.shaderPresetId = "obsidian_grid"; isDay = false;
            break;
        case LabPanelSkinChoice::GlassLight:
            sc.skin = SceneSkinPreset::GlassLight;
            bg = 0xffeef2f6u; plate = 0xffdde5efu; txt = 0xff0f172au; acc = 0xff0284c7u;
            sc.gpuShaderEnabled = false; isDay = true;
            break;
        case LabPanelSkinChoice::RadioDeepNavy:
            sc.skin = SceneSkinPreset::RadioDeepNavy;
            bg = 0xff071220u; plate = 0xff0e2236u; txt = 0xffe0f2feu; acc = 0xff2dd4bfu;
            sc.bevelChrome = true; sc.cornerScrews = true; sc.gpuShaderEnabled = true;
            sc.shaderPresetId = "obsidian_grid"; isDay = false;
            break;
        case LabPanelSkinChoice::Auto:
        default:
            break;
        }
    } else {
        if (!isDay && cr > 0.35f) {
            static constexpr uint32_t kAccPool[] = {0xff22d3eeu, 0xff10b981u, 0xffa78bfau, 0xfff59e0bu, 0xfff43f5eu};
            std::uniform_int_distribution<size_t> ad(0, 4);
            acc = kAccPool[ad(rng)];
        }
        if (isDay) {
            sc.skin = SceneSkinPreset::GlassLight;
            sc.gpuShaderEnabled = false;
        } else {
            sc.skin = (cr >= 0.72f) ? SceneSkinPreset::NacrePearl : SceneSkinPreset::ObsidianCyan;
            sc.gpuShaderEnabled = true;
            sc.shaderPresetId = "obsidian_grid";
        }
    }

    if (recipe.optionalStyle && recipe.optionalStyle->folderExists && recipe.optionalStyle->styleFileFound) {
        bg = recipe.optionalStyle->backgroundColor;
        plate = recipe.optionalStyle->platesColor;
        txt = recipe.optionalStyle->textColor;
        acc = recipe.optionalStyle->lightColor;
    }

    const bool isSplitCockpit = (recipe.panelLayout == LabPanelLayoutChoice::SplitCockpit);
    const bool isFrameless = (recipe.panelLayout == LabPanelLayoutChoice::FramelessShader);
    const bool isPixelFlat = (recipe.panelLayout == LabPanelLayoutChoice::PixelFlat);
    if (isSplitCockpit) {
        sc.layoutStyle = "split_cockpit";
        sc.showSectionPlates = true;
    } else if (isFrameless) {
        sc.layoutStyle = "frameless_shader";
        sc.showSectionPlates = false;
        sc.gpuShaderEnabled = true;
    } else if (isPixelFlat) {
        sc.layoutStyle = "pixel_flat";
        sc.borderRadiusPx = 0.0f;
        sc.knobStyle = "minimal";
        sc.gpuShaderEnabled = false;
    }

    sc.backgroundColor = bg;
    sc.accentColor = acc;
    sc.plateColor = plate;
    sc.textColor = txt;
    sc.knobsColor = acc;
    sc.panelTitle = plan.generatedTitle;
    sc.panelLocked = true;

    if (recipe.optionalStyle && (recipe.optionalStyle->styleFileFound || recipe.optionalStyle->referenceAnalysis.valid)) {
        sc.fontName = recipe.optionalStyle->fontName.empty() ? "Inter" : recipe.optionalStyle->fontName;
        sc.lookMode = recipe.optionalStyle->lookMode;
        sc.knobStyle = recipe.optionalStyle->knobStyle;
        sc.meterStyle = recipe.optionalStyle->meterStyle;
        sc.knobsColor = recipe.optionalStyle->knobsColor;
        sc.hasWoodCheeks = recipe.optionalStyle->hasWoodCheeks;
        sc.noSectionBadges = recipe.optionalStyle->noSectionBadges;
        sc.singleAccentOnly = recipe.optionalStyle->singleAccentOnly;
        sc.uppercaseLabels = recipe.optionalStyle->uppercaseLabels;
        if (sc.lookMode == "hardware" && isDay)
            sc.gpuShaderEnabled = false;
    }

    bool hadKeyboardBefore = false;
    int32_t existingMaxSlot = -1;
    float startY = 58.0f;
    if (appendMode) {
        float maxWBot = 58.0f;
        for (const auto& w : sc.widgets) {
            if (w.kind != SceneWidgetKind::Keyboard)
                maxWBot = std::max(maxWBot, w.y + w.h + 16.0f);
            else
                hadKeyboardBefore = true;
            existingMaxSlot = std::max(existingMaxSlot, w.binding.dawSlotIndex);
        }
        startY = maxWBot;
    } else {
        if (preserveValuesAndAmpEnv) {
            for (const auto& w : sc.widgets) {
                if (w.kind == SceneWidgetKind::Keyboard) { hadKeyboardBefore = true; break; }
            }
        }
        sc.widgets.clear();
        sc.layerGroups.clear();
    }

    // Extract controls cleanly across nested voice subgraph & root FX chain
    std::vector<LabKnobSpec> knobs = plan.panelKnobs;
    uint64_t scopeTapId = plan.scopeTapId;
    uint64_t ampAdsrId = plan.ampAdsrId;

    if (preserveValuesAndAmpEnv || knobs.empty()) {
        knobs.clear();
        scanExistingGraphParams(doc, registry, false, knobs, scopeTapId, ampAdsrId);
    } else {
        // Refresh current parameter values (respecting any Row Locks restored before panel generation)
        for (auto& k : knobs) {
            if (const auto* n = doc.findNodeRecursive(k.nodeId)) {
                if (const auto it = n->params.find(k.paramId); it != n->params.end())
                    k.value = it->second;
            }
        }
    }

    // Group controls by section preserving logical order (MNodes Page 10: one section per stage!)
    std::vector<std::string> sectionOrder;
    std::map<std::string, std::vector<LabKnobSpec>> bySection;
    for (const auto& k : knobs) {
        const std::string sec = k.section.empty() ? "Voice" : k.section;
        if (!containsSectionName(sectionOrder, sec))
            sectionOrder.push_back(sec);
        bySection[sec].push_back(k);
    }

    if (!appendMode) {
        SceneWidgetModel titleW;
        titleW.id = doc.allocateId();
        titleW.kind = SceneWidgetKind::Label;
        titleW.label = plan.generatedTitle;
        titleW.x = 24.0f;
        titleW.y = 14.0f;
        titleW.w = sc.width - 48.0f;
        titleW.h = 30.0f;
        titleW.anchorLeft = true;
        titleW.anchorRight = true;
        titleW.fontSize = 15.5f;
        titleW.accentColor = acc;
        titleW.bgColor = bg;
        titleW.textColor = txt;
        titleW.binding.dawSlotIndex = -1;
        doc.addSceneWidget(std::move(titleW), false);
    }

    const float marginX = 24.0f;
    const float gap = 14.0f;
    const float maxRight = sc.width - marginX;
    bool embeddedDynEq = false;
    bool embeddedTopScope = false;

    // Split Cockpit top telemetry bay (or Dynamic EQ hero bay for Mastering!)
    if (!appendMode && (isSplitCockpit || (plan.hasDynamicEq && plan.dynamicEqId != 0))) {
        const float bayY = 54.0f;
        const float bayH = 128.0f;
        const float totalW = maxRight - marginX;
        if (plan.hasDynamicEq && plan.dynamicEqId != 0) {
            const float eqW = isSplitCockpit ? (totalW - 220.0f - gap) : totalW;
            SceneWidgetModel eqWgt;
            eqWgt.id = doc.allocateId();
            eqWgt.kind = SceneWidgetKind::DynamicEq;
            eqWgt.label = "Dynamic EQ 24";
            eqWgt.x = marginX;
            eqWgt.y = bayY;
            eqWgt.w = std::max(320.0f, eqW);
            eqWgt.h = bayH;
            eqWgt.anchorLeft = true;
            eqWgt.anchorRight = true;
            eqWgt.scopeNodeId = plan.dynamicEqId;
            eqWgt.accentColor = acc;
            eqWgt.bgColor = bg;
            eqWgt.textColor = txt;
            eqWgt.cornerRadius = isPixelFlat ? 0.0f : 8.0f;
            eqWgt.binding.dawSlotIndex = -1;
            doc.addSceneWidget(std::move(eqWgt), false);
            embeddedDynEq = true;

            if (isSplitCockpit && scopeTapId != 0) {
                SceneWidgetModel scopeW;
                scopeW.id = doc.allocateId();
                scopeW.kind = SceneWidgetKind::ScopeDisplay;
                scopeW.label = "Master Scope";
                scopeW.x = marginX + std::max(320.0f, eqW) + gap;
                scopeW.y = bayY;
                scopeW.w = std::max(140.0f, maxRight - scopeW.x);
                scopeW.h = bayH;
                scopeW.anchorLeft = false;
                scopeW.anchorRight = true;
                scopeW.scopeNodeId = scopeTapId;
                scopeW.accentColor = acc;
                scopeW.bgColor = bg;
                scopeW.textColor = txt;
                scopeW.cornerRadius = isPixelFlat ? 0.0f : 8.0f;
                scopeW.binding.dawSlotIndex = -1;
                doc.addSceneWidget(std::move(scopeW), false);
                embeddedTopScope = true;
            }
            startY = bayY + bayH + gap;
        } else if (isSplitCockpit && scopeTapId != 0) {
            const float halfW = (totalW - gap) * 0.5f;
            SceneWidgetModel scopeW;
            scopeW.id = doc.allocateId();
            scopeW.kind = SceneWidgetKind::ScopeDisplay;
            scopeW.label = "Scope";
            scopeW.x = marginX;
            scopeW.y = bayY;
            scopeW.w = halfW;
            scopeW.h = bayH;
            scopeW.anchorLeft = true;
            scopeW.anchorRight = false;
            scopeW.scopeNodeId = scopeTapId;
            scopeW.accentColor = acc;
            scopeW.bgColor = bg;
            scopeW.textColor = txt;
            scopeW.cornerRadius = 8.0f;
            scopeW.binding.dawSlotIndex = -1;
            doc.addSceneWidget(std::move(scopeW), false);

            SceneWidgetModel specW;
            specW.id = doc.allocateId();
            specW.kind = SceneWidgetKind::SpectrumAnalyzer;
            specW.label = "Spectrum";
            specW.x = marginX + halfW + gap;
            specW.y = bayY;
            specW.w = halfW;
            specW.h = bayH;
            specW.anchorLeft = false;
            specW.anchorRight = true;
            specW.scopeNodeId = scopeTapId;
            specW.accentColor = acc;
            specW.bgColor = bg;
            specW.textColor = txt;
            specW.cornerRadius = 8.0f;
            specW.binding.dawSlotIndex = -1;
            doc.addSceneWidget(std::move(specW), false);
            embeddedTopScope = true;
            startY = bayY + bayH + gap;
        }
    }
    (void)embeddedDynEq;

    static constexpr uint32_t kStagePalette[] = {
        0xff22d3eeu, 0xff10b981u, 0xfff59e0bu, 0xffa78bfau, 0xff38bdf8u, 0xfff43f5eu
    };
    float curX = marginX;
    float curY = startY;
    float rowMaxH = 146.0f;
    int32_t slot = existingMaxSlot + 1;
    size_t stageIdx = 0;

    const int maxPerSec = (recipe.optionalStyle && recipe.optionalStyle->maxKnobsPerSection > 0)
        ? recipe.optionalStyle->maxKnobsPerSection : 0;
    const bool addVuMeter = (sc.meterStyle == "needle_vu");

    uint64_t filterNodeId = 0;
    std::map<std::string, uint64_t> dynNodeBySec;
    findVisualTelemetryNodes(doc, false, filterNodeId, dynNodeBySec);
    for (const auto& [fxSec, fxId] : plan.fxStageNodes) {
        if (const auto* fn = doc.findNodeRecursive(fxId)) {
            if (isDynamicsFxType(fn->typeId))
                dynNodeBySec[fxSec] = fxId;
            if (fn->typeId.rfind("flt.", 0) == 0 && filterNodeId == 0)
                filterNodeId = fxId;
        }
    }

    for (const auto& secName : sectionOrder) {
        auto sknobs = bySection[secName];
        if (maxPerSec > 0 && static_cast<int>(sknobs.size()) > maxPerSec)
            sknobs.resize(static_cast<size_t>(maxPerSec));
        const bool isAmpSec = (secName == "Amp Env" && ampAdsrId != 0);
        const bool isFilterSec = (secName == "Filter" && !embeddedTopScope && (filterNodeId != 0 || scopeTapId != 0));
        const auto dynIt = dynNodeBySec.find(secName);
        const bool isDynSec = (dynIt != dynNodeBySec.end());
        const bool isMasterSec = (secName == "Master" && !embeddedTopScope && scopeTapId != 0);
        const bool hasVu = (secName == "Master" && addVuMeter);
        const float extraW = (isAmpSec ? 148.0f : 0.0f)
                           + (isFilterSec ? 144.0f : 0.0f)
                           + (isDynSec ? 52.0f : 0.0f)
                           + (isMasterSec ? 148.0f : 0.0f)
                           + (hasVu ? 124.0f : 0.0f);
        const float knobW = 78.0f;
        const float knobPitch = 82.0f;
        const float plateW = std::clamp(24.0f + static_cast<float>(sknobs.size()) * knobPitch + extraW, 130.0f, maxRight - marginX);
        const float plateH = 144.0f;

        if (curX + plateW > maxRight && curX > marginX) {
            curX = marginX;
            curY += rowMaxH + gap;
            rowMaxH = plateH;
        }
        rowMaxH = std::max(rowMaxH, plateH);

        const uint32_t secAcc = (cr >= 0.78f && !isDay && !sc.singleAccentOnly) ? kStagePalette[stageIdx % 6] : acc;
        ++stageIdx;

        if (!isFrameless) {
            SceneWidgetModel plateWgt;
            plateWgt.id = doc.allocateId();
            plateWgt.kind = SceneWidgetKind::Shape;
            plateWgt.cornerRadius = isPixelFlat ? 0.0f : (10.0f + cr * 6.0f);
            plateWgt.label = secName;
            plateWgt.x = curX;
            plateWgt.y = curY;
            plateWgt.w = plateW;
            plateWgt.h = plateH;
            plateWgt.bgColor = plate;
            plateWgt.accentColor = secAcc;
            plateWgt.textColor = txt;
            plateWgt.binding.dawSlotIndex = -1;
            doc.addSceneWidget(std::move(plateWgt), false);
        }

        float itemX = curX + 12.0f;
        if (isAmpSec) {
            SceneWidgetModel envView;
            envView.id = doc.allocateId();
            envView.kind = SceneWidgetKind::EnvelopeView;
            envView.label = "Env";
            envView.x = itemX;
            envView.y = curY + 30.0f;
            envView.w = 136.0f;
            envView.h = 98.0f;
            envView.scopeNodeId = ampAdsrId;
            envView.accentColor = secAcc;
            envView.bgColor = bg;
            envView.textColor = txt;
            envView.binding.dawSlotIndex = -1;
            doc.addSceneWidget(std::move(envView), false);
            itemX += 144.0f;
        } else if (isFilterSec) {
            SceneWidgetModel fltSpec;
            fltSpec.id = doc.allocateId();
            fltSpec.kind = SceneWidgetKind::SpectrumAnalyzer;
            fltSpec.label = "Filter Curve";
            fltSpec.x = itemX;
            fltSpec.y = curY + 30.0f;
            fltSpec.w = 136.0f;
            fltSpec.h = 98.0f;
            fltSpec.scopeNodeId = (scopeTapId != 0) ? scopeTapId : filterNodeId;
            fltSpec.accentColor = secAcc;
            fltSpec.bgColor = bg;
            fltSpec.textColor = txt;
            fltSpec.binding.dawSlotIndex = -1;
            doc.addSceneWidget(std::move(fltSpec), false);
            itemX += 144.0f;
        } else if (isMasterSec) {
            SceneWidgetModel scopeW;
            scopeW.id = doc.allocateId();
            scopeW.kind = SceneWidgetKind::ScopeDisplay;
            scopeW.label = "Scope";
            scopeW.x = itemX;
            scopeW.y = curY + 30.0f;
            scopeW.w = 136.0f;
            scopeW.h = 98.0f;
            scopeW.scopeNodeId = scopeTapId;
            scopeW.accentColor = secAcc;
            scopeW.bgColor = bg;
            scopeW.textColor = txt;
            scopeW.binding.dawSlotIndex = -1;
            doc.addSceneWidget(std::move(scopeW), false);
            itemX += 144.0f;
        }
        if (isDynSec) {
            SceneWidgetModel grMeter;
            grMeter.id = doc.allocateId();
            grMeter.kind = SceneWidgetKind::LevelMeter;
            grMeter.label = "GR dB";
            grMeter.x = itemX;
            grMeter.y = curY + 30.0f;
            grMeter.w = 44.0f;
            grMeter.h = 98.0f;
            grMeter.scopeNodeId = dynIt->second;
            grMeter.accentColor = secAcc;
            grMeter.bgColor = bg;
            grMeter.textColor = txt;
            grMeter.binding.dawSlotIndex = -1;
            doc.addSceneWidget(std::move(grMeter), false);
            itemX += 52.0f;
        }
        if (hasVu) {
            SceneWidgetModel vu;
            vu.id = doc.allocateId();
            vu.kind = SceneWidgetKind::LevelMeter;
            vu.label = "OUTPUT VU";
            vu.x = itemX;
            vu.y = curY + 30.0f;
            vu.w = 116.0f;
            vu.h = 98.0f;
            vu.accentColor = secAcc;
            vu.bgColor = bg;
            vu.textColor = txt;
            vu.binding.dawSlotIndex = -1;
            doc.addSceneWidget(std::move(vu), false);
            itemX += 122.0f;
        }

        for (const auto& k : sknobs) {
            doc.addSceneWidget(
                makePanelKnob(doc.allocateId(), k.label, itemX, curY + 32.0f, secAcc, plate, txt,
                              k.nodeId, registry, k.typeId, k.paramId, k.value, slot++, knobW, 98.0f),
                false);
            itemX += knobPitch;
        }

        curX += plateW + gap;
    }

    float bottomY = curY + rowMaxH + gap;

    // Optional visual orb on high-creativity panels (non-overlapping right corner if space or bottom strip)
    if (cr >= 0.72f && scopeTapId != 0) {
        SceneWidgetModel orb;
        orb.id = doc.allocateId();
        orb.kind = SceneWidgetKind::ShaderOrb;
        orb.label = "Resonance Orb";
        orb.x = marginX;
        orb.y = bottomY;
        orb.w = 96.0f;
        orb.h = 96.0f;
        orb.scopeNodeId = scopeTapId;
        orb.accentColor = acc;
        orb.bgColor = bg;
        orb.textColor = txt;
        orb.binding.dawSlotIndex = -1;
        doc.addSceneWidget(std::move(orb), false);
        bottomY += 108.0f;
    }

    const bool hasMidi = (recipe.mode != LabMode::FxChain && recipe.mode != LabMode::Mastering) || hadKeyboardBefore;
    if (hasMidi && !appendMode) {
        SceneWidgetModel kb;
        kb.id = doc.allocateId();
        kb.kind = SceneWidgetKind::Keyboard;
        kb.label = "MIDI Keyboard";
        kb.x = marginX;
        kb.y = bottomY;
        kb.w = sc.width - marginX * 2.0f;
        kb.h = 104.0f;
        kb.anchorLeft = true;
        kb.anchorRight = true;
        kb.accentColor = acc;
        kb.bgColor = isDay ? 0xffe2e8f0u : 0xff0d121au;
        kb.textColor = txt;
        kb.binding.dawSlotIndex = -1;
        doc.addSceneWidget(std::move(kb), false);
        bottomY += 118.0f;
    }

    sc.height = std::max(520.0f, bottomY + 14.0f);

    if (recipe.useWebViewSkin)
        populateLabWebViewSkin(doc, recipe, plan, rng);
}

} // namespace plugit::model::detail
