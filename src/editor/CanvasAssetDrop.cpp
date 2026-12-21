#include "plugit/editor/NodeCanvasComponent.h"
#include "plugit/model/ModulePackager.h"
#include "plugit/nodes/DatitVmNode.h"
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>

namespace plugit::editor {

bool NodeCanvasComponent::isInterestedInFileDrag(const juce::StringArray& files)
{
    for (const auto& f : files) {
        const juce::File jf(f);
        if (jf.isDirectory())
            return true;
        const auto ext = jf.getFileExtension().toLowerCase();
        if (ext == ".wav" || ext == ".aif" || ext == ".aiff" || ext == ".flac"
            || ext == ".ogg" || ext == ".mp3"
            || ext == ".sfz" || ext == ".plugsamplepack"
            || ext == ".nam" || ext == ".aidax" || ext == ".json"
            || ext == ".scl" || ext == ".plugsubgraph"
            || ext == ".pluglook" || ext == ".plugit" || ext == ".plugitbundle"
            || ext == ".plugmod" || ext == ".plugmodpack" || ext == ".plugmprst")
            return true;
    }
    return false;
}

void NodeCanvasComponent::filesDropped(const juce::StringArray& files, int x, int y)
{
    if (files.isEmpty()) return;
    const juce::File file(files[0]);
    const auto ext = file.getFileExtension().toLowerCase();

    if (ext == ".plugit" || ext == ".plugitbundle") {
        if (onExternalPatchFileDropped)
            onExternalPatchFileDropped(file);
        return;
    }

    const auto worldPos = screenToWorld({static_cast<float>(x), static_cast<float>(y)});
    if (ext == ".plugsubgraph") {
        uint64_t nid = 0;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            nid = activeDocument().importSubgraphFromFile(
                file.getFullPathName().toStdString(), processor_.registry(),
                worldPos.x - 107.0f, worldPos.y - 40.0f, true);
        }
        if (nid != 0) {
            selectedNodeIds_.clear();
            selectedNodeIds_.insert(nid);
            processor_.recompileGraph();
            notifySelectionChanged();
            if (onGraphChanged) onGraphChanged();
            repaint();
        }
        return;
    }

    if (ext == ".pluglook") {
        try {
            std::ifstream ifs(file.getFullPathName().toStdString());
            const auto j = nlohmann::json::parse(ifs, nullptr, false);
            if (j.is_object()) {
                {
                    std::lock_guard<std::mutex> lock(processor_.modelMutex());
                    processor_.patchDocument().applyLookBundleJson(j, true);
                }
                processor_.recompileGraph();
                if (onGraphChanged) onGraphChanged();
                repaint();
            }
        } catch (...) {}
        return;
    }

    if (ext == ".plugmod") {
        model::PackagedModuleEntry entry;
        std::string err;
        if (model::ModulePackager::loadSingleModule(std::filesystem::path(file.getFullPathName().toStdString()), entry, &err)) {
            uint64_t nid = 0;
            {
                std::lock_guard<std::mutex> lock(processor_.modelMutex());
                nid = model::ModulePackager::instantiatePackagedModule(
                    activeDocument(), processor_.registry(), entry, worldPos.x - 107.0f, worldPos.y - 40.0f, true);
            }
            if (nid != 0) {
                selectedNodeIds_.clear();
                selectedNodeIds_.insert(nid);
                processor_.recompileGraph();
                notifySelectionChanged();
                if (onGraphChanged) onGraphChanged();
                repaint();
            }
        }
        return;
    }

    if (ext == ".plugmodpack") {
        model::ModulePackBundle bundle;
        std::string err;
        if (model::ModulePackager::loadModulePack(std::filesystem::path(file.getFullPathName().toStdString()), bundle, &err)) {
            uint64_t firstId = 0;
            {
                std::lock_guard<std::mutex> lock(processor_.modelMutex());
                auto& doc = activeDocument();
                doc.commitHistoryCheckpoint("Import .plugmodpack");
                for (size_t i = 0; i < bundle.modules.size(); ++i) {
                    const float col = static_cast<float>(i % 4) * 245.0f;
                    const float row = static_cast<float>(i / 4) * 145.0f;
                    const uint64_t nid = model::ModulePackager::instantiatePackagedModule(
                        doc, processor_.registry(), bundle.modules[i],
                        worldPos.x - 107.0f + col, worldPos.y - 40.0f + row, false);
                    if (firstId == 0 && nid != 0)
                        firstId = nid;
                }
            }
            if (firstId != 0) {
                selectedNodeIds_.clear();
                selectedNodeIds_.insert(firstId);
                processor_.recompileGraph();
                notifySelectionChanged();
                if (onGraphChanged) onGraphChanged();
                repaint();
            }
        }
        return;
    }

    if (ext == ".plugmprst") {
        model::ModulePresetArchive preset;
        std::string err;
        if (model::ModulePackager::loadModulePreset(std::filesystem::path(file.getFullPathName().toStdString()), preset, &err)) {
            uint64_t appliedId = 0;
            {
                std::lock_guard<std::mutex> lock(processor_.modelMutex());
                auto& doc = activeDocument();
                for (auto it = doc.nodes().rbegin(); it != doc.nodes().rend(); ++it) {
                    if (computeNodeLayout(*it).bounds.contains(worldPos)) {
                        if (model::ModulePackager::applyModulePreset(doc, it->id, preset, true))
                            appliedId = it->id;
                        break;
                    }
                }
                if (appliedId == 0 && !preset.targetTypeId.empty() && processor_.registry().find(preset.targetTypeId) != nullptr) {
                    const uint64_t nid = doc.addNode(processor_.registry(), preset.targetTypeId,
                                                     worldPos.x - 107.0f, worldPos.y - 40.0f, true);
                    if (nid != 0) {
                        (void)model::ModulePackager::applyModulePreset(doc, nid, preset, false);
                        appliedId = nid;
                    }
                }
            }
            if (appliedId != 0) {
                selectedNodeIds_.clear();
                selectedNodeIds_.insert(appliedId);
                processor_.recompileGraph();
                notifySelectionChanged();
                if (onGraphChanged) onGraphChanged();
                repaint();
            }
        }
        return;
    }

    if (file.isDirectory()) {
        const std::string dirStr = file.getFullPathName().toStdString();
        bool dirApplied = false;
        {
            std::lock_guard<std::mutex> lock(processor_.modelMutex());
            auto& doc = activeDocument();
            for (auto it = doc.nodes().rbegin(); it != doc.nodes().rend(); ++it) {
                if (it->typeId != "util.folder_list") continue;
                const auto layout = computeNodeLayout(*it);
                if (!layout.bounds.contains(worldPos)) continue;
                if (auto* nm = doc.findNode(it->id); nm && nm->processor) {
                    doc.commitHistoryCheckpoint();
                    if (nm->processor->setProgramSource(dirStr)) {
                        nm->state["source"] = dirStr;
                        nm->state["assetPath"] = dirStr;
                        dirApplied = true;
                    }
                }
                break;
            }
            if (!dirApplied) {
                const uint64_t nid = doc.addNode(processor_.registry(), "util.folder_list", worldPos.x - 107.0f, worldPos.y - 40.0f, true);
                if (auto* nm = doc.findNode(nid); nm && nm->processor) {
                    if (nm->processor->setProgramSource(dirStr)) {
                        nm->state["source"] = dirStr;
                        nm->state["assetPath"] = dirStr;
                    }
                    selectedNodeIds_.clear();
                    selectedNodeIds_.insert(nid);
                    dirApplied = true;
                }
            }
        }
        if (dirApplied) {
            processor_.recompileGraph();
            processor_.syncRuntimeFileLinks();
            notifySelectionChanged();
            if (onGraphChanged) onGraphChanged();
            repaint();
        }
        return;
    }

    const bool isAudioAsset = (ext == ".wav" || ext == ".aif" || ext == ".aiff" || ext == ".flac"
                               || ext == ".ogg" || ext == ".mp3");
    const bool isNeuralAsset = (ext == ".nam" || ext == ".aidax" || ext == ".json");
    const bool isOnnxAsset = (ext == ".onnx");
    const bool isMultisampleAsset = (ext == ".sfz" || ext == ".plugsamplepack");
    if (!isAudioAsset && !isNeuralAsset && !isOnnxAsset && !isMultisampleAsset && ext != ".scl") return;
    const std::string pathStr = file.getFullPathName().toStdString();
    bool applied = false;

    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        auto& doc = activeDocument();

        for (auto it = doc.nodes().rbegin(); it != doc.nodes().rend(); ++it) {
            const auto layout = computeNodeLayout(*it);
            if (!layout.bounds.contains(worldPos)) continue;
            if (ext == ".wav" && it->typeId == "datit.vm") {
                if (auto* nm = doc.findNode(it->id); nm && nm->processor) {
                    if (auto* vmNode = dynamic_cast<nodes::DatitVmNode*>(nm->processor.get());
                        vmNode && vmNode->feedCount() > 0)
                    {
                        doc.commitHistoryCheckpoint();
                        if (vmNode->triggerFeedFile(0, pathStr)) {
                            nm->state["lastFeedPath"] = pathStr;
                            applied = true;
                        }
                        break;
                    }
                }
            }
            if ((isAudioAsset && (it->typeId == "util.audio_player"
                                  || it->typeId == "gen.sampler"
                                  || it->typeId == "osc.wavetable_user"
                                  || it->typeId == "fx.convolver"
                                  || it->typeId == "fx.ir_loader"
                                  || it->typeId == "util.file_info"))
                || (isNeuralAsset && it->typeId == "fx.neural_amp")
                || (isOnnxAsset && it->typeId == "ml.onnx_runtime")
                || (isMultisampleAsset && it->typeId == "gen.multisampler")
                || (ext == ".scl" && it->typeId == "math.scala_quantize"))
            {
                if (auto* nm = doc.findNode(it->id); nm && nm->processor) {
                    doc.commitHistoryCheckpoint();
                    if (nm->processor->setProgramSource(pathStr)) {
                        nm->state["source"] = pathStr;
                        nm->state["assetPath"] = pathStr;
                        applied = true;
                    }
                }
                break;
            }
        }

        if (!applied) {
            const std::string spawnType = isAudioAsset
                ? ((ext == ".wav") ? "gen.sampler" : "util.audio_player")
                : (isMultisampleAsset ? "gen.multisampler"
                                      : (isOnnxAsset ? "ml.onnx_runtime"
                                                     : (isNeuralAsset ? "fx.neural_amp" : "math.scala_quantize")));
            const uint64_t nid = doc.addNode(processor_.registry(), spawnType, worldPos.x - 107.0f, worldPos.y - 40.0f, true);
            if (auto* nm = doc.findNode(nid); nm && nm->processor) {
                if (nm->processor->setProgramSource(pathStr)) {
                    nm->state["source"] = pathStr;
                    nm->state["assetPath"] = pathStr;
                }
                selectedNodeIds_.clear();
                selectedNodeIds_.insert(nid);
                applied = true;
            }
        }
    }

    if (applied) {
        processor_.recompileGraph();
        notifySelectionChanged();
        if (onGraphChanged) onGraphChanged();
        repaint();
    }
}

void NodeCanvasComponent::openAssetPickerForNode(uint64_t nodeId)
{
    std::string typeId;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (const auto* nm = activeDocument().findNode(nodeId))
            typeId = nm->typeId;
    }
    const bool isScala = (typeId == "math.scala_quantize" || typeId == "midi.scala_tune");
    const bool isPlayer = (typeId == "util.audio_player");
    const bool isNeural = (typeId == "fx.neural_amp");
    const bool isOnnx = (typeId == "ml.onnx_runtime");
    const bool isMultisample = (typeId == "gen.multisampler");
    assetChooser_ = std::make_unique<juce::FileChooser>(
        isScala ? "Load Scala Tuning (.scl)"
                : (isMultisample ? "Load Multisample Bank (.sfz, .plugsamplepack)"
                                 : (isOnnx ? "Load ONNX Model (.onnx)"
                                           : (isNeural ? "Load Neural Model (.nam, .aidax, .json)"
                                                       : (isPlayer ? "Load Audio File (.wav, .aif, .flac)" : "Load Audio Sample / Wavetable (.wav)")))),
        juce::File::getSpecialLocation(juce::File::userDocumentsDirectory),
        isScala ? "*.scl"
                : (isMultisample ? "*.sfz;*.plugsamplepack"
                                 : (isOnnx ? "*.onnx"
                                           : (isNeural ? "*.nam;*.aidax;*.json"
                                                       : (isPlayer ? "*.wav;*.aif;*.aiff;*.flac" : "*.wav")))));

    juce::Component::SafePointer<NodeCanvasComponent> safeThis(this);
    assetChooser_->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [safeThis, nodeId](const juce::FileChooser& fc) {
            if (safeThis == nullptr) return;
            const auto file = fc.getResult();
            if (!file.existsAsFile()) return;
            const std::string pathStr = file.getFullPathName().toStdString();
            bool ok = false;
            {
                std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
                if (auto* nm = safeThis->activeDocument().findNode(nodeId); nm && nm->processor) {
                    safeThis->activeDocument().commitHistoryCheckpoint();
                    if (nm->typeId == "datit.vm") {
                        if (auto* vmNode = dynamic_cast<nodes::DatitVmNode*>(nm->processor.get());
                            vmNode && vmNode->feedCount() > 0 && vmNode->triggerFeedFile(0, pathStr))
                        {
                            nm->state["lastFeedPath"] = pathStr;
                            ok = true;
                        }
                    } else if (nm->processor->setProgramSource(pathStr)) {
                        nm->state["source"] = pathStr;
                        nm->state["assetPath"] = pathStr;
                        ok = true;
                    }
                }
            }
            if (ok) {
                safeThis->processor_.recompileGraph();
                safeThis->notifySelectionChanged();
                if (safeThis->onGraphChanged) safeThis->onGraphChanged();
                safeThis->repaint();
            }
        });
}

void NodeCanvasComponent::openZoneEditorForNode(uint64_t nodeId)
{
    if (zoneEditorOverlay_) {
        removeChildComponent(zoneEditorOverlay_.get());
        zoneEditorOverlay_.reset();
    }
    juce::Component::SafePointer<NodeCanvasComponent> safeThis(this);
    zoneEditorOverlay_ = std::make_unique<MultisampleZoneEditorDialog>(processor_, nodeId);
    zoneEditorOverlay_->onClose = [safeThis]() {
        if (!safeThis) return;
        if (safeThis->zoneEditorOverlay_) {
            safeThis->removeChildComponent(safeThis->zoneEditorOverlay_.get());
            safeThis->zoneEditorOverlay_.reset();
        }
        safeThis->repaint();
    };
    zoneEditorOverlay_->onBankApplied = [safeThis]() {
        if (!safeThis) return;
        safeThis->processor_.recompileGraph();
        if (safeThis->onGraphChanged) safeThis->onGraphChanged();
        safeThis->repaint();
    };
    addAndMakeVisible(*zoneEditorOverlay_);
    zoneEditorOverlay_->setBounds(getLocalBounds().isEmpty() ? juce::Rectangle<int>(0, 0, 760, 520) : getLocalBounds());
    zoneEditorOverlay_->toFront(true);
}

void NodeCanvasComponent::openTextEditorForNode(uint64_t nodeId)
{
    juce::String initialText = "PLUGIT";
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (const auto* nm = activeDocument().findNode(nodeId); nm && nm->processor) {
            const auto src = nm->processor->getProgramSource();
            if (!src.empty()) initialText = juce::String(std::string(src));
        }
    }

    auto* aw = new juce::AlertWindow("Edit Widget Text", "Enter display text for ui.widget_text:", juce::MessageBoxIconType::NoIcon);
    aw->addTextEditor("labelText", initialText, "Display Text:");
    aw->addButton("Apply", 1, juce::KeyPress(juce::KeyPress::returnKey));
    aw->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));

    juce::Component::SafePointer<NodeCanvasComponent> safeThis(this);
    aw->enterModalState(true, juce::ModalCallbackFunction::create([safeThis, nodeId, aw](int result) {
        std::unique_ptr<juce::AlertWindow> deleter(aw);
        if (safeThis == nullptr || result != 1) return;
        const std::string newText = aw->getTextEditorContents("labelText").toStdString();
        {
            std::lock_guard<std::mutex> lock(safeThis->processor_.modelMutex());
            if (auto* nm = safeThis->activeDocument().findNode(nodeId); nm && nm->processor) {
                safeThis->activeDocument().commitHistoryCheckpoint();
                nm->processor->setProgramSource(newText);
                nm->state["source"] = newText;
            }
        }
        safeThis->notifySelectionChanged();
        if (safeThis->onGraphChanged) safeThis->onGraphChanged();
        safeThis->repaint();
    }));
}

} // namespace plugit::editor
