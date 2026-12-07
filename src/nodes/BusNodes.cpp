#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/BusBank.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <string>

namespace plugit::nodes {

using namespace plugit::core;

namespace {

[[nodiscard]] BusBank* resolveBusBank(const ProcessContext& ctx, bool localScope) noexcept
{
    if (localScope)
        return ctx.localBusBank ? ctx.localBusBank : ctx.globalBusBank;
    return ctx.globalBusBank ? ctx.globalBusBank : ctx.localBusBank;
}

template <SignalType SigT, bool LocalScope>
class BusAudioOrCvNode final : public NodeProcessor {
public:
    BusAudioOrCvNode(const char* typeId, bool isReceiver)
        : typeId_(typeId), isReceiver_(isReceiver)
    {
        recomputeHash();
    }

    const char* getTypeId() const noexcept override { return typeId_; }

    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        if constexpr (SigT == SignalType::Audio) {
            static constexpr PortDescriptor kSendPorts[] = {
                {"inL", SignalType::Audio, false},
                {"inR", SignalType::Audio, false},
                {"thruL", SignalType::Audio, true},
                {"thruR", SignalType::Audio, true},
            };
            static constexpr PortDescriptor kRecvPorts[] = {
                {"outL", SignalType::Audio, true},
                {"outR", SignalType::Audio, true},
            };
            return isReceiver_ ? std::span<const PortDescriptor>(kRecvPorts) : std::span<const PortDescriptor>(kSendPorts);
        } else {
            static constexpr PortDescriptor kSendPorts[] = {
                {"in", SignalType::CV, false},
                {"thru", SignalType::CV, true},
            };
            static constexpr PortDescriptor kRecvPorts[] = {
                {"out", SignalType::CV, true},
            };
            return isReceiver_ ? std::span<const PortDescriptor>(kRecvPorts) : std::span<const PortDescriptor>(kSendPorts);
        }
    }

    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"channel", "Bus Channel", 0.0f, 31.0f, 0.0f, 1.0f, "", "", 1.0f},
            {"gain", "Bus Gain", 0.0f, 4.0f, 1.0f, 1.0f, ""},
        };
        return kParams;
    }

    void prepare(double, size_t) override {}
    void reset() noexcept override {}

    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) {
            channel_.store(static_cast<int>(std::clamp(std::round(value), 0.0f, 31.0f)), std::memory_order_relaxed);
            recomputeHash();
        } else if (idx == 1) {
            gain_.store(std::clamp(value, 0.0f, 4.0f), std::memory_order_relaxed);
        }
    }

    bool setProgramSource(std::string_view src, std::string* = nullptr) override
    {
        busName_ = std::string(src);
        recomputeHash();
        return true;
    }
    std::string_view getProgramSource() const noexcept override { return busName_; }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        const size_t n = std::min(ctx.numSamples, kSubBlockSize);
        auto* bank = resolveBusBank(ctx, LocalScope);
        const float g = gain_.load(std::memory_order_relaxed);
        const uint64_t kL = hashL_.load(std::memory_order_relaxed);
        const uint64_t kR = hashR_.load(std::memory_order_relaxed);

        if constexpr (SigT == SignalType::Audio) {
            if (!isReceiver_) {
                if (bank) {
                    bank->writeAudioOrCv(kL, SignalType::Audio, inputs[0].audioOrCv.subspan(0, n), g);
                    bank->writeAudioOrCv(kR, SignalType::Audio, inputs[1].audioOrCv.subspan(0, n), g);
                }
                std::memcpy(outputs[0].audioOrCv.data(), inputs[0].audioOrCv.data(), n * sizeof(float));
                std::memcpy(outputs[1].audioOrCv.data(), inputs[1].audioOrCv.data(), n * sizeof(float));
            } else {
                if (bank) {
                    bank->readAudioOrCv(kL, SignalType::Audio, outputs[0].audioOrCv.subspan(0, n), g);
                    bank->readAudioOrCv(kR, SignalType::Audio, outputs[1].audioOrCv.subspan(0, n), g);
                } else {
                    std::fill_n(outputs[0].audioOrCv.data(), n, 0.0f);
                    std::fill_n(outputs[1].audioOrCv.data(), n, 0.0f);
                }
            }
        } else {
            if (!isReceiver_) {
                if (bank)
                    bank->writeAudioOrCv(kL, SignalType::CV, inputs[0].audioOrCv.subspan(0, n), g);
                std::memcpy(outputs[0].audioOrCv.data(), inputs[0].audioOrCv.data(), n * sizeof(float));
            } else {
                if (bank)
                    bank->readAudioOrCv(kL, SignalType::CV, outputs[0].audioOrCv.subspan(0, n), g);
                else
                    std::fill_n(outputs[0].audioOrCv.data(), n, 0.0f);
            }
        }
    }

private:
    void recomputeHash() noexcept
    {
        const int ch = channel_.load(std::memory_order_relaxed);
        if (!busName_.empty()) {
            const uint64_t h = BusBank::hashKey(busName_, SigT) ^ (static_cast<uint64_t>(ch) * 0x9e3779b97f4a7c15ULL);
            hashL_.store(h, std::memory_order_relaxed);
            hashR_.store(h ^ 0x517cc1b727220a95ULL, std::memory_order_relaxed);
        } else {
            hashL_.store(BusBank::hashChannelIndex(ch * 2, SigT), std::memory_order_relaxed);
            hashR_.store(BusBank::hashChannelIndex(ch * 2 + 1, SigT), std::memory_order_relaxed);
        }
    }

    const char* typeId_;
    bool isReceiver_;
    std::string busName_;
    std::atomic<int> channel_{0};
    std::atomic<float> gain_{1.0f};
    std::atomic<uint64_t> hashL_{1};
    std::atomic<uint64_t> hashR_{2};
};

template <bool LocalScope>
class BusMidiNode final : public NodeProcessor {
public:
    BusMidiNode(const char* typeId, bool isReceiver)
        : typeId_(typeId), isReceiver_(isReceiver)
    {
        recomputeHash();
    }

    const char* getTypeId() const noexcept override { return typeId_; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kSend[] = {{"midiIn", SignalType::Midi, false}, {"midiThru", SignalType::Midi, true}};
        static constexpr PortDescriptor kRecv[] = {{"midiOut", SignalType::Midi, true}};
        return isReceiver_ ? std::span<const PortDescriptor>(kRecv) : std::span<const PortDescriptor>(kSend);
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"channel", "Bus Channel", 0.0f, 31.0f, 0.0f, 1.0f, "", "", 1.0f},
        };
        return kParams;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) {
            channel_.store(static_cast<int>(std::clamp(std::round(value), 0.0f, 31.0f)), std::memory_order_relaxed);
            recomputeHash();
        }
    }
    bool setProgramSource(std::string_view src, std::string* = nullptr) override
    {
        busName_ = std::string(src);
        recomputeHash();
        return true;
    }
    std::string_view getProgramSource() const noexcept override { return busName_; }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        auto* bank = resolveBusBank(ctx, LocalScope);
        const uint64_t k = hashKey_.load(std::memory_order_relaxed);
        if (!isReceiver_) {
            const size_t mc = inputs[0].midiCount ? *inputs[0].midiCount : 0;
            if (bank && mc > 0)
                bank->writeMidi(k, inputs[0].midiEvents.subspan(0, mc));
            const size_t tc = std::min(mc, outputs[0].midiEvents.size());
            for (size_t i = 0; i < tc; ++i)
                outputs[0].midiEvents[i] = inputs[0].midiEvents[i];
            *outputs[0].midiCount = tc;
        } else {
            *outputs[0].midiCount = bank ? bank->readMidi(k, outputs[0].midiEvents) : 0;
        }
    }

private:
    void recomputeHash() noexcept
    {
        const int ch = channel_.load(std::memory_order_relaxed);
        const uint64_t h = busName_.empty()
            ? BusBank::hashChannelIndex(ch, SignalType::Midi)
            : (BusBank::hashKey(busName_, SignalType::Midi) ^ static_cast<uint64_t>(ch));
        hashKey_.store(h, std::memory_order_relaxed);
    }

    const char* typeId_;
    bool isReceiver_;
    std::string busName_;
    std::atomic<int> channel_{0};
    std::atomic<uint64_t> hashKey_{1};
};

template <SignalType SigT, bool LocalScope>
class BusDataLikeNode final : public NodeProcessor {
public:
    BusDataLikeNode(const char* typeId, bool isReceiver)
        : typeId_(typeId), isReceiver_(isReceiver)
    {
        recomputeHash();
    }

    const char* getTypeId() const noexcept override { return typeId_; }
    std::span<const PortDescriptor> getPorts() const noexcept override
    {
        static constexpr PortDescriptor kSend[] = {{"in", SigT, false}, {"thru", SigT, true}};
        static constexpr PortDescriptor kRecv[] = {{"out", SigT, true}};
        return isReceiver_ ? std::span<const PortDescriptor>(kRecv) : std::span<const PortDescriptor>(kSend);
    }
    std::span<const ParameterDescriptor> getParameters() const noexcept override
    {
        static constexpr ParameterDescriptor kParams[] = {
            {"channel", "Bus Channel", 0.0f, 31.0f, 0.0f, 1.0f, "", "", 1.0f},
        };
        return kParams;
    }
    void prepare(double, size_t) override {}
    void reset() noexcept override {}
    void setParameter(uint32_t idx, float value) noexcept override
    {
        if (idx == 0) {
            channel_.store(static_cast<int>(std::clamp(std::round(value), 0.0f, 31.0f)), std::memory_order_relaxed);
            recomputeHash();
        }
    }
    bool setProgramSource(std::string_view src, std::string* = nullptr) override
    {
        busName_ = std::string(src);
        recomputeHash();
        return true;
    }
    std::string_view getProgramSource() const noexcept override { return busName_; }

    void processSubBlock(const ProcessContext& ctx, std::span<const PortView> inputs, std::span<PortView> outputs) noexcept override
    {
        auto* bank = resolveBusBank(ctx, LocalScope);
        const uint64_t k = hashKey_.load(std::memory_order_relaxed);
        if (!isReceiver_) {
            const size_t dc = inputs[0].dataCount ? *inputs[0].dataCount : 0;
            if (bank && dc > 0)
                bank->writeData(k, SigT, inputs[0].dataEvents.subspan(0, dc));
            const size_t tc = std::min(dc, outputs[0].dataEvents.size());
            for (size_t i = 0; i < tc; ++i)
                outputs[0].dataEvents[i] = inputs[0].dataEvents[i];
            *outputs[0].dataCount = tc;
        } else {
            *outputs[0].dataCount = bank ? bank->readData(k, SigT, outputs[0].dataEvents) : 0;
        }
    }

private:
    void recomputeHash() noexcept
    {
        const int ch = channel_.load(std::memory_order_relaxed);
        const uint64_t h = busName_.empty()
            ? BusBank::hashChannelIndex(ch, SigT)
            : (BusBank::hashKey(busName_, SigT) ^ static_cast<uint64_t>(ch));
        hashKey_.store(h, std::memory_order_relaxed);
    }

    const char* typeId_;
    bool isReceiver_;
    std::string busName_;
    std::atomic<int> channel_{0};
    std::atomic<uint64_t> hashKey_{1};
};

template <typename NodeT, typename... Args>
void regBusNode(NodeRegistry& reg, const char* typeId, const char* displayName, const char* category, Args... args)
{
    NodeT proto(args...);
    auto portsSpan = proto.getPorts();
    auto paramsSpan = proto.getParameters();
    NodeMetadata meta{
        .typeId = typeId,
        .displayName = displayName,
        .category = category,
        .ports = std::vector<PortDescriptor>(portsSpan.begin(), portsSpan.end()),
        .parameters = std::vector<ParameterDescriptor>(paramsSpan.begin(), paramsSpan.end()),
    };
    reg.registerNode(std::move(meta), [args...]() -> std::unique_ptr<NodeProcessor> {
        return std::make_unique<NodeT>(args...);
    });
}

} // namespace

// Global Buses (14)
void register_bus_send_audio(NodeRegistry& reg)          { regBusNode<BusAudioOrCvNode<SignalType::Audio, false>>(reg, "bus.send_audio", "Bus Send Audio", "Buses", "bus.send_audio", false); }
void register_bus_recv_audio(NodeRegistry& reg)          { regBusNode<BusAudioOrCvNode<SignalType::Audio, false>>(reg, "bus.recv_audio", "Bus Recv Audio", "Buses", "bus.recv_audio", true); }
void register_bus_send_cv(NodeRegistry& reg)             { regBusNode<BusAudioOrCvNode<SignalType::CV, false>>(reg, "bus.send_cv", "Bus Send CV", "Buses", "bus.send_cv", false); }
void register_bus_recv_cv(NodeRegistry& reg)             { regBusNode<BusAudioOrCvNode<SignalType::CV, false>>(reg, "bus.recv_cv", "Bus Recv CV", "Buses", "bus.recv_cv", true); }
void register_bus_send_midi(NodeRegistry& reg)           { regBusNode<BusMidiNode<false>>(reg, "bus.send_midi", "Bus Send MIDI", "Buses", "bus.send_midi", false); }
void register_bus_recv_midi(NodeRegistry& reg)           { regBusNode<BusMidiNode<false>>(reg, "bus.recv_midi", "Bus Recv MIDI", "Buses", "bus.recv_midi", true); }
void register_bus_send_data(NodeRegistry& reg)           { regBusNode<BusDataLikeNode<SignalType::Data, false>>(reg, "bus.send_data", "Bus Send Data", "Buses", "bus.send_data", false); }
void register_bus_recv_data(NodeRegistry& reg)           { regBusNode<BusDataLikeNode<SignalType::Data, false>>(reg, "bus.recv_data", "Bus Recv Data", "Buses", "bus.recv_data", true); }
void register_bus_send_scene_object(NodeRegistry& reg)   { regBusNode<BusDataLikeNode<SignalType::SceneObject, false>>(reg, "bus.send_scene_object", "Bus Send SceneObj", "Buses", "bus.send_scene_object", false); }
void register_bus_recv_scene_object(NodeRegistry& reg)   { regBusNode<BusDataLikeNode<SignalType::SceneObject, false>>(reg, "bus.recv_scene_object", "Bus Recv SceneObj", "Buses", "bus.recv_scene_object", true); }
void register_bus_send_scene_material(NodeRegistry& reg) { regBusNode<BusDataLikeNode<SignalType::SceneMaterial, false>>(reg, "bus.send_scene_material", "Bus Send Material", "Buses", "bus.send_scene_material", false); }
void register_bus_recv_scene_material(NodeRegistry& reg) { regBusNode<BusDataLikeNode<SignalType::SceneMaterial, false>>(reg, "bus.recv_scene_material", "Bus Recv Material", "Buses", "bus.recv_scene_material", true); }
void register_bus_send_scene_surface(NodeRegistry& reg)  { regBusNode<BusDataLikeNode<SignalType::SceneSurface, false>>(reg, "bus.send_scene_surface", "Bus Send Surface", "Buses", "bus.send_scene_surface", false); }
void register_bus_recv_scene_surface(NodeRegistry& reg)  { regBusNode<BusDataLikeNode<SignalType::SceneSurface, false>>(reg, "bus.recv_scene_surface", "Bus Recv Surface", "Buses", "bus.recv_scene_surface", true); }

// Container-Local Buses (14)
void register_sub_send_audio(NodeRegistry& reg)          { regBusNode<BusAudioOrCvNode<SignalType::Audio, true>>(reg, "sub.send_audio", "Sub Send Audio", "Buses", "sub.send_audio", false); }
void register_sub_recv_audio(NodeRegistry& reg)          { regBusNode<BusAudioOrCvNode<SignalType::Audio, true>>(reg, "sub.recv_audio", "Sub Recv Audio", "Buses", "sub.recv_audio", true); }
void register_sub_send_cv(NodeRegistry& reg)             { regBusNode<BusAudioOrCvNode<SignalType::CV, true>>(reg, "sub.send_cv", "Sub Send CV", "Buses", "sub.send_cv", false); }
void register_sub_recv_cv(NodeRegistry& reg)             { regBusNode<BusAudioOrCvNode<SignalType::CV, true>>(reg, "sub.recv_cv", "Sub Recv CV", "Buses", "sub.recv_cv", true); }
void register_sub_send_midi(NodeRegistry& reg)           { regBusNode<BusMidiNode<true>>(reg, "sub.send_midi", "Sub Send MIDI", "Buses", "sub.send_midi", false); }
void register_sub_recv_midi(NodeRegistry& reg)           { regBusNode<BusMidiNode<true>>(reg, "sub.recv_midi", "Sub Recv MIDI", "Buses", "sub.recv_midi", true); }
void register_sub_send_data(NodeRegistry& reg)           { regBusNode<BusDataLikeNode<SignalType::Data, true>>(reg, "sub.send_data", "Sub Send Data", "Buses", "sub.send_data", false); }
void register_sub_recv_data(NodeRegistry& reg)           { regBusNode<BusDataLikeNode<SignalType::Data, true>>(reg, "sub.recv_data", "Sub Recv Data", "Buses", "sub.recv_data", true); }
void register_sub_send_scene_object(NodeRegistry& reg)   { regBusNode<BusDataLikeNode<SignalType::SceneObject, true>>(reg, "sub.send_scene_object", "Sub Send SceneObj", "Buses", "sub.send_scene_object", false); }
void register_sub_recv_scene_object(NodeRegistry& reg)   { regBusNode<BusDataLikeNode<SignalType::SceneObject, true>>(reg, "sub.recv_scene_object", "Sub Recv SceneObj", "Buses", "sub.recv_scene_object", true); }
void register_sub_send_scene_material(NodeRegistry& reg) { regBusNode<BusDataLikeNode<SignalType::SceneMaterial, true>>(reg, "sub.send_scene_material", "Sub Send Material", "Buses", "sub.send_scene_material", false); }
void register_sub_recv_scene_material(NodeRegistry& reg) { regBusNode<BusDataLikeNode<SignalType::SceneMaterial, true>>(reg, "sub.recv_scene_material", "Sub Recv Material", "Buses", "sub.recv_scene_material", true); }
void register_sub_send_scene_surface(NodeRegistry& reg)  { regBusNode<BusDataLikeNode<SignalType::SceneSurface, true>>(reg, "sub.send_scene_surface", "Sub Send Surface", "Buses", "sub.send_scene_surface", false); }
void register_sub_recv_scene_surface(NodeRegistry& reg)  { regBusNode<BusDataLikeNode<SignalType::SceneSurface, true>>(reg, "sub.recv_scene_surface", "Sub Recv Surface", "Buses", "sub.recv_scene_surface", true); }

void registerBusNodes6B(NodeRegistry& reg)
{
    register_bus_send_audio(reg); register_bus_recv_audio(reg);
    register_bus_send_cv(reg); register_bus_recv_cv(reg);
    register_bus_send_midi(reg); register_bus_recv_midi(reg);
    register_bus_send_data(reg); register_bus_recv_data(reg);
    register_bus_send_scene_object(reg); register_bus_recv_scene_object(reg);
    register_bus_send_scene_material(reg); register_bus_recv_scene_material(reg);
    register_bus_send_scene_surface(reg); register_bus_recv_scene_surface(reg);
    register_sub_send_audio(reg); register_sub_recv_audio(reg);
    register_sub_send_cv(reg); register_sub_recv_cv(reg);
    register_sub_send_midi(reg); register_sub_recv_midi(reg);
    register_sub_send_data(reg); register_sub_recv_data(reg);
    register_sub_send_scene_object(reg); register_sub_recv_scene_object(reg);
    register_sub_send_scene_material(reg); register_sub_recv_scene_material(reg);
    register_sub_send_scene_surface(reg); register_sub_recv_scene_surface(reg);
}

} // namespace plugit::nodes
