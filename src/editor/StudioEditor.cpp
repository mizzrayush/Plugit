#include "plugit/editor/StudioEditor.h"
#include "plugit/editor/CrashReporter.h"
#include "plugit/editor/StandaloneAudioBridge.h"
#include "plugit/editor/StudioAccessibility.h"
#include "plugit/model/FactoryLibraryInstaller.h"
#include "plugit/model/FactoryModuleLibrary6B.h"
#include "plugit/model/ModulePackager.h"
#include "plugit/model/PatchBundle.h"
#include "plugit/model/PatchVersioning.h"
#include "plugit/nodes/Vst3HostNode.h"
#include "plugit/runtime/LiveSceneRuntime.h"
#include "plugit/runtime/Vst3PluginScanner.h"
#include "plugit/runtime/Vst3WorkerSupervisor.h"
#include <algorithm>
#include <filesystem>

namespace plugit::editor {

class StudioEditor::PeakMeterBar final : public juce::Component {
public:
    explicit PeakMeterBar(runtime::PlugitAudioProcessor& proc) : processor_(proc) {}

    void paint(juce::Graphics& g) override
    {
        const float l = std::clamp(processor_.masterPeakLeft(), 0.0f, 1.0f);
        const float r = std::clamp(processor_.masterPeakRight(), 0.0f, 1.0f);
        auto b = getLocalBounds().toFloat().reduced(2.0f, 4.0f);
        auto top = b.removeFromTop(b.getHeight() * 0.44f);
        b.removeFromTop(2.0f);

        auto drawBar = [&g](juce::Rectangle<float> rect, float level) {
            g.setColour(theme::live(ThemeToken::Background));
            g.fillRoundedRectangle(rect, 2.0f);
            g.setColour(level > 0.9f ? juce::Colour(0xffef4444) : theme::live(ThemeToken::MainAccent));
            g.fillRoundedRectangle(rect.withWidth(rect.getWidth() * level), 2.0f);
        };
        drawBar(top, l);
        drawBar(b, r);
    }

private:
    runtime::PlugitAudioProcessor& processor_;
};

class StudioEditor::MiniKeyboardBar final : public juce::Component {
public:
    explicit MiniKeyboardBar(runtime::PlugitAudioProcessor& proc) : processor_(proc) {}

    void paint(juce::Graphics& g) override
    {
        g.fillAll(theme::live(ThemeToken::Background));
        const int numKeys = 24;
        const float w = static_cast<float>(getWidth()) / static_cast<float>(numKeys);
        for (int i = 0; i < numKeys; ++i) {
            const int note = 48 + i;
            const int pc = note % 12;
            const bool isBlack = (pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10);
            const bool active = (note == activeNote_);
            const auto r = juce::Rectangle<float>(static_cast<float>(i) * w + 1.0f, 2.0f, w - 2.0f, static_cast<float>(getHeight()) - 4.0f);
            g.setColour(active ? theme::live(ThemeToken::MainAccent) : (isBlack ? theme::live(ThemeToken::Hover) : theme::live(ThemeToken::InterfaceText)));
            g.fillRoundedRectangle(r, 3.0f);
        }
    }

    void mouseDown(const juce::MouseEvent& e) override { triggerNoteAt(e.position.x); }
    void mouseDrag(const juce::MouseEvent& e) override { triggerNoteAt(e.position.x); }
    void mouseUp(const juce::MouseEvent&) override
    {
        if (activeNote_ >= 0) {
            processor_.pushEditorMidi(0x80u, static_cast<uint8_t>(activeNote_), 0);
            activeNote_ = -1;
            repaint();
        }
    }

private:
    void triggerNoteAt(float x)
    {
        const int idx = std::clamp(static_cast<int>((x / std::max(1.0f, static_cast<float>(getWidth()))) * 24.0f), 0, 23);
        const int note = 48 + idx;
        if (note != activeNote_) {
            if (activeNote_ >= 0) processor_.pushEditorMidi(0x80u, static_cast<uint8_t>(activeNote_), 0);
            activeNote_ = note;
            processor_.pushEditorMidi(0x90u, static_cast<uint8_t>(activeNote_), 110);
            repaint();
        }
    }

    runtime::PlugitAudioProcessor& processor_;
    int activeNote_ = -1;
};

class StudioEditor::SplitDividerBar final : public juce::Component {
public:
    explicit SplitDividerBar(std::function<void(int deltaY)> onDragDelta, std::function<void()> onDragEnd)
        : onDragDelta_(std::move(onDragDelta))
        , onDragEnd_(std::move(onDragEnd))
    {
        setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(theme::live(ThemeToken::Chrome));
        g.setColour(theme::live(ThemeToken::Borders));
        g.drawHorizontalLine(0, 0.0f, static_cast<float>(getWidth()));
        g.drawHorizontalLine(getHeight() - 1, 0.0f, static_cast<float>(getWidth()));
        g.setColour(theme::live(ThemeToken::Borders).brighter(0.25f));
        const float cx = static_cast<float>(getWidth()) * 0.5f;
        g.fillRoundedRectangle(cx - 18.0f, static_cast<float>(getHeight()) * 0.5f - 1.5f, 36.0f, 3.0f, 1.5f);
    }

    void mouseDown(const juce::MouseEvent& e) override { lastY_ = e.getScreenY(); }
    void mouseDrag(const juce::MouseEvent& e) override
    {
        const int dy = e.getScreenY() - lastY_;
        lastY_ = e.getScreenY();
        if (dy != 0 && onDragDelta_) onDragDelta_(dy);
    }
    void mouseUp(const juce::MouseEvent&) override { if (onDragEnd_) onDragEnd_(); }

private:
    std::function<void(int)> onDragDelta_;
    std::function<void()> onDragEnd_;
    int lastY_ = 0;
};

class StudioEditor::VerticalDividerBar final : public juce::Component {
public:
    VerticalDividerBar(std::function<void(int deltaX)> onDragDelta, std::function<void()> onDragEnd)
        : onDragDelta_(std::move(onDragDelta))
        , onDragEnd_(std::move(onDragEnd))
    {
        setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(theme::live(ThemeToken::Borders));
        g.setColour(theme::live(ThemeToken::MainAccent).withAlpha(0.35f));
        const float cy = static_cast<float>(getHeight()) * 0.5f;
        g.fillRoundedRectangle(static_cast<float>(getWidth()) * 0.5f - 1.0f, cy - 16.0f, 2.0f, 32.0f, 1.0f);
    }

    void mouseDown(const juce::MouseEvent& e) override { lastX_ = e.getScreenX(); }
    void mouseDrag(const juce::MouseEvent& e) override
    {
        const int dx = e.getScreenX() - lastX_;
        lastX_ = e.getScreenX();
        if (dx != 0 && onDragDelta_) onDragDelta_(dx);
    }
    void mouseUp(const juce::MouseEvent&) override { if (onDragEnd_) onDragEnd_(); }

private:
    std::function<void(int)> onDragDelta_;
    std::function<void()> onDragEnd_;
    int lastX_ = 0;
};

class StudioEditor::DockedPanelBar final : public juce::Component {
public:
    DockedPanelBar(runtime::PlugitAudioProcessor& proc, std::function<void()> onEditScene,
                   std::function<void()> onFullPerform, std::function<void()> onRefresh,
                   std::function<void(bool)> onToggleSplitEdit)
        : processor_(proc)
        , onEditScene_(std::move(onEditScene))
        , onFullPerform_(std::move(onFullPerform))
        , onRefresh_(std::move(onRefresh))
        , onToggleSplitEdit_(std::move(onToggleSplitEdit))
    {
        titleLbl_.setText("FRONT PANEL", juce::dontSendNotification);
        titleLbl_.setFont(juce::FontOptions(11.0f, juce::Font::bold));
        titleLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::MainAccent));
        addAndMakeVisible(titleLbl_);

        sizeCombo_.addItem("480 x 300 (Compact)", 1);
        sizeCombo_.addItem("720 x 420 (Medium)", 2);
        sizeCombo_.addItem("920 x 520 (Full Rack)", 3);
        sizeCombo_.setSelectedId(3, juce::dontSendNotification);
        sizeCombo_.onChange = [this]() {
            const int id = sizeCombo_.getSelectedId();
            {
                std::lock_guard<std::mutex> lock(processor_.modelMutex());
                auto& s = processor_.patchDocument().scene();
                if (id == 1) { s.width = 480.0f; s.height = 300.0f; }
                else if (id == 2) { s.width = 720.0f; s.height = 420.0f; }
                else { s.width = 920.0f; s.height = 520.0f; }
            }
            if (onRefresh_) onRefresh_();
        };
        addAndMakeVisible(sizeCombo_);

        editBtn_.onClick = [this]() { if (onEditScene_) onEditScene_(); };
        addAndMakeVisible(editBtn_);

        splitEditToggleBtn_.setClickingTogglesState(true);
        splitEditToggleBtn_.setTooltip("Toggle Docked Front Panel between Perform (Locked) and Edit Layout");
        splitEditToggleBtn_.onClick = [this]() {
            const bool editing = splitEditToggleBtn_.getToggleState();
            splitEditToggleBtn_.setButtonText(editing ? "Edit Layout" : "Perform (Locked)");
            if (onToggleSplitEdit_) onToggleSplitEdit_(editing);
        };
        addAndMakeVisible(splitEditToggleBtn_);

        expandBtn_.onClick = [this]() { if (onFullPerform_) onFullPerform_(); };
        addAndMakeVisible(expandBtn_);
    }

    void setSplitEditMode(bool editing)
    {
        splitEditToggleBtn_.setToggleState(editing, juce::dontSendNotification);
        splitEditToggleBtn_.setButtonText(editing ? "Edit Layout" : "Perform (Locked)");
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(theme::live(ThemeToken::Chrome));
        g.setColour(theme::live(ThemeToken::Borders));
        g.drawHorizontalLine(getHeight() - 1, 0.0f, static_cast<float>(getWidth()));
    }

    void resized() override
    {
        auto b = getLocalBounds().reduced(8, 2);
        titleLbl_.setBounds(b.removeFromLeft(110));
        expandBtn_.setBounds(b.removeFromRight(96));
        b.removeFromRight(4);
        editBtn_.setBounds(b.removeFromRight(86));
        b.removeFromRight(4);
        splitEditToggleBtn_.setBounds(b.removeFromRight(116));
        b.removeFromRight(6);
        sizeCombo_.setBounds(b.removeFromRight(156));
    }

private:
    runtime::PlugitAudioProcessor& processor_;
    std::function<void()> onEditScene_, onFullPerform_, onRefresh_;
    std::function<void(bool)> onToggleSplitEdit_;
    juce::Label titleLbl_;
    juce::ComboBox sizeCombo_;
    juce::TextButton splitEditToggleBtn_{"Perform (Locked)"};
    juce::TextButton editBtn_{"Edit Panel"};
    juce::TextButton expandBtn_{"Full Perform"};
};

StudioEditor::StudioEditor(runtime::PlugitAudioProcessor& processor)
    : AudioProcessorEditor(&processor)
    , processor_(processor)
    , presetBrowser_(processor, &prefs_)
    , nodesDrawer_(processor.registry())
    , canvas_(processor)
    , inspector_(processor, &prefs_)
    , undoDrawer_(processor)
    , sceneEdit_(processor)
    , scenePerform_(processor)
    , datitIde_(processor)
{
    setWantsKeyboardFocus(true);

    addAndMakeVisible(leftRail_);
    addChildComponent(presetBrowser_);
    addChildComponent(nodesDrawer_);
    addAndMakeVisible(canvas_);
    addAndMakeVisible(inspector_);
    addChildComponent(undoDrawer_);
    undoDrawer_.onHistoryJumped = [this]() { refreshFromDocument(); };
    undoDrawer_.onCloseRequested = [this]() { showUndoDrawer_ = false; resized(); };
    busMonitorDrawer_ = std::make_unique<BusMonitorDrawer>(processor_.patchDocument());
    busMonitorDrawer_->setAudioProcessor(&processor_);
    addChildComponent(*busMonitorDrawer_);

    labDrawer_ = std::make_unique<LabDrawerComponent>(processor_, prefs_);
    labDrawer_->getActiveContainerDoc = [this]() -> model::PatchDocument* {
        return canvas_.isInSubgraph() ? &canvas_.activeDocument() : nullptr;
    };
    labDrawer_->getActiveContainerId = [this]() { return canvas_.currentSubgraphNodeId(); };
    labDrawer_->getSelectedNodeId = [this]() { return canvas_.primarySelectedNodeId(); };
    labDrawer_->onPatchGenerated = [this](const model::LabGenerationSummary&) {
        datitIde_.refreshNodeList();
        refreshFromDocument();
    };
    addChildComponent(*labDrawer_);

    assistDrawer_ = std::make_unique<AssistDrawerComponent>(processor_, prefs_);
    assistDrawer_->onPatchMutated = [this]() {
        datitIde_.refreshNodeList();
        refreshFromDocument();
    };
    assistDrawer_->onOpenDiffDialog = [this](const std::string& prompt, const model::AssistExecutionOptions& opts) {
        openAssistDiffDialog(prompt, opts);
    };
    assistDrawer_->onOpenStyleEditor = [this](const std::filesystem::path& folder) {
        openStyleEditorModal(folder);
    };
    addChildComponent(*assistDrawer_);

    {
        const auto modsDir = std::filesystem::path(prefs_.resolvedModulesDir().getFullPathName().toStdString());
        const auto presetsDir = std::filesystem::path(prefs_.resolvedNodePresetsDir().getFullPathName().toStdString());
        (void)model::FactoryLibraryInstaller::installIfNeeded(modsDir, processor_.registry(), nullptr, nullptr, presetsDir);
    }

    modulesDrawer_ = std::make_unique<ModulesDrawerComponent>(processor_, prefs_);
    modulesDrawer_->onInsertFactoryModule = [this](const std::string& specId) {
        if (mode_ != WorkspaceMode::Patch) setWorkspaceMode(WorkspaceMode::Patch);
        const auto center = canvas_.viewportCenterWorld();
        uint64_t nid = 0;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            const auto entry = model::FactoryModuleLibrary6B::buildModuleEntry(specId, processor_.registry());
            nid = model::ModulePackager::instantiatePackagedModule(
                canvas_.activeDocument(), processor_.registry(), entry,
                center.x - 108.0f, center.y - 42.0f, true);
        }
        if (nid != 0) {
            canvas_.selectNodes({nid}, true);
            processor_.recompileGraph();
            datitIde_.refreshNodeList();
            refreshFromDocument();
        }
    };
    modulesDrawer_->onInsertPackagedModule = [this](const std::filesystem::path& filePath, const std::string& moduleId) {
        model::PackagedModuleEntry entry;
        const auto ext = juce::String(filePath.extension().string()).toLowerCase();
        if (ext == ".plugmodpack" || !model::ModulePackager::loadSingleModule(filePath, entry)) {
            model::ModulePackBundle pack;
            if (!model::ModulePackager::loadModulePack(filePath, pack) || pack.modules.empty())
                return;
            bool matched = false;
            for (const auto& m : pack.modules) {
                if (!moduleId.empty() && (m.meta.id == moduleId || m.meta.name == moduleId)) {
                    entry = m;
                    matched = true;
                    break;
                }
            }
            if (!matched)
                entry = pack.modules.front();
        }
        if (mode_ != WorkspaceMode::Patch) setWorkspaceMode(WorkspaceMode::Patch);
        const auto center = canvas_.viewportCenterWorld();
        uint64_t nid = 0;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            nid = model::ModulePackager::instantiatePackagedModule(
                canvas_.activeDocument(), processor_.registry(), entry,
                center.x - 108.0f, center.y - 42.0f, true);
        }
        if (nid != 0) {
            canvas_.selectNodes({nid}, true);
            processor_.recompileGraph();
            refreshFromDocument();
        }
    };
    modulesDrawer_->onImportSubgraph = [this](const std::filesystem::path& filePath) {
        if (mode_ != WorkspaceMode::Patch) setWorkspaceMode(WorkspaceMode::Patch);
        const auto center = canvas_.viewportCenterWorld();
        uint64_t nid = 0;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            nid = canvas_.activeDocument().importSubgraphFromFile(
                filePath.string(), processor_.registry(), center.x - 108.0f, center.y - 42.0f, true);
        }
        if (nid != 0) {
            canvas_.selectNodes({nid}, true);
            processor_.recompileGraph();
            refreshFromDocument();
        }
    };
    modulesDrawer_->onOpenModuleHelp = [this](const std::string& specId) {
        if (const auto* sp = model::FactoryModuleLibrary6B::findSpec(specId)) {
            uint64_t createdOrFound = 0;
            {
                std::lock_guard<std::mutex> lock(processor_.modelMutex());
                for (const auto& n : canvas_.activeDocument().nodes()) {
                    if (n.typeId == sp->primaryNodeTypeId) { createdOrFound = n.id; break; }
                }
            }
            if (createdOrFound != 0) {
                openNodeHelp(createdOrFound);
            } else {
                nodeHelpWin_ = std::make_unique<NodeHelpWindow>(
                    processor_, sp->primaryNodeTypeId,
                    [this](const std::string& tid) { spawnNodeAtCanvasCenter(tid); },
                    [this]() {
                        juce::Component::SafePointer<StudioEditor> safeThis(this);
                        juce::MessageManager::callAsync([safeThis]() {
                            if (safeThis) safeThis->nodeHelpWin_.reset();
                        });
                    });
                nodeHelpWin_->applyScale(std::clamp(prefs_.uiScale, 0.90f, 2.0f));
            }
        }
    };
    modulesDrawer_->onOpenPackager = [this]() { openModulePackDialog(); };
    modulesDrawer_->onDocumentMutated = [this]() { refreshFromDocument(); };
    addChildComponent(*modulesDrawer_);

    addChildComponent(sceneEdit_);
    addAndMakeVisible(scenePerform_);
    addChildComponent(datitIde_);

    splitDivider_ = std::make_unique<SplitDividerBar>(
        [this](int dy) {
            splitPanelHeight_ = std::clamp(splitPanelHeight_ - dy, 120, std::max(160, getHeight() - 220));
            resized();
        },
        [this]() { persistLayoutPreferences(); });
    addAndMakeVisible(*splitDivider_);

    explorerDivider_ = std::make_unique<VerticalDividerBar>(
        [this](int dx) {
            explorerWidth_ = std::clamp(explorerWidth_ + dx, StudioLayoutBudget::kExplorerMinW, StudioLayoutBudget::kExplorerMaxW);
            resized();
        },
        [this]() { persistLayoutPreferences(); });
    addChildComponent(*explorerDivider_);

    inspectorDivider_ = std::make_unique<VerticalDividerBar>(
        [this](int dx) {
            inspectorWidth_ = std::clamp(inspectorWidth_ - dx, StudioLayoutBudget::kInspectorMinW, StudioLayoutBudget::kInspectorMaxW);
            resized();
        },
        [this]() { persistLayoutPreferences(); });
    addChildComponent(*inspectorDivider_);

    canvas_.onExternalPatchFileDropped = [this](const juce::File& file) {
        if (!file.existsAsFile()) return;
        bool ok = false;
        std::string pName;
        const bool isBundle = file.hasFileExtension(".plugitbundle");
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            if (isBundle) {
                const auto extractDir = prefs_.resolvedProjectsDir()
                                            .getChildFile("ImportedBundles")
                                            .getChildFile(file.getFileNameWithoutExtension());
                ok = model::PatchBundle::importBundle(
                    std::filesystem::path(file.getFullPathName().toStdString()),
                    std::filesystem::path(extractDir.getFullPathName().toStdString()),
                    processor_.patchDocument(),
                    processor_.registry()).ok;
            } else {
                ok = processor_.patchDocument().loadFromFile(file.getFullPathName().toStdString(), processor_.registry());
            }
            if (ok) pName = processor_.patchDocument().name();
        }
        if (ok) {
            prefs_.recordRecentPatch(false, file.getFullPathName().toStdString(), pName, isBundle ? "Bundle" : "Dropped");
            canvas_.exitToRoot();
            processor_.recompileGraph();
            datitIde_.refreshNodeList();
            refreshFromDocument();
        }
    };

    dockedPanelBar_ = std::make_unique<DockedPanelBar>(
        processor_,
        [this]() { setWorkspaceMode(WorkspaceMode::SceneEdit); },
        [this]() { setWorkspaceMode(WorkspaceMode::Perform); },
        [this]() { scenePerform_.repaint(); sceneEdit_.repaint(); },
        [this](bool editing) {
            splitPanelEditMode_ = editing;
            if (editing) sceneEdit_.refreshInspector();
            resized();
        });
    addAndMakeVisible(*dockedPanelBar_);

    leftRail_.onDrawerToggled = [this](LeftRailComponent::ToolTab tab) {
        openLeftDrawer(tab);
    };
    leftRail_.onOpenModules = [this]() { openModulePackDialog(); };
    leftRail_.onSwitchPatch = [this]() { setWorkspaceMode(WorkspaceMode::Patch); };
    leftRail_.onSwitchDatit = [this]() { setWorkspaceMode(WorkspaceMode::DatitIde); };
    leftRail_.onSwitchScene = [this]() { setWorkspaceMode(WorkspaceMode::SceneEdit); };
    leftRail_.onSwitchPerform = [this]() { setWorkspaceMode(WorkspaceMode::Perform); };
    leftRail_.onOpenExport = [this]() { openExportDialog(); };
    leftRail_.onOpenSettings = [this]() { showSettingsModal(); };

    nodesDrawer_.setPreferences(&prefs_);
    nodesDrawer_.onSpawnNode = [this](const std::string& typeId) { spawnNodeAtCanvasCenter(typeId); };
    nodesDrawer_.onSpawnNodeTemplate = [this](const std::string& typeId, const std::unordered_map<std::string, float>& params, uint32_t accentColor) {
        if (mode_ != WorkspaceMode::Patch) setWorkspaceMode(WorkspaceMode::Patch);
        const auto center = canvas_.viewportCenterWorld();
        uint64_t id = 0;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            auto& doc = canvas_.activeDocument();
            id = doc.addNode(processor_.registry(), typeId, center.x - 98.0f, center.y - 48.0f, true);
            if (auto* n = doc.findNode(id)) {
                n->customAccentColor = accentColor;
                for (const auto& [pk, pv] : params)
                    doc.setNodeParam(id, pk, pv, false);
            }
        }
        if (id != 0) {
            prefs_.recordRecentNodeType(typeId);
            processor_.recompileGraph();
            refreshFromDocument();
        }
    };
    nodesDrawer_.onOpenNodeHelp = [this](const std::string& typeId) {
        nodeHelpWin_.reset();
        juce::Component::SafePointer<StudioEditor> safeThis(this);
        nodeHelpWin_ = std::make_unique<NodeHelpWindow>(
            processor_, typeId.empty() ? std::string("osc.basic") : typeId,
            [safeThis](const std::string& chosenType) {
                if (safeThis) safeThis->spawnNodeAtCanvasCenter(chosenType);
            },
            [safeThis]() {
                if (safeThis) juce::MessageManager::callAsync([safeThis]() { if (safeThis) safeThis->nodeHelpWin_.reset(); });
            });
        nodeHelpWin_->applyScale(std::clamp(prefs_.uiScale, 0.90f, 2.0f));
    };
    nodesDrawer_.onSpawnVst3Plugin = [this](const core::host::ScannedVst3Plugin& pl) {
        if (mode_ != WorkspaceMode::Patch) setWorkspaceMode(WorkspaceMode::Patch);
        const auto center = canvas_.viewportCenterWorld();
        uint64_t id = 0;
        nodes::Vst3HostNode* vh = nullptr;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            auto& doc = canvas_.activeDocument();
            id = doc.addNode(processor_.registry(), "host.vst3", center.x - 98.0f, center.y - 48.0f, true);
            if (auto* n = doc.findNode(id)) {
                n->label = pl.name.empty() ? "VST3 Host" : pl.name;
                vh = dynamic_cast<nodes::Vst3HostNode*>(n->processor.get());
                if (vh) vh->applyCatalogMetadata(pl);
            }
        }
        if (id != 0 && vh != nullptr) {
            if (auto* sup = processor_.vst3Supervisor()) {
                (void)sup->attachAndLoadNode(id, vh, pl.filePath, processor_.currentSampleRateHz(), 64);
            }
            processor_.recompileGraph();
            refreshFromDocument();
        }
    };
    if (auto* sc = processor_.vst3Scanner()) {
        nodesDrawer_.setVst3Catalog(sc->catalogSnapshot().plugins);
        juce::Component::SafePointer<StudioEditor> safeEd(this);
        sc->onCatalogUpdated = [safeEd]() {
            juce::MessageManager::callAsync([safeEd]() {
                if (!safeEd) return;
                if (auto* scanner = safeEd->processor_.vst3Scanner()) {
                    safeEd->nodesDrawer_.setVst3Catalog(scanner->catalogSnapshot().plugins);
                }
            });
        };
    }
    nodesDrawer_.onSpawnNodeWithTopology = [this](const std::string& typeId, bool stereo) {
        if (mode_ != WorkspaceMode::Patch) setWorkspaceMode(WorkspaceMode::Patch);
        const auto center = canvas_.viewportCenterWorld();
        uint64_t id = 0;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            auto& doc = canvas_.activeDocument();
            id = doc.addNode(processor_.registry(), typeId, center.x - 98.0f, center.y - 48.0f, true);
            if (id != 0) {
                if (const auto defPreset = prefs_.defaultPresetForNode(typeId)) {
                    for (const auto& [pk, pv] : defPreset->params)
                        doc.setNodeParam(id, pk, pv, false);
                }
                doc.setNodeParam(id, "stereo", stereo ? 1.0f : 0.0f, false);
                doc.setNodeParam(id, "channels", stereo ? 2.0f : 1.0f, false);
            }
        }
        if (id != 0) { processor_.recompileGraph(); refreshFromDocument(); }
    };

    canvas_.onRequestPalette = [this](juce::Point<float> worldPos, juce::Point<int> screenPos) {
        pendingCableLink_.active = false;
        showPaletteAt(worldPos, getLocalPoint(nullptr, screenPos));
    };
    canvas_.onCableDroppedEmpty = [this](uint64_t nid, uint32_t portIdx, bool fromOut, core::SignalType sig, juce::Point<float> worldPos, juce::Point<int> screenPos) {
        pendingCableLink_ = {true, nid, portIdx, fromOut, sig};
        showPaletteAt(worldPos, getLocalPoint(nullptr, screenPos));
    };
    canvas_.onGraphChanged = [this]() {
        updateStatusLabel();
        inspector_.inspectNode(canvas_.primarySelectedNodeId());
        if (modulesDrawer_) modulesDrawer_->syncMorphSelectionWithCanvasNode(canvas_.primarySelectedNodeId());
        if (showUndoDrawer_) undoDrawer_.refreshHistory();
    };
    canvas_.onSelectionChanged = [this]() {
        const auto selIds = canvas_.selectedNodeIdsVector();
        inspector_.inspectNodes(selIds);
        if (assistDrawer_) assistDrawer_->setSelectedNodeIds(selIds);
        if (modulesDrawer_) modulesDrawer_->syncMorphSelectionWithCanvasNode(canvas_.primarySelectedNodeId());
    };
    canvas_.onSubgraphChanged = [this]() {
        updateStatusLabel();
        inspector_.inspectNode(canvas_.primarySelectedNodeId());
        resized();
    };
    canvas_.onToggleFrontPanelRequested = [this]() {
        showSplitFrontPanel_ = !showSplitFrontPanel_;
        persistLayoutPreferences();
        canvas_.syncDockState(showSplitFrontPanel_, showRightInspector_);
        resized();
    };
    canvas_.onToggleInspectorRequested = [this]() {
        showRightInspector_ = !showRightInspector_;
        persistLayoutPreferences();
        canvas_.syncDockState(showSplitFrontPanel_, showRightInspector_);
        resized();
    };
    canvas_.onCanvasPrefsChanged = [this]() { persistLayoutPreferences(); };
    canvas_.onRequestSwapNode = [this](uint64_t oldId) {
        showPaletteAt(canvas_.viewportCenterWorld(), {getWidth() / 2 - 140, 64}, oldId);
    };
    canvas_.onRequestNodeHelp = [this](uint64_t nid) { openNodeHelp(nid); };
    canvas_.onOpenVst3Editor = [this](uint64_t nid) { openVst3HostWindow(nid); };
    canvas_.onSelectVst3Plugin = [this](uint64_t nid) {
        showPaletteAt(canvas_.viewportCenterWorld(), {getWidth() / 2 - 140, 64}, nid);
        if (palette_)
            palette_->setSourceMode(NodePaletteComponent::SourceMode::Vst3);
    };
    canvas_.onOpenDatitIdeForNode = [this](uint64_t nid) {
        setWorkspaceMode(WorkspaceMode::DatitIde);
        datitIde_.focusNode(nid);
    };
    canvas_.onReloadVst3Worker = [this](uint64_t nid) {
        if (auto* sup = processor_.vst3Supervisor()) {
            nodes::Vst3HostNode* vh = nullptr;
            {
                std::lock_guard<std::mutex> lock(processor_.modelMutex());
                if (auto* n = canvas_.activeDocument().findNode(nid))
                    vh = dynamic_cast<nodes::Vst3HostNode*>(n->processor.get());
            }
            if (vh) {
                (void)sup->reloadNode(nid, vh, processor_.currentSampleRateHz(), 64);
                processor_.recompileGraph();
                refreshFromDocument();
            }
        }
    };
    canvas_.onShowWidgetInFrontPanel = [this](uint64_t wid) {
        setWorkspaceMode(WorkspaceMode::SceneEdit);
        sceneEdit_.highlightWidgetPulse(wid);
    };
    canvas_.onRequestPinScenePreview = [this](uint64_t sceneNodeId) {
        if (pinnedPreviewWin_) {
            pinnedPreviewWin_->setSceneNodeId(sceneNodeId);
            pinnedPreviewWin_->toFront(true);
            return;
        }
        juce::Component::SafePointer<StudioEditor> safeThis(this);
        pinnedPreviewWin_ = std::make_unique<PinnedScenePreviewWindow>(processor_, sceneNodeId, [safeThis]() {
            if (safeThis) {
                juce::MessageManager::callAsync([safeThis]() {
                    if (safeThis) safeThis->pinnedPreviewWin_.reset();
                });
            }
        });
        pinnedPreviewWin_->applyScale(std::clamp(prefs_.uiScale, 0.90f, 2.0f));
    };
    canvas_.onAddNodeToFrontPanel = [this](uint64_t nodeId) {
        uint64_t createdWid = 0;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            auto& rootDoc = processor_.patchDocument();
            const auto* nm = canvas_.activeDocument().findNode(nodeId);
            if (!nm) nm = rootDoc.findNodeRecursive(nodeId);
            if (nm) {
                model::SceneWidgetModel w;
                w.label = nm->label;
                w.accentColor = rootDoc.scene().accentColor;
                w.x = 42.0f + static_cast<float>((rootDoc.scene().widgets.size() % 6) * 44);
                w.y = 74.0f + static_cast<float>((rootDoc.scene().widgets.size() % 3) * 42);
                const std::string& tid = nm->typeId;
                if (tid == "ui.rack") {
                    w.kind = model::SceneWidgetKind::RackCanvas; w.w = 280.0f; w.h = 168.0f;
                    w.scopeNodeId = nm->id;
                } else if (tid.rfind("analysis.", 0) == 0 || tid == "scene.scope") {
                    w.kind = model::SceneWidgetKind::ScopeDisplay; w.w = 240.0f; w.h = 128.0f;
                    w.scopeNodeId = nm->id;
                } else if (tid == "ui.keyboard" || tid == "midi.keyboard") {
                    w.kind = model::SceneWidgetKind::Keyboard; w.w = 560.0f; w.h = 80.0f;
                    w.binding.targetNodeId = nm->id;
                } else {
                    w.kind = model::SceneWidgetKind::RotaryKnob; w.w = 96.0f; w.h = 112.0f;
                    w.binding.targetNodeId = nm->id;
                    if (nm->processor) {
                        const auto& params = nm->processor->getParameters();
                        if (!params.empty()) {
                            const auto& p = params.front();
                            w.binding.targetParamName = p.id;
                            w.binding.exposedParamId = p.id;
                            w.binding.minValue = p.minValue;
                            w.binding.maxValue = p.maxValue;
                            w.binding.defaultValue = p.defaultValue;
                            w.binding.skew = p.skew;
                            w.binding.unit = p.unit;
                        }
                    }
                }
                createdWid = rootDoc.addSceneWidget(std::move(w), true);
            }
        }
        if (createdWid != 0) {
            showSplitFrontPanel_ = true;
            processor_.recompileGraph();
            sceneEdit_.highlightWidgetPulse(createdWid);
            refreshFromDocument();
        }
    };
    canvas_.onShowNodeInInspector = [this](uint64_t nodeId) {
        showRightInspector_ = true;
        inspector_.inspectNode(nodeId);
        resized();
    };
    inspector_.onSaveNodeTemplateRequested = [this](uint64_t nodeId) {
        std::string typeId, defaultName;
        std::unordered_map<std::string, float> params;
        uint32_t accent = 0;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            if (const auto* n = processor_.patchDocument().findNodeRecursive(nodeId)) {
                typeId = n->typeId;
                defaultName = n->label + " Template";
                params = n->params;
                accent = n->customAccentColor;
            }
        }
        if (typeId.empty()) return;
        juce::Component::SafePointer<StudioEditor> safeThis(this);
        auto* aw = new juce::AlertWindow("Save Node Template", "Template name for " + juce::String(typeId) + ":", juce::MessageBoxIconType::NoIcon, this);
        aw->addTextEditor("name", defaultName, "Template:");
        aw->addButton("Save", 1, juce::KeyPress(juce::KeyPress::returnKey));
        aw->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
        aw->enterModalState(true, juce::ModalCallbackFunction::create([safeThis, aw, typeId, params, accent](int btn) {
            std::unique_ptr<juce::AlertWindow> holder(aw);
            if (!safeThis || btn != 1) return;
            const auto tName = aw->getTextEditorContents("name").trim().toStdString();
            if (tName.empty()) return;
            UserNodeTemplate tmpl;
            tmpl.name = tName;
            tmpl.typeId = typeId;
            tmpl.params = params;
            tmpl.accentColor = accent;
            safeThis->prefs_.saveUserNodeTemplate(std::move(tmpl));
            safeThis->nodesDrawer_.setPreferences(&safeThis->prefs_);
        }), false);
    };
    canvas_.onSaveNodePresetRequested = [this](uint64_t nodeId) {
        std::string typeId, defaultName;
        std::unordered_map<std::string, float> params;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            if (const auto* n = canvas_.activeDocument().findNode(nodeId)) {
                typeId = n->typeId;
                defaultName = n->label + " Preset";
                params = n->params;
            }
        }
        if (typeId.empty()) return;
        juce::Component::SafePointer<StudioEditor> safeThis(this);
        auto* aw = new juce::AlertWindow("Save Node Preset", "Preset name for " + juce::String(typeId) + ":", juce::MessageBoxIconType::NoIcon, this);
        aw->addTextEditor("name", defaultName, "Preset:");
        aw->addButton("Save", 1, juce::KeyPress(juce::KeyPress::returnKey));
        aw->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
        aw->enterModalState(true, juce::ModalCallbackFunction::create([safeThis, aw, typeId, params, nodeId](int btn) {
            std::unique_ptr<juce::AlertWindow> holder(aw);
            if (!safeThis || btn != 1) return;
            const auto pName = aw->getTextEditorContents("name").trim().toStdString();
            if (pName.empty()) return;
            safeThis->prefs_.saveNodePreset(typeId, pName, params, false);
            safeThis->inspector_.inspectNode(nodeId);
        }), false);
    };
    canvas_.onSetNodeDefaultPresetRequested = [this](uint64_t nodeId) {
        std::string typeId;
        std::unordered_map<std::string, float> params;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            if (const auto* n = canvas_.activeDocument().findNode(nodeId)) {
                typeId = n->typeId;
                params = n->params;
            }
        }
        if (!typeId.empty()) {
            prefs_.saveNodePreset(typeId, "Default", std::move(params), true);
            inspector_.inspectNode(nodeId);
            updateStatusLabel();
        }
    };

    scenePerform_.onRequestExitPerform = [this]() { setWorkspaceMode(WorkspaceMode::Patch); };
    scenePerform_.onRequestPopoutAnalyzer = [this]() {
        if (popoutScopeWindow_) {
            popoutScopeWindow_->toFront(true);
            return;
        }
        class LiveScopeView final : public juce::Component, private juce::Timer {
        public:
            explicit LiveScopeView(runtime::PlugitAudioProcessor& p) : proc_(p) { startTimerHz(30); }
            ~LiveScopeView() override { stopTimer(); }
            void timerCallback() override
            {
                proc_.readVisualTelemetry(frame_);
                repaint();
            }
            void paint(juce::Graphics& g) override
            {
                g.fillAll(juce::Colour(0xff0b121cu));
                auto b = getLocalBounds().reduced(12);
                auto meters = b.removeFromRight(64);
                b.removeFromRight(10);

                // Waveform grid + trace
                g.setColour(juce::Colour(0xff182230u));
                g.fillRoundedRectangle(b.toFloat(), 6.0f);
                g.setColour(juce::Colour(0xff263447u));
                g.drawRoundedRectangle(b.toFloat(), 6.0f, 1.0f);
                g.drawHorizontalLine(b.getCentreY(), static_cast<float>(b.getX()), static_cast<float>(b.getRight()));

                juce::Path p;
                const auto& wf = frame_.waveformSamples;
                for (size_t i = 0; i < wf.size(); ++i) {
                    const float tx = static_cast<float>(i) / static_cast<float>(wf.size() - 1);
                    const float px = static_cast<float>(b.getX() + 4) + tx * static_cast<float>(b.getWidth() - 8);
                    const float py = static_cast<float>(b.getCentreY()) - std::clamp(wf[i], -1.0f, 1.0f) * static_cast<float>(b.getHeight() * 0.42f);
                    if (i == 0) p.startNewSubPath(px, py);
                    else p.lineTo(px, py);
                }
                g.setColour(juce::Colour(0xff38bdf8u));
                g.strokePath(p, juce::PathStrokeType(1.8f));

                // L/R peak + RMS bars
                auto drawBar = [&](juce::Rectangle<int> r, float pk, float rms, const char* lbl) {
                    g.setColour(juce::Colour(0xff182230u));
                    g.fillRoundedRectangle(r.toFloat(), 4.0f);
                    const int ph = static_cast<int>(std::clamp(pk, 0.0f, 1.0f) * static_cast<float>(r.getHeight() - 18));
                    const int rh = static_cast<int>(std::clamp(rms, 0.0f, 1.0f) * static_cast<float>(r.getHeight() - 18));
                    g.setColour(juce::Colour(0xff22d3eeu).withAlpha(0.45f));
                    g.fillRect(r.getX() + 3, r.getBottom() - 16 - ph, r.getWidth() - 6, ph);
                    g.setColour(pk > 0.98f ? juce::Colour(0xfff87171u) : juce::Colour(0xff34d399u));
                    g.fillRect(r.getX() + 3, r.getBottom() - 16 - rh, r.getWidth() - 6, rh);
                    g.setColour(juce::Colours::white.withAlpha(0.7f));
                    g.setFont(10.0f);
                    g.drawText(lbl, r.getX(), r.getBottom() - 14, r.getWidth(), 13, juce::Justification::centred);
                };
                const int bw = (meters.getWidth() - 6) / 2;
                drawBar(meters.removeFromLeft(bw), frame_.peakL, frame_.rmsL, "L");
                meters.removeFromLeft(6);
                drawBar(meters, frame_.peakR, frame_.rmsR, "R");
            }
        private:
            runtime::PlugitAudioProcessor& proc_;
            core::VisualTelemetryFrame frame_{};
        };
        class ScopeWin final : public juce::DocumentWindow {
        public:
            ScopeWin(runtime::PlugitAudioProcessor& p, std::function<void()> onClose)
                : juce::DocumentWindow("Plugit Live Scope & Telemetry", juce::Colour(0xff0b121cu),
                                       juce::DocumentWindow::closeButton | juce::DocumentWindow::minimiseButton)
                , onClose_(std::move(onClose))
            {
                setUsingNativeTitleBar(true);
                setResizable(true, false);
                setContentOwned(new LiveScopeView(p), true);
                centreWithSize(520, 260);
                setVisible(true);
            }
            void closeButtonPressed() override { if (onClose_) onClose_(); }
        private:
            std::function<void()> onClose_;
        };
        juce::Component::SafePointer<StudioEditor> safeEd(this);
        popoutScopeWindow_ = std::make_unique<ScopeWin>(processor_, [safeEd]() {
            juce::MessageManager::callAsync([safeEd]() {
                if (safeEd) safeEd->popoutScopeWindow_.reset();
            });
        });
    };
    sceneEdit_.onSelectionChanged = [this](std::vector<uint64_t> wids) {
        if (assistDrawer_) assistDrawer_->setSelectedWidgetIds(std::move(wids));
    };
    sceneEdit_.onShowNodeInGraph = [this](uint64_t nid) {
        setWorkspaceMode(WorkspaceMode::Patch);
        canvas_.selectNodes({nid}, true);
    };
    sceneEdit_.onRequestDetachPanel = [this]() {
        if (detachedPanelWin_) {
            detachedPanelWin_->toFront(true);
            return;
        }
        juce::Component::SafePointer<StudioEditor> safeThis(this);
        detachedPanelWin_ = std::make_unique<DetachedPanelWindow>(processor_, prefs_, [safeThis]() {
            if (safeThis) {
                juce::MessageManager::callAsync([safeThis]() {
                    if (safeThis) safeThis->detachedPanelWin_.reset();
                });
            }
        });
        detachedPanelWin_->applyScaleAndMotion(std::clamp(prefs_.uiScale, 0.90f, 2.0f), prefs_.reducedMotion);
    };

    inspector_.onMutated = [this]() {
        updateStatusLabel();
        canvas_.repaint();
        scenePerform_.repaint();
    };
    inspector_.onOpenVst3Editor = [this](uint64_t nid) { openVst3HostWindow(nid); };
    inspector_.onShowPanelPopoutRequested = [this](uint64_t nid) { openContainerShowPanel(nid); };
    inspector_.onCloseRequested = [this]() {
        showRightInspector_ = false;
        persistLayoutPreferences();
        canvas_.syncDockState(showSplitFrontPanel_, showRightInspector_);
        resized();
    };

    sceneEdit_.onSceneChanged = [this]() { updateStatusLabel(); scenePerform_.repaint(); };
    sceneEdit_.setUserLooksDirectory(std::filesystem::path(
        StudioPreferences::prefsFile().getParentDirectory().getChildFile("Looks").getFullPathName().toStdString()));
    presetBrowser_.onPresetLoaded = [this]() {
        canvas_.exitToRoot();
        datitIde_.refreshNodeList();
        refreshFromDocument();
        scenePerform_.notifyPatchReloaded();
    };
    datitIde_.onPatchMutated = [this]() {
        canvas_.exitToRoot();
        refreshFromDocument();
    };

    auto styleBtn = [this](juce::TextButton& b) {
        b.setColour(juce::TextButton::buttonColourId, theme::live(ThemeToken::NodeBody));
        b.setColour(juce::TextButton::textColourOffId, theme::live(ThemeToken::InterfaceText));
        addAndMakeVisible(b);
    };
    brandBtn_.setColour(juce::TextButton::buttonColourId, theme::live(ThemeToken::Chrome));
    brandBtn_.setColour(juce::TextButton::textColourOffId, theme::live(ThemeToken::MainAccent));
    brandBtn_.onClick = [this]() { showWelcomeModal(); };
    addAndMakeVisible(brandBtn_);

    styleBtn(fileMenuBtn_); styleBtn(editMenuBtn_); styleBtn(viewMenuBtn_);
    styleBtn(patchTabBtn_); styleBtn(sceneEditTabBtn_); styleBtn(performTabBtn_); styleBtn(datitTabBtn_);
    styleBtn(addNodeBtn_); styleBtn(undoBtn_); styleBtn(redoBtn_); styleBtn(subUpBtn_);
    subUpBtn_.setVisible(false);

    exportBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff0f5132));
    exportBtn_.setColour(juce::TextButton::textColourOffId, juce::Colours::white);
    addAndMakeVisible(exportBtn_);

    styleBtn(learnBtn_);
    learnBtn_.setTooltip("Open 74 Interactive Plugit Curriculum Lessons");
    learnBtn_.onClick = [this]() { openLearnTutorials(); };

    styleBtn(transportBtn_);
    transportBtn_.setTooltip("Play / Stop Sequencers & Clocks in Standalone Studio");
    transportBtn_.onClick = [this]() {
        const bool nextPlay = !processor_.standalonePlaying();
        processor_.setStandalonePlaying(nextPlay);
        transportBtn_.setButtonText(nextPlay ? "Stop" : "Play");
        transportBtn_.setColour(juce::TextButton::buttonColourId,
            nextPlay ? juce::Colour(0xff0284c7) : theme::live(ThemeToken::NodeBody));
    };

    audioEngineBtn_.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff0f5132));
    audioEngineBtn_.setColour(juce::TextButton::textColourOffId, juce::Colours::white);
    audioEngineBtn_.setTooltip("Start / Pause Live Audio DSP Engine (mutes mic/line input & stops FX feedback loops)");
    audioEngineBtn_.onClick = [this]() {
        const bool nextEnabled = !processor_.audioProcessingEnabled();
        processor_.setAudioProcessingEnabled(nextEnabled);
        audioEngineBtn_.setButtonText(nextEnabled ? "Audio On" : "Audio Off");
        audioEngineBtn_.setColour(juce::TextButton::buttonColourId,
            nextEnabled ? juce::Colour(0xff0f5132) : juce::Colour(0xff991b1b));
    };
    addAndMakeVisible(audioEngineBtn_);

    fileMenuBtn_.onClick = [this]() { showFileMenu(); };
    editMenuBtn_.onClick = [this]() { showEditMenu(); };
    viewMenuBtn_.onClick = [this]() { showViewMenu(); };
    patchTabBtn_.onClick = [this]() { setWorkspaceMode(WorkspaceMode::Patch); };
    sceneEditTabBtn_.onClick = [this]() { setWorkspaceMode(WorkspaceMode::SceneEdit); };
    performTabBtn_.onClick = [this]() { setWorkspaceMode(WorkspaceMode::Perform); };
    datitTabBtn_.onClick = [this]() { setWorkspaceMode(WorkspaceMode::DatitIde); };

    addNodeBtn_.onClick = [this]() { showPaletteAt(canvas_.viewportCenterWorld(), {120, 48}); };
    exportBtn_.onClick = [this]() { openExportDialog(); };
    subUpBtn_.onClick = [this]() { canvas_.stepUpSubgraph(); };

    undoBtn_.onClick = [this]() {
        bool ok = false;
        { std::lock_guard<std::mutex> lock(processor_.modelMutex()); ok = processor_.patchDocument().undo(processor_.registry()); }
        if (ok) { processor_.recompileGraph(); refreshFromDocument(); }
    };
    redoBtn_.onClick = [this]() {
        bool ok = false;
        { std::lock_guard<std::mutex> lock(processor_.modelMutex()); ok = processor_.patchDocument().redo(processor_.registry()); }
        if (ok) { processor_.recompileGraph(); refreshFromDocument(); }
    };

    titleLabel_.setJustificationType(juce::Justification::centred);
    titleLabel_.setFont(juce::FontOptions(13.0f, juce::Font::bold));
    titleLabel_.setColour(juce::Label::textColourId, juce::Colours::white);
    titleLabel_.setEditable(false, true, false);
    titleLabel_.setTooltip("Double-click to rename project");
    titleLabel_.onTextChange = [this]() {
        auto clean = titleLabel_.getText().trim();
        if (clean.endsWith(" *"))
            clean = clean.dropLastCharacters(2).trim();
        if (clean.isEmpty()) {
            updateStatusLabel();
            return;
        }
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            auto& doc = processor_.patchDocument();
            if (clean.toStdString() != doc.name()) {
                doc.commitHistoryCheckpoint("Rename Project");
                doc.setName(clean.toStdString());
            }
        }
        updateStatusLabel();
    };
    addAndMakeVisible(titleLabel_);

    breadcrumbLabel_.setColour(juce::Label::textColourId, theme::live(ThemeToken::WireAudio));
    addChildComponent(breadcrumbLabel_);

    masterVolLbl_.setFont(10.5f);
    masterVolLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    masterVolLbl_.setJustificationType(juce::Justification::centredRight);
    addAndMakeVisible(masterVolLbl_);

    masterVolSlider_.setRange(0.0, 1.5, 0.01);
    masterVolSlider_.setValue(processor_.masterVolume(), juce::dontSendNotification);
    masterVolSlider_.setSliderStyle(juce::Slider::LinearHorizontal);
    masterVolSlider_.setTextBoxStyle(juce::Slider::NoTextBox, true, 0, 0);
    masterVolSlider_.setTooltip("Master Output Volume (0%..150%)");
    masterVolSlider_.onValueChange = [this]() {
        processor_.setMasterVolume(static_cast<float>(masterVolSlider_.getValue()));
    };
    addAndMakeVisible(masterVolSlider_);

    meterBar_ = std::make_unique<PeakMeterBar>(processor_);
    addAndMakeVisible(*meterBar_);

    headerOverflowBtn_.setTooltip("More header actions");
    headerOverflowBtn_.onClick = [this]() {
        juce::PopupMenu m;
        m.addItem(1, "Undo (Ctrl+Z)");
        m.addItem(2, "Redo (Ctrl+Y)");
        m.addItem(3, "Add Node (+ Node)");
        m.addItem(4, "Learn Tutorials...");
        m.addItem(5, "Direct Export...");
        juce::Component::SafePointer<StudioEditor> safeThis(this);
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&headerOverflowBtn_), [safeThis](int r) {
            if (!safeThis) return;
            if (r == 1) safeThis->undoBtn_.triggerClick();
            else if (r == 2) safeThis->redoBtn_.triggerClick();
            else if (r == 3) safeThis->addNodeBtn_.triggerClick();
            else if (r == 4) safeThis->learnBtn_.triggerClick();
            else if (r == 5) safeThis->exportBtn_.triggerClick();
        });
    };
    addChildComponent(headerOverflowBtn_);

    keyboardBar_ = std::make_unique<MiniKeyboardBar>(processor_);
    addChildComponent(*keyboardBar_);

    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        juce::Component::SafePointer<StudioEditor> safeThis(this);
        processor_.onPatchReloaded = [safeThis]() { if (safeThis != nullptr) safeThis->refreshFromDocument(); };
    }

    setLookAndFeel(&lookAndFeel_);
    applyPreferences();
    if (prefs_.skipWelcomeOnStartup && !prefs_.startWithTemplate.empty()) {
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            if (prefs_.startWithTemplate == "blank") {
                processor_.patchDocument().clear(false);
                processor_.patchDocument().clearAssistHistory();
                processor_.patchDocument().setName("New Plugit Project");
                processor_.patchDocument().addNode(processor_.registry(), "core.audio_out", 620.0f, 180.0f, false);
            } else {
                processor_.patchDocument().loadFactoryPreset(prefs_.startWithTemplate, processor_.registry());
            }
        }
        processor_.recompileGraph();
    }
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        savedDocRevision_ = processor_.patchDocument().changeRevision();
    }
    setWorkspaceMode(prefs_.openInPerformDefault ? WorkspaceMode::Perform : WorkspaceMode::Patch);
    updateStatusLabel();
    startTimerHz(60);

    setResizable(true, true);
    setResizeLimits(StudioLayoutBudget::kWindowMinW, StudioLayoutBudget::kWindowMinH, 3840, 2160);
    setSize(1360, 820);

    if (prefs_.phase7.crashReporter) {
        const auto dumpDir = prefs_.crashDumpDir.empty()
            ? std::filesystem::path(StudioPreferences::crashReportsDir().getFullPathName().toStdString())
            : std::filesystem::path(prefs_.crashDumpDir);
        const auto pending = CrashReporter::listPendingCrashDumps(dumpDir);
        if (!pending.empty()) {
            const std::string notice = "Found " + std::to_string(pending.size())
                + " local crash minidump(s) (never uploaded): " + dumpDir.string();
            pendingCrashDumpNotice_ = notice;
            titleLabel_.setTooltip(juce::String::fromUTF8(notice.c_str()));
            CrashReporter::markCrashDumpsSeen(dumpDir);
            juce::Component::SafePointer<StudioEditor> safeThis(this);
            juce::MessageManager::callAsync([safeThis, dumpDir, notice]() {
                if (!safeThis || !safeThis->isShowing())
                    return;
                juce::AlertWindow::showOkCancelBox(
                    juce::AlertWindow::WarningIcon,
                    "Plugit Local Crash Report",
                    juce::String::fromUTF8(notice.c_str()),
                    "Open Crash Reports Folder",
                    "Dismiss",
                    safeThis.getComponent(),
                    juce::ModalCallbackFunction::create([dumpDir](int res) {
                        if (res == 1)
                            juce::File(juce::String::fromUTF8(dumpDir.string().c_str())).revealToUser();
                    }));
            });
        }
    }

    if (!prefs_.skipWelcomeOnStartup)
        showWelcomeModal();

    if (juce::JUCEApplicationBase::isStandaloneApp()) {
        juce::Component::SafePointer<StudioEditor> safeThis(this);
        StandaloneAudioBridge::setCloseConfirmHandler([safeThis](std::function<void()> proceedToClose) {
            if (!safeThis) {
                if (proceedToClose) proceedToClose();
                return;
            }
            safeThis->confirmDiscardChangesThen(std::move(proceedToClose));
        });
        juce::MessageManager::callAsync([safeThis]() {
            if (safeThis == nullptr)
                return;
            if (auto* tlw = dynamic_cast<juce::ResizableWindow*>(safeThis->getTopLevelComponent())) {
                if (!tlw->isFullScreen())
                    tlw->setFullScreen(true);
            }
        });
    }
}

StudioEditor::~StudioEditor()
{
    if (juce::JUCEApplicationBase::isStandaloneApp())
        StandaloneAudioBridge::setCloseConfirmHandler(nullptr);
    stopTimer();
    closeSettingsModal();
    closeWelcomeModal();
    closeExportDialog();
    closeModulePackDialog();
    closeLearnTutorials();
    closeGraphDoctor();
    closeAssistDiffDialog();
    closeStyleEditorModal();
    retiredOverlays_.clear();
    hideFindBar();
    detachedPanelWin_.reset();
    pinnedPreviewWin_.reset();
    popoutScopeWindow_.reset();
    nodeHelpWin_.reset();
    vst3Windows_.clear();
    // Close any modeless child DialogWindows so none can outlive processor_.
    for (int i = juce::TopLevelWindow::getNumTopLevelWindows() - 1; i >= 0; --i) {
        if (auto* dw = dynamic_cast<juce::DialogWindow*>(juce::TopLevelWindow::getTopLevelWindow(i))) {
            const auto name = dw->getName();
            if (name.startsWith("MELODYA - ARA2")
                || name.startsWith("PBR Material")
                || name.startsWith("Scene GLSL")
                || name.startsWith("Scene Shader")
                || name.startsWith("Scene Script")
                || name.startsWith("Game World"))
            {
                dw->exitModalState(0);
                delete dw;
            }
        }
    }
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        processor_.onPatchReloaded = nullptr;
    }
    setLookAndFeel(nullptr);
}

void StudioEditor::parentHierarchyChanged()
{
    juce::AudioProcessorEditor::parentHierarchyChanged();
    configureTopLevelWindowButtons();
}

void StudioEditor::configureTopLevelWindowButtons()
{
    if (auto* dw = dynamic_cast<juce::DocumentWindow*>(getTopLevelComponent())) {
        dw->setTitleBarButtonsRequired(juce::DocumentWindow::allButtons, false);
        dw->setResizable(true, true);
        windowButtonsConfigured_ = true;
    }
}

void StudioEditor::lookAndFeelChanged()
{
    auto styleBtn = [](juce::TextButton& b) {
        b.setColour(juce::TextButton::buttonColourId, theme::live(ThemeToken::NodeBody));
        b.setColour(juce::TextButton::textColourOffId, theme::live(ThemeToken::InterfaceText));
    };
    brandBtn_.setColour(juce::TextButton::buttonColourId, theme::live(ThemeToken::Chrome));
    brandBtn_.setColour(juce::TextButton::textColourOffId, theme::live(ThemeToken::MainAccent));
    styleBtn(fileMenuBtn_); styleBtn(editMenuBtn_); styleBtn(viewMenuBtn_);
    styleBtn(addNodeBtn_); styleBtn(undoBtn_); styleBtn(redoBtn_); styleBtn(subUpBtn_);
    titleLabel_.setColour(juce::Label::textColourId, theme::live(ThemeToken::InterfaceText));
    breadcrumbLabel_.setColour(juce::Label::textColourId, theme::live(ThemeToken::WireAudio));
    masterVolLbl_.setColour(juce::Label::textColourId, theme::live(ThemeToken::SecondaryText));
    setWorkspaceMode(mode_);
}

void StudioEditor::applyPreferences()
{
    StudioTheme::instance().apply(prefs_.themeColors, prefs_.textContrast);
    StudioTheme::instance().setFontScale(prefs_.fontScale);
    StudioTheme::instance().setHighContrast(prefs_.highContrastMode);
    lookAndFeel_.syncFromTheme();
    shortcuts_.loadOverrides(prefs_.customShortcuts);
    sendLookAndFeelChange();

    scenePerform_.setReducedMotion(prefs_.reducedMotion);
    if (prefs_.phase7.crashReporter) {
        const auto dumpDir = prefs_.crashDumpDir.empty()
            ? std::filesystem::path(StudioPreferences::crashReportsDir().getFullPathName().toStdString())
            : std::filesystem::path(prefs_.crashDumpDir);
        (void)CrashReporter::install(dumpDir);
    } else {
        CrashReporter::uninstall();
    }

    if (prefs_.showTooltips) {
        if (!tooltipWindow_)
            tooltipWindow_ = std::make_unique<juce::TooltipWindow>(nullptr, 500);
    } else {
        tooltipWindow_.reset();
    }

    showSplitFrontPanel_ = prefs_.showSplitFrontPanel;
    showRightInspector_ = prefs_.showRightInspector;
    showKeyboardBar_ = prefs_.showKeyboardBar;
    splitPanelHeight_ = prefs_.splitPanelHeight;
    explorerWidth_ = std::clamp(prefs_.explorerWidth, StudioLayoutBudget::kExplorerMinW, StudioLayoutBudget::kExplorerMaxW);
    inspectorWidth_ = std::clamp(prefs_.inspectorWidth, StudioLayoutBudget::kInspectorMinW, StudioLayoutBudget::kInspectorMaxW);

    canvas_.setSnapEnabled(prefs_.snapToGrid);
    canvas_.setGridLinesMode(prefs_.gridLinesMode);
    canvas_.setGridStep(static_cast<float>(prefs_.gridStep));
    canvas_.setSnapNodesToCables(prefs_.snapNodesToCables);
    canvas_.setPanWithAltDrag(prefs_.panWithAltDrag);
    canvas_.setMouseWheelZooms(prefs_.mouseWheelZooms);
    canvas_.setCablesOnTop(prefs_.cablesOnTop);
    canvas_.setHighlightSelectedCables(prefs_.highlightSelectedCables);
    canvas_.setFadedCableOpacity(prefs_.fadedCableOpacity);
    canvas_.setCableTension(prefs_.cableTension);
    canvas_.setCableRoutingMode(prefs_.cableRoutingMode);
    canvas_.setShowNodeCpu(prefs_.showNodeCpu);
    canvas_.setShowNodeLatency(prefs_.showNodeLatency);
    canvas_.setShowCableTooltips(prefs_.showCableTooltips);
    canvas_.setShowMinimap(prefs_.showMinimap);
    canvas_.setShowGraphStats(prefs_.showGraphStats);
    canvas_.syncDockState(showSplitFrontPanel_, showRightInspector_);
    if (auto* sc = processor_.vst3Scanner()) {
        if (!prefs_.vst3SearchFolders.empty())
            sc->setSearchFolders(prefs_.vst3SearchFolders);
        nodesDrawer_.setVst3Catalog(sc->catalogSnapshot().plugins);
    }
    if (auto* sup = processor_.vst3Supervisor()) {
        sup->setAutoRecoverOnCrash(prefs_.vst3AutoRecoverOnCrash);
        sup->setDefaultIsolationMode(prefs_.vst3IsolationMode == 1
                                         ? core::host::WorkerIsolationMode::SharedWorkerPool
                                         : core::host::WorkerIsolationMode::IsolatedPerPlugin);
    }
    const float clampedScale = std::clamp(prefs_.uiScale, 0.90f, 2.0f);
    setScaleFactor(clampedScale);
    if (detachedPanelWin_)
        detachedPanelWin_->applyScaleAndMotion(clampedScale, prefs_.reducedMotion);
    if (pinnedPreviewWin_)
        pinnedPreviewWin_->applyScale(clampedScale);
    if (nodeHelpWin_)
        nodeHelpWin_->applyScale(clampedScale);
    for (auto& [nid, vwin] : vst3Windows_) {
        (void)nid;
        if (vwin)
            vwin->applyScale(clampedScale);
    }
    resized();
    repaint();
}

void StudioEditor::persistLayoutPreferences()
{
    prefs_.showSplitFrontPanel = showSplitFrontPanel_;
    prefs_.showRightInspector = showRightInspector_;
    prefs_.showKeyboardBar = showKeyboardBar_;
    prefs_.splitPanelHeight = splitPanelHeight_;
    prefs_.explorerWidth = explorerWidth_;
    prefs_.inspectorWidth = inspectorWidth_;
    prefs_.snapToGrid = canvas_.snapEnabled();
    prefs_.gridLinesMode = canvas_.gridLinesMode();
    prefs_.gridStep = static_cast<int>(canvas_.gridStep());
    prefs_.showMinimap = canvas_.showMinimap();
    prefs_.showGraphStats = canvas_.showGraphStats();
    prefs_.cableRoutingMode = canvas_.cableRoutingMode();
    prefs_.save();
}

void StudioEditor::setWorkspaceMode(WorkspaceMode mode)
{
    mode_ = mode;
    hidePalette();
    leftRail_.setActiveWorkspace(static_cast<int>(mode));

    auto styleTab = [](juce::TextButton& b, bool active) {
        b.setColour(juce::TextButton::buttonColourId,
                    active ? theme::live(ThemeToken::MainAccent).withAlpha(0.22f).overlaidWith(theme::live(ThemeToken::NodeBody))
                           : theme::live(ThemeToken::NodeBody));
        b.setColour(juce::TextButton::textColourOffId,
                    active ? theme::live(ThemeToken::MainAccent) : theme::live(ThemeToken::SecondaryText));
    };
    styleTab(patchTabBtn_, mode == WorkspaceMode::Patch);
    styleTab(sceneEditTabBtn_, mode == WorkspaceMode::SceneEdit);
    styleTab(performTabBtn_, mode == WorkspaceMode::Perform);
    styleTab(datitTabBtn_, mode == WorkspaceMode::DatitIde);

    addNodeBtn_.setVisible(mode == WorkspaceMode::Patch);
    scenePerform_.setUtilityBarEnabled(mode == WorkspaceMode::Perform);
    if (mode == WorkspaceMode::Patch) canvas_.syncInlineNodeComponents();
    if (mode == WorkspaceMode::SceneEdit) sceneEdit_.refreshInspector();
    if (mode == WorkspaceMode::DatitIde) datitIde_.refreshNodeList();
    patchTabBtn_.repaint();
    sceneEditTabBtn_.repaint();
    performTabBtn_.repaint();
    datitTabBtn_.repaint();
    leftRail_.repaint();
    resized();
    if (mode == WorkspaceMode::Perform && scenePerform_.isShowing())
        scenePerform_.grabKeyboardFocus();
}

void StudioEditor::retireOverlay(std::unique_ptr<juce::Component> dead)
{
    if (!dead) return;
    dead->setVisible(false);
    removeChildComponent(dead.get());
    retiredOverlays_.push_back(std::move(dead));
    resized();
    juce::Component::SafePointer<StudioEditor> safeThis(this);
    juce::MessageManager::callAsync([safeThis]() {
        if (safeThis)
            safeThis->retiredOverlays_.clear();
    });
}

void StudioEditor::timerCallback()
{
    if (!retiredOverlays_.empty())
        retiredOverlays_.clear();
    if (!windowButtonsConfigured_)
        configureTopLevelWindowButtons();

    ++animationTickCounter_;
    if (meterBar_ && (animationTickCounter_ % 3) == 0) meterBar_->repaint();
    {
        const bool stPlay = processor_.standalonePlaying();
        const bool lvPlay = processor_.livePlaying();
        const juce::String wantTxt = stPlay ? "Stop" : (lvPlay ? "Live" : "Play");
        if (transportBtn_.getButtonText() != wantTxt) {
            transportBtn_.setButtonText(wantTxt);
            transportBtn_.setColour(juce::TextButton::buttonColourId,
                stPlay ? juce::Colour(0xff059669)
                       : (lvPlay ? juce::Colour(0xff0284c7) : theme::live(ThemeToken::NodeBody)));
        }
        const bool audOn = processor_.audioProcessingEnabled();
        const juce::String wantAudTxt = audOn ? "Audio On" : "Audio Off";
        if (audioEngineBtn_.getButtonText() != wantAudTxt) {
            audioEngineBtn_.setButtonText(wantAudTxt);
            audioEngineBtn_.setColour(juce::TextButton::buttonColourId,
                audOn ? juce::Colour(0xff0f5132) : juce::Colour(0xff991b1b));
        }
    }
    if (mode_ == WorkspaceMode::Patch) {
        const bool animDirty = canvas_.tickAnimations(1.0f / 60.0f);
        const bool slowTick = (animationTickCounter_ % 2) == 0;
        if (slowTick && !pinnedPreviewWin_) {
            bool hasSceneNode = false;
            {
                std::lock_guard<std::mutex> lock(processor_.modelMutex());
                for (const auto& n : processor_.patchDocument().nodes()) {
                    if (n.typeId == "scene.root" || n.typeId == "scene3d.view"
                        || n.typeId == "scene2d.world" || n.typeId == "scene3d.world")
                    {
                        hasSceneNode = true;
                        break;
                    }
                }
            }
            if (hasSceneNode) {
                core::VisualTelemetryFrame tele{};
                processor_.readVisualTelemetry(tele);
                processor_.liveSceneRuntime().setPausedWhenHidden(false);
                processor_.liveSceneRuntime().tickAndRender(processor_, tele, 360, 220, 1.0f / 30.0f);
            }
        }
        if (animDirty || (animationTickCounter_ % 3) == 0)
            canvas_.repaint();
    }
    if (prefs_.mcpLiveSyncEnabled && (animationTickCounter_ % 30) == 0)
        pollMcpLiveInbox();
}

void StudioEditor::openLeftDrawer(LeftRailComponent::ToolTab tab)
{
    leftDrawer_ = tab;
    leftRail_.setActiveDrawer(tab);
    presetBrowser_.setVisible(tab == LeftRailComponent::ToolTab::Files);
    nodesDrawer_.setVisible(tab == LeftRailComponent::ToolTab::Nodes);
    if (modulesDrawer_) modulesDrawer_->setVisible(tab == LeftRailComponent::ToolTab::Modules);
    if (labDrawer_) labDrawer_->setVisible(tab == LeftRailComponent::ToolTab::Lab);
    if (assistDrawer_) assistDrawer_->setVisible(tab == LeftRailComponent::ToolTab::Assist);

    if (tab == LeftRailComponent::ToolTab::Nodes)
        nodesDrawer_.focusSearch();
    else if (tab == LeftRailComponent::ToolTab::Modules && modulesDrawer_) {
        modulesDrawer_->refreshCatalog(true);
        modulesDrawer_->syncMorphSelectionWithCanvasNode(canvas_.primarySelectedNodeId());
    }
    else if (tab == LeftRailComponent::ToolTab::Lab && labDrawer_)
        labDrawer_->refreshDestinationCaption(
            canvas_.isInSubgraph() ? &canvas_.activeDocument() : nullptr,
            canvas_.currentSubgraphNodeId(),
            canvas_.primarySelectedNodeId());
    else if (tab == LeftRailComponent::ToolTab::Assist && assistDrawer_)
        assistDrawer_->reloadActiveStyleProfile();

    const char* tabName = "Drawer Closed";
    switch (tab) {
    case LeftRailComponent::ToolTab::Files:   tabName = "Files & Presets Drawer Opened"; break;
    case LeftRailComponent::ToolTab::Nodes:   tabName = "Nodes Explorer Drawer Opened"; break;
    case LeftRailComponent::ToolTab::Modules: tabName = "Modules & Packs Drawer Opened"; break;
    case LeftRailComponent::ToolTab::Lab:     tabName = "The Lab Drawer Opened"; break;
    case LeftRailComponent::ToolTab::Assist:  tabName = "AI Assist Drawer Opened"; break;
    case LeftRailComponent::ToolTab::None:    break;
    }
    StudioAccessibility::announce(*this, tabName, prefs_.screenReaderAnnouncements);
    resized();
}

void StudioEditor::pollMcpLiveInbox()
{
    const auto inboxFile = StudioPreferences::prefsFile()
                               .getParentDirectory()
                               .getChildFile("mcp_inbox")
                               .getChildFile("pending_patch.json");
    if (!inboxFile.existsAsFile())
        return;
    const auto raw = inboxFile.loadFileAsString().toStdString();
    inboxFile.deleteFile();
    try {
        const auto env = nlohmann::json::parse(raw);
        if (!env.contains("patch") || !env["patch"].is_object())
            return;
        const std::string undoLabel = env.value("undoLabel", "MCP Live Sync");

        // Stage & validate cleanly BEFORE locking live audio model or mutating Undo stack!
        model::PatchDocument staged;
        std::string loadErr;
        if (!staged.fromJson(env["patch"], processor_.registry(), &loadErr))
            return;
        const auto rep = model::PatchValidator::inspectOnly(staged, processor_.registry());
        if (rep.errorCount > 0)
            return;

        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            processor_.patchDocument().commitHistoryCheckpoint(undoLabel);
            processor_.patchDocument().fromJson(staged.toJson(), processor_.registry());
        }
        canvas_.exitToRoot();
        processor_.recompileGraph();
        datitIde_.refreshNodeList();
        refreshFromDocument();
    } catch (...) {}
}

void StudioEditor::spawnNodeAtCanvasCenter(const std::string& typeId)
{
    if (mode_ != WorkspaceMode::Patch) setWorkspaceMode(WorkspaceMode::Patch);
    const auto center = canvas_.viewportCenterWorld();
    uint64_t id = 0;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = canvas_.activeDocument();
        id = doc.addNode(processor_.registry(), typeId, center.x - 98.0f, center.y - 48.0f, true);
        if (id != 0) {
            if (const auto defPreset = prefs_.defaultPresetForNode(typeId)) {
                for (const auto& [pk, pv] : defPreset->params)
                    doc.setNodeParam(id, pk, pv, false);
            }
        }
    }
    if (id != 0) { prefs_.recordRecentNodeType(typeId); processor_.recompileGraph(); refreshFromDocument(); }
}

void StudioEditor::openPatchDialog()
{
    confirmDiscardChangesThen([this]() {
        fileChooser_ = std::make_unique<juce::FileChooser>(
            "Open Plugit Patch or Bundle",
            juce::File::getSpecialLocation(juce::File::userDocumentsDirectory),
            "*.plugit;*.plugitbundle");
        juce::Component::SafePointer<StudioEditor> safeThis(this);
        fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [safeThis](const juce::FileChooser& fc) {
            if (safeThis == nullptr) return;
            const auto file = fc.getResult();
            if (!file.existsAsFile()) return;
            bool ok = false;
            std::string pName;
            const bool isBundle = file.hasFileExtension(".plugitbundle");
            {
                std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                if (isBundle) {
                    const auto extractDir = safeThis->prefs_.resolvedProjectsDir()
                                                .getChildFile("ImportedBundles")
                                                .getChildFile(file.getFileNameWithoutExtension());
                    const auto imp = model::PatchBundle::importBundle(
                        std::filesystem::path(file.getFullPathName().toStdString()),
                        std::filesystem::path(extractDir.getFullPathName().toStdString()),
                        safeThis->processor_.patchDocument(),
                        safeThis->processor_.registry());
                    ok = imp.ok;
                } else {
                    ok = safeThis->processor_.patchDocument().loadFromFile(file.getFullPathName().toStdString(), safeThis->processor_.registry());
                }
                if (ok) {
                    pName = safeThis->processor_.patchDocument().name();
                    safeThis->savedDocRevision_ = safeThis->processor_.patchDocument().changeRevision();
                }
            }
            if (ok) {
                safeThis->currentPatchFile_ = isBundle ? juce::File{} : file;
                safeThis->prefs_.recordRecentPatch(false, file.getFullPathName().toStdString(), pName, isBundle ? "Bundle" : "File");
                safeThis->canvas_.exitToRoot();
                safeThis->processor_.recompileGraph();
                safeThis->refreshFromDocument();
                safeThis->scenePerform_.notifyPatchReloaded();
            }
        });
    });
}

bool StudioEditor::isDocumentDirty() const noexcept
{
    return processor_.patchDocument().changeRevision() != savedDocRevision_;
}

void StudioEditor::confirmDiscardChangesThen(std::function<void()> action)
{
    if (!action) return;
    if (!isDocumentDirty() || !isShowing() || getPeer() == nullptr) {
        action();
        return;
    }
    if (discardConfirmOpen_)
        return;
    discardConfirmOpen_ = true;
    juce::Component::SafePointer<StudioEditor> safeThis(this);
    juce::AlertWindow::showYesNoCancelBox(
        juce::MessageBoxIconType::QuestionIcon,
        "Unsaved Changes",
        "Current project has unsaved changes. Save before continuing?",
        "Save", "Don't Save", "Cancel", this,
        juce::ModalCallbackFunction::create([safeThis, act = std::move(action)](int res) mutable {
            if (!safeThis) return;
            if (res == 1) {
                safeThis->savePatchInPlace([safeThis, act = std::move(act)]() mutable {
                    if (safeThis && !safeThis->isDocumentDirty() && act)
                        act();
                });
            } else if (res == 2) {
                safeThis->discardConfirmOpen_ = false;
                act();
            } else {
                safeThis->discardConfirmOpen_ = false;
            }
        }));
}

void StudioEditor::createNewProject()
{
    confirmDiscardChangesThen([this]() {
        {
            std::lock_guard<std::mutex> lk(processor_.modelMutex());
            if (prefs_.startWithTemplate == "blank") {
                processor_.patchDocument().clear(false);
                processor_.patchDocument().clearAssistHistory();
                processor_.patchDocument().setName("New Plugit Project");
                processor_.patchDocument().addNode(processor_.registry(), "core.audio_out", 620.0f, 180.0f, false);
            } else {
                const auto& tmpl = prefs_.startWithTemplate.empty() ? std::string("init_poly_sub") : prefs_.startWithTemplate;
                processor_.patchDocument().loadFactoryPreset(tmpl, processor_.registry());
            }
            savedDocRevision_ = processor_.patchDocument().changeRevision();
        }
        currentPatchFile_ = {};
        canvas_.exitToRoot();
        processor_.recompileGraph();
        refreshFromDocument();
        scenePerform_.notifyPatchReloaded();
    });
}

void StudioEditor::savePatchInPlace(std::function<void()> onSaved)
{
    if (currentPatchFile_ == juce::File{} || currentPatchFile_.isDirectory()) {
        savePatchDialog(std::move(onSaved));
        return;
    }
    std::string pName;
    bool ok = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        pName = currentPatchFile_.getFileNameWithoutExtension().toStdString();
        processor_.patchDocument().setName(pName);
        ok = processor_.patchDocument().saveToFile(currentPatchFile_.getFullPathName().toStdString());
        if (ok) {
            savedDocRevision_ = processor_.patchDocument().changeRevision();
            if (prefs_.keepVersionsOnSave) {
                model::PatchVersioning::saveVersionSnapshot(
                    std::filesystem::path(StudioPreferences::libraryRootDir().getFullPathName().toStdString()),
                    processor_.patchDocument(), "", prefs_.readableProjectFiles);
            }
        }
    }
    if (ok) {
        const auto folderPath = std::filesystem::path(currentPatchFile_.getParentDirectory().getFullPathName().toStdString());
        if (model::PatchVersioning::isGitRepo(folderPath))
            model::PatchVersioning::commitGitSnapshot(folderPath, pName + ": saved");
        prefs_.recordRecentPatch(false, currentPatchFile_.getFullPathName().toStdString(), pName, "Saved");
        presetBrowser_.refreshUserPresets();
        updateStatusLabel();
        discardConfirmOpen_ = false;
        if (onSaved)
            onSaved();
    } else {
        discardConfirmOpen_ = false;
    }
}

void StudioEditor::savePatchDialog(std::function<void()> onSaved)
{
    const auto initialTarget = (currentPatchFile_ != juce::File{})
        ? currentPatchFile_
        : juce::File::getSpecialLocation(juce::File::userDocumentsDirectory);
    fileChooser_ = std::make_unique<juce::FileChooser>("Save Plugit Patch", initialTarget, "*.plugit");
    juce::Component::SafePointer<StudioEditor> safeThis(this);
    fileChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles, [safeThis, cb = std::move(onSaved)](const juce::FileChooser& fc) mutable {
        if (safeThis == nullptr) return;
        auto file = fc.getResult();
        if (file == juce::File{}) {
            safeThis->discardConfirmOpen_ = false;
            return;
        }
        if (!file.hasFileExtension(".plugit")) file = file.withFileExtension(".plugit");
        std::string pName;
        bool ok = false;
        {
            std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
            pName = file.getFileNameWithoutExtension().toStdString();
            safeThis->processor_.patchDocument().setName(pName);
            ok = safeThis->processor_.patchDocument().saveToFile(file.getFullPathName().toStdString());
            if (ok) {
                safeThis->savedDocRevision_ = safeThis->processor_.patchDocument().changeRevision();
                if (safeThis->prefs_.keepVersionsOnSave) {
                    model::PatchVersioning::saveVersionSnapshot(
                        std::filesystem::path(StudioPreferences::libraryRootDir().getFullPathName().toStdString()),
                        safeThis->processor_.patchDocument(), "", safeThis->prefs_.readableProjectFiles);
                }
            }
        }
        if (ok) {
            safeThis->currentPatchFile_ = file;
            const auto folderPath = std::filesystem::path(file.getParentDirectory().getFullPathName().toStdString());
            if (model::PatchVersioning::isGitRepo(folderPath))
                model::PatchVersioning::commitGitSnapshot(folderPath, pName + ": saved");
            safeThis->prefs_.recordRecentPatch(false, file.getFullPathName().toStdString(), pName, "Saved");
            safeThis->presetBrowser_.refreshUserPresets();
            safeThis->updateStatusLabel();
            safeThis->discardConfirmOpen_ = false;
            if (cb)
                cb();
        } else {
            safeThis->discardConfirmOpen_ = false;
        }
    });
}

void StudioEditor::exportBundleDialog()
{
    fileChooser_ = std::make_unique<juce::FileChooser>("Collect All & Export Bundle", juce::File::getSpecialLocation(juce::File::userDocumentsDirectory), "*.plugitbundle");
    juce::Component::SafePointer<StudioEditor> safeThis(this);
    fileChooser_->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles, [safeThis](const juce::FileChooser& fc) {
        if (!safeThis) return;
        auto file = fc.getResult();
        if (file == juce::File{}) return;
        if (!file.hasFileExtension(".plugitbundle")) file = file.withFileExtension(".plugitbundle");
        model::BundleExportResult res;
        {
            std::lock_guard<std::mutex> lk(safeThis->processor_.modelMutex());
            res = model::PatchBundle::exportBundle(safeThis->processor_.patchDocument(),
                                                   std::filesystem::path(file.getFullPathName().toStdString()));
        }
        if (res.ok)
            juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::InfoIcon, "Bundle Exported",
                "Bundled " + juce::String(static_cast<int>(res.assetsBundled)) + " asset(s) to " + file.getFileName());
    });
}

void StudioEditor::importSubgraphDialog()
{
    fileChooser_ = std::make_unique<juce::FileChooser>("Import Subgraph (.plugsubgraph)", juce::File::getSpecialLocation(juce::File::userDocumentsDirectory), "*.plugsubgraph");
    juce::Component::SafePointer<StudioEditor> safeThis(this);
    fileChooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [safeThis](const juce::FileChooser& fc) {
        if (!safeThis) return;
        const auto file = fc.getResult();
        if (!file.existsAsFile()) return;
        const auto ctr = safeThis->canvas_.viewportCenterWorld();
        uint64_t nid = 0;
        {
            std::lock_guard<std::mutex> lk(safeThis->processor_.modelMutex());
            nid = safeThis->canvas_.activeDocument().importSubgraphFromFile(
                file.getFullPathName().toStdString(), safeThis->processor_.registry(),
                ctr.x - 107.0f, ctr.y - 40.0f, true);
        }
        if (nid != 0) {
            safeThis->processor_.recompileGraph();
            safeThis->refreshFromDocument();
        }
    });
}

void StudioEditor::cycleFactoryPreset(int delta)
{
    const auto presets = model::PatchDocument::factoryPresets();
    if (presets.empty()) return;
    const int n = static_cast<int>(presets.size());
    activeFactoryPresetIdx_ = ((activeFactoryPresetIdx_ + delta) % n + n) % n;
    {
        std::lock_guard<std::mutex> lk(processor_.modelMutex());
        processor_.patchDocument().loadFactoryPreset(presets[static_cast<size_t>(activeFactoryPresetIdx_)].id, processor_.registry());
        savedDocRevision_ = processor_.patchDocument().changeRevision();
    }
    currentPatchFile_ = {};
    canvas_.exitToRoot();
    processor_.recompileGraph();
    refreshFromDocument();
    scenePerform_.notifyPatchReloaded();
}

void StudioEditor::showPaletteAt(juce::Point<float> worldPos, juce::Point<int> localPos, uint64_t swapTargetNodeId)
{
    if (mode_ != WorkspaceMode::Patch) return;
    hidePalette();
    pendingSpawnWorld_ = worldPos;
    palette_ = std::make_unique<NodePaletteComponent>(processor_.registry());
    if (pendingCableLink_.active) {
        palette_->setCompatiblePortFilter(pendingCableLink_.signalType, pendingCableLink_.fromOutput);
    }
    if (auto* sc = processor_.vst3Scanner()) {
        palette_->setVst3Catalog(sc->catalogSnapshot().plugins);
    }
    {
        std::vector<NodePaletteComponent::PaletteModuleEntry> mods;
        for (const auto& sp : model::FactoryModuleLibrary6B::allSpecs()) {
            std::string joinedTags;
            for (const auto& t : sp.tags) { joinedTags += t; joinedTags.push_back(' '); }
            mods.push_back({sp.id, sp.name, sp.category, {}, true, std::move(joinedTags)});
        }
        std::error_code ec;
        const auto modsDir = std::filesystem::path(prefs_.resolvedModulesDir().getFullPathName().toStdString());
        if (std::filesystem::exists(modsDir, ec)) {
            auto it = std::filesystem::recursive_directory_iterator(
                modsDir, std::filesystem::directory_options::skip_permission_denied, ec);
            for (; !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
                std::error_code fEc;
                if (!it->is_regular_file(fEc)) continue;
                const auto ext = it->path().extension().string();
                if (ext == ".plugmod" || ext == ".plugsubgraph") {
                    mods.push_back({
                        it->path().stem().string(),
                        it->path().stem().string(),
                        ext == ".plugsubgraph" ? "Subgraph" : "User Module",
                        it->path().string(),
                        false
                    });
                }
            }
        }
        palette_->setModuleCatalog(std::move(mods));
    }
    palette_->onModuleChosen = [this](const NodePaletteComponent::PaletteModuleEntry& mod) {
        uint64_t nid = 0;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            auto& doc = canvas_.activeDocument();
            if (mod.isFactory) {
                const auto entry = model::FactoryModuleLibrary6B::buildModuleEntry(mod.id, processor_.registry());
                nid = model::ModulePackager::instantiatePackagedModule(
                    doc, processor_.registry(), entry, pendingSpawnWorld_.x, pendingSpawnWorld_.y, true);
            } else if (!mod.filePath.empty()) {
                model::PackagedModuleEntry entry;
                if (model::ModulePackager::loadSingleModule(std::filesystem::path(mod.filePath), entry)) {
                    nid = model::ModulePackager::instantiatePackagedModule(
                        doc, processor_.registry(), entry, pendingSpawnWorld_.x, pendingSpawnWorld_.y, true);
                }
            }
        }
        hidePalette();
        if (nid != 0) { processor_.recompileGraph(); refreshFromDocument(); }
    };
    palette_->onVst3PluginChosen = [this, swapTargetNodeId](const core::host::ScannedVst3Plugin& pl) {
        uint64_t nid = 0;
        nodes::Vst3HostNode* vh = nullptr;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            if (swapTargetNodeId != 0) {
                if (canvas_.activeDocument().swapNodePreserveCables(swapTargetNodeId, processor_.registry(), "host.vst3", true))
                    nid = swapTargetNodeId;
            } else {
                nid = canvas_.activeDocument().addNode(processor_.registry(), "host.vst3", pendingSpawnWorld_.x, pendingSpawnWorld_.y, true);
            }
            if (auto* n = canvas_.activeDocument().findNode(nid)) {
                n->label = pl.name.empty() ? "VST3 Host" : pl.name;
                vh = dynamic_cast<nodes::Vst3HostNode*>(n->processor.get());
                if (vh) vh->applyCatalogMetadata(pl);
            }
        }
        hidePalette();
        if (nid != 0 && vh != nullptr) {
            if (auto* sup = processor_.vst3Supervisor()) {
                (void)sup->attachAndLoadNode(nid, vh, pl.filePath, processor_.currentSampleRateHz(), 64);
            }
            processor_.recompileGraph();
            refreshFromDocument();
        }
    };
    palette_->onNodeChosen = [this, swapTargetNodeId](const std::string& typeId) {
        const auto linkReq = pendingCableLink_;
        pendingCableLink_.active = false;
        bool changed = false;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            auto& doc = canvas_.activeDocument();
            if (swapTargetNodeId != 0)
                changed = doc.swapNodePreserveCables(swapTargetNodeId, processor_.registry(), typeId, true);
            else {
                const uint64_t spawnedId = doc.addNode(processor_.registry(), typeId, pendingSpawnWorld_.x, pendingSpawnWorld_.y, true);
                changed = (spawnedId != 0);
                if (spawnedId != 0) {
                    if (const auto defPreset = prefs_.defaultPresetForNode(typeId)) {
                        for (const auto& [pk, pv] : defPreset->params)
                            doc.setNodeParam(spawnedId, pk, pv, false);
                    }
                    if (linkReq.active && linkReq.nodeId != 0) {
                        if (const auto* spawnedNode = doc.findNode(spawnedId); spawnedNode && spawnedNode->processor) {
                            uint32_t matchIdx = 0;
                            for (const auto& p : spawnedNode->processor->getPorts()) {
                                if (p.isOutput == linkReq.fromOutput) continue;
                                if (p.type == linkReq.signalType || core::areSignalTypesCompatible(linkReq.signalType, p.type)) {
                                    if (linkReq.fromOutput)
                                        (void)doc.addCable(linkReq.signalType, linkReq.nodeId, linkReq.portIndex, spawnedId, matchIdx, false);
                                    else
                                        (void)doc.addCable(linkReq.signalType, spawnedId, matchIdx, linkReq.nodeId, linkReq.portIndex, false);
                                    break;
                                }
                                ++matchIdx;
                            }
                        }
                    }
                }
            }
        }
        hidePalette();
        if (changed) { processor_.recompileGraph(); refreshFromDocument(); }
    };
    palette_->onDismiss = [this]() { pendingCableLink_.active = false; hidePalette(); };
    addAndMakeVisible(*palette_);
    const int pw = 340, ph = 400;
    palette_->setBounds(std::clamp(localPos.x, 8, std::max(8, getWidth() - pw - 8)),
                        std::clamp(localPos.y, 44, std::max(44, getHeight() - ph - 44)), pw, ph);
    palette_->focusSearch();
}

void StudioEditor::hidePalette()
{
    pendingCableLink_.active = false;
    if (palette_) { removeChildComponent(palette_.get()); palette_.reset(); }
}

void StudioEditor::showFindBar()
{
    hideFindBar();
    findOverlay_ = std::make_unique<CanvasFloatingFindBar>(processor_.patchDocument());
    findOverlay_->onJumpToHit = [this](const model::PatchSearchHit& hit) {
        if (mode_ != WorkspaceMode::Patch) setWorkspaceMode(WorkspaceMode::Patch);
        canvas_.navigateToSearchHit(hit);
        hideFindBar();
    };
    findOverlay_->onClose = [this]() { hideFindBar(); };
    addAndMakeVisible(*findOverlay_);
    findOverlay_->setBounds(std::max(12, getWidth() / 2 - 210), 48, 420, 260);
    findOverlay_->toFront(true);
    findOverlay_->focusInput();
}

void StudioEditor::hideFindBar()
{
    if (findOverlay_) { removeChildComponent(findOverlay_.get()); findOverlay_.reset(); }
}

void StudioEditor::openVst3HostWindow(uint64_t nodeId)
{
    if (nodeId == 0) return;
    if (auto it = vst3Windows_.find(nodeId); it != vst3Windows_.end() && it->second) {
        it->second->setVisible(true);
        it->second->toFront(true);
        if (auto* hc = it->second->hostContent()) hc->attachHostedEditor();
        return;
    }

    juce::String title = "VST3 Sandbox Host";
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (const auto* n = canvas_.activeDocument().findNode(nodeId)) {
            title = n->label;
        }
    }
    auto win = std::make_unique<Vst3HostWindow>(processor_, nodeId, title);
    juce::Component::SafePointer<StudioEditor> safeThis(this);
    win->onClosed = [safeThis](uint64_t closedId) {
        if (!safeThis) return;
        juce::MessageManager::callAsync([safeThis, closedId]() {
            if (safeThis) safeThis->vst3Windows_.erase(closedId);
        });
    };
    win->applyScale(std::clamp(prefs_.uiScale, 0.90f, 2.0f));
    vst3Windows_[nodeId] = std::move(win);
}

void StudioEditor::openNodeHelp(uint64_t nodeId)
{
    std::string typeId;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (const auto* nm = canvas_.activeDocument().findNode(nodeId))
            typeId = nm->typeId;
    }
    if (typeId.empty()) typeId = "osc.basic";
    nodeHelpWin_.reset();
    juce::Component::SafePointer<StudioEditor> safeThis(this);
    nodeHelpWin_ = std::make_unique<NodeHelpWindow>(
        processor_, typeId,
        [safeThis](const std::string& chosenType) {
            if (safeThis) safeThis->spawnNodeAtCanvasCenter(chosenType);
        },
        [safeThis]() {
            if (safeThis) juce::MessageManager::callAsync([safeThis]() { if (safeThis) safeThis->nodeHelpWin_.reset(); });
        });
    nodeHelpWin_->applyScale(std::clamp(prefs_.uiScale, 0.90f, 2.0f));
}

void StudioEditor::showVersionsMenu()
{
    const auto libRoot = std::filesystem::path(StudioPreferences::libraryRootDir().getFullPathName().toStdString());
    std::string slug;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        slug = processor_.patchDocument().name();
    }
    const auto versions = model::PatchVersioning::listVersions(libRoot, slug);
    juce::PopupMenu m;
    m.addItem(1, "Save Named Bookmark Version...");
    m.addItem(2, "Connect Library Folder to Git...");
    m.addSeparator();
    for (size_t i = 0; i < std::min<size_t>(versions.size(), 15); ++i) {
        const auto& v = versions[i];
        m.addItem(100 + static_cast<int>(i),
                  (v.isNamedBookmark ? "* " : "") + juce::String(v.filename));
    }
    juce::Component::SafePointer<StudioEditor> safeThis(this);
    m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&fileMenuBtn_), [safeThis, libRoot, versions](int r) {
        if (!safeThis) return;
        if (r == 1) {
            auto* aw = new juce::AlertWindow("Save Bookmark Version", "Enter bookmark name:", juce::MessageBoxIconType::NoIcon, safeThis.getComponent());
            aw->addTextEditor("name", "Bookmark", "Name:");
            aw->addButton("Save", 1, juce::KeyPress(juce::KeyPress::returnKey));
            aw->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
            aw->enterModalState(true, juce::ModalCallbackFunction::create([safeThis, aw, libRoot](int btn) {
                std::unique_ptr<juce::AlertWindow> holder(aw);
                if (!safeThis || btn != 1) return;
                auto bName = aw->getTextEditorContents("name").trim().toStdString();
                if (bName.empty()) bName = "Bookmark";
                std::lock_guard<std::mutex> lk(safeThis->processor_.modelMutex());
                model::PatchVersioning::saveVersionSnapshot(
                    libRoot, safeThis->processor_.patchDocument(), bName, safeThis->prefs_.readableProjectFiles);
            }), false);
        } else if (r == 2) {
            std::string logOut;
            std::string pName;
            { std::lock_guard<std::mutex> lk(safeThis->processor_.modelMutex()); pName = safeThis->processor_.patchDocument().name(); }
            const auto repoFolder = model::PatchVersioning::versionsRootForProject(libRoot, pName);
            const bool ok = model::PatchVersioning::connectProjectFolderToGit(repoFolder, pName, &logOut);
            juce::AlertWindow::showMessageBoxAsync(
                ok ? juce::AlertWindow::InfoIcon : juce::AlertWindow::WarningIcon,
                "Git Repository",
                ok ? juce::String("Git initialized & committed cleanly!\n\n" + logOut)
                   : juce::String("Git init failed or git not installed.\n" + logOut));
        } else if (r >= 100) {
            const size_t idx = static_cast<size_t>(r - 100);
            if (idx < versions.size()) {
                bool ok = false;
                {
                    std::lock_guard<std::mutex> lk(safeThis->processor_.modelMutex());
                    ok = model::PatchVersioning::restoreVersion(
                        std::filesystem::path(versions[idx].fullPath), libRoot,
                        safeThis->processor_.patchDocument(), safeThis->processor_.registry());
                }
                if (ok) { safeThis->canvas_.exitToRoot(); safeThis->processor_.recompileGraph(); safeThis->refreshFromDocument(); safeThis->scenePerform_.notifyPatchReloaded(); }
            }
        }
    });
}

void StudioEditor::updateStatusLabel()
{
    std::lock_guard<std::mutex> lock(processor_.modelMutex());
    const bool dirty = (processor_.patchDocument().changeRevision() != savedDocRevision_);
    if (!titleLabel_.isBeingEdited())
        titleLabel_.setText(juce::String(processor_.patchDocument().name()) + (dirty ? " *" : ""), juce::dontSendNotification);
    const bool inSub = canvas_.isInSubgraph();
    const bool showCrumbs = inSub && mode_ == WorkspaceMode::Patch;
    subUpBtn_.setVisible(showCrumbs);
    breadcrumbLabel_.setVisible(false);

    for (auto& b : breadcrumbButtons_)
        removeChildComponent(b.get());
    breadcrumbButtons_.clear();

    if (showCrumbs) {
        const auto segs = canvas_.breadcrumbSegments();
        juce::Component::SafePointer<StudioEditor> safeThis(this);
        for (size_t i = 0; i < segs.size(); ++i) {
            auto btn = std::make_unique<juce::TextButton>(i + 1 < segs.size() ? (segs[i] + "  >") : segs[i]);
            btn->setColour(juce::TextButton::buttonColourId, juce::Colour(i + 1 == segs.size() ? 0xff163b52u : 0xff161f2cu));
            btn->setColour(juce::TextButton::textColourOffId, theme::live(i + 1 == segs.size() ? ThemeToken::MainAccent : ThemeToken::WireAudio));
            btn->onClick = [safeThis, i]() {
                juce::MessageManager::callAsync([safeThis, i]() {
                    if (safeThis) safeThis->canvas_.popSubgraphToDepth(i);
                });
            };
            addAndMakeVisible(*btn);
            breadcrumbButtons_.push_back(std::move(btn));
        }
    }
    resized();
}

void StudioEditor::refreshFromDocument()
{
    updateStatusLabel();
    inspector_.inspectNode(canvas_.primarySelectedNodeId());
    if (busMonitorDrawer_) {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        busMonitorDrawer_->refreshFromDocument(processor_.patchDocument());
    }
    if (mode_ == WorkspaceMode::SceneEdit) sceneEdit_.refreshInspector();
    if (modulesDrawer_ && leftDrawer_ == LeftRailComponent::ToolTab::Modules)
        modulesDrawer_->refreshCatalog(true);
    if (labDrawer_ && leftDrawer_ == LeftRailComponent::ToolTab::Lab)
        labDrawer_->refreshDestinationCaption(
            canvas_.isInSubgraph() ? &canvas_.activeDocument() : nullptr,
            canvas_.currentSubgraphNodeId(),
            canvas_.primarySelectedNodeId());
    if (assistDrawer_)
        assistDrawer_->syncHistoryFromDocument();
    canvas_.syncInlineNodeComponents();
    canvas_.repaint();
    sceneEdit_.repaint();
    scenePerform_.refreshUiNow();
}

void StudioEditor::showFileMenu()
{
    juce::PopupMenu m;
    m.addItem(1, "New Project (from Settings Template)");
    m.addItem(2, "Open .plugit / .plugitbundle File...");
    m.addItem(3, "Save (Ctrl+S)");
    m.addItem(8, "Save As .plugit File... (Ctrl+Shift+S)");
    m.addItem(9, "Import Subgraph (.plugsubgraph)...");
    m.addItem(10, "Collect All & Export (.plugitbundle)...");
    m.addItem(11, "Module Packager & " + juce::String(model::FactoryModuleLibrary6B::allSpecs().size()) + " Factory Racks (.plugmod / .plugmodpack)...");
    m.addItem(12, "Learn Curriculum (74 Interactive Lessons)...");
    m.addItem(13, "Graph Doctor (Signal & Bus Health Check)...");
    m.addSeparator();
    m.addItem(4, "Direct Export (VST3 / CLAP / Standalone)...");
    m.addItem(7, "Versions & Git History...");
    m.addItem(5, "Show Welcome Launcher...");
    m.addItem(6, "Studio Settings...");
    juce::Component::SafePointer<StudioEditor> safeThis(this);
    m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&fileMenuBtn_), [safeThis](int r) {
        if (safeThis == nullptr) return;
        if (r == 1) safeThis->createNewProject();
        else if (r == 2) safeThis->openPatchDialog();
        else if (r == 3) safeThis->savePatchInPlace();
        else if (r == 8) safeThis->savePatchDialog();
        else if (r == 9) safeThis->importSubgraphDialog();
        else if (r == 10) safeThis->exportBundleDialog();
        else if (r == 11) safeThis->openModulePackDialog();
        else if (r == 12) safeThis->openLearnTutorials();
        else if (r == 13) safeThis->openGraphDoctor();
        else if (r == 4) safeThis->openExportDialog();
        else if (r == 7) safeThis->showVersionsMenu();
        else if (r == 5) safeThis->showWelcomeModal();
        else if (r == 6) safeThis->showSettingsModal();
    });
}

void StudioEditor::showEditMenu()
{
    juce::PopupMenu m;
    m.addItem(1, "Undo (Ctrl+Z)");
    m.addItem(2, "Redo (Ctrl+Y)");
    m.addSeparator();
    m.addItem(3, "Copy Selected (Ctrl+C)");
    m.addItem(4, "Paste (Ctrl+V)");
    m.addItem(5, "Duplicate Selected (Ctrl+D)");
    m.addItem(6, "Wrap Selection in Group Frame");
    m.addItem(7, "Tidy / Auto-Layout Graph");
    m.addSeparator();
    m.addItem(8, "Bypass / Unbypass Selected (B)");
    m.addItem(9, "Delete Selected (Del)");
    juce::Component::SafePointer<StudioEditor> safeThis(this);
    m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&editMenuBtn_), [safeThis](int r) {
        if (safeThis == nullptr) return;
        if (r == 1) safeThis->undoBtn_.triggerClick();
        else if (r == 2) safeThis->redoBtn_.triggerClick();
        else if (r == 3) safeThis->canvas_.copySelected();
        else if (r == 4) safeThis->canvas_.pasteClipboard();
        else if (r == 5) safeThis->canvas_.duplicateSelected();
        else if (r == 6) safeThis->canvas_.wrapSelectionInFrame();
        else if (r == 7) safeThis->canvas_.autoArrangeGraph();
        else if (r == 8) safeThis->canvas_.toggleBypassSelected();
        else if (r == 9) safeThis->canvas_.deleteSelected();
    });
}

void StudioEditor::showViewMenu()
{
    juce::PopupMenu panelsMenu;
    panelsMenu.addItem(10, "The Lab (Procedural Synth/FX)... (Ctrl+Alt+L)", true, leftDrawer_ == LeftRailComponent::ToolTab::Lab);
    panelsMenu.addItem(12, "Modules Drawer (.plugmod / Racks)... (Ctrl+Alt+O)", true, leftDrawer_ == LeftRailComponent::ToolTab::Modules);
    panelsMenu.addItem(11, "AI Assist (Offline + style.md)... (Ctrl+Alt+A)", true, leftDrawer_ == LeftRailComponent::ToolTab::Assist);
    panelsMenu.addSeparator();
    panelsMenu.addItem(7, "Undo History Drawer (Ctrl+Alt+Z)", true, showUndoDrawer_);
    panelsMenu.addItem(8, "Wireless BusBank Monitor Drawer", true, showBusMonitor_);

    juce::PopupMenu m;
    m.addItem(1, "Split Front Panel", true, showSplitFrontPanel_);
    m.addItem(2, "Docked Right Inspector", true, showRightInspector_);
    m.addItem(3, "Canvas Minimap", true, canvas_.showMinimap());
    m.addItem(4, "Graph Stats HUD", true, canvas_.showGraphStats());
    m.addItem(5, "Bottom Keyboard Strip", true, showKeyboardBar_);
    m.addSeparator();
    m.addSubMenu("Panels", panelsMenu);
    m.addSeparator();
    m.addItem(9, "Graph Doctor (Health & Auto-Fix)... (Ctrl+Shift+D)");
    m.addItem(6, "Fit All Nodes in Canvas (F)");
    juce::Component::SafePointer<StudioEditor> safeThis(this);
    m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&viewMenuBtn_), [safeThis](int r) {
        if (safeThis == nullptr) return;
        if (r == 1) { safeThis->showSplitFrontPanel_ = !safeThis->showSplitFrontPanel_; safeThis->resized(); }
        else if (r == 2) { safeThis->showRightInspector_ = !safeThis->showRightInspector_; safeThis->resized(); }
        else if (r == 3) safeThis->canvas_.setShowMinimap(!safeThis->canvas_.showMinimap());
        else if (r == 4) safeThis->canvas_.setShowGraphStats(!safeThis->canvas_.showGraphStats());
        else if (r == 5) { safeThis->showKeyboardBar_ = !safeThis->showKeyboardBar_; safeThis->resized(); }
        else if (r == 6) safeThis->canvas_.fitAllNodes();
        else if (r == 7) {
            safeThis->showUndoDrawer_ = !safeThis->showUndoDrawer_;
            if (safeThis->showUndoDrawer_) safeThis->undoDrawer_.refreshHistory();
            safeThis->resized();
        } else if (r == 8) {
            safeThis->showBusMonitor_ = !safeThis->showBusMonitor_;
            if (safeThis->showBusMonitor_ && safeThis->busMonitorDrawer_) {
                std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                safeThis->busMonitorDrawer_->refreshFromDocument(safeThis->processor_.patchDocument());
            }
            safeThis->resized();
        } else if (r == 9) {
            safeThis->openGraphDoctor();
        } else if (r == 10) {
            safeThis->openLeftDrawer(safeThis->leftDrawer_ == LeftRailComponent::ToolTab::Lab
                                         ? LeftRailComponent::ToolTab::None : LeftRailComponent::ToolTab::Lab);
        } else if (r == 11) {
            safeThis->openLeftDrawer(safeThis->leftDrawer_ == LeftRailComponent::ToolTab::Assist
                                         ? LeftRailComponent::ToolTab::None : LeftRailComponent::ToolTab::Assist);
        } else if (r == 12) {
            safeThis->openLeftDrawer(safeThis->leftDrawer_ == LeftRailComponent::ToolTab::Modules
                                         ? LeftRailComponent::ToolTab::None : LeftRailComponent::ToolTab::Modules);
        }
        safeThis->persistLayoutPreferences();
        safeThis->canvas_.syncDockState(safeThis->showSplitFrontPanel_, safeThis->showRightInspector_);
    });
}

bool StudioEditor::keyPressed(const juce::KeyPress& key)
{
    if (settingsOverlay_ && settingsOverlay_->isVisible())
        return settingsOverlay_->keyPressed(key);

    const bool drawerOrInspectorFocused = leftRail_.hasKeyboardFocus(true)
                                       || presetBrowser_.hasKeyboardFocus(true)
                                       || nodesDrawer_.hasKeyboardFocus(true)
                                       || inspector_.hasKeyboardFocus(true)
                                       || (modulesDrawer_ && modulesDrawer_->hasKeyboardFocus(true))
                                       || (labDrawer_ && labDrawer_->hasKeyboardFocus(true))
                                       || (assistDrawer_ && assistDrawer_->hasKeyboardFocus(true));
    if (key == juce::KeyPress::tabKey && mode_ == WorkspaceMode::Patch && !drawerOrInspectorFocused) {
        showPaletteAt(canvas_.viewportCenterWorld(), {getWidth() / 2 - 140, 60});
        return true;
    }
    if (key == juce::KeyPress::escapeKey) {
        if (findOverlay_) { hideFindBar(); return true; }
        if (settingsOverlay_) { closeSettingsModal(); return true; }
        if (welcomeOverlay_) { closeWelcomeModal(); return true; }
        if (exportOverlay_) { closeExportDialog(); return true; }
        if (modulePackOverlay_) { closeModulePackDialog(); return true; }
        if (learnOverlay_) { closeLearnTutorials(); return true; }
        if (graphDoctorOverlay_) { closeGraphDoctor(); return true; }
        if (assistDiffOverlay_) { closeAssistDiffDialog(); return true; }
        if (styleEditorOverlay_) { closeStyleEditorModal(); return true; }
        if (palette_) { hidePalette(); return true; }
        if (canvas_.isInSubgraph() && mode_ == WorkspaceMode::Patch) { canvas_.stepUpSubgraph(); return true; }
    }

    const auto cmd = shortcuts_.resolveCommand(key, mode_ == WorkspaceMode::Perform);
    if (!cmd.empty()) {
        if (cmd == "view.settings") { showSettingsModal(); return true; }
        if (cmd == "view.node_help") { openNodeHelp(canvas_.primarySelectedNodeId()); return true; }
        if (cmd == "view.perform") {
            setWorkspaceMode(mode_ == WorkspaceMode::Perform ? WorkspaceMode::Patch : WorkspaceMode::Perform);
            return true;
        }
        if (cmd == "view.front_panel") {
            showSplitFrontPanel_ = !showSplitFrontPanel_;
            persistLayoutPreferences(); canvas_.syncDockState(showSplitFrontPanel_, showRightInspector_); resized();
            return true;
        }
        if (cmd == "view.inspector") {
            showRightInspector_ = !showRightInspector_;
            persistLayoutPreferences(); canvas_.syncDockState(showSplitFrontPanel_, showRightInspector_); resized();
            return true;
        }
        if (cmd == "view.explorer") {
            openLeftDrawer(leftDrawer_ == LeftRailComponent::ToolTab::Nodes
                               ? LeftRailComponent::ToolTab::None : LeftRailComponent::ToolTab::Nodes);
            return true;
        }
        if (cmd == "view.only_front_panel") { setWorkspaceMode(WorkspaceMode::SceneEdit); return true; }
        if (cmd == "view.wires_on_top") {
            prefs_.cablesOnTop = !prefs_.cablesOnTop;
            canvas_.setCablesOnTop(prefs_.cablesOnTop);
            prefs_.save();
            return true;
        }
        if (cmd == "view.node_cpu") {
            prefs_.showNodeCpu = !prefs_.showNodeCpu;
            canvas_.setShowNodeCpu(prefs_.showNodeCpu);
            prefs_.save();
            return true;
        }
        if (cmd == "view.minimap") {
            prefs_.showMinimap = !prefs_.showMinimap;
            canvas_.setShowMinimap(prefs_.showMinimap);
            prefs_.save();
            return true;
        }
        if (cmd == "view.perf_stats") {
            prefs_.showGraphStats = !prefs_.showGraphStats;
            canvas_.setShowGraphStats(prefs_.showGraphStats);
            prefs_.save();
            return true;
        }
        if (cmd == "view.undo_history") {
            showUndoDrawer_ = !showUndoDrawer_;
            if (showUndoDrawer_) undoDrawer_.refreshHistory();
            resized();
            return true;
        }
        if (cmd == "view.lab") {
            openLeftDrawer(leftDrawer_ == LeftRailComponent::ToolTab::Lab
                               ? LeftRailComponent::ToolTab::None : LeftRailComponent::ToolTab::Lab);
            return true;
        }
        if (cmd == "view.modules") {
            openLeftDrawer(leftDrawer_ == LeftRailComponent::ToolTab::Modules
                               ? LeftRailComponent::ToolTab::None : LeftRailComponent::ToolTab::Modules);
            return true;
        }
        if (cmd == "view.assist") {
            openLeftDrawer(leftDrawer_ == LeftRailComponent::ToolTab::Assist
                               ? LeftRailComponent::ToolTab::None : LeftRailComponent::ToolTab::Assist);
            return true;
        }
        if (cmd == "view.zoom_in") {
            if (mode_ == WorkspaceMode::SceneEdit) sceneEdit_.setPanelZoom(std::clamp((sceneEdit_.panelZoom() <= 0.01f ? 1.0f : sceneEdit_.panelZoom()) * 1.15f, 0.15f, 5.0f));
            else canvas_.setZoomCentered(canvas_.zoom() * 1.15f);
            return true;
        }
        if (cmd == "view.zoom_out") {
            if (mode_ == WorkspaceMode::SceneEdit) sceneEdit_.setPanelZoom(std::clamp((sceneEdit_.panelZoom() <= 0.01f ? 1.0f : sceneEdit_.panelZoom()) / 1.15f, 0.15f, 5.0f));
            else canvas_.setZoomCentered(canvas_.zoom() / 1.15f);
            return true;
        }
        if (cmd == "view.zoom_reset") {
            if (mode_ == WorkspaceMode::SceneEdit) sceneEdit_.resetPanelViewToFit();
            else canvas_.resetView();
            return true;
        }
        if (cmd == "view.graph_grid") {
            canvas_.setSnapEnabled(!canvas_.snapEnabled());
            canvas_.setGridLinesMode(canvas_.snapEnabled());
            return true;
        }
        if (cmd == "view.panel_grid") {
            {
                std::lock_guard<std::mutex> lk(processor_.modelMutex());
                processor_.patchDocument().scene().snapToGrid = !processor_.patchDocument().scene().snapToGrid;
            }
            sceneEdit_.refreshInspector();
            return true;
        }
        if (cmd == "file.new") { createNewProject(); return true; }
        if (cmd == "file.save") { savePatchInPlace(); return true; }
        if (cmd == "file.save_as") { savePatchDialog(); return true; }
        if (cmd == "file.open") { openPatchDialog(); return true; }
        if (cmd == "file.import_modules") { importSubgraphDialog(); return true; }
        if (cmd == "file.prev_preset") { cycleFactoryPreset(-1); return true; }
        if (cmd == "file.next_preset") { cycleFactoryPreset(1); return true; }
        if (cmd == "edit.undo") { undoBtn_.triggerClick(); return true; }
        if (cmd == "edit.redo") { redoBtn_.triggerClick(); return true; }
        if (cmd == "edit.find_node") { showFindBar(); return true; }
        auto alignModeForCmd = [](const std::string& c) -> std::optional<model::PatchDocument::AlignMode> {
            using A = model::PatchDocument::AlignMode;
            if (c == "align.left") return A::Left;
            if (c == "align.right") return A::Right;
            if (c == "align.top") return A::Top;
            if (c == "align.bottom") return A::Bottom;
            if (c == "align.center_h") return A::CenterX;
            if (c == "align.center_v") return A::CenterY;
            if (c == "align.dist_h") return A::DistributeH;
            if (c == "align.dist_v") return A::DistributeV;
            if (c == "align.dist_h_top") return A::DistributeHTop;
            if (c == "align.dist_v_left") return A::DistributeVLeft;
            return std::nullopt;
        };
        if (const auto am = alignModeForCmd(cmd)) {
            if (mode_ == WorkspaceMode::SceneEdit) sceneEdit_.alignSelected(*am);
            else if (mode_ == WorkspaceMode::Patch) canvas_.alignSelection(*am);
            return true;
        }
        if (mode_ == WorkspaceMode::Patch) {
            if (cmd == "edit.copy") { canvas_.copySelected(); return true; }
            if (cmd == "edit.cut") { canvas_.copySelected(); canvas_.deleteSelected(key.getModifiers().isShiftDown()); return true; }
            if (cmd == "edit.paste") { canvas_.pasteClipboard(); return true; }
            if (cmd == "edit.duplicate") { canvas_.duplicateSelected(); return true; }
            if (cmd == "edit.select_all") { canvas_.selectAll(); return true; }
            if (cmd == "edit.delete") { canvas_.deleteSelected(key.getModifiers().isShiftDown()); return true; }
            if (cmd == "edit.frame_selection") { canvas_.wrapSelectionInFrame(); return true; }
            if (cmd == "graph.rename") { canvas_.promptRenameSelectedNode(); return true; }
            if (cmd == "graph.enter") { canvas_.enterSelectedSubgraph(); return true; }
            if (cmd == "graph.group_subgraph") { canvas_.encapsulateSelectedIntoSubgraph(); return true; }
            if (cmd == "graph.group_module") { canvas_.encapsulateSelectedIntoModule(); return true; }
            if (cmd == "graph.bypass") { canvas_.toggleBypassSelected(); return true; }
            if (cmd == "graph.fit_view") { canvas_.fitAllNodes(); return true; }
            if (cmd == "graph.hide_unconn") { canvas_.toggleHideUnconnectedSelected(); return true; }
            if (cmd == "graph.straighten") { canvas_.straightenSelectedCables(); return true; }
            if (cmd == "graph.auto_layout" || cmd == "align.auto_layout") { canvas_.autoArrangeGraph(); return true; }
            if (cmd == "graph.show_ui_only") { canvas_.cycleSelectedViewMode(); return true; }
            if (cmd == "graph.compact") { canvas_.setSelectedViewMode(model::NodeViewMode::Compact); return true; }
            if (cmd == "graph.expand") { canvas_.setSelectedViewMode(model::NodeViewMode::ShowParams); return true; }
        }
    }

    const auto mods = key.getModifiers();
    if (mode_ == WorkspaceMode::Patch && key.getKeyCode() >= '1' && key.getKeyCode() <= '4') {
        const int slot = key.getKeyCode() - '1';
        if (mods.isCtrlDown() && !mods.isAltDown()) {
            canvas_.saveCanvasBookmark(slot);
            return true;
        }
        if (mods.isAltDown() && !mods.isCtrlDown()) {
            (void)canvas_.jumpToCanvasBookmark(slot);
            return true;
        }
    }
    if (key == juce::KeyPress::F2Key && mode_ == WorkspaceMode::Patch) {
        canvas_.promptRenameSelectedNode();
        return true;
    }
    if ((key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey) && mode_ == WorkspaceMode::Patch) {
        canvas_.deleteSelected(mods.isShiftDown());
        return true;
    }
    const int upperKey = (key.getKeyCode() >= 'a' && key.getKeyCode() <= 'z')
        ? (key.getKeyCode() - ('a' - 'A'))
        : key.getKeyCode();
    if (key == juce::KeyPress::spaceKey && mode_ != WorkspaceMode::DatitIde && !drawerOrInspectorFocused
        && dynamic_cast<juce::TextEditor*>(juce::Component::getCurrentlyFocusedComponent()) == nullptr)
    {
        if (mode_ == WorkspaceMode::Perform && scenePerform_.keyPressed(key))
            return true;
        transportBtn_.triggerClick();
        return true;
    }
    if (mode_ == WorkspaceMode::Perform && !drawerOrInspectorFocused
        && dynamic_cast<juce::TextEditor*>(juce::Component::getCurrentlyFocusedComponent()) == nullptr
        && !mods.isCommandDown() && !mods.isCtrlDown() && !mods.isAltDown())
    {
        if (scenePerform_.keyPressed(key))
            return true;
    }
    if (mods.isCommandDown() && upperKey == 'D' && mods.isShiftDown()) {
        openGraphDoctor();
        return true;
    }
    if (mods.isCommandDown() && upperKey == 'Z' && mods.isShiftDown()) {
        redoBtn_.triggerClick();
        return true;
    }
    if (mods.isCommandDown() && mods.isAltDown() && upperKey == 'L') {
        openLeftDrawer(leftDrawer_ == LeftRailComponent::ToolTab::Lab
                           ? LeftRailComponent::ToolTab::None : LeftRailComponent::ToolTab::Lab);
        return true;
    }
    if (mods.isCommandDown() && mods.isAltDown() && upperKey == 'O') {
        openLeftDrawer(leftDrawer_ == LeftRailComponent::ToolTab::Modules
                           ? LeftRailComponent::ToolTab::None : LeftRailComponent::ToolTab::Modules);
        return true;
    }
    if (mods.isCommandDown() && mods.isAltDown() && upperKey == 'A') {
        openLeftDrawer(leftDrawer_ == LeftRailComponent::ToolTab::Assist
                           ? LeftRailComponent::ToolTab::None : LeftRailComponent::ToolTab::Assist);
        return true;
    }
    return false;
}

bool StudioEditor::keyStateChanged(bool isKeyDown)
{
    if (mode_ == WorkspaceMode::Perform)
        return scenePerform_.keyStateChanged(isKeyDown);
    return false;
}

void StudioEditor::paint(juce::Graphics& g)
{
    g.fillAll(theme::live(ThemeToken::Background));
    g.setColour(theme::live(ThemeToken::Borders));
    g.drawHorizontalLine(StudioLayoutBudget::kHeaderBarH - 1, 0.0f, static_cast<float>(getWidth()));
}

void StudioEditor::resized()
{
    auto fullBounds = getLocalBounds();
    const bool showKbd = (showKeyboardBar_ && mode_ != WorkspaceMode::Perform);
    if (keyboardBar_) {
        keyboardBar_->setVisible(showKbd);
        if (showKbd) keyboardBar_->setBounds(fullBounds.removeFromBottom(36));
    }

    const bool wantExp = (leftDrawer_ != LeftRailComponent::ToolTab::None) && (mode_ != WorkspaceMode::Perform);
    const bool wantInsp = (mode_ == WorkspaceMode::Patch && showRightInspector_);
    const bool wantSplit = (mode_ == WorkspaceMode::Patch && showSplitFrontPanel_);

    const auto solved = LayoutMetrics::solveMainWorkspace(
        fullBounds, wantExp, wantInsp, wantSplit, explorerWidth_, inspectorWidth_, splitPanelHeight_);

    auto topBar = solved.headerBar.reduced(6, 5);
    auto place = [&topBar](juce::Component& c, int w) {
        c.setBounds(topBar.removeFromLeft(std::min(w, std::max(0, topBar.getWidth()))));
        topBar.removeFromLeft(4);
    };
    place(brandBtn_, 64); place(fileMenuBtn_, 44); place(editMenuBtn_, 44); place(viewMenuBtn_, 46);

    if (meterBar_)
        meterBar_->setBounds(topBar.removeFromRight(76));
    topBar.removeFromRight(6);
    masterVolSlider_.setBounds(topBar.removeFromRight(92));
    masterVolLbl_.setBounds(topBar.removeFromRight(34));
    topBar.removeFromRight(6);
    transportBtn_.setVisible(true);
    transportBtn_.setBounds(topBar.removeFromRight(mode_ == WorkspaceMode::Perform ? 64 : 46));
    topBar.removeFromRight(4);
    audioEngineBtn_.setVisible(true);
    audioEngineBtn_.setBounds(topBar.removeFromRight(68));
    topBar.removeFromRight(6);

    // Perform view keeps only transport essentials in the header; editing actions live in "..."
    const bool compactHeader = (getWidth() < 1100) || (mode_ == WorkspaceMode::Perform);
    headerOverflowBtn_.setVisible(compactHeader);
    if (compactHeader) {
        headerOverflowBtn_.setBounds(topBar.removeFromRight(32));
        topBar.removeFromRight(4);
        exportBtn_.setVisible(false);
        learnBtn_.setVisible(false);
        addNodeBtn_.setVisible(false);
        redoBtn_.setVisible(false);
        undoBtn_.setVisible(false);
    } else {
        exportBtn_.setVisible(true);
        learnBtn_.setVisible(true);
        redoBtn_.setVisible(true);
        undoBtn_.setVisible(true);
        exportBtn_.setBounds(topBar.removeFromRight(62));
        topBar.removeFromRight(4);
        learnBtn_.setBounds(topBar.removeFromRight(48));
        topBar.removeFromRight(6);
        addNodeBtn_.setVisible(mode_ == WorkspaceMode::Patch);
        if (mode_ == WorkspaceMode::Patch) {
            addNodeBtn_.setBounds(topBar.removeFromRight(64));
            topBar.removeFromRight(4);
        }
        redoBtn_.setBounds(topBar.removeFromRight(46));
        topBar.removeFromRight(4);
        undoBtn_.setBounds(topBar.removeFromRight(46));
        topBar.removeFromRight(8);
    }

    datitTabBtn_.setBounds(topBar.removeFromRight(72));
    topBar.removeFromRight(4);
    performTabBtn_.setBounds(topBar.removeFromRight(66));
    topBar.removeFromRight(4);
    sceneEditTabBtn_.setBounds(topBar.removeFromRight(58));
    topBar.removeFromRight(4);
    patchTabBtn_.setBounds(topBar.removeFromRight(56));
    topBar.removeFromRight(8);
    titleLabel_.setBounds(topBar);

    leftRail_.setVisible(mode_ != WorkspaceMode::Perform);
    leftRail_.setBounds(solved.leftRail);

    presetBrowser_.setVisible(solved.explorerShown && leftDrawer_ == LeftRailComponent::ToolTab::Files);
    nodesDrawer_.setVisible(solved.explorerShown && leftDrawer_ == LeftRailComponent::ToolTab::Nodes);
    if (modulesDrawer_) modulesDrawer_->setVisible(solved.explorerShown && leftDrawer_ == LeftRailComponent::ToolTab::Modules);
    if (labDrawer_) labDrawer_->setVisible(solved.explorerShown && leftDrawer_ == LeftRailComponent::ToolTab::Lab);
    if (assistDrawer_) assistDrawer_->setVisible(solved.explorerShown && leftDrawer_ == LeftRailComponent::ToolTab::Assist);
    if (solved.explorerShown) {
        presetBrowser_.setBounds(solved.explorerDrawer);
        nodesDrawer_.setBounds(solved.explorerDrawer);
        if (modulesDrawer_) modulesDrawer_->setBounds(solved.explorerDrawer);
        if (labDrawer_) labDrawer_->setBounds(solved.explorerDrawer);
        if (assistDrawer_) assistDrawer_->setBounds(solved.explorerDrawer);
    }
    if (explorerDivider_) {
        explorerDivider_->setVisible(solved.explorerShown);
        if (solved.explorerShown)
            explorerDivider_->setBounds(solved.explorerDrawer.getRight() - 3, solved.explorerDrawer.getY(), 6, solved.explorerDrawer.getHeight());
    }

    inspector_.setVisible(solved.inspectorShown);
    if (solved.inspectorShown)
        inspector_.setBounds(solved.inspectorDrawer);
    if (inspectorDivider_) {
        inspectorDivider_->setVisible(solved.inspectorShown);
        if (solved.inspectorShown)
            inspectorDivider_->setBounds(solved.inspectorDrawer.getX() - 3, solved.inspectorDrawer.getY(), 6, solved.inspectorDrawer.getHeight());
    }

    undoDrawer_.setVisible(showUndoDrawer_ && mode_ != WorkspaceMode::Perform);
    if (undoDrawer_.isVisible()) {
        const int dw = 228;
        const int rightEdge = solved.inspectorShown ? solved.inspectorDrawer.getX() : getWidth();
        undoDrawer_.setBounds(std::max(56, rightEdge - dw), solved.headerBar.getBottom(), dw,
                              std::max(120, fullBounds.getHeight() - solved.headerBar.getHeight()));
        undoDrawer_.toFront(false);
    }

    if (busMonitorDrawer_) {
        const bool showBus = showBusMonitor_ && mode_ != WorkspaceMode::Perform;
        busMonitorDrawer_->setVisible(showBus);
        if (showBus) {
            const int bw = 256;
            const int leftEdge = solved.explorerShown ? solved.explorerDrawer.getRight() : solved.leftRail.getRight();
            busMonitorDrawer_->setBounds(leftEdge, solved.headerBar.getBottom(), bw,
                                         std::max(120, fullBounds.getHeight() - solved.headerBar.getHeight()));
            busMonitorDrawer_->toFront(false);
        }
    }

    if (mode_ == WorkspaceMode::Patch) {
        auto centerArea = solved.canvasArea;
        if (canvas_.isInSubgraph()) {
            auto subBar = centerArea.removeFromTop(28).reduced(8, 3);
            subUpBtn_.setBounds(subBar.removeFromLeft(56));
            subBar.removeFromLeft(8);
            for (auto& b : breadcrumbButtons_) {
                const int bw = std::clamp(b->getButtonText().length() * 8 + 18, 48, 160);
                b->setBounds(subBar.removeFromLeft(std::min(bw, std::max(0, subBar.getWidth()))));
                subBar.removeFromLeft(4);
            }
            breadcrumbLabel_.setBounds(subBar);
        }

        const bool modalBlocksGl = hasBlockingModalOverlay();
        const bool splitPerform = solved.splitPanelShown && !splitPanelEditMode_ && !modalBlocksGl;
        const bool splitEdit = solved.splitPanelShown && splitPanelEditMode_ && !modalBlocksGl;
        scenePerform_.setVisible(splitPerform);
        sceneEdit_.setVisible(splitEdit);
        if (splitDivider_) splitDivider_->setVisible(solved.splitPanelShown);
        if (dockedPanelBar_) dockedPanelBar_->setVisible(solved.splitPanelShown);

        if (solved.splitPanelShown) {
            if (splitDivider_) splitDivider_->setBounds(solved.splitDivider);
            if (dockedPanelBar_) dockedPanelBar_->setBounds(solved.dockedBar);
            if (splitPerform) scenePerform_.setBounds(solved.splitFrontPanel);
            if (splitEdit) sceneEdit_.setBounds(solved.splitFrontPanel);
        }
        canvas_.setVisible(true);
        canvas_.setBounds(centerArea);
        datitIde_.setVisible(false);
    } else {
        for (auto& b : breadcrumbButtons_) b->setVisible(false);
        if (splitDivider_) splitDivider_->setVisible(false);
        if (dockedPanelBar_) dockedPanelBar_->setVisible(false);
        const bool modalBlocksGl = hasBlockingModalOverlay();
        canvas_.setVisible(false);
        sceneEdit_.setVisible(mode_ == WorkspaceMode::SceneEdit && !modalBlocksGl);
        scenePerform_.setVisible(mode_ == WorkspaceMode::Perform && !modalBlocksGl);
        datitIde_.setVisible(mode_ == WorkspaceMode::DatitIde);
        const auto mainArea = (mode_ == WorkspaceMode::Perform) ? fullBounds.withTrimmedTop(solved.headerBar.getHeight()) : solved.centerColumn;
        sceneEdit_.setBounds(solved.centerColumn);
        scenePerform_.setBounds(mainArea);
        datitIde_.setBounds(solved.centerColumn);
    }

    if (findOverlay_) findOverlay_->setBounds(std::max(12, getWidth() / 2 - 210), 48, 420, 260);
    if (exportOverlay_) exportOverlay_->setBounds(getLocalBounds());
    if (modulePackOverlay_) modulePackOverlay_->setBounds(getLocalBounds());
    if (learnOverlay_) learnOverlay_->setBounds(getLocalBounds());
    if (graphDoctorOverlay_) {
        const int gw = std::min(760, std::max(380, getWidth() - 48));
        const int gh = std::min(500, std::max(280, getHeight() - 48));
        graphDoctorOverlay_->setBounds((getWidth() - gw) / 2, (getHeight() - gh) / 2, gw, gh);
    }
    if (welcomeOverlay_) welcomeOverlay_->setBounds(getLocalBounds());
    if (settingsOverlay_) settingsOverlay_->setBounds(getLocalBounds());
    if (assistDiffOverlay_) assistDiffOverlay_->setBounds(getLocalBounds());
    if (styleEditorOverlay_) styleEditorOverlay_->setBounds(getLocalBounds());
}

void StudioEditor::openExportDialog()
{
    hidePalette(); closeExportDialog();
    exportOverlay_ = std::make_unique<ExportDialogComponent>(processor_, &prefs_);
    juce::Component::SafePointer<StudioEditor> safeThis(this);
    exportOverlay_->onClose = [safeThis]() { if (safeThis != nullptr) safeThis->closeExportDialog(); };
    addAndMakeVisible(*exportOverlay_);
    resized();
    exportOverlay_->setBounds(getLocalBounds());
    exportOverlay_->toFront(true);
}

void StudioEditor::closeExportDialog()
{
    retireOverlay(std::move(exportOverlay_));
}

void StudioEditor::openModulePackDialog()
{
    hidePalette(); closeModulePackDialog();
    modulePackOverlay_ = std::make_unique<ModulePackDialog>(processor_, canvas_.primarySelectedNodeId(), &prefs_);
    juce::Component::SafePointer<StudioEditor> safeThis(this);
    modulePackOverlay_->onPatchMutated = [safeThis]() {
        if (safeThis) { safeThis->canvas_.exitToRoot(); safeThis->refreshFromDocument(); }
    };
    modulePackOverlay_->onDismiss = [safeThis]() { if (safeThis) safeThis->closeModulePackDialog(); };
    addAndMakeVisible(*modulePackOverlay_);
    resized();
    modulePackOverlay_->setBounds(getLocalBounds());
    modulePackOverlay_->toFront(true);
}

void StudioEditor::closeModulePackDialog()
{
    retireOverlay(std::move(modulePackOverlay_));
}

void StudioEditor::openGraphDoctor()
{
    hidePalette(); closeGraphDoctor();
    graphDoctorOverlay_ = std::make_unique<GraphDoctorDialog>(processor_);
    juce::Component::SafePointer<StudioEditor> safeThis(this);
    graphDoctorOverlay_->onJumpToNode = [safeThis](uint64_t nid) {
        if (!safeThis) return;
        safeThis->closeGraphDoctor();
        safeThis->setWorkspaceMode(WorkspaceMode::Patch);
        safeThis->canvas_.exitToRoot();
        safeThis->canvas_.selectNodes({nid}, true);
        safeThis->inspector_.inspectNode(nid);
    };
    graphDoctorOverlay_->onPatchFixed = [safeThis]() {
        if (safeThis) safeThis->refreshFromDocument();
    };
    graphDoctorOverlay_->onDismiss = [safeThis]() {
        if (safeThis) safeThis->closeGraphDoctor();
    };
    addAndMakeVisible(*graphDoctorOverlay_);
    resized();
    graphDoctorOverlay_->toFront(true);
}

void StudioEditor::closeGraphDoctor()
{
    retireOverlay(std::move(graphDoctorOverlay_));
}

void StudioEditor::openContainerShowPanel(uint64_t nodeId)
{
    if (sceneEdit_.onRequestDetachPanel)
        sceneEdit_.onRequestDetachPanel();
    if (detachedPanelWin_ && nodeId != 0)
        detachedPanelWin_->inspectNode(nodeId);
}

void StudioEditor::openLearnTutorials()
{
    hidePalette(); closeLearnTutorials();
    learnOverlay_ = std::make_unique<LearnTutorialsDialog>(processor_, prefs_);
    juce::Component::SafePointer<StudioEditor> safeThis(this);
    learnOverlay_->onPatchLoaded = [safeThis]() {
        if (safeThis) {
            safeThis->canvas_.exitToRoot();
            safeThis->datitIde_.refreshNodeList();
            safeThis->refreshFromDocument();
            safeThis->scenePerform_.notifyPatchReloaded();
            safeThis->setWorkspaceMode(WorkspaceMode::Patch);
        }
    };
    learnOverlay_->onDismiss = [safeThis]() { if (safeThis) safeThis->closeLearnTutorials(); };
    addAndMakeVisible(*learnOverlay_);
    resized();
    learnOverlay_->setBounds(getLocalBounds());
    learnOverlay_->toFront(true);
}

void StudioEditor::closeLearnTutorials()
{
    retireOverlay(std::move(learnOverlay_));
}

void StudioEditor::showWelcomeModal()
{
    hidePalette(); closeWelcomeModal();
    welcomeOverlay_ = std::make_unique<WelcomeModalComponent>(processor_, prefs_);
    juce::Component::SafePointer<StudioEditor> safeThis(this);
    welcomeOverlay_->onOpenPerform = [safeThis]() { if (safeThis) { safeThis->closeWelcomeModal(); safeThis->setWorkspaceMode(WorkspaceMode::Perform); } };
    welcomeOverlay_->onOpenCreate = [safeThis]() { if (safeThis) { safeThis->closeWelcomeModal(); safeThis->setWorkspaceMode(WorkspaceMode::Patch); } };
    welcomeOverlay_->onNewBlankProject = [safeThis]() {
        if (!safeThis) return;
        {
            std::lock_guard<std::mutex> lk(safeThis->processor_.modelMutex());
            auto& doc = safeThis->processor_.patchDocument();
            doc.clear(false);
            doc.clearAssistHistory();
            doc.setName("New Plugit Project");
            doc.addNode(safeThis->processor_.registry(), "core.audio_out", 620.0f, 180.0f, false);
        }
        safeThis->canvas_.exitToRoot();
        safeThis->processor_.recompileGraph();
        safeThis->closeWelcomeModal();
        safeThis->refreshFromDocument();
        safeThis->scenePerform_.notifyPatchReloaded();
        safeThis->setWorkspaceMode(WorkspaceMode::Patch);
    };
    welcomeOverlay_->onLoadPatch = [safeThis](bool isFactory, const std::string& idOrPath) {
        if (!safeThis) return;
        bool ok = false;
        std::string loadedName, loadedCat;
        {
            std::lock_guard<std::mutex> lk(safeThis->processor_.modelMutex());
            if (isFactory) ok = safeThis->processor_.patchDocument().loadFactoryPreset(idOrPath, safeThis->processor_.registry());
            else ok = safeThis->processor_.patchDocument().loadFromFile(idOrPath, safeThis->processor_.registry());
            if (ok) {
                loadedName = safeThis->processor_.patchDocument().name();
                loadedCat = safeThis->processor_.patchDocument().meta().category;
            }
        }
        if (ok) {
            safeThis->prefs_.recordRecentPatch(isFactory, idOrPath, loadedName, loadedCat);
            safeThis->canvas_.exitToRoot();
            safeThis->processor_.recompileGraph();
            safeThis->datitIde_.refreshNodeList();
            safeThis->closeWelcomeModal();
            safeThis->refreshFromDocument();
            safeThis->scenePerform_.notifyPatchReloaded();
        }
    };
    welcomeOverlay_->onOpenFile = [safeThis]() { if (safeThis) { safeThis->closeWelcomeModal(); safeThis->openPatchDialog(); } };
    welcomeOverlay_->onOpenLearn = [safeThis]() { if (safeThis) { safeThis->closeWelcomeModal(); safeThis->openLearnTutorials(); } };
    welcomeOverlay_->onDismiss = [safeThis]() { if (safeThis) safeThis->closeWelcomeModal(); };
    addAndMakeVisible(*welcomeOverlay_);
    resized();
    welcomeOverlay_->setBounds(getLocalBounds());
    welcomeOverlay_->toFront(true);
}

void StudioEditor::closeWelcomeModal()
{
    retireOverlay(std::move(welcomeOverlay_));
}

void StudioEditor::showSettingsModal()
{
    hidePalette(); closeSettingsModal();
    settingsOverlay_ = std::make_unique<SettingsDialogComponent>(
        prefs_, processor_, &shortcuts_, StandaloneAudioBridge::getDeviceManager());
    juce::Component::SafePointer<StudioEditor> safeThis(this);
    settingsOverlay_->onPreferencesApplied = [safeThis]() { if (safeThis) safeThis->applyPreferences(); };
    settingsOverlay_->onRescanLibrary = [safeThis]() { if (safeThis) safeThis->presetBrowser_.refreshUserPresets(); };
    settingsOverlay_->onClose = [safeThis]() { if (safeThis) safeThis->closeSettingsModal(); };
    addAndMakeVisible(*settingsOverlay_);
    resized();
    settingsOverlay_->setBounds(getLocalBounds());
    settingsOverlay_->toFront(true);
}

void StudioEditor::closeSettingsModal()
{
    retireOverlay(std::move(settingsOverlay_));
}

void StudioEditor::openAssistDiffDialog(const std::string& prompt, const model::AssistExecutionOptions& opts)
{
    hidePalette(); closeAssistDiffDialog();
    assistDiffOverlay_ = std::make_unique<AssistDiffDialogComponent>(processor_, prefs_, prompt, opts);
    juce::Component::SafePointer<StudioEditor> safeThis(this);
    assistDiffOverlay_->onApplied = [safeThis](const model::AssistTurnRecord&) {
        if (!safeThis) return;
        safeThis->closeAssistDiffDialog();
        safeThis->datitIde_.refreshNodeList();
        safeThis->refreshFromDocument();
    };
    assistDiffOverlay_->onDismiss = [safeThis]() {
        if (safeThis) safeThis->closeAssistDiffDialog();
    };
    addAndMakeVisible(*assistDiffOverlay_);
    resized();
    assistDiffOverlay_->toFront(true);
}

void StudioEditor::closeAssistDiffDialog()
{
    retireOverlay(std::move(assistDiffOverlay_));
}

void StudioEditor::openStyleEditorModal(const std::filesystem::path& folder)
{
    hidePalette(); closeStyleEditorModal();
    styleEditorOverlay_ = std::make_unique<StyleEditorModalComponent>(prefs_, folder);
    juce::Component::SafePointer<StudioEditor> safeThis(this);
    styleEditorOverlay_->onSaved = [safeThis](const model::StyleProfile&) {
        if (!safeThis) return;
        if (safeThis->assistDrawer_)
            safeThis->assistDrawer_->reloadActiveStyleProfile();
    };
    styleEditorOverlay_->onDismiss = [safeThis]() {
        if (safeThis) safeThis->closeStyleEditorModal();
    };
    addAndMakeVisible(*styleEditorOverlay_);
    resized();
    styleEditorOverlay_->toFront(true);
}

void StudioEditor::closeStyleEditorModal()
{
    retireOverlay(std::move(styleEditorOverlay_));
}

} // namespace plugit::editor
