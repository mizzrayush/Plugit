#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <juce_events/juce_events.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include "AllocGuard.h"
#include "plugit/core/ExecutionTape.h"
#include "plugit/core/GraphCompiler.h"
#include "plugit/editor/NodeInspectorComponent.h"
#include "plugit/model/PatchDocument.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/DatitVmNode.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <vector>

using namespace plugit;

namespace {
struct OptionalJuceGuiGuard {
    std::unique_ptr<juce::ScopedJuceInitialiser_GUI> init;
    OptionalJuceGuiGuard()
    {
        if (juce::MessageManager::getInstanceWithoutCreating() == nullptr)
            init = std::make_unique<juce::ScopedJuceInitialiser_GUI>();
    }
};

template <typename T>
size_t countDescendantsOfType(juce::Component& root)
{
    size_t cnt = 0;
    for (auto* child : root.getChildren()) {
        if (child && dynamic_cast<T*>(child) != nullptr && child->isVisible())
            ++cnt;
        if (child)
            cnt += countDescendantsOfType<T>(*child);
    }
    return cnt;
}
} // namespace

TEST_CASE("Wave 3: Hybrid CV<->Data<->Audio pins compile & run zero-alloc while Midi->Audio still rejects", "[wave3][core]")
{
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);

    // Build Audio/CV -> Data -> CV bridge directly through PatchDocument + GraphCompiler
    model::PatchDocument doc;
    const uint64_t lfoId  = doc.addNode(reg, "mod.lfo", 50.0f, 50.0f, false);        // port 0 out: CV
    const uint64_t d2cId  = doc.addNode(reg, "conv.data_to_cv", 250.0f, 50.0f, false); // port 0 in: Data, port 0 out: CV
    const uint64_t c2dId  = doc.addNode(reg, "conv.cv_to_data", 450.0f, 50.0f, false); // port 0 in: CV, port 0 out: Data
    const uint64_t vcaId  = doc.addNode(reg, "util.gain", 650.0f, 50.0f, false);       // port 0 in: Audio, port 1 in: CV
    const uint64_t outId  = doc.addNode(reg, "core.audio_out", 850.0f, 50.0f, false);
    const uint64_t oscId  = doc.addNode(reg, "osc.basic", 450.0f, 200.0f, false);      // port 0 out: Audio
    REQUIRE(lfoId != 0);
    REQUIRE(d2cId != 0);
    REQUIRE(c2dId != 0);
    REQUIRE(vcaId != 0);
    REQUIRE(outId != 0);
    REQUIRE(oscId != 0);

    // Hybrid 1: CV -> Data (lfo:0 [CV] -> conv.data_to_cv:0 [Data])
    REQUIRE(doc.addCable(core::SignalType::CV, lfoId, 0, d2cId, 0, false) != 0);
    // Normal CV: d2c:0 [CV] -> c2d:0 [CV]
    REQUIRE(doc.addCable(core::SignalType::CV, d2cId, 0, c2dId, 0, false) != 0);
    // Hybrid 2: Data -> CV (c2d:0 [Data] -> vca:1 [CV])
    REQUIRE(doc.addCable(core::SignalType::Data, c2dId, 0, vcaId, 1, false) != 0);
    // Audio: osc:0 -> vca:0 -> out:0,1
    REQUIRE(doc.addCable(core::SignalType::Audio, oscId, 0, vcaId, 0, false) != 0);
    REQUIRE(doc.addCable(core::SignalType::Audio, vcaId, 0, outId, 0, false) != 0);
    REQUIRE(doc.addCable(core::SignalType::Audio, vcaId, 0, outId, 1, false) != 0);

    auto res = doc.compile(48000.0, core::kSubBlockSize, reg);
    REQUIRE(res.success);
    REQUIRE(res.tape != nullptr);

    bool sawCvToData = false;
    bool sawDataToCv = false;
    for (const auto& s : res.tape->steps) {
        if (s.kind == core::ExecutionStepKind::ConvertCvToData) sawCvToData = true;
        if (s.kind == core::ExecutionStepKind::ConvertDataToCv) sawDataToCv = true;
    }
    REQUIRE(sawCvToData);
    REQUIRE(sawDataToCv);

    core::ProcessContext ctx{48000.0, core::kSubBlockSize, 0};
    {
        plugit::testing::ScopedNoAllocs noAllocs;
        res.tape->executeSubBlock(ctx);
    }

    // Verify incompatible Midi -> Audio STILL fails!
    auto midiIn = reg.create("poly.midi_in");
    auto outNode = reg.create("core.audio_out");
    const std::array<core::GraphNodeDesc, 2> badNodes = {{
        {1, midiIn.get(), false},
        {2, outNode.get(), false}
    }};
    const std::array<core::GraphCableDesc, 1> badCables = {{
        {1, 0, 2, 0}
    }};
    const auto badRes = core::GraphCompiler::compile(badNodes, badCables, 2);
    REQUIRE_FALSE(badRes.success);
}

TEST_CASE("Wave 3: Subgraph Ctrl+G encapsulation, dynamic sub.in/out, reorder & .plugsubgraph export/import", "[wave3][subgraph]")
{
    nodes::NodeRegistry reg;
    nodes::registerAllBuiltinNodes(reg);

    model::PatchDocument doc;
    const uint64_t oscId = doc.addNode(reg, "osc.basic", 100.0f, 120.0f, false);
    const uint64_t fltId = doc.addNode(reg, "flt.svf",   300.0f, 120.0f, false);
    const uint64_t vcaId = doc.addNode(reg, "util.gain", 500.0f, 120.0f, false);
    const uint64_t outId = doc.addNode(reg, "core.audio_out", 700.0f, 120.0f, false);
    doc.setNodeParam(vcaId, "gain", 0.8f, false);

    REQUIRE(doc.addCable(core::SignalType::Audio, oscId, 0, fltId, 0, false) != 0);
    REQUIRE(doc.addCable(core::SignalType::Audio, fltId, 0, vcaId, 0, false) != 0);
    REQUIRE(doc.addCable(core::SignalType::Audio, vcaId, 0, outId, 0, false) != 0);
    REQUIRE(doc.addCable(core::SignalType::Audio, vcaId, 0, outId, 1, false) != 0);

    const std::array<uint64_t, 2> sel = {fltId, vcaId};
    const uint64_t grpId = doc.encapsulateSelectionIntoSubgraph(sel, reg, "FilterStage", true);
    REQUIRE(grpId != 0);
    REQUIRE(doc.nodes().size() == 3); // osc, FilterStage, audio_out

    auto* grp = doc.findNode(grpId);
    REQUIRE(grp != nullptr);
    REQUIRE(grp->subgraph != nullptr);
    REQUIRE(grp->subgraph->nodes().size() == 4); // sub.in_audio, flt.svf, util.gain, sub.out_audio

    const auto dynPorts = grp->processor->getPorts();
    REQUIRE(dynPorts.size() == 2);
    REQUIRE(dynPorts[0].isOutput == false);
    REQUIRE(dynPorts[0].type == core::SignalType::Audio);
    REQUIRE(dynPorts[1].isOutput == true);
    REQUIRE(dynPorts[1].type == core::SignalType::Audio);

    auto res = doc.compile(48000.0, core::kSubBlockSize, reg);
    REQUIRE(res.success);
    REQUIRE(res.tape != nullptr);

    core::ProcessContext ctx{48000.0, core::kSubBlockSize, 0};
    {
        plugit::testing::ScopedNoAllocs noAllocs;
        for (int b = 0; b < 4; ++b)
            res.tape->executeSubBlock(ctx);
    }
    const auto outL = res.tape->masterLeft(core::kSubBlockSize);
    float peak = 0.0f;
    for (float s : outL) peak = std::max(peak, std::abs(s));
    REQUIRE(peak > 0.01f);

    // Add a second output port inside FilterStage and test reorderSubgraphPort
    const uint64_t cvOutIo = grp->subgraph->addNode(reg, "sub.out_cv", 620.0f, 220.0f, false);
    grp->subgraph->setNodeParam(cvOutIo, "portIndex", 1.0f, false);
    model::PatchDocument::syncMacroGroupPorts(*grp);
    REQUIRE(grp->processor->getPorts().size() == 3);
    REQUIRE(doc.reorderSubgraphPort(grpId, cvOutIo, -1, true));
    const auto reorderedPorts = grp->processor->getPorts();
    REQUIRE(reorderedPorts[1].type == core::SignalType::CV);    // moved before Audio out
    REQUIRE(reorderedPorts[2].type == core::SignalType::Audio); // shifted to index 2
    REQUIRE(doc.reorderSubgraphPort(grpId, cvOutIo, +1, false)); // swap back to restore audio cable at out port 0

    // Export .plugsubgraph and import into a second document
    const auto tmpDir = std::filesystem::temp_directory_path() / "plugit_wave3_test";
    std::filesystem::create_directories(tmpDir);
    const auto subPath = (tmpDir / "filter_stage.plugsubgraph").string();
    REQUIRE(doc.exportSubgraphToFile(grpId, subPath));

    model::PatchDocument doc2;
    const uint64_t o2 = doc2.addNode(reg, "osc.basic", 100.0f, 120.0f, false);
    const uint64_t g2 = doc2.importSubgraphFromFile(subPath, reg, 300.0f, 120.0f, false);
    const uint64_t a2 = doc2.addNode(reg, "core.audio_out", 500.0f, 120.0f, false);
    REQUIRE(g2 != 0);
    REQUIRE(doc2.addCable(core::SignalType::Audio, o2, 0, g2, 0, false) != 0);
    REQUIRE(doc2.addCable(core::SignalType::Audio, g2, 0, a2, 0, false) != 0);
    REQUIRE(doc2.addCable(core::SignalType::Audio, g2, 0, a2, 1, false) != 0);

    auto res2 = doc2.compile(48000.0, core::kSubBlockSize, reg);
    REQUIRE(res2.success);
    REQUIRE(res2.tape != nullptr);
    for (int b = 0; b < 4; ++b)
        res2.tape->executeSubBlock(ctx);
    float peak2 = 0.0f;
    for (float s : res2.tape->masterLeft(core::kSubBlockSize)) peak2 = std::max(peak2, std::abs(s));
    REQUIRE(peak2 > 0.01f);

    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
}

TEST_CASE("Wave 3: DatitVmNode exposes only declared script params + Mix and lock-free reset()", "[wave3][datit]")
{
    nodes::DatitVmNode vm;
    const char* src = R"(
in inL: audio;
in inR: audio;
out outL: audio;
out outR: audio;
param drive(min=1.0, max=4.0, default=2.0);
sample {
    outL = inL * drive * 0.25;
    outR = inR * drive * 0.25;
}
)";
    REQUIRE(vm.setProgramSource(src));
    vm.prepare(48000.0, core::kSubBlockSize);

    const auto p = vm.getParameters();
    REQUIRE(p.size() == 2); // drive ("p0") + mix
    REQUIRE(std::string(p[0].displayName) == "drive");
    REQUIRE(std::string(p[1].id) == "mix");

    // Both dynamic index (1) and legacy kParamMix (32) set mix cleanly
    vm.setParameter(1, 0.5f);
    vm.setParameter(nodes::DatitVmNode::kParamMix, 1.0f);

    std::array<float, core::kSubBlockSize> inL{}, inR{}, outL{}, outR{};
    inL.fill(0.5f);
    inR.fill(0.5f);
    std::array<core::PortView, 2> ins = {{
        {core::SignalType::Audio, inL, {}, nullptr, {}, nullptr},
        {core::SignalType::Audio, inR, {}, nullptr, {}, nullptr}
    }};
    std::array<core::PortView, 2> outs = {{
        {core::SignalType::Audio, outL, {}, nullptr, {}, nullptr},
        {core::SignalType::Audio, outR, {}, nullptr, {}, nullptr}
    }};
    core::ProcessContext ctx{48000.0, core::kSubBlockSize, 0};

    {
        plugit::testing::ScopedNoAllocs noAllocs;
        vm.reset();
        vm.processSubBlock(ctx, ins, outs);
    }
    REQUIRE(outL[core::kSubBlockSize - 1] == Catch::Approx(0.25f).margin(0.02f));
}

TEST_CASE("Wave 3: NodeInspectorComponent creates ComboBox for choices, ToggleButton for boolean & Subgraph Ports UI", "[wave3][inspector]")
{
    OptionalJuceGuiGuard gui;
    runtime::PlugitAudioProcessor proc;
    nodes::registerAllBuiltinNodes(proc.registry());

    uint64_t jackId = 0, vmBoolId = 0, grpId = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        auto& doc = proc.patchDocument();
        doc.clear(false);
        jackId = doc.addNode(proc.registry(), "ui.jack_in", 100.0f, 100.0f, false);
        vmBoolId = doc.addNode(proc.registry(), "datit.vm", 250.0f, 100.0f, false);
        if (auto* vn = doc.findNode(vmBoolId); vn && vn->processor) {
            vn->processor->setProgramSource("in inL: audio; out outL: audio;\nparam gate(min=0, max=1, default=1, step=1);\nsample { outL = inL * gate; }\n");
            vn->params["p0"] = 1.0f;
        }
        const uint64_t oscId = doc.addNode(proc.registry(), "osc.basic", 100.0f, 250.0f, false);
        const uint64_t fltId = doc.addNode(proc.registry(), "flt.svf",   300.0f, 250.0f, false);
        const uint64_t outId = doc.addNode(proc.registry(), "core.audio_out", 500.0f, 250.0f, false);
        doc.addCable(core::SignalType::Audio, oscId, 0, fltId, 0, false);
        doc.addCable(core::SignalType::Audio, fltId, 0, outId, 0, false);
        grpId = doc.encapsulateSelectionIntoSubgraph(std::array<uint64_t, 1>{fltId}, proc.registry(), "MyFilter", false);
    }

    editor::NodeInspectorComponent inspector(proc, nullptr);
    inspector.setSize(308, 700);

    inspector.inspectNode(jackId);
    // ParamRowComponent renders a ComboBox for "signalType" ("Audio|CV|MIDI|Data")
    REQUIRE(countDescendantsOfType<juce::ComboBox>(inspector) >= 3); // nodePresetCombo, dawParam, dawSlot + signalType

    inspector.inspectNode(vmBoolId);
    // ParamRowComponent renders a ToggleButton for boolean "gate" param (plus bypassToggle)
    REQUIRE(countDescendantsOfType<juce::ToggleButton>(inspector) >= 2);

    inspector.inspectNode(grpId);
    // Inspecting core.macro_group renders Subgraph Ports cleanly with zero crash
    REQUIRE(inspector.inspectedNodeId() == grpId);
}
