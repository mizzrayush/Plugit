#include <catch2/catch_test_macros.hpp>
#include <juce_events/juce_events.h>
#include "AllocGuard.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/runtime/PlugitAudioProcessor.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <cmath>

using namespace plugit::runtime;

TEST_CASE("PlugitAudioProcessor exposes lock-free CPU percent and live Port Probe readout cleanly", "[phase5a][runtime]")
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    PlugitAudioProcessor proc;
    if (proc.registry().count() == 0)
        plugit::nodes::registerAllBuiltinNodes(proc.registry());
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        REQUIRE(proc.patchDocument().loadFactoryPreset("init_poly_sub", proc.registry()));
    }
    proc.prepareToPlay(48000.0, 256);

    uint64_t targetNodeId = 0;
    {
        std::lock_guard<std::mutex> lock(proc.modelMutex());
        for (const auto& n : proc.patchDocument().nodes()) {
            if (n.typeId == "core.poly_container" || n.typeId == "osc.basic") {
                targetNodeId = n.id;
                break;
            }
        }
    }
    REQUIRE(targetNodeId != 0);

    proc.setProbeTarget(targetNodeId, 0, true);
    proc.pushEditorMidi(0x90u, 60, 120);

    juce::AudioBuffer<float> buf(2, 256);
    juce::MidiBuffer midi;
    {
        plugit::testing::ScopedNoAllocs guard;
        for (int block = 0; block < 4; ++block) {
            buf.clear();
            proc.processBlock(buf, midi);
        }
        REQUIRE(guard.count() == 0);
    }

    const auto probe = proc.getProbeReadout();
    REQUIRE(probe.active);
    REQUIRE(std::isfinite(probe.instantValue));
    REQUIRE(std::isfinite(probe.rmsValue));
    REQUIRE(proc.audioCpuPercent() >= 0.0f);

    proc.clearProbeTarget();
    REQUIRE_FALSE(proc.getProbeReadout().active);
    proc.releaseResources();
}
