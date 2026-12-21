#include <catch2/catch_test_macros.hpp>
#include "plugit/editor/InlineOnnxNodeView.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <juce_events/juce_events.h>
#include <filesystem>
#include <fstream>
#include <mutex>

using namespace plugit::editor;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::runtime;

TEST_CASE("InlineOnnxNodeView zero-overlap card layout & help patch compile check", "[onnx]")
{
    juce::ScopedJuceInitialiser_GUI gui;
    PlugitAudioProcessor proc;
    registerAllBuiltinNodes(proc.registry());

    uint64_t nid = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        proc.patchDocument().clear(false);
        nid = proc.patchDocument().addNode(proc.registry(), "ml.onnx_runtime", 100, 100, false);
    }

    InlineOnnxNodeView card(proc, nid);
    card.setSize(320, 140);
    card.resized();
    REQUIRE_FALSE(card.hasAnyChildOverlap());
    REQUIRE(card.badgeText() == "ONNX");

    card.setSize(336, 140);
    card.resized();
    REQUIRE_FALSE(card.hasAnyChildOverlap());

    // Help patch loads and compiles cleanly
    const auto helpPath = std::filesystem::path(PLUGIT_REPO_ROOT) / "assets" / "help" / "ml.onnx_runtime.plugit";
    std::ifstream hfs(helpPath);
    REQUIRE(hfs.good());
    PatchDocument hDoc;
    REQUIRE(hDoc.fromJson(nlohmann::json::parse(hfs), proc.registry()));
    const auto hRes = hDoc.compile(48000.0, plugit::core::kSubBlockSize, proc.registry());
    REQUIRE(hRes.success);
    REQUIRE(hRes.tape != nullptr);
}
