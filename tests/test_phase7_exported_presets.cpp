// Phase 7 Section B2 (tasks 7.38 - 7.41): the exported plugin lists its baked
// bank, applies the default preset once, and recalls presets through the
// existing parameter slots. No disk access and no graph reload.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "AllocGuard.h"
#include "plugit/export/ExportValidator.h"
#include "plugit/runtime/PlugitExportedProcessor.h"
#include <juce_events/juce_events.h>
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include <filesystem>
#include <memory>

using namespace plugit::exporter;
using namespace plugit::model;
using namespace plugit::nodes;
using namespace plugit::runtime;

namespace {

struct Fixture {
    NodeRegistry reg;
    PatchDocument doc;
    uint64_t oscId = 0;
};

std::unique_ptr<Fixture> makeFixture()
{
    auto f = std::make_unique<Fixture>();
    registerAllBuiltinNodes(f->reg);
    f->oscId = f->doc.addNode(f->reg, "osc.basic", 40.0f, 40.0f, false);
    REQUIRE(f->oscId != 0);

    auto addKnob = [&](const char* param, const char* exposedId, int32_t slot) {
        SceneWidgetModel w;
        w.kind = SceneWidgetKind::RotaryKnob;
        w.label = exposedId;
        w.binding.targetNodeId = f->oscId;
        w.binding.targetParamName = param;
        w.binding.exposedParamId = exposedId;
        w.binding.dawSlotIndex = slot;
        w.binding.label = exposedId;
        w.binding.minValue = 0.0f;
        w.binding.maxValue = 1.0f;
        w.binding.skew = 1.0f;
        REQUIRE(f->doc.addSceneWidget(std::move(w), false) != 0);
    };
    addKnob("level", "Level", 0);
    addKnob("pulseWidth", "Pulse Width", 1);
    return f;
}

ExportedPluginSpec makeSpec(Fixture& f)
{
    ExportRequest req;
    req.outputDir = std::filesystem::temp_directory_path() / "plugit_phase7_runtime_spec";
    const auto report = ExportValidator::validate(f.doc, req);

    ExportedPluginSpec spec;
    spec.pluginName = "Phase7FactoryBank";
    // string_view must outlive the processor that parses it.
    static std::string patchStorage;
    patchStorage = f.doc.toJson().dump();
    spec.patchJson = patchStorage;
    spec.registerNodesFn = &registerAllBuiltinNodes;
    for (const auto& p : report.exposedParameters) {
        spec.parameters.push_back(ExportedParamDesc{
            p.exposedParamId.c_str(), p.label.c_str(), p.targetNodeId, p.targetParamName.c_str(),
            p.minValue, p.maxValue, p.defaultValue, p.skew, p.unit.c_str(), p.step});
    }
    // The strings must outlive the processor; keep them in a static pool.
    static std::vector<std::string> pool;
    pool.clear();
    for (auto& d : spec.parameters) {
        pool.emplace_back(d.id);
        pool.emplace_back(d.displayName);
        pool.emplace_back(d.targetParamName);
        pool.emplace_back(d.unit);
    }
    size_t idx = 0;
    for (auto& d : spec.parameters) {
        d.id = pool[idx++].c_str();
        d.displayName = pool[idx++].c_str();
        d.targetParamName = pool[idx++].c_str();
        d.unit = pool[idx++].c_str();
    }

    spec.presets = {
        {"p1", "Bass", "Bass", "Plugit Factory", {{"Level", 0.2}, {"Pulse Width", 0.4}}},
        {"p2", "Lead", "Lead", "Plugit Factory", {{"Level", 0.9}, {"Pulse Width", 0.6}}},
    };
    spec.defaultPresetIndex = 0;
    return spec;
}

float paramValue(PlugitAudioProcessor& p, uint64_t nodeId, const char* name)
{
    return p.patchDocument().findNodeRecursive(nodeId)->params.at(name);
}

} // namespace

TEST_CASE("Phase 7: exported plugin exposes its compiled bank and recalls presets (7.38, 7.39, 7.43)",
          "[phase7][factory]")
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    auto f = makeFixture();
    auto spec = makeSpec(*f);
    PlugitExportedProcessor proc(std::move(spec));
    proc.prepareToPlay(48000.0, 256);

    const auto presets = proc.runtimeFactoryPresets();
    REQUIRE(presets.size() == 2);
    REQUIRE(presets[0].name == "Bass");
    REQUIRE(presets[1].category == "Lead");
    REQUIRE(proc.defaultRuntimeFactoryPresetIndex() == 0);

    // 7.41: the default preset was applied on the first prepareToPlay.
    REQUIRE(paramValue(proc, f->oscId, "level") == Catch::Approx(0.2f).margin(1.0e-5));
    REQUIRE(paramValue(proc, f->oscId, "pulseWidth") == Catch::Approx(0.4f).margin(1.0e-5));

    // 7.39: recall runs on the message thread and updates the same slots.
    REQUIRE(proc.applyRuntimeFactoryPreset("p1")); // same preset as the default: safe re-apply
    REQUIRE(proc.applyRuntimeFactoryPreset("p2"));
    REQUIRE(paramValue(proc, f->oscId, "level") == Catch::Approx(0.9f).margin(1.0e-5));
    REQUIRE(paramValue(proc, f->oscId, "pulseWidth") == Catch::Approx(0.6f).margin(1.0e-5));

    // Unknown ids are refused, not guessed.
    REQUIRE_FALSE(proc.applyRuntimeFactoryPreset("missing"));
    REQUIRE(paramValue(proc, f->oscId, "level") == Catch::Approx(0.9f).margin(1.0e-5));

    // 7.42: the header shows the recalled preset and clears once a control
    // moves away from the stored values.
    REQUIRE(proc.activeFactoryPresetName() == "Lead");
    {
        juce::AudioProcessorParameter* levelParam = nullptr;
        for (auto* p : proc.getParameters())
            if (p != nullptr && p->getName(32) == "Level")
                levelParam = p;
        REQUIRE(levelParam != nullptr);
        levelParam->setValueNotifyingHost(0.31f);
    }
    REQUIRE(proc.activeFactoryPresetName().empty());
    REQUIRE(proc.applyRuntimeFactoryPreset("p2"));
    REQUIRE(proc.activeFactoryPresetName() == "Lead");

    // 7.44: 100 recalls during processing, each block allocation-free.
    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;
    for (int block = 0; block < 8; ++block) {
        buffer.clear();
        proc.processBlock(buffer, midi);
    }
    for (int i = 0; i < 100; ++i) {
        REQUIRE(proc.applyRuntimeFactoryPreset((i & 1) ? "p2" : "p1"));
        buffer.clear();
        plugit::testing::ScopedNoAllocs guard;
        proc.processBlock(buffer, midi);
        REQUIRE(guard.count() == 0);
    }
    // The last recall (i = 99 -> p2) is still the live preset name.
    REQUIRE(proc.activeFactoryPresetName() == "Lead");
}

TEST_CASE("Phase 7: a host-restored state wins over the default preset (7.41, 7.45)",
          "[phase7][factory]")
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    auto f = makeFixture();
    auto spec = makeSpec(*f);
    PlugitExportedProcessor source(std::move(spec));
    source.prepareToPlay(48000.0, 256);

    // Host edits arrive through the parameter slot, not the patch directly.
    juce::AudioProcessorParameter* levelParam = nullptr;
    for (auto* p : source.getParameters()) {
        if (p != nullptr && p->getName(32) == "Level")
            levelParam = p;
    }
    REQUIRE(levelParam != nullptr);
    levelParam->setValueNotifyingHost(0.77f);
    juce::MemoryBlock state;
    source.getStateInformation(state);

    auto spec2 = makeSpec(*f);
    PlugitExportedProcessor restored(std::move(spec2));
    restored.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    restored.prepareToPlay(48000.0, 256);

    // 7.45: host state carries live values, so the default preset must not
    // overwrite what the user heard.
    REQUIRE(paramValue(restored, f->oscId, "level") == Catch::Approx(0.77f).margin(1.0e-4));
}
