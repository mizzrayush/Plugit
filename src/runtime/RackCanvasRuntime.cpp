#include "plugit/runtime/RackCanvasRuntime.h"
#include "plugit/model/FactoryModuleLibrary6B.h"
#include "plugit/model/ModulePackager.h"
#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace plugit::runtime {
namespace {

juce::Colour rackSigCol(uint8_t sig) noexcept
{
    switch (sig) {
    case 0: return juce::Colour(0xffd8b65au);
    case 1: return juce::Colour(0xff82dca0u);
    case 2: return juce::Colour(0xffff4d6du);
    default: return juce::Colour(0xff5cb8ffu);
    }
}

uint32_t resolvePortIndex(const core::NodeProcessor* proc, const std::string& jackId, bool isOutput, uint8_t sigType) noexcept
{
    if (!proc) return 0;
    const auto ports = proc->getPorts();
    uint32_t idx = 0;
    uint32_t fallback = UINT32_MAX;
    for (const auto& p : ports) {
        if (p.isOutput != isOutput) continue;
        if (p.name && jackId == p.name) return idx;
        if (fallback == UINT32_MAX && static_cast<uint8_t>(p.type) == sigType) fallback = idx;
        ++idx;
    }
    return fallback != UINT32_MAX ? fallback : 0u;
}

uint8_t signalTypeFromJsonField(const nlohmann::json& jj) noexcept
{
    if (!jj.is_object()) return 0u;
    if (jj.contains("signalType") && jj["signalType"].is_number_integer())
        return static_cast<uint8_t>(std::clamp(jj["signalType"].get<int>(), 0, 3));
    std::string s;
    if (jj.contains("type") && jj["type"].is_string())
        s = jj["type"].get<std::string>();
    else if (jj.contains("signal") && jj["signal"].is_string())
        s = jj["signal"].get<std::string>();
    if (s == "CV" || s == "cv") return 1u;
    if (s == "Midi" || s == "MIDI" || s == "midi") return 2u;
    if (s == "Data" || s == "data") return 3u;
    return 0u;
}

std::vector<model::RackModuleJack> defaultModuleJacks()
{
    return {
        {"in_l",    "In L",  0, false, 0.22f, 0.84f},
        {"in_r",    "In R",  0, false, 0.36f, 0.84f},
        {"cv_in",   "CV",    1, false, 0.50f, 0.84f},
        {"midi_in", "MIDI",  2, false, 0.64f, 0.84f},
        {"out_l",   "Out L", 0, true,  0.76f, 0.84f},
        {"out_r",   "Out R", 0, true,  0.88f, 0.84f},
    };
}

void populateJacksAndParamsFromEntry(const model::PackagedModuleEntry& entry, model::RackModuleInstance& inst)
{
    inst.jacks.clear();
    auto appendPorts = [&](const char* key, bool isOut, float baseRelX, float spanRelX) {
        if (!entry.nodePayloadJson.contains(key) || !entry.nodePayloadJson[key].is_array())
            return;
        const auto& arr = entry.nodePayloadJson[key];
        const size_t n = arr.size();
        for (size_t i = 0; i < n; ++i) {
            const auto& jp = arr[i];
            model::RackModuleJack jk;
            jk.id = jp.value("name", jp.value("id", (isOut ? "out_" : "in_") + std::to_string(i)));
            jk.name = jk.id;
            jk.signalType = signalTypeFromJsonField(jp);
            jk.isOutput = isOut;
            const float t = (n > 1) ? static_cast<float>(i) / static_cast<float>(n - 1) : 0.5f;
            jk.relX = baseRelX + spanRelX * t;
            jk.relY = 0.84f;
            inst.jacks.push_back(std::move(jk));
        }
    };
    appendPorts("dynamicInputs", false, 0.14f, 0.34f);
    appendPorts("dynamicOutputs", true, 0.58f, 0.30f);
    if (inst.jacks.empty())
        inst.jacks = defaultModuleJacks();

    if (entry.nodePayloadJson.contains("params") && entry.nodePayloadJson["params"].is_object()) {
        for (const auto& [pk, pv] : entry.nodePayloadJson["params"].items()) {
            if (pv.is_number())
                inst.params[pk] = pv.get<float>();
        }
    }
}

bool loadPackagedEntrySpec(
    const model::RackModuleInstance& mod,
    const nodes::NodeRegistry& registry,
    model::PackagedModuleEntry& outEntry)
{
    if (!mod.factorySpecId.empty()) {
        outEntry = model::FactoryModuleLibrary6B::buildModuleEntry(mod.factorySpecId, registry);
        return !outEntry.meta.id.empty();
    }
    if (!mod.packagedModulePath.empty()) {
        const size_t hashPos = mod.packagedModulePath.find('#');
        const std::string filePart = (hashPos == std::string::npos)
            ? mod.packagedModulePath : mod.packagedModulePath.substr(0, hashPos);
        const std::string modId = (hashPos == std::string::npos)
            ? std::string{} : mod.packagedModulePath.substr(hashPos + 1);
        const std::filesystem::path p(filePart);
        if (!modId.empty() || p.extension() == ".plugmodpack") {
            model::ModulePackBundle pack;
            if (model::ModulePackager::loadModulePack(p, pack) && !pack.modules.empty()) {
                for (const auto& m : pack.modules) {
                    if (modId.empty() || m.meta.id == modId) {
                        outEntry = m;
                        return true;
                    }
                }
                outEntry = pack.modules.front();
                return true;
            }
        }
        return model::ModulePackager::loadSingleModule(p, outEntry);
    }
    return false;
}

struct RackKnobCell {
    std::string key;
    float value = 0.0f;
    juce::Rectangle<float> bounds;
};

std::vector<RackKnobCell> layoutModuleKnobs(const model::RackModuleInstance& mod, const juce::Rectangle<float>& mr, float zoom)
{
    std::vector<RackKnobCell> out;
    const size_t total = std::min<size_t>(6u, mod.params.size());
    if (total == 0) return out;
    const juce::Rectangle<float> area(mr.getX() + 5.0f * zoom, mr.getY() + mr.getHeight() * 0.23f,
                                      std::max(12.0f, mr.getWidth() - 10.0f * zoom),
                                      std::max(16.0f, mr.getHeight() * 0.44f));
    const size_t cols = (total == 1) ? 1u : (total <= 4 && area.getWidth() >= 108.0f * zoom ? total : (total <= 4 && area.getWidth() < 86.0f * zoom ? 2u : std::min<size_t>(3u, total)));
    const size_t rows = (total + cols - 1u) / cols;
    const float cellW = area.getWidth() / static_cast<float>(cols);
    const float cellH = area.getHeight() / static_cast<float>(rows);
    const float kd = std::clamp(std::min(cellW * 0.72f, cellH * 0.72f), 10.0f * zoom, 28.0f * zoom);
    size_t idx = 0;
    for (const auto& [pk, pv] : mod.params) {
        if (idx >= total) break;
        const size_t r = idx / cols;
        const size_t c = idx % cols;
        const float cx = area.getX() + (static_cast<float>(c) + 0.5f) * cellW;
        const float cy = area.getY() + (static_cast<float>(r) + 0.46f) * cellH;
        out.push_back({pk, pv, juce::Rectangle<float>(cx - kd * 0.5f, cy - kd * 0.5f, kd, kd)});
        ++idx;
    }
    return out;
}

float normalizeRackParamForDisplay(const std::string& key, float val) noexcept
{
    if (key == "rateHz") {
        const float clamped = std::clamp(val, 0.05f, 25.0f);
        return std::log2(clamped / 0.05f) / std::log2(25.0f / 0.05f);
    }
    if (key == "waveform")
        return std::clamp(val / 3.0f, 0.0f, 1.0f);
    if (key == "attack" || key == "decay" || key == "release")
        return std::clamp(val / 2.0f, 0.0f, 1.0f);
    if (key.find("Hz") != std::string::npos || key.find("freq") != std::string::npos || key.find("cutoff") != std::string::npos) {
        const float clamped = std::clamp(val, 20.0f, 20000.0f);
        return std::log2(clamped / 20.0f) / std::log2(20000.0f / 20.0f);
    }
    if (key.find("Ms") != std::string::npos || key.find("time") != std::string::npos)
        return std::clamp(val / 2000.0f, 0.0f, 1.0f);
    if (key.find("Db") != std::string::npos || key.find("thresh") != std::string::npos)
        return std::clamp((val + 60.0f) / 60.0f, 0.0f, 1.0f);
    if (key.find("ratio") != std::string::npos || key.find("drive") != std::string::npos)
        return std::clamp(val / 10.0f, 0.0f, 1.0f);
    return std::clamp(val, 0.0f, 1.0f);
}

} // namespace

const std::vector<RackModuleTemplate>& RackCanvasRuntime::moduleCatalog()
{
    static const std::vector<RackModuleTemplate> kCatalog = {
        {"osc.basic", "VCO Basic", "Oscillators", 10, 0xff16202cu, 0xff22d3eeu,
         {{"pitchCv", "Pitch", 1, false, 0.25f, 0.84f}, {"pwCv", "PW", 1, false, 0.50f, 0.84f}, {"out", "Out", 0, true, 0.78f, 0.84f}},
         {{"freqHz", 220.0f}, {"level", 0.7f}}},
        {"osc.wavetable", "Wavetable VCO", "Oscillators", 12, 0xff172230u, 0xff38bdf8u,
         {{"pitchCv", "Pitch", 1, false, 0.22f, 0.84f}, {"morphCv", "Morph", 1, false, 0.50f, 0.84f}, {"out", "Out", 0, true, 0.78f, 0.84f}},
         {{"morph", 0.5f}, {"level", 0.7f}}},
        {"osc.fm2", "2-Op FM", "Oscillators", 12, 0xff192030u, 0xff818cf8u,
         {{"pitchCv", "Pitch", 1, false, 0.22f, 0.84f}, {"indexCv", "Index", 1, false, 0.50f, 0.84f}, {"out", "Out", 0, true, 0.78f, 0.84f}},
         {{"ratio", 2.0f}, {"index", 1.5f}}},
        {"osc.supersaw", "Supersaw", "Oscillators", 12, 0xff18212du, 0xff22d3eeu,
         {{"pitchCv", "Pitch", 1, false, 0.2f, 0.84f}, {"outL", "Out L", 0, true, 0.6f, 0.84f}, {"outR", "Out R", 0, true, 0.84f, 0.84f}},
         {{"detune", 0.35f}, {"level", 0.7f}}},
        {"osc.noise", "Noise Gen", "Oscillators", 6, 0xff1a222eu, 0xff94a3b8u,
         {{"out", "Noise", 0, true, 0.50f, 0.84f}},
         {{"level", 0.45f}}},
        {"flt.svf", "ZDF SVF", "Filters", 10, 0xff1b212au, 0xffd8b65au,
         {{"in", "In", 0, false, 0.22f, 0.84f}, {"cutoffCv", "Cut", 1, false, 0.50f, 0.84f}, {"out", "LP Out", 0, true, 0.78f, 0.84f}},
         {{"cutoffHz", 1200.0f}, {"resonance", 0.4f}}},
        {"flt.ladder", "Ladder LP", "Filters", 10, 0xff1f1d27u, 0xfff59e0bu,
         {{"in", "In", 0, false, 0.22f, 0.84f}, {"cutoffCv", "Cut", 1, false, 0.50f, 0.84f}, {"out", "Out", 0, true, 0.78f, 0.84f}},
         {{"cutoffHz", 950.0f}, {"resonance", 0.55f}}},
        {"flt.comb", "Comb Resonator", "Filters", 10, 0xff1a2029u, 0xfffbbf24u,
         {{"in", "In", 0, false, 0.24f, 0.84f}, {"out", "Out", 0, true, 0.76f, 0.84f}},
         {{"freqHz", 220.0f}, {"feedback", 0.65f}}},
        {"mod.adsr", "ADSR Env", "Modulation", 10, 0xff142522u, 0xff82dca0u,
         {{"gateCv", "Gate", 1, false, 0.24f, 0.84f}, {"envOut", "Env", 1, true, 0.76f, 0.84f}},
         {{"attack", 0.02f}, {"decay", 0.22f}, {"sustain", 0.65f}, {"release", 0.3f}}},
        {"mod.lfo", "Multi LFO", "Modulation", 8, 0xff132624u, 0xff34d399u,
         {{"rateCv", "Rate", 1, false, 0.28f, 0.84f}, {"out", "CV Out", 1, true, 0.74f, 0.84f}},
         {{"rateHz", 2.2f}, {"depth", 0.75f}}},
        {"fx.delay", "Stereo Delay", "Effects", 12, 0xff1e222eu, 0xfff59e0bu,
         {{"inL", "In L", 0, false, 0.2f, 0.84f}, {"inR", "In R", 0, false, 0.4f, 0.84f}, {"outL", "Out L", 0, true, 0.65f, 0.84f}, {"outR", "Out R", 0, true, 0.85f, 0.84f}},
         {{"timeMs", 320.0f}, {"feedback", 0.42f}, {"mix", 0.35f}}},
        {"fx.reverb", "Space Reverb", "Effects", 12, 0xff1d1e2cu, 0xffa78bfau,
         {{"inL", "In L", 0, false, 0.2f, 0.84f}, {"inR", "In R", 0, false, 0.4f, 0.84f}, {"outL", "Out L", 0, true, 0.65f, 0.84f}, {"outR", "Out R", 0, true, 0.85f, 0.84f}},
         {{"size", 0.72f}, {"damp", 0.35f}, {"mix", 0.32f}}},
        {"fx.chorus", "BBD Chorus", "Effects", 10, 0xff19232eu, 0xff38bdf8u,
         {{"inL", "In L", 0, false, 0.22f, 0.84f}, {"outL", "Out L", 0, true, 0.76f, 0.84f}},
         {{"rateHz", 0.8f}, {"mix", 0.5f}}},
        {"fx.saturator", "Saturator", "Effects", 8, 0xff281b1bu, 0xfff43f5eu,
         {{"in", "In", 0, false, 0.28f, 0.84f}, {"out", "Out", 0, true, 0.74f, 0.84f}},
         {{"drive", 2.5f}, {"mix", 0.8f}}},
        {"fx.compressor", "Compressor", "Effects", 10, 0xff1e222bu, 0xfffb923cu,
         {{"in", "In", 0, false, 0.24f, 0.84f}, {"out", "Out", 0, true, 0.76f, 0.84f}},
         {{"threshDb", -18.0f}, {"ratio", 4.0f}}},
        {"midi.note_to_cv", "MIDI -> CV", "MIDI & Core", 10, 0xff271925u, 0xffff4d6du,
         {{"midiIn", "MIDI", 2, false, 0.2f, 0.84f}, {"pitchCv", "Pitch", 1, true, 0.52f, 0.84f}, {"gateCv", "Gate", 1, true, 0.82f, 0.84f}},
         {}},
        {"util.gain", "VCA Mix", "MIDI & Core", 8, 0xff151e28u, 0xffd8b65au,
         {{"in", "In", 0, false, 0.25f, 0.84f}, {"modCv", "CV", 1, false, 0.5f, 0.84f}, {"out", "Out", 0, true, 0.78f, 0.84f}},
         {{"gain", 0.8f}}},
        {"core.audio_out", "Stereo Out", "MIDI & Core", 8, 0xff13221eu, 0xff10b981u,
         {{"inL", "In L", 0, false, 0.30f, 0.84f}, {"inR", "In R", 0, false, 0.70f, 0.84f}},
         {{"gain", 0.85f}}},
    };

    static const std::vector<RackModuleTemplate> kMerged = []() {
        std::vector<RackModuleTemplate> out = kCatalog;
        std::unordered_set<std::string> seen;
        for (const auto& t : out)
            seen.insert(t.typeId);

        for (const auto& sp : model::FactoryModuleLibrary6B::allSpecs()) {
            if (seen.count(sp.primaryNodeTypeId) > 0)
                continue;
            seen.insert(sp.primaryNodeTypeId);

            RackModuleTemplate t;
            t.typeId = sp.primaryNodeTypeId;
            t.title = sp.name;
            t.category = sp.category;
            t.widthHp = std::clamp(sp.widthHp, 6, 28);
            t.panelColor = 0xff182230u;
            t.accentColor = sp.accentColorArgb != 0 ? sp.accentColorArgb : 0xff38bdf8u;
            if (sp.primaryNodeTypeId.rfind("inst.", 0) == 0 || sp.primaryNodeTypeId == "mod.poly_module") {
                t.accentColor = 0xff22d3eeu;
                t.jacks = {{"midiIn", "MIDI", 2, false, 0.18f, 0.84f},
                           {"outL", "Out L", 0, true, 0.62f, 0.84f},
                           {"outR", "Out R", 0, true, 0.84f, 0.84f}};
            } else if (sp.primaryNodeTypeId.rfind("midi.", 0) == 0 || sp.primaryNodeTypeId.rfind("comp.", 0) == 0) {
                t.accentColor = 0xffa78bfau;
                t.jacks = {{"midiIn", "In", 2, false, 0.25f, 0.84f}, {"midiOut", "Out", 2, true, 0.75f, 0.84f}};
            } else if (sp.primaryNodeTypeId.rfind("mod.", 0) == 0) {
                t.accentColor = 0xff34d399u;
                t.jacks = {{"in", "In", 1, false, 0.25f, 0.84f}, {"out", "CV", 1, true, 0.75f, 0.84f}};
            } else if (sp.primaryNodeTypeId.rfind("bus.", 0) == 0 || sp.primaryNodeTypeId.rfind("sub.", 0) == 0) {
                t.accentColor = 0xfffbbf24u;
                t.widthHp = 10;
                t.jacks = {{"inL", "In", 0, false, 0.28f, 0.84f}, {"outL", "Out", 0, true, 0.72f, 0.84f}};
            } else {
                t.accentColor = 0xfff59e0bu;
                t.jacks = {{"inL", "In L", 0, false, 0.20f, 0.84f}, {"inR", "In R", 0, false, 0.40f, 0.84f},
                           {"outL", "Out L", 0, true, 0.64f, 0.84f}, {"outR", "Out R", 0, true, 0.84f, 0.84f}};
            }
            out.push_back(std::move(t));
        }
        return out;
    }();
    return kMerged;
}

const RackModuleTemplate* RackCanvasRuntime::findTemplate(const std::string& typeId)
{
    for (const auto& t : moduleCatalog()) {
        if (t.typeId == typeId) return &t;
    }
    return nullptr;
}

uint64_t RackCanvasRuntime::instantiateModule(
    const std::string& typeId, int row, int colHp, model::RackCanvasState& state)
{
    const auto* tmpl = findTemplate(typeId);
    model::RackModuleInstance inst;
    inst.id = state.nextModuleId++;
    inst.moduleTypeId = typeId;
    inst.row = std::clamp(row, 0, std::max(0, state.rows - 1));
    if (tmpl) {
        inst.title = tmpl->title;
        inst.category = tmpl->category;
        inst.widthHp = tmpl->widthHp;
        inst.panelColor = tmpl->panelColor;
        inst.accentColor = tmpl->accentColor;
        inst.jacks = tmpl->jacks;
        for (const auto& [k, v] : tmpl->defaultParams)
            inst.params[k] = v;
    } else {
        inst.title = typeId;
        inst.widthHp = 10;
        inst.missing = true;
        inst.jacks = {{"in", "In", 0, false, 0.28f, 0.84f}, {"out", "Out", 0, true, 0.72f, 0.84f}};
    }
    inst.colHp = std::clamp(colHp, 0, std::max(0, state.hpPerRow - inst.widthHp));
    state.modules.push_back(std::move(inst));
    if (state.autoPushOverlap)
        state.resolveHorizontalOverlap(state.modules.back().id);
    return state.modules.back().id;
}

uint64_t RackCanvasRuntime::instantiatePackagedModule(
    const std::string& plugmodPath,
    const std::string& moduleId,
    int row,
    int colHp,
    model::RackCanvasState& state)
{
    model::RackModuleInstance inst;
    inst.id = state.nextModuleId++;
    inst.moduleTypeId = "mod.module";
    inst.packagedModulePath = moduleId.empty() ? plugmodPath : (plugmodPath + "#" + moduleId);
    inst.row = std::clamp(row, 0, std::max(0, state.rows - 1));
    inst.panelColor = 0xff16202cu;
    inst.accentColor = 0xff22d3eeu;

    model::PackagedModuleEntry entry;
    bool loaded = false;
    const std::filesystem::path p(plugmodPath);
    if (!moduleId.empty() || p.extension() == ".plugmodpack") {
        model::ModulePackBundle pack;
        if (model::ModulePackager::loadModulePack(p, pack) && !pack.modules.empty()) {
            loaded = true;
            entry = pack.modules.front();
            if (!moduleId.empty()) {
                for (const auto& m : pack.modules) {
                    if (m.meta.id == moduleId) { entry = m; break; }
                }
            }
        }
    } else {
        loaded = model::ModulePackager::loadSingleModule(p, entry);
    }

    if (loaded) {
        inst.title = entry.meta.name.empty() ? p.stem().string() : entry.meta.name;
        inst.category = entry.meta.category.empty() ? "Module" : entry.meta.category;
        inst.widthHp = std::clamp(entry.meta.widthHp, 4, 32);
        inst.accentColor = entry.meta.accentColorArgb != 0 ? entry.meta.accentColorArgb : 0xff22d3eeu;
        populateJacksAndParamsFromEntry(entry, inst);
        inst.missing = false;
    } else {
        inst.title = p.stem().string();
        inst.category = "Module";
        inst.widthHp = 12;
        inst.jacks = defaultModuleJacks();
        inst.missing = true;
    }

    inst.colHp = std::clamp(colHp, 0, std::max(0, state.hpPerRow - inst.widthHp));
    state.modules.push_back(std::move(inst));
    if (state.autoPushOverlap)
        state.resolveHorizontalOverlap(state.modules.back().id);
    return state.modules.back().id;
}

uint64_t RackCanvasRuntime::instantiateFactorySpec(
    const std::string& factorySpecId,
    int row,
    int colHp,
    model::RackCanvasState& state)
{
    model::RackModuleInstance inst;
    inst.id = state.nextModuleId++;
    inst.moduleTypeId = "mod.module";
    inst.factorySpecId = factorySpecId;
    inst.row = std::clamp(row, 0, std::max(0, state.rows - 1));
    inst.panelColor = 0xff16202cu;
    inst.jacks = defaultModuleJacks();

    if (const auto* spec = model::FactoryModuleLibrary6B::findSpec(factorySpecId)) {
        inst.title = spec->name;
        inst.category = spec->category;
        inst.widthHp = std::clamp(spec->widthHp, 4, 32);
        inst.accentColor = spec->accentColorArgb != 0 ? spec->accentColorArgb : 0xff22d3eeu;
        inst.missing = false;
    } else {
        inst.title = factorySpecId;
        inst.category = "Module";
        inst.widthHp = 12;
        inst.accentColor = 0xff22d3eeu;
        inst.missing = true;
    }

    inst.colHp = std::clamp(colHp, 0, std::max(0, state.hpPerRow - inst.widthHp));
    state.modules.push_back(std::move(inst));
    if (state.autoPushOverlap)
        state.resolveHorizontalOverlap(state.modules.back().id);
    return state.modules.back().id;
}

void RackCanvasRuntime::syncRackToPatchGraph(
    model::RackCanvasState& state,
    model::PatchDocument& doc,
    const nodes::NodeRegistry& registry)
{
    float spawnX = 120.0f;
    float spawnY = 120.0f;
    for (auto& mod : state.modules) {
        model::NodeModel* existing = (mod.backingNodeId != 0) ? doc.findNode(mod.backingNodeId) : nullptr;
        if (!existing) {
            if (mod.moduleTypeId == "mod.module" && (!mod.factorySpecId.empty() || !mod.packagedModulePath.empty())) {
                model::PackagedModuleEntry entry;
                if (loadPackagedEntrySpec(mod, registry, entry)) {
                    mod.backingNodeId = model::ModulePackager::instantiatePackagedModule(
                        doc, registry, entry,
                        spawnX + static_cast<float>(mod.colHp) * 18.0f,
                        spawnY + static_cast<float>(mod.row) * 160.0f,
                        false);
                    mod.missing = (mod.backingNodeId == 0);
                    existing = doc.findNode(mod.backingNodeId);
                    if (existing && mod.params.empty())
                        mod.params = existing->params;
                } else {
                    mod.missing = true;
                    continue;
                }
            } else {
                if (registry.find(mod.moduleTypeId) == nullptr) {
                    mod.missing = true;
                    continue;
                }
                mod.missing = false;
                mod.backingNodeId = doc.addNode(registry, mod.moduleTypeId, spawnX + static_cast<float>(mod.colHp) * 18.0f,
                                                spawnY + static_cast<float>(mod.row) * 160.0f, false);
                existing = doc.findNode(mod.backingNodeId);
            }
        }
        if (existing) {
            for (const auto& [pk, pv] : mod.params)
                doc.setNodeParam(existing->id, pk, pv, false);
        }
    }

    std::unordered_set<uint64_t> rackNodeIds;
    for (const auto& mod : state.modules) {
        if (mod.backingNodeId != 0)
            rackNodeIds.insert(mod.backingNodeId);
    }

    // Prune stale DSP cables between rack backing nodes that no longer exist in state.cables
    if (!rackNodeIds.empty()) {
        std::vector<uint64_t> staleIds;
        for (const auto& gc : doc.cables()) {
            if (!rackNodeIds.contains(gc.srcNodeId) || !rackNodeIds.contains(gc.dstNodeId))
                continue;
            bool matchActive = false;
            for (const auto& rc : state.cables) {
                const auto* sm = state.findModule(rc.srcModuleId);
                const auto* dm = state.findModule(rc.dstModuleId);
                if (!sm || !dm || sm->backingNodeId != gc.srcNodeId || dm->backingNodeId != gc.dstNodeId)
                    continue;
                const auto* sn = doc.findNode(sm->backingNodeId);
                const auto* dn = doc.findNode(dm->backingNodeId);
                if (!sn || !dn) continue;
                const uint32_t sp = resolvePortIndex(sn->processor.get(), rc.srcJackId, true, rc.signalType);
                const uint32_t dp = resolvePortIndex(dn->processor.get(), rc.dstJackId, false, rc.signalType);
                if (gc.srcPort == sp && gc.dstPort == dp) {
                    matchActive = true;
                    break;
                }
            }
            if (!matchActive)
                staleIds.push_back(gc.id);
        }
        for (uint64_t cid : staleIds)
            doc.removeCable(cid, false);
    }

    for (const auto& rc : state.cables) {
        const auto* sm = state.findModule(rc.srcModuleId);
        const auto* dm = state.findModule(rc.dstModuleId);
        if (!sm || !dm || sm->backingNodeId == 0 || dm->backingNodeId == 0) continue;
        const auto* sn = doc.findNode(sm->backingNodeId);
        const auto* dn = doc.findNode(dm->backingNodeId);
        if (!sn || !dn) continue;
        const uint32_t sp = resolvePortIndex(sn->processor.get(), rc.srcJackId, true, rc.signalType);
        const uint32_t dp = resolvePortIndex(dn->processor.get(), rc.dstJackId, false, rc.signalType);
        bool exists = false;
        for (const auto& gc : doc.cables()) {
            if (gc.srcNodeId == sn->id && gc.srcPort == sp && gc.dstNodeId == dn->id && gc.dstPort == dp) {
                exists = true;
                break;
            }
        }
        if (!exists) {
            const core::SignalType st = (rc.signalType == 0) ? core::SignalType::Audio
                                      : (rc.signalType == 1 ? core::SignalType::CV
                                      : (rc.signalType == 2 ? core::SignalType::Midi : core::SignalType::Data));
            doc.addCable(st, sn->id, sp, dn->id, dp, false);
        }
    }
}

void RackCanvasRuntime::fitRackView(const juce::Rectangle<float>& bounds, model::RackCanvasState& state) noexcept
{
    const float worldW = static_cast<float>(state.hpPerRow) * state.pxPerHp + 24.0f;
    const float worldH = static_cast<float>(state.rows) * (state.rowHeightPx + state.railGapPx) + 24.0f;
    const float sx = std::max(0.25f, (bounds.getWidth() - 16.0f) / std::max(100.0f, worldW));
    const float sy = std::max(0.25f, (bounds.getHeight() - kToolbarH - 16.0f) / std::max(100.0f, worldH));
    state.zoom = std::clamp(std::min(sx, sy), state.minZoom, state.maxZoom);
    state.panX = 12.0f;
    state.panY = 8.0f;
}

juce::Rectangle<float> RackCanvasRuntime::moduleScreenBounds(
    const juce::Rectangle<float>& canvasBounds,
    const model::RackCanvasState& state,
    const model::RackModuleInstance& mod) noexcept
{
    const float z = std::clamp(state.zoom, state.minZoom, state.maxZoom);
    const float x = canvasBounds.getX() + 10.0f + state.panX + static_cast<float>(mod.colHp) * state.pxPerHp * z;
    const float y = canvasBounds.getY() + (state.showToolbar ? kToolbarH : 0.0f) + 8.0f + state.panY + static_cast<float>(mod.row) * (state.rowHeightPx + state.railGapPx) * z;
    return {x, y, static_cast<float>(mod.widthHp) * state.pxPerHp * z, state.rowHeightPx * z};
}

juce::Point<float> RackCanvasRuntime::jackScreenCenter(
    const juce::Rectangle<float>& modRect,
    const model::RackModuleJack& jk) noexcept
{
    return {modRect.getX() + jk.relX * modRect.getWidth(), modRect.getY() + jk.relY * modRect.getHeight()};
}

RackHitResult RackCanvasRuntime::hitTest(
    const juce::Rectangle<float>& canvasBounds,
    const model::RackCanvasState& state,
    juce::Point<float> pt,
    bool showToolbar) noexcept
{
    if (!canvasBounds.contains(pt)) return {};
    if (showToolbar) {
        const auto bar = canvasBounds.withHeight(kToolbarH);
        if (bar.contains(pt)) {
            const float x = pt.x - bar.getX();
            if (x < 86.0f) return {RackHitResult::Kind::ToolbarAddMod};
            if (x < 124.0f) return {RackHitResult::Kind::ToolbarFit};
            if (x < 170.0f) return {RackHitResult::Kind::ToolbarUndo};
            if (x < 216.0f) return {RackHitResult::Kind::ToolbarRedo};
            return {RackHitResult::Kind::EmptyRail};
        }
    }

    for (auto it = state.modules.rbegin(); it != state.modules.rend(); ++it) {
        const auto mr = moduleScreenBounds(canvasBounds, state, *it);
        if (!mr.contains(pt)) continue;
        for (const auto& jk : it->jacks) {
            if (jackScreenCenter(mr, jk).getDistanceFrom(pt) <= 9.0f * state.zoom) {
                return {RackHitResult::Kind::ModuleJack, it->id, jk.id, jk.signalType, jk.isOutput, "", it->row, it->colHp};
            }
        }
        if (!it->params.empty()) {
            const auto knobs = layoutModuleKnobs(*it, mr, state.zoom);
            for (const auto& kn : knobs) {
                if (kn.bounds.expanded(4.0f).contains(pt))
                    return {RackHitResult::Kind::ModuleKnob, it->id, "", 0, false, kn.key, it->row, it->colHp};
            }
        }
        return {RackHitResult::Kind::ModuleBody, it->id, "", 0, false, "", it->row, it->colHp};
    }

    const float z = std::clamp(state.zoom, state.minZoom, state.maxZoom);
    const float tbH = state.showToolbar ? kToolbarH : 0.0f;
    const int r = std::clamp(static_cast<int>((pt.y - (canvasBounds.getY() + tbH + 8.0f + state.panY)) / ((state.rowHeightPx + state.railGapPx) * z)), 0, std::max(0, state.rows - 1));
    const int hp = std::clamp(static_cast<int>((pt.x - (canvasBounds.getX() + 10.0f + state.panX)) / (state.pxPerHp * z)), 0, state.hpPerRow - 1);
    return {RackHitResult::Kind::EmptyRail, 0, "", 0, false, "", r, hp};
}

void RackCanvasRuntime::paintRackCanvas(
    juce::Graphics& g,
    const juce::Rectangle<float>& canvasBounds,
    const model::RackCanvasState& state,
    const RackInteractionOverlay& overlay)
{
    g.saveState();
    g.reduceClipRegion(canvasBounds.toNearestInt());
    g.setColour(juce::Colour(0xff0b1016));
    g.fillRoundedRectangle(canvasBounds, 6.0f);

    const float z = std::clamp(state.zoom, state.minZoom, state.maxZoom);
    const float tbH = state.showToolbar ? kToolbarH : 0.0f;
    for (int r = 0; r < state.rows; ++r) {
        const float ry = canvasBounds.getY() + tbH + 8.0f + state.panY + static_cast<float>(r) * (state.rowHeightPx + state.railGapPx) * z;
        const float rw = static_cast<float>(state.hpPerRow) * state.pxPerHp * z;
        const juce::Rectangle<float> rail(canvasBounds.getX() + 10.0f + state.panX, ry, rw, state.rowHeightPx * z);
        g.setColour(juce::Colour(0xff101720));
        g.fillRoundedRectangle(rail, 3.0f);
        // Top & bottom aluminum mounting rails
        g.setColour(juce::Colour(0xff334155));
        g.fillRect(rail.getX(), rail.getY(), rail.getWidth(), 5.0f * z);
        g.fillRect(rail.getX(), rail.getBottom() - 5.0f * z, rail.getWidth(), 5.0f * z);
        g.setColour(juce::Colour(0xff1e293b));
        for (int hp = 0; hp <= state.hpPerRow; hp += 4)
            g.drawVerticalLine(static_cast<int>(rail.getX() + static_cast<float>(hp) * state.pxPerHp * z), rail.getY() + 6.0f * z, rail.getBottom() - 6.0f * z);
    }

    auto findJackPt = [&](uint64_t modId, const std::string& jackId) -> std::pair<bool, juce::Point<float>> {
        if (const auto* m = state.findModule(modId)) {
            const auto mr = moduleScreenBounds(canvasBounds, state, *m);
            for (const auto& jk : m->jacks) {
                if (jk.id == jackId) return {true, jackScreenCenter(mr, jk)};
            }
        }
        return {false, {}};
    };

    for (const auto& mod : state.modules) {
        const auto mr = moduleScreenBounds(canvasBounds, state, mod);
        const bool sel = overlay.selectedModuleIds.contains(mod.id);
        const auto acc = mod.missing ? juce::Colour(0xfff43f5eu) : juce::Colour(mod.accentColor);
        g.setColour(juce::Colour(mod.panelColor));
        g.fillRoundedRectangle(mr.reduced(0.5f, 4.0f * z), 3.0f);
        g.setColour(sel ? juce::Colours::white : acc.withAlpha(0.55f));
        g.drawRoundedRectangle(mr.reduced(0.5f, 4.0f * z), 3.0f, sel ? 1.8f : 1.0f);
        // Screws
        g.setColour(juce::Colour(0xff94a3b8));
        g.fillEllipse(mr.getX() + 4.0f * z, mr.getY() + 6.0f * z, 4.0f * z, 4.0f * z);
        g.fillEllipse(mr.getRight() - 8.0f * z, mr.getY() + 6.0f * z, 4.0f * z, 4.0f * z);
        g.fillEllipse(mr.getX() + 4.0f * z, mr.getBottom() - 10.0f * z, 4.0f * z, 4.0f * z);
        g.fillEllipse(mr.getRight() - 8.0f * z, mr.getBottom() - 10.0f * z, 4.0f * z, 4.0f * z);

        bool hasL = false, hasR = false;
        for (const auto& jk : mod.jacks) {
            if (jk.id == "outL" || jk.id == "inL" || jk.id == "out_l" || jk.id == "in_l") hasL = true;
            if (jk.id == "outR" || jk.id == "inR" || jk.id == "out_r" || jk.id == "in_r") hasR = true;
        }
        if (hasL && hasR) {
            const juce::Rectangle<float> stR(mr.getX() + 11.0f * z, mr.getY() + 3.5f * z, 18.0f * z, 9.0f * z);
            g.setColour(acc.withAlpha(0.22f));
            g.fillRoundedRectangle(stR, 2.0f);
            g.setColour(acc);
            g.setFont(std::max(6.5f, 7.2f * z));
            g.drawText("ST", stR, juce::Justification::centred);
        }
        // Mini 4-segment LED activity strip in module header right
        int activeLeds = static_cast<int>(std::clamp(std::round((mod.params.empty() ? 0.5f : normalizeRackParamForDisplay(mod.params.begin()->first, mod.params.begin()->second)) * 4.0f), 1.0f, 4.0f));
        for (int li = 0; li < 4; ++li) {
            const float lx = mr.getRight() - (28.0f - static_cast<float>(li) * 4.5f) * z;
            const float ly = mr.getY() + 6.0f * z;
            const bool lit = (li < activeLeds);
            g.setColour(lit ? acc : juce::Colour(0xff1e293b));
            g.fillRoundedRectangle(lx, ly, 3.0f * z, 5.0f * z, 1.0f);
        }

        g.setColour(acc);
        g.setFont(juce::FontOptions(std::max(8.5f, 10.5f * z), juce::Font::bold));
        g.drawText(mod.title, mr.withTrimmedTop(12.0f * z).withHeight(16.0f * z).reduced(4.0f, 0.0f), juce::Justification::centred, true);

        for (const auto& kn : layoutModuleKnobs(mod, mr, z)) {
            const float v = std::clamp(normalizeRackParamForDisplay(kn.key, kn.value), 0.05f, 0.95f);
            const auto& kb = kn.bounds;
            const float kd = kb.getWidth();
            g.setColour(juce::Colour(0xff0b1118));
            g.fillEllipse(kb);
            g.setColour(acc);
            g.drawEllipse(kb, 1.3f);
            const float ang = -2.35f + v * 4.7f;
            g.drawLine(kb.getCentreX(), kb.getCentreY(), kb.getCentreX() + std::sin(ang) * kd * 0.4f, kb.getCentreY() - std::cos(ang) * kd * 0.4f, 1.5f);
            g.setColour(juce::Colour(0xff94a3b8));
            g.setFont(std::max(6.2f, 7.5f * z));
            const std::string shortLbl = kn.key.size() > 6 ? kn.key.substr(0, 6) : kn.key;
            g.drawText(shortLbl, kb.getX() - 4.0f * z, kb.getBottom() + 1.0f, kb.getWidth() + 8.0f * z, 10.0f * z, juce::Justification::centred, true);
        }

        for (const auto& jk : mod.jacks) {
            const auto jp = jackScreenCenter(mr, jk);
            const float jr = 5.5f * z;
            g.setColour(juce::Colour(0xffcbd5e1));
            g.setFont(std::max(6.0f, 7.2f * z));
            g.drawText(jk.name.empty() ? jk.id : jk.name,
                       jp.x - 16.0f * z, jp.y - jr - 10.5f * z, 32.0f * z, 9.5f * z,
                       juce::Justification::centred, true);
            g.setColour(juce::Colour(0xff0b1016));
            g.fillEllipse(jp.x - jr, jp.y - jr, jr * 2.0f, jr * 2.0f);
            g.setColour(rackSigCol(jk.signalType));
            g.drawEllipse(jp.x - jr, jp.y - jr, jr * 2.0f, jr * 2.0f, jk.isOutput ? 2.0f : 1.4f);
        }
    }

    // Patch cables with realistic catenary droop
    for (const auto& c : state.cables) {
        const auto [okA, pA] = findJackPt(c.srcModuleId, c.srcJackId);
        const auto [okB, pB] = findJackPt(c.dstModuleId, c.dstJackId);
        if (!okA || !okB) continue;
        juce::Path p;
        p.startNewSubPath(pA);
        const float droop = (26.0f + std::min(60.0f, pA.getDistanceFrom(pB) * 0.2f)) * (0.4f + state.cableDroop * 1.4f);
        p.quadraticTo((pA.x + pB.x) * 0.5f, std::max(pA.y, pB.y) + droop, pB.x, pB.y);
        g.setColour(juce::Colour(c.colour).withAlpha(state.cableAlpha));
        g.strokePath(p, juce::PathStrokeType(state.cableThickness, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    if (overlay.cableDragging) {
        const auto [okA, pA] = findJackPt(overlay.dragCableSrcModId, overlay.dragCableSrcJackId);
        if (okA) {
            juce::Path p;
            p.startNewSubPath(pA);
            const float droop = 24.0f + std::min(50.0f, pA.getDistanceFrom(overlay.dragCableCursor) * 0.18f);
            p.quadraticTo((pA.x + overlay.dragCableCursor.x) * 0.5f, std::max(pA.y, overlay.dragCableCursor.y) + droop,
                          overlay.dragCableCursor.x, overlay.dragCableCursor.y);
            g.setColour(rackSigCol(overlay.dragCableSignal).withAlpha(0.9f));
            g.strokePath(p, juce::PathStrokeType(2.4f));
        }
    }

    if (overlay.marqueeActive) {
        g.setColour(juce::Colour(0x2822d3ee));
        g.fillRect(overlay.marqueeRect);
        g.setColour(juce::Colour(0xff22d3ee));
        g.drawRect(overlay.marqueeRect, 1.2f);
    }

    if (overlay.showToolbar && state.showToolbar) {
        const auto bar = canvasBounds.withHeight(kToolbarH);
        g.setColour(juce::Colour(0xdc0e151d));
        g.fillRect(bar);
        auto drawPill = [&](float x, float w, const juce::String& label, juce::Colour c) {
            const juce::Rectangle<float> pr(bar.getX() + x, bar.getY() + 3.0f, w, kToolbarH - 6.0f);
            g.setColour(c.withAlpha(0.18f));
            g.fillRoundedRectangle(pr, 4.0f);
            g.setColour(c);
            g.drawRoundedRectangle(pr, 4.0f, 1.0f);
            g.setFont(10.5f);
            g.drawText(label, pr, juce::Justification::centred);
        };
        drawPill(4.0f, 80.0f, "+ Module", juce::Colour(0xff22d3ee));
        drawPill(88.0f, 34.0f, "Fit", juce::Colour(0xff94a3b8));
        drawPill(126.0f, 42.0f, "Undo", juce::Colour(0xff94a3b8));
        drawPill(172.0f, 42.0f, "Redo", juce::Colour(0xff94a3b8));
        if (bar.getWidth() >= 560.0f) {
            g.setColour(juce::Colour(0xff64748b));
            g.setFont(10.0f);
            g.drawText("Drag Jack -> Jack to Patch  •  Drag Knobs  •  Right-Click Unplug / Delete",
                       bar.withTrimmedLeft(224.0f).withTrimmedRight(160.0f), juce::Justification::centredLeft, true);
        }
        g.setColour(juce::Colour(0xff8b9bb0));
        g.setFont(10.5f);
        g.drawText(juce::String(static_cast<int>(std::round(state.zoom * 100.0f))) + "%  |  Mods: "
                       + juce::String(state.modules.size()) + "  Cables: " + juce::String(state.cables.size()),
                   bar.withTrimmedLeft(224.0f).withTrimmedRight(8.0f), juce::Justification::centredRight);
    }

    g.setColour(juce::Colour(0xff293b4f));
    g.drawRoundedRectangle(canvasBounds, 6.0f, 1.2f);
    g.restoreState();
}

} // namespace plugit::runtime
