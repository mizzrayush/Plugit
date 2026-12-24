#pragma once
#include "plugit/model/LabEngine.h"
#include "plugit/model/PatchDiffEngine6B.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/model/PatchValidator.h"
#include "plugit/model/StyleProfile.h"
#include "plugit/nodes/NodeRegistry.h"
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace plugit::model {

enum class AssistEffortTier : uint8_t {
    Quick = 0,    // Structured macro graph; style affects colours/font/controls/audio rules only
    Standard = 1, // Full voice architecture + layers + tuned values + per-FX Front Panel sections
    Crafted = 2   // Full mod matrix + Scene shaders/3D/States + self-repair + custom panels + references
};

enum class AssistEditScope : uint8_t {
    CreateNew = 0,       // Generate a complete new synth/FX patch from scratch
    ModifyCurrent = 1,   // Surgically edit nodes, params, wiring, or panels of the open patch
    UiAndShaderOnly = 2, // Tweak Scene colors, widgets, customFragmentShader, or WebView2 HTML/CSS/JS only
    BackendDspOnly = 3   // Build/edit DSP nodes, cables & params while hard-locking Scene/UI/shaders/HTML/CSS
};

enum class AssistActionIntent : uint8_t {
    CreateInstrument = 0,
    CreateFxChain = 1,
    SurgicalEdit = 2,
    RestylePanel = 3,
    ValidateAndRepair = 4,
    SceneOrGame = 5,
    CreateDatitDsp = 6
};

struct AssistParsedIntent {
    AssistActionIntent action = AssistActionIntent::CreateInstrument;
    std::string rawPrompt;
    std::string normalizedTitle;
    std::string synthTopology{"Subtractive"}; // FM, Subtractive, Wavetable, Supersaw, Additive, WestCoast, Formant
    std::string voiceShape{"Keys"};           // Bell, Pluck, Keys, Pad, Bass, Lead
    std::string fxArchetype;                  // DubEcho, LoFiTape, DreamWash, WideChorus, JetFlanger, Crunch, Glue, TremoloPan
    std::vector<std::string> requestedFxStages;
    uint32_t voices = 8;
    bool mono = false;
    bool autoPlayClock = false;
    bool velocityMod = true;
    bool keyTrack = true;
    bool perNoteVariation = true;
    bool wantSceneShaderOr3D = false;
    bool wantStates = false;
    bool restyleWholeProject = false;
    std::string restyleTargetComponent;
    uint32_t requestedAccentArgb = 0;
    uint32_t requestedPanelBgArgb = 0;
    bool hasRequestedColors = false;
    std::vector<std::string> exposeDawTargets;
    bool targetFxSubgraph = false;
    std::string datitModuleTypeId;
    bool datitCustomVm = false;
    bool datitIsFx = false;
};

struct AssistDiffSummary {
    size_t nodesAdded = 0;
    size_t nodesRemoved = 0;
    size_t nodesModified = 0;
    size_t cablesAdded = 0;
    size_t widgetsAdded = 0;
    size_t widgetsStyled = 0;
    std::vector<std::string> highlights;
};

struct AssistTurnRecord {
    uint64_t turnId = 0;
    std::string userPrompt;
    AssistEffortTier effort = AssistEffortTier::Standard;
    std::string activeStyleName{"Default"};
    AssistParsedIntent parsed{};
    AssistDiffSummary diff{};
    PatchValidationReport validation{};
    std::string summaryMarkdown;
    double elapsedMs = 0.0;
    bool appliedToDocument = false;
    nlohmann::json beforePatchSnapshot;
};

struct AssistExecutionOptions {
    AssistEffortTier effort = AssistEffortTier::Standard;
    AssistEditScope scope = AssistEditScope::CreateNew;
    bool applyStyle = true;
    StyleProfile activeStyle{};
    bool dryRunDiffOnly = false; // Computes result on clone first without mutating live doc
    bool recordUndo = true;
    uint32_t seed = 0;
    bool restrictToSelection = false;
    std::vector<uint64_t> selectedNodeIds;
    std::vector<uint64_t> selectedWidgetIds;
    std::vector<std::pair<std::string, std::string>> conversationHistory;
    std::string attachedAudioDescriptor;
    std::string attachedImageBase64;
};

class AssistEngine {
public:
    [[nodiscard]] static AssistParsedIntent parsePrompt(
        std::string_view prompt,
        const PatchDocument* existingDoc = nullptr);

    // Executes offline deterministic AI planning, patch building/editing, styling, validation & auto-repair.
    static AssistTurnRecord executeOffline(
        PatchDocument& targetDoc,
        std::string_view prompt,
        const AssistExecutionOptions& options,
        const nodes::NodeRegistry& registry);

    // Produces compact structural outline of a PatchDocument suitable for surgical editing / LLM context.
    [[nodiscard]] static nlohmann::json buildStructuralOutline(const PatchDocument& doc);

    // Produces scope-trimmed context slice for local/cloud LLMs (CreateNew vs ModifyCurrent vs UiAndShaderOnly).
    [[nodiscard]] static nlohmann::json buildPromptContextSlice(const PatchDocument& doc, AssistEditScope scope);

    // Applies an LLM/BYOK-generated JSON delta or full patch JSON after PatchValidator auto-repair.
    static AssistTurnRecord applyExternalPatchJson(
        PatchDocument& targetDoc,
        const nlohmann::json& candidatePatchJson,
        std::string_view promptLabel,
        const AssistExecutionOptions& options,
        const nodes::NodeRegistry& registry);

    static AssistDiffSummary computeDiffSummary(
        const PatchDocument& beforeDoc,
        const PatchDocument& afterDoc,
        const nodes::NodeRegistry& registry);

    // Surgical delta editor preserving existing node layout & manual wiring.
    static bool applySurgicalDelta(
        PatchDocument& doc,
        const AssistParsedIntent& intent,
        const AssistExecutionOptions& options,
        const nodes::NodeRegistry& registry,
        std::vector<std::string>& outActions);

    [[nodiscard]] static const std::vector<std::pair<std::string, std::string>>& examplePrompts();
};

namespace detail {
void buildSceneOrGamePatch(
    PatchDocument& doc,
    const AssistParsedIntent& intent,
    const AssistExecutionOptions& options,
    const nodes::NodeRegistry& registry);

void buildDatitDspPatch(
    PatchDocument& doc,
    const AssistParsedIntent& intent,
    const AssistExecutionOptions& options,
    const nodes::NodeRegistry& registry);
} // namespace detail

} // namespace plugit::model
