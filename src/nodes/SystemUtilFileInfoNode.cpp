#include "plugit/nodes/FileInfoNode.h"
#include "plugit/nodes/SelectiveNodes.h"

// Phase 7 Section E (7.107): catalog registration for `util.file_info`.
namespace plugit::nodes {

void register_util_file_info(NodeRegistry& r)
{
    r.registerType<FileInfoNode>("File Info", "Utilities");
}

} // namespace plugit::nodes
