#include "plugit/nodes/AudioPlayerNode.h"
#include "plugit/nodes/SelectiveNodes.h"

// Phase 7 Section D (7.87): catalog registration for `util.audio_player`.
namespace plugit::nodes {

void register_util_audio_player(NodeRegistry& r)
{
    r.registerType<AudioPlayerNode>("Audio Player", "Samplers & Clips");
}

} // namespace plugit::nodes
