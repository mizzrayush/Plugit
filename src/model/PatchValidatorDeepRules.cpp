#include "plugit/model/PatchValidator.h"
#include "PatchBuilderHelper.h"
#include "plugit/core/datit/DatitCompilerFrontend.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_set>

namespace plugit::model::detail {

namespace {

bool isContainerType(std::string_view typeId) noexcept
{
    return typeId == "mod.subgraph" || typeId == "core.macro_group"
        || typeId == "mod.module" || typeId == "mod.poly_module"
        || typeId == "mod.parallel_module";
}

bool isFeedbackNodeType(std::string_view typeId) noexcept
{
    return typeId == "fx.delay" || typeId == "fx.fdn_reverb"
        || typeId == "fx.shimmer_fdn" || typeId == "fx.flanger"
        || typeId == "fx.phaser" || typeId == "fx.comb_chorus";
}

bool subgraphHasAudioExit(const PatchDocument& sub) noexcept
{
    for (const auto& n : sub.nodes()) {
        if (n.typeId == "core.audio_out" || n.typeId == "poly.audio_out" || n.typeId == "core.cv_out" || n.typeId == "core.midi_out")
            return true;
    }
    return false;
}

uint64_t findBestAudioProducerInSub(const PatchDocument& sub, const nodes::NodeRegistry& registry) noexcept
{
    uint64_t bestId = 0;
    for (const auto& n : sub.nodes()) {
        if (n.typeId == "core.audio_out" || n.typeId == "poly.audio_out")
            continue;
        const auto* meta = registry.find(n.typeId);
        if (!meta)
            continue;
        for (const auto& port : meta->ports) {
            if (port.isOutput && port.type == core::SignalType::Audio) {
                bestId = n.id;
                break;
            }
        }
    }
    return bestId;
}

bool isSlotUsed(const std::unordered_set<int32_t>& used, int32_t s) noexcept
{
    return used.find(s) != used.end();
}

int32_t nextFreeSlot(std::unordered_set<int32_t>& used) noexcept
{
    for (int32_t s = 0; s < 128; ++s) {
        if (!isSlotUsed(used, s)) {
            used.insert(s);
            return s;
        }
    }
    return -1;
}

void validateDeepTree(
    const PatchDocument& doc,
    std::vector<PatchDiagnosticItem>& diags)
{
    // 1. Check Datit VM bytecode syntax + line diagnostics
    for (const auto& n : doc.nodes()) {
        if (n.typeId == "datit.vm") {
            std::string src;
            if (n.state.is_object() && n.state.contains("source") && n.state["source"].is_string())
                src = n.state["source"].get<std::string>();
            else if (n.state.is_object() && n.state.contains("code") && n.state["code"].is_string())
                src = n.state["code"].get<std::string>();
            else if (n.processor)
                src = std::string(n.processor->getProgramSource());
            if (src.empty())
                continue;
            const auto fe = core::datit::DatitCompilerFrontend::compileSource(src);
            if (!fe.success) {
                uint32_t lineNum = 1;
                std::string msg = "Datit program compile error.";
                for (const auto& d : fe.diagnostics.items()) {
                    if (d.severity == core::datit::DiagnosticSeverity::Error) {
                        lineNum = std::max(1u, d.span.begin.line);
                        msg = d.message;
                        break;
                    }
                }
                diags.push_back({ValidationSeverity::Error, "DATIT_SYNTAX", n.id, 0, lineNum, n.label, msg, false});
            }
        }

        // 2. DAC saturation gain hazard on master outputs
        if (n.typeId == "core.audio_out") {
            const float gain = n.params.contains("gain") ? n.params.at("gain") : 1.0f;
            if (gain > 1.65f) {
                diags.push_back({ValidationSeverity::Warning, "DAC_SATURATION_GAIN", n.id, 0, 0, n.label,
                                 "Master Audio Out gain above 1.65 risks digital DAC saturation.", false});
            }
        }

        // 3. Runaway / near-unity feedback instability check
        if (isFeedbackNodeType(n.typeId) && n.params.contains("feedback")) {
            if (n.params.at("feedback") >= 0.992f) {
                diags.push_back({ValidationSeverity::Warning, "RUNAWAY_FEEDBACK", n.id, 0, 0, n.label,
                                 "Feedback >= 0.992 risks self-oscillation/runaway buildup.", false});
            }
        }

        // 4. Container subgraph contract checks
        if (isContainerType(n.typeId)) {
            if (!n.subgraph || n.subgraph->nodes().empty()) {
                diags.push_back({ValidationSeverity::Warning, "SUBGRAPH_EMPTY_IO", n.id, 0, 0, n.label,
                                 "Container node has an empty subgraph.", false});
            } else if (!subgraphHasAudioExit(*n.subgraph)) {
                const ValidationSeverity sev = (n.typeId == "mod.poly_module")
                    ? ValidationSeverity::Error : ValidationSeverity::Warning;
                diags.push_back({sev,
                                 (n.typeId == "mod.poly_module") ? "POLY_MISSING_AUDIO_OUT" : "SUBGRAPH_EMPTY_IO",
                                 n.id, 0, 0, n.label,
                                 "Subgraph has no output sink (core.audio_out / poly.audio_out / core.cv_out).", false});
            }
        }

        if (n.subgraph)
            validateDeepTree(*n.subgraph, diags);
    }

    // 5. Scene3D pitch-black scene check (scene3d.view + shapes without scene3d.light)
    bool has3dView = false;
    bool has3dGeometry = false;
    bool has3dLight = false;
    uint64_t viewId = 0;
    for (const auto& n : doc.nodes()) {
        if (n.typeId == "scene3d.view" || n.typeId == "scene3d.world") {
            has3dView = true;
            viewId = n.id;
        } else if (n.typeId == "scene3d.light") {
            has3dLight = true;
        } else if (n.typeId == "scene3d.shape" || n.typeId == "scene3d.mesh" || n.typeId == "scene3d.particles") {
            has3dGeometry = true;
        }
    }
    if (has3dView && has3dGeometry && !has3dLight) {
        diags.push_back({ValidationSeverity::Warning, "SCENE3D_UNLIT_DARKNESS", viewId, 0, 0, "3D View",
                         "3D scene contains geometry without any scene3d.light source.", false});
    }
}

void validateDuplicateDawSlots(
    const PatchDocument& doc,
    std::vector<PatchDiagnosticItem>& diags)
{
    std::unordered_set<int32_t> seenSlots;
    for (const auto& w : doc.scene().widgets) {
        if (w.binding.dawSlotIndex >= 0) {
            if (!seenSlots.insert(w.binding.dawSlotIndex).second) {
                diags.push_back({ValidationSeverity::Warning, "DUPLICATE_DAW_SLOT", w.binding.targetNodeId, 0, 0, w.label,
                                 "Duplicate DAW automation slot index " + std::to_string(w.binding.dawSlotIndex) + " on Front Panel.", false});
            }
        }
        if (w.bindingY.dawSlotIndex >= 0) {
            if (!seenSlots.insert(w.bindingY.dawSlotIndex).second) {
                diags.push_back({ValidationSeverity::Warning, "DUPLICATE_DAW_SLOT", w.bindingY.targetNodeId, 0, 0, w.label,
                                 "Duplicate DAW automation slot index " + std::to_string(w.bindingY.dawSlotIndex) + " (Y axis).", false});
            }
        }
    }
    for (const auto& b : doc.bindings()) {
        if (b.dawSlotIndex >= 0) {
            if (!seenSlots.insert(b.dawSlotIndex).second) {
                diags.push_back({ValidationSeverity::Warning, "DUPLICATE_DAW_SLOT", b.targetNodeId, 0, 0, b.label,
                                 "Duplicate legacy DAW automation slot index " + std::to_string(b.dawSlotIndex) + ".", false});
            }
        }
    }
}

bool repairDeepTree(
    PatchDocument& doc,
    const nodes::NodeRegistry& registry,
    std::vector<PatchDiagnosticItem>& fixLog)
{
    bool mutated = false;

    for (size_t i = 0; i < doc.nodes().size(); ++i) {
        const auto& n = doc.nodes()[i];

        if (n.typeId == "core.audio_out") {
            const float gain = n.params.contains("gain") ? n.params.at("gain") : 1.0f;
            if (gain > 1.65f) {
                doc.setNodeParam(n.id, "gain", 1.0f, false);
                fixLog.push_back({ValidationSeverity::Info, "DAC_SATURATION_GAIN", n.id, 0, 0, n.label,
                                  "Clamped excessive Master Audio Out gain to 1.0.", true});
                mutated = true;
            }
        }

        if (isFeedbackNodeType(n.typeId) && n.params.contains("feedback") && n.params.at("feedback") >= 0.992f) {
            doc.setNodeParam(n.id, "feedback", 0.92f, false);
            fixLog.push_back({ValidationSeverity::Info, "RUNAWAY_FEEDBACK", n.id, 0, 0, n.label,
                              "Clamped near-unity feedback loop gain to 0.92.", true});
            mutated = true;
        }

        if (isContainerType(n.typeId)) {
            if (auto* mutNode = doc.findNode(n.id); mutNode && mutNode->subgraph && !mutNode->subgraph->nodes().empty()
                && !subgraphHasAudioExit(*mutNode->subgraph)) {
                const uint64_t bestProd = findBestAudioProducerInSub(*mutNode->subgraph, registry);
                if (bestProd != 0) {
                    const std::string sinkType = (n.typeId == "mod.poly_module") ? "poly.audio_out" : "core.audio_out";
                    const uint64_t sinkId = mutNode->subgraph->addNode(registry, sinkType, 620.0f, 100.0f, false);
                    connectAudioPair(*mutNode->subgraph, registry, bestProd, sinkId);
                    fixLog.push_back({ValidationSeverity::Info,
                                      (n.typeId == "mod.poly_module") ? "POLY_MISSING_AUDIO_OUT" : "SUBGRAPH_EMPTY_IO",
                                      n.id, 0, 0, n.label,
                                      "Inserted & wired missing subgraph audio exit sink.", true});
                    mutated = true;
                }
            }
        }

        if (auto* mutNode = doc.findNode(n.id); mutNode && mutNode->subgraph) {
            if (repairDeepTree(*mutNode->subgraph, registry, fixLog))
                mutated = true;
        }
    }

    // Add missing warm key light for 3D scenes with geometry
    bool has3dView = false, has3dGeometry = false, has3dLight = false;
    uint64_t viewId = 0;
    for (const auto& n : doc.nodes()) {
        if (n.typeId == "scene3d.view" || n.typeId == "scene3d.world") { has3dView = true; viewId = n.id; }
        else if (n.typeId == "scene3d.light") has3dLight = true;
        else if (n.typeId == "scene3d.shape" || n.typeId == "scene3d.mesh" || n.typeId == "scene3d.particles") has3dGeometry = true;
    }
    if (has3dView && has3dGeometry && !has3dLight && registry.find("scene3d.light") != nullptr) {
        const uint64_t lightId = doc.addNode(registry, "scene3d.light", 520.0f, 340.0f, false);
        doc.setNodeParam(lightId, "intensity", 2.8f, false);
        connectNodes(doc, registry, lightId, "lightOut", core::SignalType::SceneObject, viewId, "objectsIn");
        fixLog.push_back({ValidationSeverity::Info, "SCENE3D_UNLIT_DARKNESS", lightId, 0, 0, "Auto Key Light",
                          "Inserted warm key scene3d.light wired to scene3d.view.", true});
        mutated = true;
    }

    return mutated;
}

bool repairDuplicateDawSlots(PatchDocument& doc, std::vector<PatchDiagnosticItem>& fixLog)
{
    bool mutated = false;
    std::unordered_set<int32_t> usedSlots;

    // First pass records unique valid slots; second assigns collisions deterministically
    for (auto& w : doc.scene().widgets) {
        if (w.binding.dawSlotIndex >= 0) {
            if (!usedSlots.insert(w.binding.dawSlotIndex).second) {
                const int32_t oldSlot = w.binding.dawSlotIndex;
                w.binding.dawSlotIndex = nextFreeSlot(usedSlots);
                fixLog.push_back({ValidationSeverity::Info, "DUPLICATE_DAW_SLOT", w.binding.targetNodeId, 0, 0, w.label,
                                  "Reassigned duplicate DAW slot " + std::to_string(oldSlot) + " -> " + std::to_string(w.binding.dawSlotIndex), true});
                mutated = true;
            }
        }
        if (w.bindingY.dawSlotIndex >= 0) {
            if (!usedSlots.insert(w.bindingY.dawSlotIndex).second) {
                const int32_t oldSlot = w.bindingY.dawSlotIndex;
                w.bindingY.dawSlotIndex = nextFreeSlot(usedSlots);
                fixLog.push_back({ValidationSeverity::Info, "DUPLICATE_DAW_SLOT", w.bindingY.targetNodeId, 0, 0, w.label,
                                  "Reassigned duplicate Y-axis DAW slot " + std::to_string(oldSlot) + " -> " + std::to_string(w.bindingY.dawSlotIndex), true});
                mutated = true;
            }
        }
    }

    // Also update legacy binding records via public addOrUpdateBinding
    std::vector<ParameterBindingModel> repairedBindings;
    for (const auto& b : doc.bindings()) {
        if (b.dawSlotIndex >= 0 && !usedSlots.insert(b.dawSlotIndex).second) {
            auto copy = b;
            copy.dawSlotIndex = nextFreeSlot(usedSlots);
            repairedBindings.push_back(copy);
            fixLog.push_back({ValidationSeverity::Info, "DUPLICATE_DAW_SLOT", b.targetNodeId, 0, 0, b.label,
                              "Reassigned duplicate binding DAW slot " + std::to_string(b.dawSlotIndex) + " -> " + std::to_string(copy.dawSlotIndex), true});
            mutated = true;
        }
    }
    for (auto& rb : repairedBindings)
        doc.addOrUpdateBinding(std::move(rb), false);

    return mutated;
}

} // namespace

void runDeepValidationRules(
    const PatchDocument& doc,
    const nodes::NodeRegistry&,
    std::vector<PatchDiagnosticItem>& diagnostics)
{
    validateDeepTree(doc, diagnostics);
    validateDuplicateDawSlots(doc, diagnostics);
}

bool runDeepRepairRules(
    PatchDocument& doc,
    const nodes::NodeRegistry& registry,
    std::vector<PatchDiagnosticItem>& fixLog)
{
    bool mutated = repairDeepTree(doc, registry, fixLog);
    if (repairDuplicateDawSlots(doc, fixLog))
        mutated = true;
    return mutated;
}

} // namespace plugit::model::detail
