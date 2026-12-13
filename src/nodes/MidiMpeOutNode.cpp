#include "plugit/nodes/MpeOutNode.h"
#include "plugit/nodes/SelectiveNodes.h"

// Phase 7 Section F (7.120): catalog registration for `midi.mpe_out`.
namespace plugit::nodes {

void register_midi_mpe_out(NodeRegistry& r)
{
    r.registerType<MpeOutNode>("MPE Out", "MIDI Processors");
}

} // namespace plugit::nodes
