#include "plugit/editor/NodeInspectorComponent.h"
#include "plugit/model/FactoryModuleLibrary6B.h"
#include <algorithm>
#include <filesystem>

namespace plugit::editor {

void NodeInspectorComponent::saveCurrentAsNodePreset()
{
    if (!prefs_ || inspectedNodeId_ == 0) return;
    std::string typeId;
    std::unordered_map<std::string, float> params;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        if (const auto* nm = processor_.patchDocument().findNodeRecursive(inspectedNodeId_)) {
            typeId = nm->typeId;
            if (nm->processor) {
                for (const auto& pd : nm->processor->getParameters()) {
                    const auto it = nm->params.find(pd.id);
                    params[pd.id] = (it != nm->params.end()) ? it->second : pd.defaultValue;
                }
            }
        }
    }
    if (typeId.empty()) return;
    auto name = newPresetNameEdit_.getText().trim().toStdString();
    if (name.empty())
        name = "User Preset " + std::to_string(prefs_->presetsForNode(typeId).size() + 1);
    prefs_->saveNodePreset(typeId, name, std::move(params));
    newPresetNameEdit_.setText("", juce::dontSendNotification);
    refreshNodePresetsCombo(typeId);
}

void NodeInspectorComponent::refreshNodePresetsCombo(const std::string& typeId)
{
    nodePresetCombo_.clear(juce::dontSendNotification);
    if (!prefs_ || typeId.empty()) return;
    int pid = 1;
    for (const auto& p : prefs_->presetsForNode(typeId))
        nodePresetCombo_.addItem(p.isFavorite ? ("* " + juce::String(p.name)) : juce::String(p.name), pid++);
}

void NodeInspectorComponent::refreshModuleMorphBar(const model::NodeModel& nm)
{
    mprstList_.clear();
    mprstACombo_.clear(juce::dontSendNotification);
    mprstBCombo_.clear(juce::dontSendNotification);

    for (const auto& sp : model::FactoryModuleLibrary6B::allSpecs()) {
        if (sp.name == nm.label || sp.primaryNodeTypeId == nm.typeId) {
            auto fps = model::FactoryModuleLibrary6B::factoryPresetsForSpec(sp.id, processor_.registry());
            for (auto& fp : fps)
                mprstList_.push_back(std::move(fp));
            break;
        }
    }
    if (prefs_) {
        const auto root = std::filesystem::path(prefs_->resolvedNodePresetsDir().getFullPathName().toStdString());
        for (const auto& path : model::ModulePackager::scanModulePresetsForTitle(root, nm.label)) {
            model::ModulePresetArchive arc;
            if (model::ModulePackager::loadModulePreset(path, arc))
                mprstList_.push_back(std::move(arc));
        }
    }

    const bool isContainer = (nm.subgraph != nullptr || nm.typeId == "mod.module"
                              || nm.typeId == "mod.poly_module" || nm.typeId == "mod.parallel_module"
                              || nm.typeId == "core.poly_container" || nm.typeId == "core.macro_group");
    hasModuleMorphBar_ = isContainer || !mprstList_.empty();

    for (size_t i = 0; i < mprstList_.size(); ++i) {
        const int id = static_cast<int>(i) + 1;
        mprstACombo_.addItem(mprstList_[i].presetName, id);
        mprstBCombo_.addItem(mprstList_[i].presetName, id);
    }
    if (!mprstList_.empty()) {
        mprstACombo_.setSelectedId(1, juce::dontSendNotification);
        mprstBCombo_.setSelectedId(mprstList_.size() > 1 ? 2 : 1, juce::dontSendNotification);
    }

    for (juce::Component* c : std::initializer_list<juce::Component*>{
             &mprstACombo_, &mprstBCombo_, &mprstMorphSlider_, &mprstValLbl_, &saveMprstBtn_})
    {
        c->setVisible(hasModuleMorphBar_);
    }
}

void NodeInspectorComponent::applyInspectorMorph(float morphT)
{
    if (inspectedNodeId_ == 0 || mprstList_.empty())
        return;
    const size_t ia = static_cast<size_t>(std::max(0, mprstACombo_.getSelectedId() - 1));
    const size_t ib = static_cast<size_t>(std::max(0, mprstBCombo_.getSelectedId() - 1));
    if (ia >= mprstList_.size() || ib >= mprstList_.size())
        return;

    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(processor_.modelMutex());
        changed = model::ModulePackager::morphModulePresets(
            processor_.patchDocument(), inspectedNodeId_,
            mprstList_[ia], mprstList_[ib], std::clamp(morphT, 0.0f, 1.0f), true);
    }
    if (changed) {
        processor_.recompileGraph();
        rebuildFields();
        if (onMutated) onMutated();
    }
}

} // namespace plugit::editor
