#pragma once
#include "plugit/model/PatchDocument.h"
#include "plugit/model/PatchValidator.h"
#include "plugit/model/StyleProfile.h"
#include "plugit/nodes/NodeRegistry.h"
#include <cstdint>
#include <string>
#include <vector>

namespace plugit::model {

enum class LabMode : uint8_t { Instrument = 0, FxChain = 1 };
enum class LabVoicing : uint8_t { Auto = 0, Poly = 1, Mono = 2 };
enum class LabVoicesChoice : uint8_t { Auto = 0, V2 = 2, V4 = 4, V8 = 8, V16 = 16 };
enum class LabGlideChoice : uint8_t { Auto = 0, Off = 1, On = 2 };
enum class LabSourceType : uint8_t {
    Auto = 0, Subtractive = 1, Supersaw = 2, Wavetable = 3, Fm = 4, Additive = 5, Pluck = 6,
    WestCoast = 7, Formant = 8
};
enum class LabVoiceArchitecture : uint8_t {
    Auto = 0, Keys = 1, Pad = 2, Lead = 3, Bass = 4, Pluck = 5, Weird = 6
};
enum class LabPanelTheme : uint8_t { Night = 0, Day = 1 };

struct LabRecipe {
    LabMode mode = LabMode::Instrument;
    LabVoiceArchitecture architecture = LabVoiceArchitecture::Auto;

    // Instrument parameters (remembered independently from FX tags)
    LabVoicing voicing = LabVoicing::Auto;
    LabVoicesChoice voices = LabVoicesChoice::Auto;
    LabGlideChoice glide = LabGlideChoice::Auto;
    LabSourceType source = LabSourceType::Auto;
    std::vector<std::string> instrumentFlavourTags; // Multi-select -> picks 1; 0 picks random main flavour
    int instrumentComplexity = 52;                  // 1..100
    bool velocityMod = true;
    bool keyTrack = true;
    bool perNoteDrift = true;
    bool autoPlayClock = false;

    // FX Chain parameters (0 selected falls back to Tone + Space)
    std::vector<std::string> fxTags;                // Tone, Drive, Motion, Transform, Space, Dynamics, Weird
    std::vector<std::string> explicitFxStageIds;    // Optional exact ordered FX stage/archetype hints (Assist/Presets)
    int fxComplexity = 48;                          // 1..100

    // Build target options
    bool createNewPatch = true;                     // At Root replaces patch; inside Subgraph/Module replaces only internal graph
    bool wrapFxInSubgraph = false;                  // Wraps newly generated FX chain in reusable subgraph
    bool replaceSelectedSubgraph = false;           // Mutually exclusive w/ createNewPatch
    uint64_t selectedSubgraphNodeId = 0;
    uint32_t seed = 0;                              // 0 = auto-seed

    // Front Panel generation options (Theme independent from Studio Appearance)
    bool generateFrontPanel = true;
    int creativity = 60;                            // 1..100 shaping BOTH DSP modulation/style & Panel aesthetics
    LabPanelTheme panelTheme = LabPanelTheme::Night;
    const StyleProfile* optionalStyle = nullptr;

    [[nodiscard]] bool effectiveVoicesControlEnabled() const noexcept { return voicing != LabVoicing::Mono; }
    [[nodiscard]] std::string computeDisplayTitle(std::string_view chosenFlavour, LabSourceType chosenSource) const;
};

struct LabGenerationSummary {
    bool success = false;
    bool usedSanityRetry = false;
    uint32_t seedUsed = 0;
    std::string generatedName;
    std::string targetCaption;
    std::string undoLabel;
    std::string chosenFlavour;
    LabVoiceArchitecture resolvedArchitecture = LabVoiceArchitecture::Keys;
    LabSourceType resolvedSource = LabSourceType::Subtractive;
    uint32_t resolvedVoices = 8;
    bool resolvedGlide = false;
    size_t nodesCreated = 0;
    size_t cablesCreated = 0;
    size_t dawExposedKnobs = 0;
    AudioSanityResult sanity{};
    std::string diagnostic;
};

struct LabRecipePresetInfo {
    std::string id;
    std::string name;
    std::string category; // "Instrument" | "FX Chain"
    std::string summary;
    LabRecipe recipe;
};

class LabGenerator {
public:
    [[nodiscard]] static const std::vector<std::string>& availableInstrumentFlavours();
    [[nodiscard]] static const std::vector<std::string>& availableFxTags();
    [[nodiscard]] static const std::vector<LabRecipePresetInfo>& builtInPresets();
    [[nodiscard]] static bool tryFindPreset(std::string_view idOrName, LabRecipePresetInfo& out);

    [[nodiscard]] static std::string describeTargetDestination(
        const LabRecipe& recipe,
        const PatchDocument& rootDoc,
        const PatchDocument* activeSubgraphDoc = nullptr,
        uint64_t activeContainerNodeId = 0);

    // Executes full Lab generation into targetDoc (committing ONE atomic Undo step & respecting Row Locks).
    static LabGenerationSummary generate(
        PatchDocument& rootDoc,
        PatchDocument* activeContainerDoc,
        uint64_t activeContainerNodeId,
        const LabRecipe& recipe,
        const nodes::NodeRegistry& registry,
        bool recordUndo = true);

    // Regenerates Front Panel styling & layout preserving active DSP parameters, Amp Env, and MIDI Keyboard.
    static LabGenerationSummary regenerateFrontPanelOnly(
        PatchDocument& doc,
        const LabRecipe& recipe,
        const nodes::NodeRegistry& registry,
        bool recordUndo = true);
};

} // namespace plugit::model
