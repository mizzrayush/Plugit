#include "plugit/nodes/FolderListNode.h"
#include "plugit/nodes/SelectiveNodes.h"

// Phase 7 Section E (7.103): catalog registration for `util.folder_list`.
namespace plugit::nodes {

void register_util_folder_list(NodeRegistry& r)
{
    r.registerType<FolderListNode>("Folder List", "Utilities");
}

} // namespace plugit::nodes
