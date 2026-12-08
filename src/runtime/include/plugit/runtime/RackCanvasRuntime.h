#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "plugit/model/PatchDocument.h"
#include "plugit/model/RackCanvasModel.h"
#include "plugit/nodes/NodeRegistry.h"
#include <functional>
#include <string>
#include <unordered_set>
#include <vector>

namespace plugit::runtime {

struct RackModuleTemplate {
    std::string typeId;
    std::string title;
    std::string category;
    int widthHp = 10;
    uint32_t panelColor = 0xff16202cu;
    uint32_t accentColor = 0xff22d3eeu;
    std::vector<model::RackModuleJack> jacks;
    std::vector<std::pair<std::string, float>> defaultParams;
};

struct RackInteractionOverlay {
    std::unordered_set<uint64_t> selectedModuleIds;
    uint64_t dragCableSrcModId = 0;
    std::string dragCableSrcJackId;
    uint64_t dragMovingCableId = 0;
    uint8_t dragCableSignal = 0;
    juce::Point<float> dragCableCursor;
    bool cableDragging = false;
    juce::Rectangle<float> marqueeRect;
    bool marqueeActive = false;
    bool showToolbar = true;
};

struct RackHitResult {
    enum class Kind { None, ToolbarAddMod, ToolbarFit, ToolbarUndo, ToolbarRedo, ModuleJack, ModuleKnob, ModuleBody, EmptyRail };
    Kind kind = Kind::None;
    uint64_t moduleId = 0;
    std::string jackId;
    uint8_t signalType = 0;
    bool jackIsOutput = false;
    std::string paramKey;
    int hitRow = 0;
    int hitColHp = 0;
};

class RackCanvasRuntime {
public:
    static constexpr float kPxPerHp = 14.0f;
    static constexpr float kRowHeightPx = 152.0f;
    static constexpr float kRailGapPx = 12.0f;
    static constexpr float kToolbarH = 26.0f;

    [[nodiscard]] static const std::vector<RackModuleTemplate>& moduleCatalog();
    [[nodiscard]] static const RackModuleTemplate* findTemplate(const std::string& typeId);

    static uint64_t instantiateModule(
        const std::string& typeId,
        int row,
        int colHp,
        model::RackCanvasState& state);

    static uint64_t instantiatePackagedModule(
        const std::string& plugmodPath,
        const std::string& moduleId,
        int row,
        int colHp,
        model::RackCanvasState& state);

    static uint64_t instantiateFactorySpec(
        const std::string& factorySpecId,
        int row,
        int colHp,
        model::RackCanvasState& state);

    static void syncRackToPatchGraph(
        model::RackCanvasState& state,
        model::PatchDocument& doc,
        const nodes::NodeRegistry& registry);

    static void fitRackView(const juce::Rectangle<float>& bounds, model::RackCanvasState& state) noexcept;

    [[nodiscard]] static juce::Rectangle<float> moduleScreenBounds(
        const juce::Rectangle<float>& canvasBounds,
        const model::RackCanvasState& state,
        const model::RackModuleInstance& mod) noexcept;

    [[nodiscard]] static juce::Point<float> jackScreenCenter(
        const juce::Rectangle<float>& modRect,
        const model::RackModuleJack& jk) noexcept;

    [[nodiscard]] static RackHitResult hitTest(
        const juce::Rectangle<float>& canvasBounds,
        const model::RackCanvasState& state,
        juce::Point<float> pt,
        bool showToolbar = true) noexcept;

    static void paintRackCanvas(
        juce::Graphics& g,
        const juce::Rectangle<float>& canvasBounds,
        const model::RackCanvasState& state,
        const RackInteractionOverlay& overlay = {});

    static std::unique_ptr<juce::Component> createModuleBrowserComponent(
        const model::RackCanvasState& state,
        std::function<void(const std::string& typeId)> onModuleChosen,
        std::function<void()> onCancel = {});

    static void launchModuleBrowser(
        juce::Component* target,
        const juce::Rectangle<int>& anchorScreenBounds,
        const model::RackCanvasState& state,
        std::function<void(const std::string& typeId)> onModuleChosen);
};

} // namespace plugit::runtime
