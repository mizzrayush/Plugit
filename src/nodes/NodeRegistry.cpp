#include "plugit/nodes/NodeRegistry.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/DatitVmNode.h"
#include "plugit/nodes/SelectiveNodes.h"

namespace plugit::nodes {

const char* NodeRegistry::internString(const char* s)
{
    if (s == nullptr || s[0] == '\0')
        return "";
    if (!stringPool_)
        stringPool_ = std::make_shared<std::deque<std::string>>();
    stringPool_->emplace_back(s);
    return stringPool_->back().c_str();
}

void NodeRegistry::registerNode(NodeMetadata meta, FactoryFn factory)
{
    for (auto& port : meta.ports)
        port.name = internString(port.name);
    for (auto& pd : meta.parameters) {
        pd.id = internString(pd.id);
        pd.displayName = internString(pd.displayName);
        pd.unit = internString(pd.unit);
        pd.choiceLabels = internString(pd.choiceLabels);
    }
    const std::string key = meta.typeId;
    if (!entries_.contains(key))
        orderedTypeIds_.push_back(key);
    entries_[key] = Entry{std::move(meta), std::move(factory)};
}

std::unique_ptr<core::NodeProcessor> NodeRegistry::create(std::string_view typeId) const
{
    const auto it = entries_.find(std::string(typeId));
    if (it == entries_.end())
        return nullptr;
    return it->second.factory();
}

const NodeMetadata* NodeRegistry::find(std::string_view typeId) const noexcept
{
    const auto it = entries_.find(std::string(typeId));
    if (it == entries_.end())
        return nullptr;
    return &it->second.meta;
}

bool NodeRegistry::contains(std::string_view typeId) const noexcept
{
    return entries_.contains(std::string(typeId));
}

std::vector<const NodeMetadata*> NodeRegistry::allMetadata() const
{
    std::vector<const NodeMetadata*> out;
    out.reserve(orderedTypeIds_.size());
    for (const auto& id : orderedTypeIds_) {
        if (const auto it = entries_.find(id); it != entries_.end())
            out.push_back(&it->second.meta);
    }
    return out;
}

void registerCore35Nodes(NodeRegistry& registry)
{
    registerIoNodes(registry);
    registerOscillatorNodes(registry);
    registerFilterNodes(registry);
    registerModulationNodes(registry);
    registerUtilityMathNodes(registry);
    registerEffectNodes(registry);
    registerMidiDataNodes(registry);
}

void registerExtended45Nodes(NodeRegistry& registry)
{
    registerOscillatorNodes2(registry);
    registerFilterNodes2(registry);
    registerModulationNodes2(registry);
    registerUtilityMathNodes2(registry);
    registerEffectNodes2(registry);
    registerMidiDataNodes2(registry);
}

void registerAllBuiltinNodes(NodeRegistry& registry)
{
    registerCore35Nodes(registry);
    registerExtended45Nodes(registry);
    registerPolyNodes(registry);
    registerSubgraphIoNodes(registry);
    registerDatitNodes(registry);
    registerAdvancedDspNodes(registry);
    registerAdvancedDspNodes2(registry);
    registerPrimitiveOpNodes(registry);
    registerDatitLibraryNodes(registry);
    registerUiWidgetNodes(registry);
    registerUiWidgetNodes2(registry);
    registerSceneNodes2D(registry);
    registerSceneNodesControls(registry);
    registerSceneNodes3D(registry);
    registerSceneNodesSurface(registry);
    registerSceneNodesPhysicsSpatial(registry);
    registerSceneNodesGameWorlds(registry);
    registerHostNodes(registry);
    registerContainerNodes6B(registry);
    registerBusNodes6B(registry);
    registerAnalysisNodes6B(registry);
    registerDistortionDynamicsNodes6BPart1(registry);
    registerDistortionDynamicsNodes6BPart2(registry);
    registerConvolverAndReverbNodes6B(registry);
    registerSpectralAndTapeFxNodes6B(registry);
    registerSpecialtyFilterNodes6B(registry);
    registerInstrumentMacroNodes6B(registry);
    registerSamplerClipPartialsNodes6B(registry);
    registerModAndMicrotonalNodes6BPart1(registry);
    registerModAndMicrotonalNodes6BPart2(registry);
    registerMidiUtilityNodes6BPart1(registry);
    registerMidiUtilityNodes6BPart2(registry);
    registerMidiGenerativeNodes6B(registry);
    registerCompositionalNodes6B(registry);
    registerClockSequencerNodes6B(registry);
    registerRoutingMatrixNodes6B(registry);
    registerTextLogicNodes6BPart1(registry);
    registerTextLogicNodes6BPart2(registry);
    registerSystemUtilNodes6B(registry);
    registerFlagshipParityNodes6B(registry);
    register_util_recorder(registry);
    register_util_audio_player(registry);
    register_util_folder_list(registry);
    register_util_file_info(registry);
    register_midi_mpe_out(registry);
    register_core_audio_out_bus(registry);
    register_flt_linear_phase_eq(registry);
    register_flt_dynamic_eq_24(registry);
    register_fx_stretch_pitch(registry);
    register_fx_neural_amp(registry);
    register_ml_onnx_runtime(registry);
    register_gen_multisampler(registry);
    register_ara_clip_reader(registry);
    register_ara_pitch_editor(registry);
    register_ara_time_align(registry);
    register_ara_harmony_gen(registry);
}

bool registerNodeById(NodeRegistry& registry, std::string_view typeId)
{
    if (registry.contains(typeId))
        return true;

    NodeRegistry full;
    registerAllBuiltinNodes(full);
    const auto* meta = full.find(typeId);
    if (meta == nullptr)
        return false;

    const std::string idCopy(typeId);
    registry.registerNode(*meta, [idCopy]() {
        NodeRegistry tmp;
        registerAllBuiltinNodes(tmp);
        return tmp.create(idCopy);
    });
    return true;
}

} // namespace plugit::nodes
