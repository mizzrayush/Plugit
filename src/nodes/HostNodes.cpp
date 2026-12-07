#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/nodes/Vst3HostNode.h"

namespace plugit::nodes {

void register_host_vst3(NodeRegistry& registry)
{
    Vst3HostNode proto;
    NodeMetadata meta;
    meta.typeId = "host.vst3";
    meta.displayName = "VST3 Host";
    meta.category = "Plugins";
    for (const auto& p : proto.getPorts()) meta.ports.push_back(p);
    for (const auto& pm : proto.getParameters()) meta.parameters.push_back(pm);
    registry.registerNode(std::move(meta), []() {
        return std::make_unique<Vst3HostNode>();
    });
}

void registerHostNodes(NodeRegistry& registry)
{
    register_host_vst3(registry);
}

} // namespace plugit::nodes
