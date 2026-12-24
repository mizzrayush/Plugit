#pragma once
#include <juce_core/juce_core.h>
#include <array>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace plugit::editor {

struct RecentPatchItem {
    bool isFactory = false;
    std::string idOrPath;
    std::string name;
    std::string category;
    int64_t timestampSec = 0;
};

struct UserNodePreset {
    std::string name;
    std::unordered_map<std::string, float> params;
    bool isFavorite = false;
    bool isDefaultForNode = false;
};

struct LabSeedHistoryEntry {
    uint32_t seed = 0;
    std::string title;
    int mode = 0;
    std::string recipeJson;
    bool isFavorite = false;
};

struct UserLabPreset {
    std::string id;
    std::string name;
    std::string category;
    std::string recipeJson;
};

struct UserNodeTemplate {
    std::string id;
    std::string name;
    std::string typeId;
    std::unordered_map<std::string, float> params;
    uint32_t accentColor = 0;
};

// ADR-013 / Phase 7: shipped Phase 7 features default ON; unbuilt sections
// remain gated OFF behind their opt-in flags until their owning task closes.
struct Phase7FeatureFlags {
    bool factoryPresetBank = true;
    bool recorder = true;
    bool audioPlayer = true;
    bool folderList = true;
    bool mpeOut = true;
    bool renderCli = true;
    bool updateCheck = false;
    bool crashReporter = false;

    [[nodiscard]] bool anyEnabled() const noexcept
    {
        return factoryPresetBank || recorder || audioPlayer || folderList || mpeOut
               || renderCli || updateCheck || crashReporter;
    }

    [[nodiscard]] bool anyUnreleasedEnabled() const noexcept
    {
        return updateCheck || crashReporter;
    }

    bool operator==(const Phase7FeatureFlags&) const = default;
};

class StudioPreferences {
public:
    static constexpr size_t kMaxRecentPatches = 200;
    static constexpr size_t kThemeTokenCount = 22;
    static constexpr size_t kCustomSwatchCount = 14;

    StudioPreferences();

    void load();
    void save() const;
    void resetToDefaults();
    void resetThemeToFactory();

    // Workspace, Startup & Canvas prefs (Settings PDF parity)
    bool skipWelcomeOnStartup = false;
    bool openInPerformDefault = false;
    std::string startWithTemplate{"init_poly_sub"};
    bool middleC4Convention = false; // false: C3 = MIDI 60 (261.63 Hz), true: C4 = MIDI 60
    bool showTooltips = true;
    bool showCableTooltips = true;
    bool snapToGrid = true;
    bool snapNodesToCables = true;
    bool cablesOnTop = false;
    bool highlightSelectedCables = false;
    float fadedCableOpacity = 0.22f;
    float cableTension = 0.0f; // 0 = Bezier curve, 1 = straight
    int cableRoutingMode = 0;  // 0 = Bezier, 1 = Straight, 2 = Orthogonal Bus
    bool scrollbarsOnCanvas = true;
    bool gridLinesMode = false;
    int gridStep = 24;
    bool showMinimap = true;
    bool showGraphStats = true;
    bool showNodeCpu = false;
    bool showNodeLatency = false;
    bool showSplitFrontPanel = true;
    bool showRightInspector = true;
    bool showKeyboardBar = false;
    int splitPanelHeight = 232;
    int explorerWidth = 284;
    int inspectorWidth = 308;
    float uiScale = 1.0f;
    float fontScale = 1.0f;
    bool highContrastMode = false;
    bool reducedMotion = false;
    bool screenReaderAnnouncements = true;
    float textContrast = 1.0f;
    int detachedPanelX = -1;
    int detachedPanelY = -1;
    int detachedPanelW = 920;
    int detachedPanelH = 560;
    bool detachedPanelInspectorOpen = false;

    // Library & Version Control prefs
    bool keepVersionsOnSave = true;
    bool readableProjectFiles = false;
    std::string codeEditorPath;
    std::string customFolderProjects;
    std::string customFolderNodePresets;
    std::string customFolderSubgraphs;
    std::string customFolderModules;
    std::string customFolderFonts;

    // Mouse & Navigation prefs (Settings -> Shortcuts)
    bool panWithAltDrag = false;     // false: Middle-drag, true: Alt+left-drag
    bool mouseWheelZooms = false;    // false: Scroll (Ctrl zooms), true: Zoom (Ctrl scrolls)

    // Layers Palette persisted geometry
    int layersPaletteX = -1;
    int layersPaletteY = -1;
    int layersPaletteW = 248;
    int layersPaletteH = 380;
    int layersRowHeight = 26;

    // Datit & Direct Export defaults
    int datitDebounceMs = 220;
    std::string defaultSdkDir;
    std::string defaultDepsDir;

    // Phase 6A Out-of-Process VST3 Hosting defaults
    std::vector<std::string> vst3SearchFolders;
    int vst3IsolationMode = 0; // 0 = Isolated Per-Plugin, 1 = Shared Worker Pool
    bool vst3AutoRecoverOnCrash = true;

    // Phase 6C The Lab & AI Assist / Style / MCP defaults
    int labMode = 0;
    int labArchitecture = 0;
    int labVoicing = 0;
    int labVoices = 0;
    int labGlide = 0;
    int labSource = 0;
    int labFilterFamily = 0;
    int labModSource = 0;
    int labLayerMode = 0;
    bool labVelocityMod = true;
    bool labKeyTrack = true;
    bool labPerNoteDrift = true;
    bool labAutoPlayClock = false;
    bool labBlendFlavourTags = true;
    std::vector<std::string> labInstrumentFlavourTags;
    std::vector<std::string> labFxTags;
    std::vector<std::string> labExplicitFxStageIds;
    int labInstrumentComplexity = 52;
    int labFxComplexity = 48;
    int labCreativity = 60;
    int labPanelTheme = 0;
    int labPanelSkin = 0;
    int labPanelLayout = 0;
    bool labUseWebViewSkin = false;
    bool labWrapFxInSubgraph = false;
    std::vector<LabSeedHistoryEntry> labSeedHistory;
    std::vector<UserLabPreset> userLabPresets;
    bool assistStyleEnabled = false;
    std::string assistStyleFolder;
    int assistEffortTier = 1; // 0=Quick, 1=Standard, 2=Crafted
    std::string assistByokProvider{"Offline"};
    std::string assistByokEndpoint;
    std::string assistByokModel;
    std::string assistByokApiKey;
    std::string assistEngineMode{"Deterministic"}; // "Deterministic" | "Local" | "Cloud"
    int assistEditScope = 0;                       // 0=CreateNew, 1=ModifyCurrent, 2=UiAndShaderOnly, 3=BackendDspOnly
    std::string assistLocalModelPath;              // Empty -> auto-resolve assets/models/model.gguf
    std::string assistLocalLoraDir;                // Empty -> auto-resolve directory containing model.gguf
    bool assistLocalUseGrammar = true;             // Enforce plugit_json.gbnf RFC 8259 grammar constraint
    bool assistLocalMultiLoraEnabled = true;       // Automatically load/switch specialist lora_<role>.gguf adapters
    std::string assistLocalGpuMode{"Auto"};        // "Auto" | "GPU" | "CPU"
    int assistLocalGpuLayers = 99;                 // Layers to offload to GPU when supported
    int assistLocalThreads = 0;                    // 0 -> auto CPU thread count
    int assistLocalContextSize = 4096;
    int assistLocalMaxTokensOverride = 0;          // 0 -> trained default budgets; >0 overrides local maxGen up to 12288
    bool mcpLiveSyncEnabled = true;

    // Phase 7 feature flags (opt-in defaults: updateCheck & crashReporter stay OFF unless enabled)
    Phase7FeatureFlags phase7{};
    std::string updateCheckUrl;
    std::string crashDumpDir;

    // 22 Appearance Colour Tokens + 14 Custom Swatches
    bool suppressDiskSave = false; // Unit tests can keep mutations in-memory to avoid parallel disk races
    std::array<uint32_t, kThemeTokenCount> themeColors{};
    std::array<uint32_t, kCustomSwatchCount> customSwatches{};
    std::unordered_map<std::string, std::string> customShortcuts;

    // History, Favorites & Per-Node Presets
    std::vector<RecentPatchItem> recentPatches;
    std::unordered_set<std::string> favoriteIds;
    std::unordered_map<std::string, std::vector<UserNodePreset>> nodePresets;
    std::vector<std::string> favoriteNodeTypes;
    std::vector<std::string> recentNodeTypes;
    std::vector<UserNodeTemplate> userNodeTemplates;
    std::unordered_map<std::string, std::vector<std::string>> presetCustomTags;
    std::vector<std::pair<std::string, std::string>> assistSavedPrompts;

    void recordRecentPatch(bool isFactory, const std::string& idOrPath, const std::string& name, const std::string& category);
    void clearRecentPatches();
    [[nodiscard]] bool isFavorite(const std::string& idOrPath) const;
    void toggleFavorite(const std::string& idOrPath);

    void recordRecentNodeType(const std::string& typeId);
    [[nodiscard]] bool isFavoriteNodeType(const std::string& typeId) const;
    void toggleFavoriteNodeType(const std::string& typeId);
    void saveUserNodeTemplate(UserNodeTemplate tmpl);
    bool deleteUserNodeTemplate(const std::string& idOrName);

    void saveNodePreset(const std::string& typeId, const std::string& presetName,
                        std::unordered_map<std::string, float> params, bool setAsDefault = false);
    [[nodiscard]] std::vector<UserNodePreset> presetsForNode(const std::string& typeId) const;
    [[nodiscard]] std::optional<UserNodePreset> defaultPresetForNode(const std::string& typeId) const;
    bool renameNodePreset(const std::string& typeId, const std::string& oldName, const std::string& newName);
    bool deleteNodePreset(const std::string& typeId, const std::string& presetName);
    bool toggleNodePresetFavorite(const std::string& typeId, const std::string& presetName);
    bool setNodePresetAsDefault(const std::string& typeId, const std::string& presetName);
    void rescanDiskNodePresets();

    [[nodiscard]] static juce::File prefsFile();
    [[nodiscard]] static juce::File userPresetsDir();
    [[nodiscard]] static juce::File libraryRootDir();
    [[nodiscard]] static juce::File logsDir();
    [[nodiscard]] static juce::File crashReportsDir();
    [[nodiscard]] juce::File resolvedProjectsDir() const;
    [[nodiscard]] juce::File resolvedNodePresetsDir() const;
    [[nodiscard]] juce::File resolvedSubgraphsDir() const;
    [[nodiscard]] juce::File resolvedModulesDir() const;
    [[nodiscard]] juce::File resolvedFontsDir() const;
    [[nodiscard]] juce::File nodePresetFile(const std::string& typeId, const std::string& presetName) const;
};

} // namespace plugit::editor
