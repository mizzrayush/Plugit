#pragma once
#include "plugit/core/EpochReclaimer.h"
#include "plugit/core/ExecutionTape.h"
#include "plugit/core/GraphCompiler.h"
#include "plugit/core/NodeProcessor.h"
#include "plugit/model/AraDocumentState.h"
#include "plugit/model/FactoryPresetBank.h"
#include "plugit/model/SceneModel.h"
#include "plugit/nodes/NodeRegistry.h"
#include <nlohmann/json.hpp>
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace plugit::model {

inline constexpr uint32_t kCurrentPatchSchemaVersion = 1;

struct PatchMetadata {
    std::string patchId;
    std::string name{"Untitled Patch"};
    std::string author{"User"};
    std::string category{"Init"};
    std::string pluginRole{"instrument"};
    std::vector<std::string> tags;
};

struct AssistHistoryItem {
    uint64_t turnId = 0;
    std::string prompt;
    int effort = 1; // 0=Quick, 1=Standard, 2=Crafted
    std::string styleName{"Default Studio"};
    std::string summary;
    std::string diagnosticsCopy;
    float rmsLevel = 0.0f;
    size_t nodesAdded = 0;
    size_t cablesAdded = 0;
    bool applied = false;
    double elapsedMs = 0.0;
};

// Phase 7 Section Q (7.215): Per-export Windows Inno Setup installer metadata (defaults OFF).
struct WindowsInstallerConfig {
    bool generateIss = false;
    bool buildSetupExe = false;
    std::string publisherUrl;
    std::string eulaPath;
    std::string iconPath;
    std::string vst3InstallDir{"{commoncf64}\\VST3"};
    std::string clapInstallDir{"{commoncf64}\\CLAP"};
    std::string standaloneInstallDir{"{autopf64}\\Plugit"};
    std::string samplePackPath;

    [[nodiscard]] bool isDefault() const noexcept
    {
        return !generateIss && !buildSetupExe
            && publisherUrl.empty() && eulaPath.empty() && iconPath.empty()
            && vst3InstallDir == "{commoncf64}\\VST3"
            && clapInstallDir == "{commoncf64}\\CLAP"
            && standaloneInstallDir == "{autopf64}\\Plugit"
            && samplePackPath.empty();
    }
};

// Phase 7 Section Q (7.215): Opt-in Authenticode code-signing config (strictly OFF by default, ZERO secret storage).
struct CodeSigningConfig {
    bool enabled = false;
    std::string certThumbprint;
    std::string pfxPath;
    std::string timestampUrl{"http://timestamp.digicert.com"};

    [[nodiscard]] bool isDefault() const noexcept
    {
        return !enabled && certThumbprint.empty() && pfxPath.empty()
            && timestampUrl == "http://timestamp.digicert.com";
    }
};

// Opt-in commercial licensing/trial UI overlay metadata (strictly OFF by default, ADR-013).
struct LicensingUiConfig {
    bool enabled = false;
    std::string vendorName;
    std::string purchaseUrl;
    std::string activationEndpointUrl;
    int trialDays = 14;
    bool allowOfflineKeyFile = true;

    [[nodiscard]] bool isDefault() const noexcept
    {
        return !enabled && vendorName.empty() && purchaseUrl.empty()
            && activationEndpointUrl.empty() && trialDays == 14 && allowOfflineKeyFile;
    }
};

struct ExportConfig {
    std::string pluginName{"PlugitPatch"};
    std::string companyName{"Plugit"};
    std::string bundleId{"com.plugit.patch"};
    std::string manufacturerCode{"Plgt"};
    std::string pluginCode{"PlgP"};
    std::string version{"1.0.0"};
    bool isSynth = true;
    bool needsMidiInput = true;
    bool needsMidiOutput = false;
    bool isMidiEffect = false;
    bool supportsMidi2 = false;
    std::string runtimeAssetPolicy{"embed"}; // "embed" | "user_supplied"
    int auxOutputBusCount = 0;               // 0..15 aux stereo pairs (2..32 out channels total)
    bool auxOutputStereoFallback = true;
    int realtimeOversampling = 1;            // 1 | 2 | 4 | 8
    int offlineOversampling = 1;             // 1 | 2 | 4 | 8
    bool exposeHqOversamplingHeader = false; // Show compact HQ selector in exported plugin header
    bool enableAra2 = false;                 // Enable ARA2 timeline clip analysis & random-access VST3 export
    bool enableNetworking = false;           // Opt-in JUCE_USE_CURL=1 for exported binaries (strictly OFF by default)
    std::string araFactoryId;
    std::string araDocumentArchiveId;
    // windows | linux | macos-source
    std::string targetPlatform{"windows"};
    // ADR-013: Windows exports Standalone, VST3 and CLAP. Cross-platform targets
    // also support LV2 (Linux) and AU / AUv3 source bundles (macOS).
    std::vector<std::string> exportFormats{"Standalone", "VST3", "CLAP"};
    WindowsInstallerConfig installerConfig{};
    CodeSigningConfig signingConfig{};
    LicensingUiConfig licensingUi{};
};

// Phase 7 Section P (7.209): User-authored C++ node attached to a patch for static linking into exports.
struct CustomCppNodeSpec {
    std::string typeId;
    std::string displayName;
    std::string sourcePath;
    int abiVersion = 1;
};

class PatchDocument;

struct SubgraphVoiceEntry {
    std::string typeId;
    std::unique_ptr<core::NodeProcessor> processor;
    std::unique_ptr<std::array<std::unordered_map<uint64_t, SubgraphVoiceEntry>, core::kMaxPolyVoices>> nestedPools;
};

enum class NodeViewMode : uint8_t {
    ShowParams = 0,
    ShowUiOnly = 1,
    Compact = 2
};

struct NodeModel {
    uint64_t id = 0;
    std::string typeId;
    std::string label;
    float x = 0.0f;
    float y = 0.0f;
    bool bypassed = false;
    uint32_t customAccentColor = 0; // 0 = automatic category color
    NodeViewMode viewMode = NodeViewMode::ShowParams;
    float customHeight = 0.0f;      // 0 = automatic height; >0 allows short ShowUiOnly pin wrap
    bool hiddenUnconnected = false; // 'H' key hide-unconnected state + header '...' indicator
    std::vector<std::string> explicitVisiblePins;
    std::vector<std::string> lockedParams; // Parameter row lock padlock (excludes from randomize / States)
    std::unordered_map<std::string, float> params;
    nlohmann::json state = nlohmann::json::object();
    std::unique_ptr<core::NodeProcessor> processor;

    // Populated for core.poly_container and core.macro_group
    std::unique_ptr<PatchDocument> subgraph;
    std::array<std::unordered_map<uint64_t, SubgraphVoiceEntry>, core::kMaxPolyVoices> voicePools;

    [[nodiscard]] bool isParamLocked(const std::string& paramId) const noexcept
    {
        for (const auto& lp : lockedParams) {
            if (lp == paramId)
                return true;
        }
        return false;
    }
};

struct GraphGroupFrame {
    uint64_t id = 0;
    std::string title{"Section"};
    std::string comment;
    float x = 0.0f;
    float y = 0.0f;
    float w = 360.0f;
    float h = 240.0f;
    uint32_t accentColor = 0xff22d3eeu;
};

struct CableJoint {
    uint64_t id = 0;
    float x = 0.0f;
    float y = 0.0f;
    bool isBranchRing = false;
};

struct CableModel {
    uint64_t id = 0;
    core::SignalType signalType = core::SignalType::Audio;
    uint64_t srcNodeId = 0;
    uint32_t srcPort = 0;
    uint64_t dstNodeId = 0;
    uint32_t dstPort = 0;
    std::vector<CableJoint> joints;
};

struct CableTieModel {
    uint64_t id = 0;
    bool vertical = true;
    float x = 0.0f;
    float y = 0.0f;
    std::vector<uint64_t> cableIds;
};

struct CanvasBookmark {
    std::string name;
    float panX = 0.0f;
    float panY = 0.0f;
    float zoom = 0.85f;
    bool valid = false;
};

struct FactoryPresetEntry {
    std::string id;
    std::string name;
    std::string category;
    std::string description;
};

struct PatchSearchHit {
    uint64_t nodeId = 0;
    std::vector<uint64_t> subgraphPath; // Empty = root graph
    std::string label;
    std::string typeId;
};

class PatchDocument {
public:
    PatchDocument() = default;

    [[nodiscard]] uint32_t schemaVersion() const noexcept { return kCurrentPatchSchemaVersion; }
    [[nodiscard]] const PatchMetadata& meta() const noexcept { return meta_; }
    PatchMetadata& meta() noexcept { return meta_; }
    [[nodiscard]] const ExportConfig& exportConfig() const noexcept { return exportConfig_; }
    ExportConfig& exportConfig() noexcept { return exportConfig_; }
    [[nodiscard]] const SceneModel& scene() const noexcept { return scene_; }
    SceneModel& scene() noexcept { return scene_; }

    [[nodiscard]] const std::string& name() const noexcept { return meta_.name; }
    void setName(std::string newName) { meta_.name = std::move(newName); }

    [[nodiscard]] const std::vector<NodeModel>& nodes() const noexcept { return nodes_; }
    [[nodiscard]] const std::vector<CableModel>& cables() const noexcept { return cables_; }
    [[nodiscard]] const std::vector<CableTieModel>& cableTies() const noexcept { return cableTies_; }
    [[nodiscard]] const std::vector<GraphGroupFrame>& frames() const noexcept { return frames_; }
    [[nodiscard]] const std::vector<ParameterBindingModel>& bindings() const noexcept { return bindings_; }
    [[nodiscard]] uint64_t masterAudioOutNodeId() const noexcept { return masterOutNodeId_; }

    // Recursive lookup across root & nested subgraphs
    [[nodiscard]] NodeModel* findNode(uint64_t nodeId) noexcept;
    [[nodiscard]] const NodeModel* findNode(uint64_t nodeId) const noexcept;
    [[nodiscard]] NodeModel* findNodeRecursive(uint64_t nodeId) noexcept;
    [[nodiscard]] const NodeModel* findNodeRecursive(uint64_t nodeId) const noexcept;
    void collectTargetProcessors(uint64_t nodeId, std::vector<core::NodeProcessor*>& out) noexcept;
    [[nodiscard]] std::vector<PatchSearchHit> findNodesDeep(const std::string& query) const;

    // Graph mutations (Message Thread only)
    uint64_t addNode(const nodes::NodeRegistry& registry, const std::string& typeId, float x, float y, bool recordUndo = true);
    bool removeNode(uint64_t nodeId, bool recordUndo = true);
    bool moveNode(uint64_t nodeId, float x, float y, bool recordUndo = false);
    bool setNodeBypassed(uint64_t nodeId, bool bypassed, bool recordUndo = true);
    bool setNodeViewMode(uint64_t nodeId, NodeViewMode mode, bool recordUndo = true);
    bool setNodeCustomHeight(uint64_t nodeId, float customH, bool recordUndo = false);
    bool setNodeHiddenUnconnected(uint64_t nodeId, bool hidden, bool recordUndo = true);
    bool revealNodePin(uint64_t nodeId, const std::string& portName);
    bool toggleParamLock(uint64_t nodeId, const std::string& paramId, bool recordUndo = true);
    bool resetNodeParams(uint64_t nodeId, bool respectLocks = true, bool recordUndo = true);
    bool randomizeNodeParams(uint64_t nodeId, uint32_t seed = 0, bool recordUndo = true);
    bool swapNodePreserveCables(uint64_t oldNodeId, const nodes::NodeRegistry& registry, const std::string& newTypeId, bool recordUndo = true);
    size_t batchSwapNodesByType(const std::string& fromTypeId, const std::string& toTypeId, const nodes::NodeRegistry& registry, bool recordUndo = true);
    size_t batchSetParameter(const std::vector<uint64_t>& nodeIds, const std::string& paramName, float plainValue, bool recordUndo = true);
    [[nodiscard]] const std::array<CanvasBookmark, 4>& canvasBookmarks() const noexcept { return canvasBookmarks_; }
    void setCanvasBookmark(int slot, CanvasBookmark bookmark);
    [[nodiscard]] const CanvasBookmark* canvasBookmark(int slot) const noexcept;
    void commitHistoryCheckpoint(std::string description = "Edit Patch");

    [[nodiscard]] nlohmann::json exportSelectionJson(std::span<const uint64_t> nodeIds) const;
    std::vector<uint64_t> importSelectionJson(
        const nlohmann::json& selection, const nodes::NodeRegistry& registry,
        float offsetX = 24.0f, float offsetY = 24.0f, bool recordUndo = true);

    // Sets parameter on nodeId (searching recursively and updating all 16 poly clones if inside PolyContainer)
    bool setNodeParam(uint64_t nodeId, const std::string& paramName, float plainValue, bool recordUndo = false);

    uint64_t addCable(core::SignalType type, uint64_t srcNodeId, uint32_t srcPort,
                      uint64_t dstNodeId, uint32_t dstPort, bool recordUndo = true);
    bool removeCable(uint64_t cableId, bool recordUndo = true);
    bool spliceNodeOnCable(uint64_t cableId, uint64_t insertedNodeId, bool recordUndo = true);

    // Cable Joints, Branching & Ties (Priority 1 Connections & Wiring)
    uint64_t addCableJoint(uint64_t cableId, float x, float y, bool isBranchRing = false, bool recordUndo = true);
    bool moveCableJoint(uint64_t cableId, uint64_t jointId, float x, float y);
    bool removeCableJoint(uint64_t cableId, uint64_t jointId, bool recordUndo = true);
    uint64_t addCableTie(std::span<const uint64_t> cableIds, bool vertical, float x, float y, bool recordUndo = true);
    bool removeCableTie(uint64_t tieId, bool recordUndo = true);
    void straightenSelectedCables(std::span<const uint64_t> selectedNodeIds, bool recordUndo = true);

    // Canvas comment/backdrop frames & auto-layout tools
    uint64_t addGroupFrame(GraphGroupFrame frame, bool recordUndo = true);
    bool removeGroupFrame(uint64_t frameId, bool recordUndo = true, bool deleteContents = false);
    [[nodiscard]] GraphGroupFrame* findGroupFrame(uint64_t frameId) noexcept;
    [[nodiscard]] const GraphGroupFrame* findGroupFrame(uint64_t frameId) const noexcept;

    enum class AlignMode {
        Left, Right, Top, Bottom, HorizontalCenter, VerticalCenter, DistributeH, DistributeV,
        DistributeHTop, DistributeVLeft,
        CenterX = HorizontalCenter, CenterY = VerticalCenter
    };
    void alignSelectedNodes(std::span<const uint64_t> nodeIds, AlignMode mode, bool recordUndo = true);
    void arrangeNodesAutoLayout(bool recordUndo = true);

    // Real Subgraph Encapsulation (Ctrl+G), Module Encapsulation (Ctrl+Shift+G), Dynamic Port Management & .plugsubgraph I/O
    static void syncMacroGroupPorts(NodeModel& groupNode);
    uint64_t encapsulateSelectionIntoSubgraph(
        std::span<const uint64_t> nodeIds, const nodes::NodeRegistry& registry,
        const std::string& groupName = "Subgraph", bool recordUndo = true,
        const std::string& containerTypeId = "core.macro_group");
    uint64_t encapsulateSelectionIntoModule(
        std::span<const uint64_t> nodeIds, const nodes::NodeRegistry& registry,
        const std::string& moduleName = "Module", bool recordUndo = true);
    bool reorderSubgraphPort(uint64_t groupNodeId, uint64_t ioNodeId, int delta, bool recordUndo = true);
    [[nodiscard]] bool exportSubgraphToFile(uint64_t groupNodeId, const std::string& filePath) const;
    uint64_t importSubgraphFromFile(
        const std::string& filePath, const nodes::NodeRegistry& registry,
        float x, float y, bool recordUndo = true);

    // Front Panel Layer Group & Jack & States tools
    uint64_t groupSelectedSceneWidgets(std::span<const uint64_t> widgetIds, const std::string& groupName, bool recordUndo = true);
    bool ungroupLayerGroup(uint64_t groupId, bool recordUndo = true);
    bool reparentSceneWidget(uint64_t widgetId, uint64_t targetGroupId, bool recordUndo = true);
    bool reorderSceneWidgetZ(uint64_t widgetId, int targetIndex, bool recordUndo = true);
    bool bringSceneWidgetToFront(uint64_t widgetId, bool recordUndo = true);
    bool sendSceneWidgetToBack(uint64_t widgetId, bool recordUndo = true);
    bool resizeLayerGroupProportional(uint64_t groupId, float newX, float newY, float newW, float newH, bool recordUndo = false);
    void alignSelectedSceneWidgets(std::span<const uint64_t> widgetIds, AlignMode mode, bool recordUndo = true);
    uint64_t connectPanelJacks(uint64_t srcWidgetId, uint64_t dstWidgetId, bool recordUndo = true);
    bool disconnectPanelWire(uint64_t wireId, bool recordUndo = true);
    bool disconnectPanelJacksByDst(uint64_t dstWidgetId, bool recordUndo = true);
    bool disconnectPanelJacksBySrc(uint64_t srcWidgetId, bool recordUndo = true);
    [[nodiscard]] bool isPanelJackFedByGraph(uint64_t widgetId) const noexcept;
    void syncPanelJackConnectedStates() noexcept;
    size_t captureStatesSnapshot(const std::string& stateName, bool recordUndo = true);
    bool recallStatesSnapshot(size_t index, bool recordUndo = true);
    bool replaceStatesSnapshot(size_t index, bool recordUndo = true);
    bool deleteStatesSnapshot(size_t index, bool recordUndo = true);
    bool renameStatesSnapshot(size_t index, std::string newName);
    bool morphStatesXY(float normX, float normY, bool snapDiscrete = true);
    [[nodiscard]] std::vector<float> computeStateMorphWeightsXY(float normX, float normY) const;
    [[nodiscard]] nlohmann::json exportLookBundleJson() const;
    bool applyLookBundleJson(const nlohmann::json& look, bool recordUndo = true);

    // Lookup/upsert binding (checks Scene widgets first, then legacy bindings_)
    [[nodiscard]] ParameterBindingModel* findMutableBindingForParam(uint64_t nodeId, const std::string& paramName) noexcept;
    [[nodiscard]] const ParameterBindingModel* findBindingForParam(uint64_t nodeId, const std::string& paramName) const noexcept;

    // Scene Studio widgets & bindings
    uint64_t addSceneWidget(SceneWidgetModel widget, bool recordUndo = true);
    bool removeSceneWidget(uint64_t widgetId, bool recordUndo = true);
    void addOrUpdateBinding(ParameterBindingModel binding, bool recordUndo = true);
    [[nodiscard]] const std::vector<AssistHistoryItem>& assistHistory() const noexcept { return assistHistory_; }
    void addAssistHistoryItem(AssistHistoryItem item) { assistHistory_.push_back(std::move(item)); }
    void clearAssistHistory() { assistHistory_.clear(); }
    [[nodiscard]] const std::unordered_map<std::string, bool>& modulesDrawerFoldState() const noexcept { return modulesDrawerFoldState_; }
    void setModulesCollectionFolded(const std::string& collectionKey, bool folded) { modulesDrawerFoldState_[collectionKey] = folded; }
    [[nodiscard]] bool isModulesCollectionFolded(const std::string& collectionKey, bool defaultFolded = true) const noexcept
    {
        if (const auto it = modulesDrawerFoldState_.find(collectionKey); it != modulesDrawerFoldState_.end())
            return it->second;
        return defaultFolded;
    }
    [[nodiscard]] uint64_t allocateId() noexcept { return nextId_++; }

    void clear(bool recordUndo = true);

    // Compiles root graph + any nested PolyContainer/MacroGroup subgraphs
    [[nodiscard]] core::CompileResult compile(double sampleRate, size_t maxSubBlockSize,
                                              const nodes::NodeRegistry& registry,
                                              bool useDenseExportSlots = false);

    // Legacy 2-arg helper for existing unit tests without subgraph node instantiation
    [[nodiscard]] core::CompileResult compile(double sampleRate, size_t maxSubBlockSize);
    [[nodiscard]] bool checkAndRecordBypassTransition(uint64_t nodeId, bool bypassed);

    [[nodiscard]] std::vector<std::unique_ptr<core::NodeProcessor>> takePendingRetiredNodes();
    [[nodiscard]] std::vector<std::unique_ptr<core::RetiredResource>> takePendingRetiredResources();

    // Deterministic JSON v1/v2 serialization & disk I/O
    [[nodiscard]] nlohmann::json toJson() const;
    bool fromJson(const nlohmann::json& j, const nodes::NodeRegistry& registry, std::string* errOut = nullptr);
    bool saveToFile(const std::string& filePath, std::string* errOut = nullptr) const;
    bool loadFromFile(const std::string& filePath, const nodes::NodeRegistry& registry, std::string* errOut = nullptr);

    // Undo / Redo with descriptive history labels
    [[nodiscard]] bool canUndo() const noexcept { return !undoStack_.empty(); }
    [[nodiscard]] bool canRedo() const noexcept { return !redoStack_.empty(); }
    [[nodiscard]] uint64_t changeRevision() const noexcept { return changeRevision_; }
    [[nodiscard]] bool isDirty() const noexcept { return changeRevision_ != cleanRevision_; }
    void markSaved() const noexcept { cleanRevision_ = changeRevision_; }
    [[nodiscard]] std::vector<std::string> undoDescriptions() const;
    [[nodiscard]] std::vector<std::string> redoDescriptions() const;
    bool undo(const nodes::NodeRegistry& registry);
    bool undoTo(size_t historyIndex, const nodes::NodeRegistry& registry);
    bool redo(const nodes::NodeRegistry& registry);
    bool redoTo(size_t redoIndex, const nodes::NodeRegistry& registry);
    void clearHistory();

    // Phase 7 export Factory Preset Bank (7.26): persisted in the project under
    // `exportFactoryBank`, edited through the authoring dialog, and baked into
    // `ExportManifest.h` by ManifestCodegen.
    [[nodiscard]] const FactoryPresetBank& exportFactoryBank() const noexcept { return exportFactoryBank_; }
    [[nodiscard]] FactoryPresetBank& exportFactoryBank() noexcept { return exportFactoryBank_; }
    void setExportFactoryBank(FactoryPresetBank bank, bool recordUndo = true);

    // ARA2 timeline document edits (note pitch/formant/drift + transient warp anchors)
    [[nodiscard]] const AraDocumentState& araState() const noexcept { return araState_; }
    [[nodiscard]] AraDocumentState& araState() noexcept { return araState_; }

    // Phase 7 Section P (7.209): custom C++ node sources compiled into Direct Export targets.
    [[nodiscard]] const std::vector<CustomCppNodeSpec>& customCppNodes() const noexcept { return customCppNodes_; }
    void setCustomCppNodes(std::vector<CustomCppNodeSpec> specs, bool recordUndo = true);
    bool addCustomCppNode(CustomCppNodeSpec spec, bool recordUndo = true);
    bool removeCustomCppNode(const std::string& typeIdOrSourcePath, bool recordUndo = true);

    // Factory Preset Bank
    [[nodiscard]] static std::vector<FactoryPresetEntry> factoryPresets();
    bool loadFactoryPreset(const std::string& presetId, const nodes::NodeRegistry& registry);
    void loadDefaultSubtractiveSynth(const nodes::NodeRegistry& registry);

private:
    friend class PatchSerializer;

    void pushUndoSnapshot(std::string description = "Edit Patch");
    void applyParamsToProcessor(const NodeModel& node, core::NodeProcessor& proc) const;
    void compileNestedSubgraphs(double sampleRate, size_t maxSubBlockSize, const nodes::NodeRegistry& registry,
                                const std::vector<ParameterBindingModel>* rootBindings = nullptr,
                                bool useDenseExportSlots = false);
    void retireAllNodeProcessors(NodeModel& nm);

    PatchMetadata meta_{};
    ExportConfig exportConfig_{};
    FactoryPresetBank exportFactoryBank_{};
    AraDocumentState araState_{};
    std::vector<CustomCppNodeSpec> customCppNodes_;
    SceneModel scene_{};
    uint64_t nextId_ = 1;
    uint64_t minNextId_ = 1;
    uint64_t masterOutNodeId_ = 0;

    std::vector<NodeModel> nodes_;
    std::vector<CableModel> cables_;
    std::vector<CableTieModel> cableTies_;
    std::vector<GraphGroupFrame> frames_;
    std::vector<ParameterBindingModel> bindings_;
    std::vector<AssistHistoryItem> assistHistory_;
    std::array<CanvasBookmark, 4> canvasBookmarks_{};
    std::unordered_map<uint64_t, bool> prevCompiledBypass_;
    std::unordered_map<std::string, bool> modulesDrawerFoldState_;
    std::vector<std::unique_ptr<core::NodeProcessor>> pendingRetiredNodes_;
    std::vector<std::unique_ptr<core::RetiredResource>> pendingRetiredResources_;

    struct UndoEntry {
        std::string description;
        nlohmann::json snapshot;
    };
    static constexpr size_t kMaxHistory = 64;
    uint64_t changeRevision_ = 0;
    mutable uint64_t cleanRevision_ = 0;
    std::vector<UndoEntry> undoStack_;
    std::vector<UndoEntry> redoStack_;
};

} // namespace plugit::model
