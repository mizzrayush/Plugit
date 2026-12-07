#include "plugit/model/ShowcasePanelBuilder.h"
#include "plugit/model/FactoryModuleLibrary6B.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>

namespace plugit::model {

namespace {

bool isLightSkin(SceneSkinPreset s)
{
    return s == SceneSkinPreset::GlassLight || s == SceneSkinPreset::NacrePearl;
}

std::string makeParamSlug(std::string_view label, std::string_view fallback)
{
    std::string out;
    out.reserve(label.size());
    for (unsigned char c : label) {
        if (std::isalnum(c))
            out.push_back(static_cast<char>(std::tolower(c)));
        else if ((c == ' ' || c == '-' || c == '_') && !out.empty() && out.back() != '_')
            out.push_back('_');
    }
    while (!out.empty() && out.back() == '_') out.pop_back();
    if (out.empty()) out = std::string(fallback);
    return out;
}

std::vector<uint32_t> collectDirPorts(const nodes::NodeMetadata* meta, core::SignalType sig, bool isOut)
{
    std::vector<uint32_t> out;
    if (!meta) return out;
    uint32_t dirIdx = 0;
    for (const auto& p : meta->ports) {
        if (p.isOutput != isOut) continue;
        if (p.type == sig) out.push_back(dirIdx);
        ++dirIdx;
    }
    return out;
}

void resolveParamDesc(
    const PatchDocument& doc,
    uint64_t nodeId,
    std::string_view paramName,
    float fMin, float fMax, float fDef, float fSkew, std::string_view fUnit,
    ParameterBindingModel& out)
{
    out.targetNodeId = nodeId;
    out.targetParamName = std::string(paramName);
    out.minValue = fMin;
    out.maxValue = fMax;
    out.defaultValue = fDef;
    out.skew = fSkew > 0.0f ? fSkew : 1.0f;
    out.unit = std::string(fUnit);
    out.step = 0.0f;

    if (const auto* nm = doc.findNodeRecursive(nodeId)) {
        if (nm->processor) {
            for (const auto& pd : nm->processor->getParameters()) {
                if (pd.id && paramName == pd.id) {
                    out.minValue = pd.minValue;
                    out.maxValue = std::max(pd.minValue + 1.0e-4f, pd.maxValue);
                    out.defaultValue = pd.defaultValue;
                    if (pd.skew > 0.0f && fSkew == 1.0f) out.skew = pd.skew;
                    if (out.unit.empty() && pd.unit) out.unit = pd.unit;
                    out.step = pd.step;
                    break;
                }
            }
        }
        if (auto it = nm->params.find(std::string(paramName)); it != nm->params.end())
            out.defaultValue = std::clamp(it->second, out.minValue, out.maxValue);
    }
}

} // namespace

ShowcasePanelBuilder::ShowcasePanelBuilder(PatchDocument& doc, const nodes::NodeRegistry& reg)
    : doc_(doc), reg_(reg)
{
}

void ShowcasePanelBuilder::configureDocument(
    std::string_view metaId,
    std::string_view title,
    std::string_view category,
    std::string_view role,
    std::string_view pluginName,
    std::string_view pluginCode,
    bool isSynth,
    bool needsMidiInput,
    bool needsMidiOutput,
    bool isMidiEffect,
    SceneSkinPreset skin,
    std::string_view shaderPresetId,
    uint32_t bgColor,
    uint32_t accentColor,
    float width,
    float height)
{
    doc_.meta() = {std::string(metaId), std::string(title), "Plugit 6E Flagship", std::string(category), std::string(role)};
    auto& ec = doc_.exportConfig();
    ec.pluginName = std::string(pluginName);
    ec.pluginCode = std::string(pluginCode);
    ec.companyName = "Plugit";
    ec.bundleId = "com.plugit." + ec.pluginName;
    ec.isSynth = isSynth;
    ec.needsMidiInput = needsMidiInput;
    ec.needsMidiOutput = needsMidiOutput;
    ec.isMidiEffect = isMidiEffect;

    accent_ = accentColor;
    bg_ = bgColor;
    const bool light = isLightSkin(skin);
    textCol_ = light ? 0xff0f172au : 0xfff0f6fcu;

    auto& sc = doc_.scene();
    sc.width = width;
    sc.height = height;
    sc.panelTitle = std::string(title);
    sc.skin = skin;
    sc.shaderPresetId = std::string(shaderPresetId);
    sc.gpuShaderEnabled = true;
    sc.backgroundColor = bgColor;
    sc.accentColor = accentColor;
    sc.knobsColor = accentColor;
    sc.deviceId = std::string(metaId);
    sc.lookMode = light ? "Day" : (skin == SceneSkinPreset::Rhythm808Analog ? "hardware" : "Night");
    sc.knobStyle = light ? "minimal" : (skin == SceneSkinPreset::Rhythm808Analog ? "hardware_dial" : "standard");
    if (skin == SceneSkinPreset::Rhythm808Analog) {
        sc.meterStyle = "needle_vu";
        sc.hasWoodCheeks = true;
        sc.uppercaseLabels = true;
    }
}

uint64_t ShowcasePanelBuilder::addNode(std::string_view typeId, float x, float y, std::string_view label)
{
    const uint64_t id = doc_.addNode(reg_, std::string(typeId), x, y, false);
    if (id != 0 && !label.empty()) {
        if (auto* nm = doc_.findNode(id))
            nm->label = std::string(label);
    }
    return id;
}

bool ShowcasePanelBuilder::setParam(uint64_t nodeId, std::string_view paramName, float plainVal)
{
    return doc_.setNodeParam(nodeId, std::string(paramName), plainVal, false);
}

bool ShowcasePanelBuilder::setSource(uint64_t nodeId, std::string_view src)
{
    if (auto* nm = doc_.findNodeRecursive(nodeId); nm && nm->processor) {
        const bool ok = nm->processor->setProgramSource(src);
        nm->state["programSource"] = std::string(src);
        return ok;
    }
    return false;
}

bool ShowcasePanelBuilder::wirePort(core::SignalType sig, uint64_t srcId, uint32_t srcPort, uint64_t dstId, uint32_t dstPort)
{
    return doc_.addCable(sig, srcId, srcPort, dstId, dstPort, false) != 0;
}

bool ShowcasePanelBuilder::wireSignal(core::SignalType sig, uint64_t srcId, uint64_t dstId, bool stereoPair)
{
    const auto* sn = doc_.findNode(srcId);
    const auto* dn = doc_.findNode(dstId);
    if (!sn || !dn) return false;
    const auto outs = collectDirPorts(reg_.find(sn->typeId), sig, true);
    const auto ins = collectDirPorts(reg_.find(dn->typeId), sig, false);
    if (outs.empty() || ins.empty()) return false;

    if (sig == core::SignalType::Audio && stereoPair) {
        doc_.addCable(sig, srcId, outs[0], dstId, ins[0], false);
        if (ins.size() >= 2) {
            const uint32_t sr = (outs.size() >= 2) ? outs[1] : outs[0];
            doc_.addCable(sig, srcId, sr, dstId, ins[1], false);
        }
        return true;
    }
    return doc_.addCable(sig, srcId, outs[0], dstId, ins[0], false) != 0;
}

void ShowcasePanelBuilder::addSectionPlate(
    float x, float y, float w, float h, std::string_view title,
    uint32_t plateBg, int tabGroup, int tabPage)
{
    const bool light = isLightSkin(doc_.scene().skin);
    uint32_t effPlate = plateBg;
    if (light && plateBg == 0xa8121926u) effPlate = 0xc8ffffffu;

    SceneWidgetModel sh;
    sh.id = doc_.allocateId();
    sh.kind = SceneWidgetKind::Shape;
    sh.label = "";
    sh.x = x; sh.y = y; sh.w = w; sh.h = h;
    sh.shapeType = 0;
    sh.cornerRadius = 11.0f;
    sh.strokeWidth = 1.1f;
    sh.bgColor = effPlate;
    sh.accentColor = light ? 0x350f172au : ((accent_ & 0x00ffffffu) | 0x42000000u);
    sh.tabGroupIndex = tabGroup;
    sh.tabPageIndex = tabPage >= 0 ? tabPage : 0;
    doc_.addSceneWidget(std::move(sh), false);

    if (!title.empty()) {
        SceneWidgetModel lbl;
        lbl.id = doc_.allocateId();
        lbl.kind = SceneWidgetKind::Label;
        lbl.label = std::string(title);
        lbl.x = x + 12.0f; lbl.y = y + 6.0f; lbl.w = std::max(40.0f, w - 24.0f); lbl.h = 18.0f;
        lbl.fontSize = 11.0f;
        lbl.textColor = light ? 0xff0f172au : accent_;
        lbl.tabGroupIndex = tabGroup;
        lbl.tabPageIndex = tabPage >= 0 ? tabPage : 0;
        doc_.addSceneWidget(std::move(lbl), false);
    }
}

uint64_t ShowcasePanelBuilder::addKnob(
    float x, float y, float w, float h, std::string_view label,
    uint64_t nodeId, std::string_view paramName,
    float fMin, float fMax, float fDef, float skew,
    std::string_view unit, std::string_view tooltip,
    int tabGroup, int tabPage, bool dawExpose)
{
    SceneWidgetModel wm;
    wm.id = doc_.allocateId();
    wm.kind = SceneWidgetKind::RotaryKnob;
    wm.label = std::string(label);
    wm.tooltip = std::string(tooltip);
    wm.x = x; wm.y = y; wm.w = w; wm.h = h;
    wm.accentColor = accent_;
    wm.bgColor = isLightSkin(doc_.scene().skin) ? 0xd8f1f5f9u : 0xff141b26u;
    wm.textColor = textCol_;
    wm.tabGroupIndex = tabGroup;
    wm.tabPageIndex = tabPage >= 0 ? tabPage : 0;
    wm.tabOrder = static_cast<int>(doc_.scene().widgets.size());

    wm.binding.widgetId = wm.id;
    wm.binding.label = wm.label;
    wm.binding.exposedParamId = makeParamSlug(label, paramName);
    wm.binding.dawSlotIndex = (dawExpose && nextDawSlot_ < static_cast<int32_t>(core::kMaxStudioDawParameters))
        ? nextDawSlot_++ : -1;
    resolveParamDesc(doc_, nodeId, paramName, fMin, fMax, fDef, skew, unit, wm.binding);
    const uint64_t wid = wm.id;
    doc_.addSceneWidget(std::move(wm), false);
    return wid;
}

uint64_t ShowcasePanelBuilder::addSlider(
    float x, float y, float w, float h, bool vertical, std::string_view label,
    uint64_t nodeId, std::string_view paramName,
    float fMin, float fMax, float fDef, std::string_view tooltip,
    int tabGroup, int tabPage, bool dawExpose)
{
    SceneWidgetModel wm;
    wm.id = doc_.allocateId();
    wm.kind = vertical ? SceneWidgetKind::VerticalSlider : SceneWidgetKind::HorizontalSlider;
    wm.label = std::string(label);
    wm.tooltip = std::string(tooltip);
    wm.x = x; wm.y = y; wm.w = w; wm.h = h;
    wm.accentColor = accent_;
    wm.bgColor = isLightSkin(doc_.scene().skin) ? 0xd8f1f5f9u : 0xff141b26u;
    wm.textColor = textCol_;
    wm.tabGroupIndex = tabGroup;
    wm.tabPageIndex = tabPage >= 0 ? tabPage : 0;
    wm.binding.widgetId = wm.id;
    wm.binding.label = wm.label;
    wm.binding.exposedParamId = makeParamSlug(label, paramName);
    wm.binding.dawSlotIndex = (dawExpose && nextDawSlot_ < static_cast<int32_t>(core::kMaxStudioDawParameters))
        ? nextDawSlot_++ : -1;
    resolveParamDesc(doc_, nodeId, paramName, fMin, fMax, fDef, 1.0f, {}, wm.binding);
    const uint64_t wid = wm.id;
    doc_.addSceneWidget(std::move(wm), false);
    return wid;
}

uint64_t ShowcasePanelBuilder::addToggle(
    float x, float y, float w, float h, std::string_view label,
    uint64_t nodeId, std::string_view paramName,
    std::string_view tooltip, int tabGroup, int tabPage)
{
    SceneWidgetModel wm;
    wm.id = doc_.allocateId();
    wm.kind = SceneWidgetKind::ToggleButton;
    wm.label = std::string(label);
    wm.tooltip = std::string(tooltip);
    wm.x = x; wm.y = y; wm.w = w; wm.h = h;
    wm.accentColor = accent_;
    wm.bgColor = isLightSkin(doc_.scene().skin) ? 0xd8e2e8f0u : 0xff141c28u;
    wm.textColor = textCol_;
    wm.fontSize = 11.5f;
    wm.tabGroupIndex = tabGroup;
    wm.tabPageIndex = tabPage >= 0 ? tabPage : 0;
    wm.binding.widgetId = wm.id;
    wm.binding.label = wm.label;
    wm.binding.exposedParamId = makeParamSlug(label, paramName);
    wm.binding.dawSlotIndex = (nextDawSlot_ < static_cast<int32_t>(core::kMaxStudioDawParameters))
        ? nextDawSlot_++ : -1;
    resolveParamDesc(doc_, nodeId, paramName, 0.0f, 1.0f, 1.0f, 1.0f, {}, wm.binding);
    wm.binding.step = 1.0f;
    const uint64_t wid = wm.id;
    doc_.addSceneWidget(std::move(wm), false);
    return wid;
}

uint64_t ShowcasePanelBuilder::addCombo(
    float x, float y, float w, float h, std::string_view label,
    uint64_t nodeId, std::string_view paramName,
    std::string_view itemsPipe, int tabGroup, int tabPage)
{
    SceneWidgetModel wm;
    wm.id = doc_.allocateId();
    wm.kind = SceneWidgetKind::ComboBox;
    wm.label = std::string(label);
    wm.tabLabels = std::string(itemsPipe);
    wm.x = x; wm.y = y; wm.w = w; wm.h = h;
    wm.accentColor = accent_;
    wm.bgColor = isLightSkin(doc_.scene().skin) ? 0xd8f1f5f9u : 0xff141c28u;
    wm.textColor = textCol_;
    wm.tabGroupIndex = tabGroup;
    wm.tabPageIndex = tabPage >= 0 ? tabPage : 0;
    wm.binding.widgetId = wm.id;
    wm.binding.label = wm.label;
    wm.binding.exposedParamId = makeParamSlug(label, paramName);
    wm.binding.dawSlotIndex = (nextDawSlot_ < static_cast<int32_t>(core::kMaxStudioDawParameters))
        ? nextDawSlot_++ : -1;
    resolveParamDesc(doc_, nodeId, paramName, 0.0f, 7.0f, 0.0f, 1.0f, {}, wm.binding);
    const uint64_t wid = wm.id;
    doc_.addSceneWidget(std::move(wm), false);
    return wid;
}

uint64_t ShowcasePanelBuilder::addPresetManager(float x, float y, float w, float h)
{
    SceneWidgetModel wm;
    wm.id = doc_.allocateId();
    wm.kind = SceneWidgetKind::PresetManager;
    wm.label = doc_.scene().panelTitle;
    wm.x = x; wm.y = y; wm.w = w; wm.h = h;
    wm.accentColor = accent_;
    wm.textColor = textCol_;
    const uint64_t wid = wm.id;
    doc_.addSceneWidget(std::move(wm), false);
    return wid;
}

uint64_t ShowcasePanelBuilder::addTabRack(float x, float y, float w, float h, std::string_view tabsPipe, int tabGroup)
{
    SceneWidgetModel wm;
    wm.id = doc_.allocateId();
    wm.kind = SceneWidgetKind::TabRack;
    wm.label = "Tabs";
    wm.tabLabels = std::string(tabsPipe);
    wm.tabGroupIndex = tabGroup;
    wm.x = x; wm.y = y; wm.w = w; wm.h = h;
    wm.accentColor = accent_;
    wm.bgColor = isLightSkin(doc_.scene().skin) ? 0xd8e2e8f0u : 0xff131b26u;
    const uint64_t wid = wm.id;
    doc_.addSceneWidget(std::move(wm), false);
    return wid;
}

uint64_t ShowcasePanelBuilder::addDiceButton(float x, float y, float w, float h, std::string_view tooltip)
{
    SceneWidgetModel wm;
    wm.id = doc_.allocateId();
    wm.kind = SceneWidgetKind::DiceButton;
    wm.label = "Dice";
    wm.tooltip = std::string(tooltip);
    wm.x = x; wm.y = y; wm.w = w; wm.h = h;
    wm.accentColor = accent_;
    const uint64_t wid = wm.id;
    doc_.addSceneWidget(std::move(wm), false);
    return wid;
}

uint64_t ShowcasePanelBuilder::addShaderOrb(
    float x, float y, float w, float h, std::string_view label,
    uint64_t nodeX, std::string_view paramX, uint64_t nodeY, std::string_view paramY)
{
    SceneWidgetModel wm;
    wm.id = doc_.allocateId();
    wm.kind = SceneWidgetKind::ShaderOrb;
    wm.label = std::string(label);
    wm.x = x; wm.y = y; wm.w = w; wm.h = h;
    wm.accentColor = accent_;
    wm.binding.widgetId = wm.id;
    wm.binding.label = wm.label + " X";
    wm.binding.exposedParamId = makeParamSlug(label, paramX) + "_x";
    wm.binding.dawSlotIndex = (nextDawSlot_ < static_cast<int32_t>(core::kMaxStudioDawParameters))
        ? nextDawSlot_++ : -1;
    resolveParamDesc(doc_, nodeX, paramX, 0.0f, 1.0f, 0.5f, 1.0f, {}, wm.binding);

    wm.bindingY.widgetId = wm.id;
    wm.bindingY.label = wm.label + " Y";
    wm.bindingY.exposedParamId = makeParamSlug(label, paramY) + "_y";
    wm.bindingY.dawSlotIndex = (nextDawSlot_ < static_cast<int32_t>(core::kMaxStudioDawParameters))
        ? nextDawSlot_++ : -1;
    resolveParamDesc(doc_, nodeY, paramY, 0.0f, 1.0f, 0.5f, 1.0f, {}, wm.bindingY);

    const uint64_t wid = wm.id;
    doc_.addSceneWidget(std::move(wm), false);
    return wid;
}

uint64_t ShowcasePanelBuilder::addXyPad(
    float x, float y, float w, float h, std::string_view label,
    uint64_t nodeX, std::string_view paramX, uint64_t nodeY, std::string_view paramY,
    int tabGroup, int tabPage)
{
    SceneWidgetModel wm;
    wm.id = doc_.allocateId();
    wm.kind = SceneWidgetKind::XYPad;
    wm.label = std::string(label);
    wm.x = x; wm.y = y; wm.w = w; wm.h = h;
    wm.accentColor = accent_;
    wm.bgColor = isLightSkin(doc_.scene().skin) ? 0xd8f1f5f9u : 0xff101824u;
    wm.textColor = textCol_;
    wm.tabGroupIndex = tabGroup;
    wm.tabPageIndex = tabPage >= 0 ? tabPage : 0;
    wm.binding.widgetId = wm.id;
    wm.binding.label = wm.label + " X";
    wm.binding.exposedParamId = makeParamSlug(label, paramX) + "_x";
    wm.binding.dawSlotIndex = (nextDawSlot_ < static_cast<int32_t>(core::kMaxStudioDawParameters))
        ? nextDawSlot_++ : -1;
    resolveParamDesc(doc_, nodeX, paramX, 0.0f, 1.0f, 0.5f, 1.0f, {}, wm.binding);

    wm.bindingY.widgetId = wm.id;
    wm.bindingY.label = wm.label + " Y";
    wm.bindingY.exposedParamId = makeParamSlug(label, paramY) + "_y";
    wm.bindingY.dawSlotIndex = (nextDawSlot_ < static_cast<int32_t>(core::kMaxStudioDawParameters))
        ? nextDawSlot_++ : -1;
    resolveParamDesc(doc_, nodeY, paramY, 0.0f, 1.0f, 0.5f, 1.0f, {}, wm.bindingY);
    const uint64_t wid = wm.id;
    doc_.addSceneWidget(std::move(wm), false);
    return wid;
}

uint64_t ShowcasePanelBuilder::addSpectrum(float x, float y, float w, float h, std::string_view label)
{
    SceneWidgetModel wm;
    wm.id = doc_.allocateId();
    wm.kind = SceneWidgetKind::SpectrumAnalyzer;
    wm.label = std::string(label);
    wm.x = x; wm.y = y; wm.w = w; wm.h = h;
    wm.accentColor = accent_;
    const uint64_t wid = wm.id;
    doc_.addSceneWidget(std::move(wm), false);
    return wid;
}

uint64_t ShowcasePanelBuilder::addScope(float x, float y, float w, float h, uint64_t tapNodeId, std::string_view label)
{
    SceneWidgetModel wm;
    wm.id = doc_.allocateId();
    wm.kind = SceneWidgetKind::ScopeDisplay;
    wm.label = std::string(label);
    wm.x = x; wm.y = y; wm.w = w; wm.h = h;
    wm.accentColor = accent_;
    wm.scopeNodeId = tapNodeId;
    const uint64_t wid = wm.id;
    doc_.addSceneWidget(std::move(wm), false);
    return wid;
}

uint64_t ShowcasePanelBuilder::addLevelMeter(float x, float y, float w, float h, std::string_view label)
{
    SceneWidgetModel wm;
    wm.id = doc_.allocateId();
    wm.kind = SceneWidgetKind::LevelMeter;
    wm.label = std::string(label);
    wm.x = x; wm.y = y; wm.w = w; wm.h = h;
    wm.accentColor = accent_;
    const uint64_t wid = wm.id;
    doc_.addSceneWidget(std::move(wm), false);
    return wid;
}

uint64_t ShowcasePanelBuilder::addMseEditor(
    float x, float y, float w, float h, uint64_t envNodeId, std::string_view label, int tabGroup, int tabPage)
{
    SceneWidgetModel wm;
    wm.id = doc_.allocateId();
    wm.kind = SceneWidgetKind::MseEditor;
    wm.label = std::string(label);
    wm.x = x; wm.y = y; wm.w = w; wm.h = h;
    wm.accentColor = accent_;
    wm.scopeNodeId = envNodeId;
    wm.binding.targetNodeId = envNodeId;
    wm.tabGroupIndex = tabGroup;
    wm.tabPageIndex = tabPage >= 0 ? tabPage : 0;
    const uint64_t wid = wm.id;
    doc_.addSceneWidget(std::move(wm), false);
    return wid;
}

uint64_t ShowcasePanelBuilder::addKeyboard(float x, float y, float w, float h)
{
    SceneWidgetModel wm;
    wm.id = doc_.allocateId();
    wm.kind = SceneWidgetKind::Keyboard;
    wm.label = "Keys";
    wm.x = x; wm.y = y; wm.w = w; wm.h = h;
    wm.accentColor = accent_;
    const uint64_t wid = wm.id;
    doc_.addSceneWidget(std::move(wm), false);
    return wid;
}

uint64_t ShowcasePanelBuilder::addStatesAndMorpher(float x, float y, float w, float h, bool withMorpher)
{
    const float stW = withMorpher ? std::max(140.0f, w - 116.0f) : w;
    SceneWidgetModel st;
    st.id = doc_.allocateId();
    st.kind = SceneWidgetKind::States;
    st.label = "STATES";
    st.x = x; st.y = y; st.w = stW; st.h = h;
    st.accentColor = accent_;
    const uint64_t sid = st.id;
    doc_.addSceneWidget(std::move(st), false);

    if (withMorpher) {
        SceneWidgetModel mp;
        mp.id = doc_.allocateId();
        mp.kind = SceneWidgetKind::StateMorpher;
        mp.label = "MORPH";
        mp.x = x + stW + 8.0f; mp.y = y; mp.w = std::max(84.0f, w - stW - 8.0f); mp.h = h;
        mp.accentColor = accent_;
        doc_.addSceneWidget(std::move(mp), false);
    }
    return sid;
}

uint64_t ShowcasePanelBuilder::addLabel(
    float x, float y, float w, float h, std::string_view text, float fontSize, int tabGroup, int tabPage)
{
    SceneWidgetModel wm;
    wm.id = doc_.allocateId();
    wm.kind = SceneWidgetKind::Label;
    wm.label = std::string(text);
    wm.x = x; wm.y = y; wm.w = w; wm.h = h;
    wm.fontSize = fontSize;
    wm.textColor = textCol_;
    wm.accentColor = accent_;
    wm.tabGroupIndex = tabGroup;
    wm.tabPageIndex = tabPage >= 0 ? tabPage : 0;
    const uint64_t wid = wm.id;
    doc_.addSceneWidget(std::move(wm), false);
    return wid;
}

uint64_t ShowcasePanelBuilder::addFileDrop(float x, float y, float w, float h, uint64_t targetNodeId, std::string_view label)
{
    SceneWidgetModel wm;
    wm.id = doc_.allocateId();
    wm.kind = SceneWidgetKind::FileDrop;
    wm.label = std::string(label);
    wm.x = x; wm.y = y; wm.w = w; wm.h = h;
    wm.accentColor = accent_;
    wm.scopeNodeId = targetNodeId;
    const uint64_t wid = wm.id;
    doc_.addSceneWidget(std::move(wm), false);
    return wid;
}

uint64_t ShowcasePanelBuilder::addSampleView(float x, float y, float w, float h, uint64_t targetNodeId, std::string_view label)
{
    SceneWidgetModel wm;
    wm.id = doc_.allocateId();
    wm.kind = SceneWidgetKind::SampleView;
    wm.label = std::string(label);
    wm.x = x; wm.y = y; wm.w = w; wm.h = h;
    wm.accentColor = accent_;
    wm.scopeNodeId = targetNodeId;
    const uint64_t wid = wm.id;
    doc_.addSceneWidget(std::move(wm), false);
    return wid;
}

uint64_t ShowcasePanelBuilder::addRackWidget(float x, float y, float w, float h, const std::vector<std::string>& factorySpecs)
{
    SceneWidgetModel wm;
    wm.id = doc_.allocateId();
    wm.kind = SceneWidgetKind::RackCanvas;
    wm.label = "Modular Rack";
    wm.x = x; wm.y = y; wm.w = w; wm.h = h;
    wm.accentColor = accent_;
    wm.rackState.rows = 1;
    wm.rackState.hpPerRow = 64;
    int col = 0;
    for (const auto& spId : factorySpecs) {
        RackModuleInstance inst;
        inst.id = wm.rackState.nextModuleId++;
        inst.moduleTypeId = "mod.module";
        inst.factorySpecId = spId;
        inst.row = 0;
        inst.colHp = col;
        if (const auto* spec = FactoryModuleLibrary6B::findSpec(spId)) {
            inst.title = spec->name;
            inst.category = spec->category;
            inst.widthHp = std::clamp(spec->widthHp, 6, 20);
            inst.accentColor = spec->accentColorArgb != 0 ? spec->accentColorArgb : accent_;
        } else {
            inst.title = spId;
            inst.widthHp = 12;
            inst.accentColor = accent_;
        }
        inst.jacks = {
            {"in_l", "In L", 0, false, 0.25f, 0.84f},
            {"cv_in", "CV", 1, false, 0.50f, 0.84f},
            {"out_l", "Out L", 0, true, 0.78f, 0.84f}
        };
        col += inst.widthHp;
        wm.rackState.modules.push_back(std::move(inst));
    }
    const uint64_t wid = wm.id;
    doc_.addSceneWidget(std::move(wm), false);
    return wid;
}

void ShowcasePanelBuilder::addStateSnapshot(
    std::string_view name, float morphX, float morphY,
    const std::vector<std::pair<uint64_t, float>>& overrides)
{
    StatesSnapshot snap;
    snap.name = std::string(name);
    snap.statePosX = std::clamp(morphX, 0.0f, 1.0f);
    snap.statePosY = std::clamp(morphY, 0.0f, 1.0f);
    for (const auto& w : doc_.scene().widgets) {
        if (w.binding.targetNodeId != 0) {
            const float range = std::max(1.0e-5f, w.binding.maxValue - w.binding.minValue);
            const float norm = std::clamp((w.binding.defaultValue - w.binding.minValue) / range, 0.0f, 1.0f);
            snap.widgetValues[w.id] = std::pow(norm, std::max(0.05f, w.binding.skew));
        }
    }
    for (const auto& [wid, normVal] : overrides)
        snap.widgetValues[wid] = std::clamp(normVal, 0.0f, 1.0f);
    doc_.scene().states.push_back(std::move(snap));
}

void ShowcasePanelBuilder::generateFourBalancedStates(const std::vector<uint64_t>& ids)
{
    static constexpr const char* kNames[4] = {"Init Studio", "Warm Satin", "Wide Shimmer", "Drive Punch"};
    static constexpr float kMx[4] = {0.15f, 0.85f, 0.20f, 0.85f};
    static constexpr float kMy[4] = {0.15f, 0.20f, 0.85f, 0.85f};
    static constexpr float kBias[4][4] = {
        { 0.00f,  0.00f,  0.00f,  0.00f},
        {-0.24f,  0.18f, -0.15f,  0.22f},
        { 0.26f, -0.22f,  0.30f, -0.18f},
        { 0.14f,  0.34f, -0.28f, -0.32f}
    };
    for (int s = 0; s < 4; ++s) {
        std::vector<std::pair<uint64_t, float>> ov;
        for (size_t i = 0; i < ids.size(); ++i) {
            if (s == 0) continue;
            const float delta = kBias[s][i % 4];
            float base = 0.5f;
            if (const auto* wm = doc_.scene().findWidget(ids[i])) {
                const float r = std::max(1.0e-5f, wm->binding.maxValue - wm->binding.minValue);
                base = std::clamp((wm->binding.defaultValue - wm->binding.minValue) / r, 0.0f, 1.0f);
            }
            float shifted = base + delta;
            if (shifted > 0.94f || shifted < 0.06f)
                shifted = base - delta;
            ov.emplace_back(ids[i], std::clamp(shifted, 0.05f, 0.95f));
        }
        addStateSnapshot(kNames[s], kMx[s], kMy[s], ov);
    }
}

} // namespace plugit::model
