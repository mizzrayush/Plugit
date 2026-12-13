#include "plugit/nodes/RecorderNode.h"
#include "plugit/nodes/SelectiveNodes.h"

// Phase 7 Section C (tasks 7.49 / 7.77 / 7.78): catalog registration for the
// runtime WAV recorder. The node itself lives in `RecorderNode.h` so tests and
// future inspectors can drive it directly.

namespace plugit::nodes {

void register_util_recorder(NodeRegistry& r)
{
    r.registerType<RecorderNode>("Recorder", "Utility");
}

} // namespace plugit::nodes
