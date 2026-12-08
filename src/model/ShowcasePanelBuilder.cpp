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
    const float stW = withMorpher ? std::max(140.0f, w - 134.0f) : w;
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
        mp.x = x + stW + 6.0f; mp.y = y; mp.w = std::max(120.0f, w - stW - 6.0f); mp.h = h;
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
        if (w.binding.targetNodeId != 0 && !w.binding.targetParamName.empty()) {
            float plainVal = w.binding.defaultValue;
            if (const auto* nm = doc_.findNodeRecursive(w.binding.targetNodeId)) {
                if (const auto it = nm->params.find(w.binding.targetParamName); it != nm->params.end())
                    plainVal = it->second;
            }
            snap.widgetValues[w.id] = std::clamp(plainVal, w.binding.minValue, w.binding.maxValue);
        }
    }
    for (const auto& [wid, normVal] : overrides) {
        if (const auto* wm = doc_.scene().findWidget(wid)) {
            const float visNorm = std::clamp(normVal, 0.0f, 1.0f);
            const float linNorm = std::pow(visNorm, 1.0f / std::max(0.05f, wm->binding.skew));
            const float plain = wm->binding.minValue + linNorm * (wm->binding.maxValue - wm->binding.minValue);
            snap.widgetValues[wid] = std::clamp(plain, wm->binding.minValue, wm->binding.maxValue);
        } else {
            snap.widgetValues[wid] = normVal;
        }
    }
    doc_.scene().states.push_back(std::move(snap));
}

void ShowcasePanelBuilder::generateFourBalancedStates(const std::vector<uint64_t>& ids)
{
    static constexpr const char* kNames[4] = {"Init", "Warm", "Wide", "Drive"};
    static constexpr float kMx[4] = {0.15f, 0.85f, 0.20f, 0.85f};
    static constexpr float kMy[4] = {0.15f, 0.20f, 0.85f, 0.85f};
    static constexpr float kBias[4][4] = {
        { 0.00f,  0.00f,  0.00f,  0.00f},
        {-0.18f,  0.16f, -0.14f,  0.18f},
        { 0.20f, -0.16f,  0.22f, -0.14f},
        { 0.14f,  0.24f, -0.20f, -0.18f}
    };
    for (int s = 0; s < 4; ++s) {
        std::vector<std::pair<uint64_t, float>> ov;
        for (size_t i = 0; i < ids.size(); ++i) {
            if (s == 0) continue;
            const float delta = kBias[s][i % 4];
            float baseVis = 0.5f;
            float minSafe = 0.08f;
            if (const auto* wm = doc_.scene().findWidget(ids[i])) {
                const float r = std::max(1.0e-5f, wm->binding.maxValue - wm->binding.minValue);
                float plain = wm->binding.defaultValue;
                if (const auto* nm = doc_.findNodeRecursive(wm->binding.targetNodeId)) {
                    if (const auto it = nm->params.find(wm->binding.targetParamName); it != nm->params.end())
                        plain = it->second;
                }
                const float lin = std::clamp((plain - wm->binding.minValue) / r, 0.0f, 1.0f);
                baseVis = std::pow(lin, std::max(0.05f, wm->binding.skew));
                const std::string& pname = wm->binding.targetParamName;
                if (pname.find("cutoff") != std::string::npos || pname.find("Cutoff") != std::string::npos)
                    minSafe = 0.30f;
                else if (pname == "gain" || wm->label == "MASTER" || wm->label == "OUTPUT")
                    minSafe = 0.42f;
            }
            float shifted = baseVis + delta;
            if (shifted > 0.94f || shifted < minSafe)
                shifted = baseVis - delta;
            ov.emplace_back(ids[i], std::clamp(shifted, minSafe, 0.94f));
        }
        addStateSnapshot(kNames[s], kMx[s], kMy[s], ov);
    }
}

void ShowcasePanelBuilder::polishLegacyChrome(
    PatchDocument& doc, uint64_t scopeId, std::string_view title,
    uint32_t accent, bool includeKeyboard, bool openLeftViewport)
{
    auto& sc = doc.scene();
    sc.width = 960.0f;
    sc.height = 528.0f;
    sc.panelTitle = std::string(title);
    sc.accentColor = accent;
    if (sc.shaderPresetId.empty())
        sc.shaderPresetId = "obsidian_grid";
    sc.gpuShaderEnabled = true;

    std::vector<SceneWidgetModel> controls;
    std::vector<SceneWidgetModel> existingScopes;
    std::vector<SceneWidgetModel> existingMeters;
    std::vector<SceneWidgetModel> existingRacks;
    std::vector<SceneWidgetModel> existingKbs;

    for (auto& w : sc.widgets) {
        if (w.kind == SceneWidgetKind::ScopeDisplay) existingScopes.push_back(std::move(w));
        else if (w.kind == SceneWidgetKind::LevelMeter) existingMeters.push_back(std::move(w));
        else if (w.kind == SceneWidgetKind::RackCanvas) existingRacks.push_back(std::move(w));
        else if (w.kind == SceneWidgetKind::Keyboard) existingKbs.push_back(std::move(w));
        else if (w.kind == SceneWidgetKind::Shape || w.kind == SceneWidgetKind::Label
                 || w.kind == SceneWidgetKind::PresetManager || w.kind == SceneWidgetKind::DiceButton)
            continue;
        else
            controls.push_back(std::move(w));
    }
    sc.widgets.clear();

    auto pushPlate = [&](float x, float y, float w, float h, std::string_view hdr, uint32_t bg = 0xa8121926u) {
        SceneWidgetModel sh;
        sh.id = doc.allocateId();
        sh.kind = SceneWidgetKind::Shape;
        sh.label.clear();
        sh.x = x; sh.y = y; sh.w = w; sh.h = h;
        sh.shapeType = 0; sh.cornerRadius = 11.0f; sh.strokeWidth = 1.1f;
        sh.bgColor = bg;
        sh.accentColor = (accent & 0x00ffffffu) | 0x42000000u;
        doc.addSceneWidget(std::move(sh), false);
        if (!hdr.empty()) {
            SceneWidgetModel lbl;
            lbl.id = doc.allocateId();
            lbl.kind = SceneWidgetKind::Label;
            lbl.label = std::string(hdr);
            lbl.x = x + 12.0f; lbl.y = y + 6.0f; lbl.w = std::max(40.0f, w - 24.0f); lbl.h = 18.0f;
            lbl.fontSize = 11.0f; lbl.textColor = 0xe8ffffffu; lbl.accentColor = accent;
            doc.addSceneWidget(std::move(lbl), false);
        }
    };

    {
        SceneWidgetModel pm;
        pm.id = doc.allocateId(); pm.kind = SceneWidgetKind::PresetManager;
        pm.label = std::string(title); pm.x = 18.0f; pm.y = 10.0f; pm.w = 224.0f; pm.h = 32.0f;
        pm.accentColor = accent; pm.textColor = 0xfff0f6fcu;
        doc.addSceneWidget(std::move(pm), false);

        SceneWidgetModel dice;
        dice.id = doc.allocateId(); dice.kind = SceneWidgetKind::DiceButton;
        dice.label = "Dice"; dice.tooltip = "Randomize Controls";
        dice.x = 250.0f; dice.y = 10.0f; dice.w = 48.0f; dice.h = 32.0f; dice.accentColor = accent;
        doc.addSceneWidget(std::move(dice), false);

        SceneWidgetModel hdrLbl;
        hdrLbl.id = doc.allocateId(); hdrLbl.kind = SceneWidgetKind::Label;
        hdrLbl.label = std::string(title);
        hdrLbl.x = 312.0f; hdrLbl.y = 12.0f; hdrLbl.w = 630.0f; hdrLbl.h = 28.0f;
        hdrLbl.fontSize = 12.5f; hdrLbl.textColor = 0xfff0f6fcu; hdrLbl.accentColor = accent;
        doc.addSceneWidget(std::move(hdrLbl), false);
    }

    const bool hasKb = includeKeyboard || !existingKbs.empty();
    const float midH = hasKb ? 340.0f : 460.0f;

    if (!existingRacks.empty()) {
        pushPlate(18.0f, 52.0f, 924.0f, midH, "INTERACTIVE EURORACK BAY");
        auto rk = std::move(existingRacks.front());
        rk.x = 32.0f; rk.y = 82.0f; rk.w = 896.0f; rk.h = midH - 42.0f;
        rk.accentColor = accent;
        doc.addSceneWidget(std::move(rk), false);
    } else if (openLeftViewport) {
        pushPlate(18.0f, 52.0f, 484.0f, midH, "LIVE INTERACTIVE STAGE", 0x0c090e18u);
        pushPlate(516.0f, 52.0f, 426.0f, midH, "CONTROLS & TELEMETRY");

        const size_t nCtrl = controls.size();
        const float slotW = (nCtrl > 0) ? std::min(92.0f, 396.0f / static_cast<float>(std::min<size_t>(5, nCtrl))) : 80.0f;
        for (size_t i = 0; i < nCtrl; ++i) {
            auto& cw = controls[i];
            const size_t col = i % 5;
            const size_t row = i / 5;
            cw.x = 530.0f + static_cast<float>(col) * slotW;
            cw.y = 82.0f + static_cast<float>(row) * 98.0f;
            cw.w = std::max(64.0f, slotW - 4.0f);
            cw.h = 90.0f;
            doc.addSceneWidget(std::move(cw), false);
        }

        const float anaY = (nCtrl > 5) ? 280.0f : 184.0f;
        const float anaH = std::max(96.0f, (52.0f + midH - 14.0f) - anaY);
        SceneWidgetModel spec;
        spec.id = doc.allocateId(); spec.kind = SceneWidgetKind::SpectrumAnalyzer;
        spec.label = "SPECTRUM"; spec.x = 530.0f; spec.y = anaY; spec.w = 170.0f; spec.h = anaH;
        spec.accentColor = accent;
        doc.addSceneWidget(std::move(spec), false);

        SceneWidgetModel scW = existingScopes.empty() ? SceneWidgetModel{} : std::move(existingScopes.front());
        if (scW.id == 0) scW.id = doc.allocateId();
        scW.kind = SceneWidgetKind::ScopeDisplay;
        if (scW.label.empty() || scW.label == "Knob") scW.label = "SCOPE";
        scW.x = 710.0f; scW.y = anaY; scW.w = 170.0f; scW.h = anaH;
        scW.accentColor = accent;
        if (scopeId != 0) scW.scopeNodeId = scopeId;
        doc.addSceneWidget(std::move(scW), false);

        SceneWidgetModel met = existingMeters.empty() ? SceneWidgetModel{} : std::move(existingMeters.front());
        if (met.id == 0) met.id = doc.allocateId();
        met.kind = SceneWidgetKind::LevelMeter;
        met.label = "OUT"; met.x = 888.0f; met.y = anaY; met.w = 40.0f; met.h = anaH;
        met.accentColor = accent;
        doc.addSceneWidget(std::move(met), false);
    } else {
        pushPlate(18.0f, 52.0f, 484.0f, midH, "SYNTHESIS & PROCESSING");
        const float rowStep = hasKb ? 132.0f : 156.0f;
        for (size_t i = 0; i < controls.size(); ++i) {
            auto& cw = controls[i];
            const size_t col = i % 4;
            const size_t row = i / 4;
            cw.x = 36.0f + static_cast<float>(col) * 114.0f;
            cw.y = 88.0f + static_cast<float>(row) * rowStep;
            cw.w = 96.0f; cw.h = 112.0f;
            doc.addSceneWidget(std::move(cw), false);
        }

        pushPlate(516.0f, 52.0f, 426.0f, midH, "ANALYZER & OUTPUT");
        const float innerH = midH - 46.0f;
        const float specH = (innerH - 12.0f) * 0.48f;
        const float scopeY = 84.0f + specH + 12.0f;
        const float scopeH = innerH - specH - 12.0f;

        SceneWidgetModel spec;
        spec.id = doc.allocateId(); spec.kind = SceneWidgetKind::SpectrumAnalyzer;
        spec.label = "SPECTRUM ANALYZER"; spec.x = 532.0f; spec.y = 84.0f; spec.w = 340.0f; spec.h = specH;
        spec.accentColor = accent;
        doc.addSceneWidget(std::move(spec), false);

        SceneWidgetModel scW = existingScopes.empty() ? SceneWidgetModel{} : std::move(existingScopes.front());
        if (scW.id == 0) scW.id = doc.allocateId();
        scW.kind = SceneWidgetKind::ScopeDisplay;
        if (scW.label.empty() || scW.label == "Knob") scW.label = "WAVEFORM SCOPE";
        scW.x = 532.0f; scW.y = scopeY; scW.w = 340.0f; scW.h = scopeH;
        scW.accentColor = accent;
        if (scopeId != 0) scW.scopeNodeId = scopeId;
        doc.addSceneWidget(std::move(scW), false);

        SceneWidgetModel met = existingMeters.empty() ? SceneWidgetModel{} : std::move(existingMeters.front());
        if (met.id == 0) met.id = doc.allocateId();
        met.kind = SceneWidgetKind::LevelMeter;
        met.label = "OUT"; met.x = 884.0f; met.y = 84.0f; met.w = 44.0f; met.h = innerH;
        met.accentColor = accent;
        doc.addSceneWidget(std::move(met), false);
    }

    if (hasKb) {
        pushPlate(18.0f, 404.0f, 924.0f, 112.0f, "PERFORMANCE KEYBOARD");
        SceneWidgetModel kb = existingKbs.empty() ? SceneWidgetModel{} : std::move(existingKbs.front());
        if (kb.id == 0) kb.id = doc.allocateId();
        kb.kind = SceneWidgetKind::Keyboard;
        kb.label = "Keys"; kb.x = 32.0f; kb.y = 432.0f; kb.w = 896.0f; kb.h = 74.0f;
        kb.accentColor = accent;
        doc.addSceneWidget(std::move(kb), false);
    }
}

} // namespace plugit::model
