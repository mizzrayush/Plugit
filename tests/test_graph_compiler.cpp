#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "AllocGuard.h"
#include "plugit/core/EpochReclaimer.h"
#include "plugit/core/ExecutionTape.h"
#include "plugit/core/GraphCompiler.h"
#include <atomic>
#include <cstdlib>
#include <new>
#include <thread>
#include <vector>

void* operator new(std::size_t size)
{
    if (plugit::testing::g_trackAudioAllocs)
        ++plugit::testing::g_audioAllocCount;
    if (size == 0)
        size = 1;
    if (void* p = std::malloc(size))
        return p;
    throw std::bad_alloc();
}

void operator delete(void* ptr) noexcept
{
    std::free(ptr);
}

void operator delete(void* ptr, std::size_t) noexcept
{
    std::free(ptr);
}

namespace {

using namespace plugit::core;

class ConstSourceNode final : public NodeProcessor {
public:
    explicit ConstSourceNode(float val, std::vector<int>* log = nullptr, int tag = 0)
        : value_(val), log_(log), tag_(tag) {}

    const char* getTypeId() const noexcept override { return "test.const_src"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {{"out", SignalType::Audio, true}};
        return kPorts;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t, float v) noexcept override { value_ = v; }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView>, std::span<PortView> outputs) noexcept override
    {
        if (log_) log_->push_back(tag_);
        for (size_t i = 0; i < ctx.numSamples; ++i)
            outputs[0].audioOrCv[i] = value_;
    }

private:
    float value_ = 0.0f;
    std::vector<int>* log_ = nullptr;
    int tag_ = 0;
};

class GainAddNode final : public NodeProcessor {
public:
    GainAddNode(float gain, float bias, std::vector<int>* log = nullptr, int tag = 0)
        : gain_(gain), bias_(bias), log_(log), tag_(tag) {}

    const char* getTypeId() const noexcept override { return "test.gain_add"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"in", SignalType::Audio, false},
            {"out", SignalType::Audio, true},
        };
        return kPorts;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float v) noexcept override
    {
        if (idx == 0) gain_ = v;
        if (idx == 1) bias_ = v;
    }
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        if (log_) log_->push_back(tag_);
        for (size_t i = 0; i < ctx.numSamples; ++i)
            outputs[0].audioOrCv[i] = inputs[0].audioOrCv[i] * gain_ + bias_;
    }

private:
    float gain_ = 1.0f;
    float bias_ = 0.0f;
    std::vector<int>* log_ = nullptr;
    int tag_ = 0;
};

class AudioSinkNode final : public NodeProcessor {
public:
    explicit AudioSinkNode(std::vector<int>* log = nullptr, int tag = 0) : log_(log), tag_(tag) {}

    const char* getTypeId() const noexcept override { return "test.audio_sink"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"inL", SignalType::Audio, false},
            {"inR", SignalType::Audio, false},
        };
        return kPorts;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t, float) noexcept override {}
    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView>) noexcept override
    {
        if (log_) log_->push_back(tag_);
        lastLeft = inputs[0].audioOrCv[0];
        lastRight = inputs[1].audioOrCv[0];
        sumLeft = 0.0f;
        for (size_t i = 0; i < ctx.numSamples; ++i)
            sumLeft += inputs[0].audioOrCv[i];
    }

    float lastLeft = 0.0f;
    float lastRight = 0.0f;
    float sumLeft = 0.0f;

private:
    std::vector<int>* log_ = nullptr;
    int tag_ = 0;
};

class MidiSourceNode final : public NodeProcessor {
public:
    explicit MidiSourceNode(std::vector<MidiEvent> events) : events_(std::move(events)) {}
    const char* getTypeId() const noexcept override { return "test.midi_src"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {{"midi_out", SignalType::Midi, true}};
        return kPorts;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t, float) noexcept override {}
    void processSubBlock(const ProcessContext&, std::span<const PortView>, std::span<PortView> outputs) noexcept override
    {
        size_t n = 0;
        for (const auto& ev : events_) {
            if (n < outputs[0].midiEvents.size())
                outputs[0].midiEvents[n++] = ev;
        }
        *outputs[0].midiCount = n;
    }

private:
    std::vector<MidiEvent> events_;
};

class MidiSinkNode final : public NodeProcessor {
public:
    const char* getTypeId() const noexcept override { return "test.midi_sink"; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kPorts[] = {
            {"midi_in", SignalType::Midi, false},
            {"midi_out", SignalType::Midi, true},
        };
        return kPorts;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t, float) noexcept override {}
    void processSubBlock(const ProcessContext&, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = *inputs[0].midiCount;
        capturedCount = n;
        for (size_t i = 0; i < n && i < 16; ++i) {
            capturedOffsets[i] = inputs[0].midiEvents[i].sampleOffset;
            capturedNotes[i] = inputs[0].midiEvents[i].data1;
            outputs[0].midiEvents[i] = inputs[0].midiEvents[i];
        }
        *outputs[0].midiCount = n;
    }

    size_t capturedCount = 0;
    uint32_t capturedOffsets[16]{};
    uint8_t capturedNotes[16]{};
};

} // namespace

TEST_CASE("GraphCompiler topological sort respects reverse node IDs", "[phase1a][compiler]")
{
    std::vector<int> execOrder;
    ConstSourceNode src(0.5f, &execOrder, 10);
    GainAddNode gain(2.0f, 0.1f, &execOrder, 5);
    AudioSinkNode sink(&execOrder, 1);

    const GraphNodeDesc nodes[] = {{10, &src}, {5, &gain}, {1, &sink}};
    const GraphCableDesc cables[] = {
        {10, 0, 5, 0},
        {5, 0, 1, 0},
        {5, 0, 1, 1},
    };

    auto res = GraphCompiler::compile(nodes, cables, 1);
    REQUIRE(res.success);
    REQUIRE(res.feedbackDelaysInserted == 0);
    REQUIRE(res.mergeStepsInserted == 0);
    REQUIRE(res.tape->hasMasterOutput);

    ProcessContext ctx{};
    res.tape->executeSubBlock(ctx);

    REQUIRE(execOrder == std::vector<int>{10, 5, 1});
    REQUIRE(sink.lastLeft == Catch::Approx(1.1f));
    REQUIRE(sink.lastRight == Catch::Approx(1.1f));
    REQUIRE(res.tape->masterLeft(kSubBlockSize)[0] == Catch::Approx(1.1f));
}

TEST_CASE("GraphCompiler inserts SumAudioStep for N-to-1 fan-in", "[phase1a][compiler]")
{
    ConstSourceNode srcA(0.25f);
    ConstSourceNode srcB(0.50f);
    AudioSinkNode sink;

    const GraphNodeDesc nodes[] = {{1, &srcA}, {2, &srcB}, {3, &sink}};
    const GraphCableDesc cables[] = {
        {1, 0, 3, 0},
        {2, 0, 3, 0},
    };

    auto res = GraphCompiler::compile(nodes, cables, 3);
    REQUIRE(res.success);
    REQUIRE(res.mergeStepsInserted == 1);

    ProcessContext ctx{};
    res.tape->executeSubBlock(ctx);

    REQUIRE(sink.lastLeft == Catch::Approx(0.75f));
    REQUIRE(sink.lastRight == Catch::Approx(0.0f)); // Unwired right channel stays silent
}

TEST_CASE("GraphCompiler merges multiple MIDI sources sorted by sampleOffset", "[phase1a][compiler][midi]")
{
    MidiSourceNode srcA({MidiEvent{0x90, 60, 100, 30}, MidiEvent{0x90, 62, 100, 5}});
    MidiSourceNode srcB({MidiEvent{0x90, 64, 100, 10}});
    MidiSinkNode sink;

    const GraphNodeDesc nodes[] = {{1, &srcA}, {2, &srcB}, {3, &sink}};
    const GraphCableDesc cables[] = {
        {1, 0, 3, 0},
        {2, 0, 3, 0},
    };

    auto res = GraphCompiler::compile(nodes, cables, 0);
    REQUIRE(res.success);
    REQUIRE(res.mergeStepsInserted == 1);

    ProcessContext ctx{};
    res.tape->executeSubBlock(ctx);

    REQUIRE(sink.capturedCount == 3);
    REQUIRE(sink.capturedOffsets[0] == 5);
    REQUIRE(sink.capturedNotes[0] == 62);
    REQUIRE(sink.capturedOffsets[1] == 10);
    REQUIRE(sink.capturedNotes[1] == 64);
    REQUIRE(sink.capturedOffsets[2] == 30);
    REQUIRE(sink.capturedNotes[2] == 60);
}

TEST_CASE("GraphCompiler breaks audio cycles and self-loops with 1-sub-block delay", "[phase1a][compiler][feedback]")
{
    // Node 1: adds +1.0 to its input (self-loop: 1 -> 1)
    GainAddNode accum(1.0f, 1.0f);
    AudioSinkNode sink;

    const GraphNodeDesc nodes[] = {{1, &accum}, {2, &sink}};
    const GraphCableDesc cables[] = {
        {1, 0, 1, 0}, // Self-loop
        {1, 0, 2, 0},
    };

    auto res = GraphCompiler::compile(nodes, cables, 2);
    REQUIRE(res.success);
    REQUIRE(res.feedbackDelaysInserted == 1);

    ProcessContext ctx{};
    res.tape->executeSubBlock(ctx);
    REQUIRE(sink.lastLeft == Catch::Approx(1.0f)); // t=0: 0 + 1.0

    res.tape->executeSubBlock(ctx);
    REQUIRE(sink.lastLeft == Catch::Approx(2.0f)); // t=1: 1.0 + 1.0

    res.tape->executeSubBlock(ctx);
    REQUIRE(sink.lastLeft == Catch::Approx(3.0f)); // t=2: 2.0 + 1.0
}

TEST_CASE("GraphCompiler breaks MIDI feedback cycles without dropping delayed events", "[phase1a][compiler][feedback]")
{
    MidiSourceNode seed({MidiEvent{0x90, 48, 90, 4}});
    MidiSinkNode loopNode;

    const GraphNodeDesc nodes[] = {{1, &seed}, {2, &loopNode}};
    const GraphCableDesc cables[] = {
        {1, 0, 2, 0},
        {2, 0, 2, 0}, // MIDI feedback loop (N-to-1 + cycle)
    };

    auto res = GraphCompiler::compile(nodes, cables, 0);
    REQUIRE(res.success);
    REQUIRE(res.feedbackDelaysInserted == 1);
    REQUIRE(res.mergeStepsInserted == 1);

    ProcessContext ctx{};
    res.tape->executeSubBlock(ctx);
    REQUIRE(loopNode.capturedCount == 1); // t=0: only seed

    res.tape->executeSubBlock(ctx);
    REQUIRE(loopNode.capturedCount == 2); // t=1: seed + delayed event from t=0
}

TEST_CASE("GraphCompiler rejects mismatched signal types and invalid ports", "[phase1a][compiler]")
{
    ConstSourceNode audioSrc(1.0f);
    MidiSinkNode midiSink;

    const GraphNodeDesc nodes[] = {{1, &audioSrc}, {2, &midiSink}};
    const GraphCableDesc badType[] = {{1, 0, 2, 0}};
    auto r1 = GraphCompiler::compile(nodes, badType, 0);
    REQUIRE_FALSE(r1.success);

    const GraphCableDesc badPort[] = {{1, 9, 2, 0}};
    auto r2 = GraphCompiler::compile(nodes, badPort, 0);
    REQUIRE_FALSE(r2.success);
}

TEST_CASE("CompiledExecutionTape::executeSubBlock performs ZERO heap allocations", "[phase1a][realtime]")
{
    ConstSourceNode srcA(0.3f);
    ConstSourceNode srcB(0.2f);
    GainAddNode feedbackGain(0.5f, 0.0f);
    AudioSinkNode sink;

    MidiSourceNode midiA({MidiEvent{0x90, 60, 120, 12}});
    MidiSourceNode midiB({MidiEvent{0x80, 60, 0, 40}});
    MidiSinkNode midiSink;

    const GraphNodeDesc nodes[] = {
        {1, &srcA}, {2, &srcB}, {3, &feedbackGain}, {4, &sink},
        {5, &midiA}, {6, &midiB}, {7, &midiSink},
    };
    const GraphCableDesc cables[] = {
        {1, 0, 3, 0},
        {2, 0, 3, 0},
        {3, 0, 3, 0}, // feedback + N-to-1 sum
        {3, 0, 4, 0},
        {5, 0, 7, 0},
        {6, 0, 7, 0}, // MIDI merge
    };

    auto res = GraphCompiler::compile(nodes, cables, 4);
    REQUIRE(res.success);

    EpochReclaimer reclaimer;
    reclaimer.publish(std::move(res.tape));

    ProcessContext ctx{};
    {
        plugit::testing::ScopedNoAllocs guard;
        for (int i = 0; i < 64; ++i) {
            EpochReclaimer::ScopedAudioReader reader(reclaimer);
            REQUIRE(reader.tape() != nullptr);
            reader.tape()->executeSubBlock(ctx);
        }
        REQUIRE(guard.count() == 0);
    }
}

TEST_CASE("EpochReclaimer defers deletion during active audio reader and survives concurrent swaps", "[phase1a][epoch]")
{
    EpochReclaimer reclaimer;

    ConstSourceNode src(1.0f);
    AudioSinkNode sink;
    const GraphNodeDesc nodes[] = {{1, &src}, {2, &sink}};
    const GraphCableDesc cables[] = {{1, 0, 2, 0}};

    auto t1 = GraphCompiler::compile(nodes, cables, 2);
    auto t2 = GraphCompiler::compile(nodes, cables, 2);
    auto t3 = GraphCompiler::compile(nodes, cables, 2);
    REQUIRE(t1.success);

    reclaimer.publish(std::move(t1.tape));

    {
        EpochReclaimer::ScopedAudioReader activeReader(reclaimer);
        REQUIRE((reclaimer.currentEpoch() & 1ULL) == 1ULL);

        // Publish t2 while Audio Thread holds activeReader on t1
        reclaimer.publish(std::move(t2.tape));
        REQUIRE(reclaimer.retiredCount() == 1);

        // Must NOT reclaim t1 while activeReader is still in scope
        REQUIRE(reclaimer.reclaim() == 0);
        REQUIRE(reclaimer.retiredCount() == 1);
    }

    // Audio Thread exited -> epoch advanced to even; t1 is now safe to reclaim
    REQUIRE((reclaimer.currentEpoch() & 1ULL) == 0ULL);
    REQUIRE(reclaimer.reclaim() == 1);
    REQUIRE(reclaimer.retiredCount() == 0);

    // Publish t3 while Audio Thread is idle -> immediate reclaim allowed
    reclaimer.publish(std::move(t3.tape));
    REQUIRE(reclaimer.reclaim() == 1);

    // Concurrent stress test
    std::atomic<bool> running{true};
    std::thread audioThread([&]() {
        ProcessContext ctx{};
        while (running.load(std::memory_order_relaxed)) {
            EpochReclaimer::ScopedAudioReader reader(reclaimer);
            if (auto* tape = reader.tape())
                tape->executeSubBlock(ctx);
        }
    });

    for (int i = 0; i < 200; ++i) {
        auto compiled = GraphCompiler::compile(nodes, cables, 2);
        reclaimer.publish(std::move(compiled.tape));
        reclaimer.reclaim();
    }

    running.store(false, std::memory_order_relaxed);
    audioThread.join();
    reclaimer.reclaim();
    REQUIRE(reclaimer.retiredCount() == 0);
}
