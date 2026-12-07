#pragma once
#include <juce_core/juce_core.h>
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/NodeRegistry.h"
#include <string>
#include <vector>

namespace plugit::editor {

struct NodeHelpLesson {
    std::string typeId;
    std::string summary;
    std::vector<std::string> numberedSteps;
    bool loadedFromDiskAsset = false;
};

/**
 * @brief Resolves interactive playable help patches for every Plugit node (Phase 5.35/5.36).
 * Loads authored .plugit tutorial patches from assets/help/<typeId>.plugit when available,
 * and synthesizes complete signal-matched playable tutorial graphs for all 256 built-in nodes.
 */
class NodeHelpCatalog {
public:
    static juce::File findHelpAssetsDir();
    static NodeHelpLesson buildPlayableHelpPatch(
        const std::string& typeId,
        const nodes::NodeRegistry& registry,
        model::PatchDocument& outDoc);
};

} // namespace plugit::editor
