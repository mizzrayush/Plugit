#pragma once
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/NodeRegistry.h"
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace plugit::model {

// Declarative boutique UI + DSP graph helper for all 54 Phase 6E Flagship Commercial Showcases.
// Enforces non-overlapping section cards, automatic ParameterDescriptor range lookup,
// sequential DAW slot assignment, multi-state snapshots, and safe signal wiring.
class ShowcasePanelBuilder {
public:
    explicit ShowcasePanelBuilder(PatchDocument& doc, const nodes::NodeRegistry& reg);

    void configureDocument(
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
        float width = 980.0f,
        float height = 560.0f);

    uint64_t addNode(std::string_view typeId, float x, float y, std::string_view label = {});
    bool setParam(uint64_t nodeId, std::string_view paramName, float plainVal);
    bool setSource(uint64_t nodeId, std::string_view src);
    bool wirePort(core::SignalType sig, uint64_t srcId, uint32_t srcPort, uint64_t dstId, uint32_t dstPort);
    bool wireSignal(core::SignalType sig, uint64_t srcId, uint64_t dstId, bool stereoPair = true);

    void addSectionPlate(float x, float y, float w, float h, std::string_view title,
                         uint32_t plateBg = 0xa8121926u, int tabGroup = -1, int tabPage = -1);

    uint64_t addKnob(float x, float y, float w, float h, std::string_view label,
                     uint64_t nodeId, std::string_view paramName,
                     float fallbackMin = 0.0f, float fallbackMax = 1.0f,
                     float fallbackDef = 0.5f, float skew = 1.0f,
                     std::string_view unit = {}, std::string_view tooltip = {},
                     int tabGroup = -1, int tabPage = -1, bool dawExpose = true);

    uint64_t addSlider(float x, float y, float w, float h, bool vertical, std::string_view label,
                       uint64_t nodeId, std::string_view paramName,
                       float fallbackMin = 0.0f, float fallbackMax = 1.0f,
                       float fallbackDef = 0.5f, std::string_view tooltip = {},
                       int tabGroup = -1, int tabPage = -1, bool dawExpose = true);

    uint64_t addToggle(float x, float y, float w, float h, std::string_view label,
                       uint64_t nodeId, std::string_view paramName,
                       std::string_view tooltip = {}, int tabGroup = -1, int tabPage = -1);

    uint64_t addCombo(float x, float y, float w, float h, std::string_view label,
                      uint64_t nodeId, std::string_view paramName,
                      std::string_view itemsPipe, int tabGroup = -1, int tabPage = -1);

    uint64_t addPresetManager(float x, float y, float w, float h);
    uint64_t addTabRack(float x, float y, float w, float h, std::string_view tabsPipe, int tabGroup = 0);
    uint64_t addDiceButton(float x, float y, float w, float h, std::string_view tooltip = "Randomize Controls");
    uint64_t addShaderOrb(float x, float y, float w, float h, std::string_view label,
                          uint64_t nodeX, std::string_view paramX,
                          uint64_t nodeY, std::string_view paramY);
    uint64_t addXyPad(float x, float y, float w, float h, std::string_view label,
                      uint64_t nodeX, std::string_view paramX,
                      uint64_t nodeY, std::string_view paramY, int tabGroup = -1, int tabPage = -1);
    uint64_t addSpectrum(float x, float y, float w, float h, std::string_view label = "SPECTRUM 64-BIN");
    uint64_t addScope(float x, float y, float w, float h, uint64_t tapNodeId, std::string_view label = "SCOPE");
    uint64_t addLevelMeter(float x, float y, float w, float h, std::string_view label = "OUT");
    uint64_t addMseEditor(float x, float y, float w, float h, uint64_t envNodeId, std::string_view label = "ENVELOPE",
                          int tabGroup = -1, int tabPage = -1);
    uint64_t addKeyboard(float x, float y, float w, float h);
    uint64_t addStatesAndMorpher(float x, float y, float w, float h, bool withMorpher = true);
    uint64_t addLabel(float x, float y, float w, float h, std::string_view text, float fontSize = 11.5f,
                      int tabGroup = -1, int tabPage = -1);
    uint64_t addFileDrop(float x, float y, float w, float h, uint64_t targetNodeId, std::string_view label);
    uint64_t addSampleView(float x, float y, float w, float h, uint64_t targetNodeId, std::string_view label);
    uint64_t addRackWidget(float x, float y, float w, float h, const std::vector<std::string>& factorySpecs);

    void addStateSnapshot(std::string_view name, float morphX, float morphY,
                          const std::vector<std::pair<uint64_t, float>>& overrides);
    void generateFourBalancedStates(const std::vector<uint64_t>& morphWidgetIds);

    static void polishLegacyChrome(PatchDocument& doc, uint64_t scopeId, std::string_view title,
                                   uint32_t accent, bool includeKeyboard, bool openLeftViewport = false);

    // Solstice 3-look theme helpers (Dark Studio / Warm Hardware / Light & Flat)
    static void applySolsticeLookTheme(SceneModel& scene, int variant);
    [[nodiscard]] static std::string buildSolsticePluglookJson(int variant);
    static bool exportSolsticePluglookThemes(const std::filesystem::path& themesDir);

private:
    PatchDocument& doc_;
    const nodes::NodeRegistry& reg_;
    uint32_t accent_ = 0xff38bdf8u;
    uint32_t bg_ = 0xff10141cu;
    uint32_t textCol_ = 0xfff0f6fcu;
    int32_t nextDawSlot_ = 0;
};

namespace detail {
void appendPhase6EShowcasePresets(std::vector<FactoryPresetEntry>& out);
bool loadPhase6EShowcasePreset(PatchDocument& doc, const std::string& presetId, const nodes::NodeRegistry& registry);
} // namespace detail

} // namespace plugit::model
