#pragma once
#include "plugit/model/PatchDocument.h"
#include "plugit/model/PatchValidator.h"
#include "plugit/model/StyleProfile.h"
#include "plugit/nodes/NodeRegistry.h"
#include <nlohmann/json.hpp>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace plugit::model {

enum class LabMode : uint8_t {
    Instrument = 0,
    FxChain = 1,
    DrumKit = 2,
    MidiFx = 3,
    Granular = 4,
    Mastering = 5,
    ZdfPhysical = 6
};
enum class LabVoicing : uint8_t { Auto = 0, Poly = 1, Mono = 2 };
enum class LabVoicesChoice : uint8_t {
    Auto = 0, V2 = 2, V4 = 4, V8 = 8, V16 = 16, V32 = 32, V64 = 64, V128 = 128
};
enum class LabGlideChoice : uint8_t { Auto = 0, Off = 1, On = 2 };
enum class LabSourceType : uint8_t {
    Auto = 0, Subtractive = 1, Supersaw = 2, Wavetable = 3, Fm = 4, Additive = 5, Pluck = 6,
    WestCoast = 7, Formant = 8
};
enum class LabVoiceArchitecture : uint8_t {
    Auto = 0, Keys = 1, Pad = 2, Lead = 3, Bass = 4, Pluck = 5, Weird = 6
};
enum class LabFilterFamily : uint8_t {
    Auto = 0, Svf = 1, MoogLadder = 2, DiodeLadder = 3, Korg35 = 4,
    OberheimSem = 5, LpgVactrol = 6, Formant = 7, Comb = 8
};
enum class LabModSource : uint8_t {
    Auto = 0, Lfo = 1, Mseg = 2, StepLfo16 = 3, ChaosLorenz = 4,
    SampleHold = 5, RandomWalk = 6, EnvelopeAr = 7
};
enum class LabLayerMode : uint8_t {
    Auto = 0, Single = 1, SubLayer = 2, DualDetuned = 3, HybridFmSub = 4
};
enum class LabPanelTheme : uint8_t { Night = 0, Day = 1 };
enum class LabPanelSkinChoice : uint8_t {
    Auto = 0, ObsidianCyan = 1, Rhythm808Analog = 2, NacrePearl = 3, GlassLight = 4, RadioDeepNavy = 5
};
enum class LabPanelLayoutChoice : uint8_t {
    Auto = 0, BoxedRack = 1, SplitCockpit = 2, FramelessShader = 3, PixelFlat = 4
};
enum class LabSectionTarget : uint8_t {
    Osc = 0, Filter = 1, Env = 2, Mod = 3, Fx = 4, Panel = 5
};

struct LabSectionLocks {
    bool lockOsc = false;
    bool lockFilter = false;
    bool lockEnv = false;
    bool lockMod = false;
    bool lockFx = false;
    bool lockPanel = false;

    [[nodiscard]] bool anyLocked() const noexcept
    {
        return lockOsc || lockFilter || lockEnv || lockMod || lockFx || lockPanel;
    }
};

struct LabSectionSeeds {
    uint32_t oscSeed = 0;
    uint32_t filterSeed = 0;
    uint32_t envSeed = 0;
    uint32_t modSeed = 0;
    uint32_t fxSeed = 0;
    uint32_t panelSeed = 0;
};

struct LabRecipe {
    LabMode mode = LabMode::Instrument;
    LabVoiceArchitecture architecture = LabVoiceArchitecture::Auto;

    // Instrument parameters (remembered independently from FX tags)
    LabVoicing voicing = LabVoicing::Auto;
    LabVoicesChoice voices = LabVoicesChoice::Auto;
    LabGlideChoice glide = LabGlideChoice::Auto;
    LabSourceType source = LabSourceType::Auto;
    LabFilterFamily filterFamily = LabFilterFamily::Auto;
    LabModSource modSource = LabModSource::Auto;
    LabLayerMode layerMode = LabLayerMode::Auto;
    std::vector<std::string> instrumentFlavourTags; // Multi-select; blends traits when blendFlavourTags == true
    bool blendFlavourTags = true;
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

    // Section-level locks & deterministic seeds for partial regeneration
    LabSectionLocks sectionLocks{};
    LabSectionSeeds sectionSeeds{};

    // Front Panel generation options (Theme independent from Studio Appearance)
    bool generateFrontPanel = true;
    int creativity = 60;                            // 1..100 shaping BOTH DSP modulation/style & Panel aesthetics
    LabPanelTheme panelTheme = LabPanelTheme::Night;
    LabPanelSkinChoice panelSkin = LabPanelSkinChoice::Auto;
    LabPanelLayoutChoice panelLayout = LabPanelLayoutChoice::Auto;
    bool useWebViewSkin = false;
    const StyleProfile* optionalStyle = nullptr;

    [[nodiscard]] bool effectiveVoicesControlEnabled() const noexcept { return voicing != LabVoicing::Mono; }
    [[nodiscard]] std::string computeDisplayTitle(std::string_view chosenFlavour, LabSourceType chosenSource) const;
};

struct LabGenerationSummary {
    bool success = false;
    bool usedSanityRetry = false;
    uint32_t seedUsed = 0;
    LabSectionSeeds sectionSeedsUsed{};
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
    std::string category; // "Instrument" | "FX Chain" | "Drum Kit" | "MIDI FX" | "Granular" | "Mastering" | "ZDF / Datit"
    std::string summary;
    LabRecipe recipe;
};

class LabGenerator {
public:
    [[nodiscard]] static const std::vector<std::string>& availableInstrumentFlavours();
    [[nodiscard]] static const std::vector<std::string>& availableFxTags();
    [[nodiscard]] static const std::vector<std::pair<std::string, std::string>>& availableFxStages();
    [[nodiscard]] static const std::vector<LabRecipePresetInfo>& builtInPresets();
    [[nodiscard]] static bool tryFindPreset(std::string_view idOrName, LabRecipePresetInfo& out);

    [[nodiscard]] static LabRecipe breedRecipes(const LabRecipe& parentA, const LabRecipe& parentB, uint32_t seed);
    [[nodiscard]] static nlohmann::json recipeToJson(const LabRecipe& recipe);
    [[nodiscard]] static LabRecipe recipeFromJson(const nlohmann::json& j);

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

    // Re-rolls a single synthesis/FX/panel section while preserving the seeds of all other sections.
    static LabGenerationSummary rerollSection(
        PatchDocument& rootDoc,
        PatchDocument* activeContainerDoc,
        uint64_t activeContainerNodeId,
        LabRecipe& inOutRecipe,
        LabSectionTarget target,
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
