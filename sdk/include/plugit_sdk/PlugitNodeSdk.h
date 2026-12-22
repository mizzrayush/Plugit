#pragma once

// Plugit Native C++ Node SDK (Pure C++20, Zero JUCE UI Dependencies)
// Phase 7 Section P (7.208-7.214)

#include "plugit/core/NodeProcessor.h"
#include "plugit/core/SignalTypes.h"
#include "plugit/nodes/NodeRegistry.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#define PLUGIT_NODE_SDK_API_VERSION 1

#define PLUGIT_NODE_SDK_DECLARE_ABI(ver) \
    static_assert((ver) == PLUGIT_NODE_SDK_API_VERSION, \
                  "Plugit Node SDK ABI version mismatch: expected version 1")

namespace plugit::sdk {

using PortSpec  = plugit::core::PortDescriptor;
using ParamSpec = plugit::core::ParameterDescriptor;
using ProcessContext = plugit::core::ProcessContext;
using PortView = plugit::core::PortView;
using SignalType = plugit::core::SignalType;

[[nodiscard]] inline constexpr PortSpec audioIn(const char* name) noexcept
{
    return PortSpec{name, SignalType::Audio, false};
}

[[nodiscard]] inline constexpr PortSpec audioOut(const char* name) noexcept
{
    return PortSpec{name, SignalType::Audio, true};
}

[[nodiscard]] inline constexpr PortSpec cvIn(const char* name) noexcept
{
    return PortSpec{name, SignalType::CV, false};
}

[[nodiscard]] inline constexpr PortSpec cvOut(const char* name) noexcept
{
    return PortSpec{name, SignalType::CV, true};
}

[[nodiscard]] inline constexpr PortSpec midiIn(const char* name = "MIDI In") noexcept
{
    return PortSpec{name, SignalType::Midi, false};
}

[[nodiscard]] inline constexpr PortSpec midiOut(const char* name = "MIDI Out") noexcept
{
    return PortSpec{name, SignalType::Midi, true};
}

[[nodiscard]] inline constexpr ParamSpec floatParam(
    const char* id,
    const char* displayName,
    float minVal,
    float maxVal,
    float defaultVal,
    float skew = 1.0f,
    const char* unit = "") noexcept
{
    return ParamSpec{id, displayName, minVal, maxVal, defaultVal, skew, unit, "", 0.0f};
}

[[nodiscard]] inline constexpr ParamSpec choiceParam(
    const char* id,
    const char* displayName,
    const char* choiceLabels,
    int defaultIndex = 0,
    int numChoices = 2) noexcept
{
    const float maxV = static_cast<float>(numChoices > 1 ? (numChoices - 1) : 1);
    const float defV = static_cast<float>(defaultIndex >= 0 ? defaultIndex : 0);
    return ParamSpec{id, displayName, 0.0f, maxV, defV, 1.0f, "", choiceLabels, 1.0f};
}

// Base class for user-authored real-time DSP nodes.
// Subclasses must obey Plugit's audio-thread contract: ZERO heap allocations,
// ZERO locks, and bounded O(N) math inside processSubBlock().
class CustomNodeBase : public plugit::core::NodeProcessor {
public:
    static constexpr size_t kMaxCustomParams = 64;

    CustomNodeBase() noexcept
    {
        for (auto& p : params_)
            p.store(0.0f, std::memory_order_relaxed);
    }

    ~CustomNodeBase() override = default;

    void prepare(double sampleRate, size_t maxSubBlockSize) override
    {
        sampleRate_ = (sampleRate > 1000.0) ? sampleRate : 48000.0;
        if (!paramsInitialized_) {
            initParamDefaults();
            paramsInitialized_ = true;
        }
        onPrepare(sampleRate_, maxSubBlockSize);
    }

    void reset() noexcept override
    {
        onReset();
    }

    void setParameter(uint32_t paramIndex, float value) noexcept override
    {
        if (paramIndex >= kMaxCustomParams)
            return;
        const auto descs = getParameters();
        if (paramIndex < descs.size()) {
            const float lo = descs[paramIndex].minValue;
            const float hi = (descs[paramIndex].maxValue > lo) ? descs[paramIndex].maxValue : lo;
            if (!std::isfinite(value))
                value = descs[paramIndex].defaultValue;
            value = std::clamp(value, lo, hi);
        } else if (!std::isfinite(value)) {
            value = 0.0f;
        }
        params_[paramIndex].store(value, std::memory_order_relaxed);
    }

protected:
    virtual void onPrepare(double sampleRate, size_t maxSubBlockSize)
    {
        (void)sampleRate;
        (void)maxSubBlockSize;
    }

    virtual void onReset() noexcept {}

    void initParamDefaults() noexcept
    {
        const auto descs = getParameters();
        const size_t n = std::min(descs.size(), kMaxCustomParams);
        for (size_t i = 0; i < n; ++i)
            params_[i].store(descs[i].defaultValue, std::memory_order_relaxed);
    }

    [[nodiscard]] float paramValue(uint32_t paramIndex, float fallback = 0.0f) const noexcept
    {
        if (paramIndex >= kMaxCustomParams)
            return fallback;
        return params_[paramIndex].load(std::memory_order_relaxed);
    }

    [[nodiscard]] double sampleRate() const noexcept { return sampleRate_; }

    static float sanitize(float x) noexcept
    {
        return std::isfinite(x) ? x : 0.0f;
    }

private:
    std::array<std::atomic<float>, kMaxCustomParams> params_{};
    double sampleRate_ = 48000.0;
    bool paramsInitialized_ = false;
};

class CustomNodeRegistrar {
public:
    struct RegistrationEntry {
        const char* typeId = "";
        const char* displayName = "";
        const char* category = "Custom";
        void (*registerFn)(plugit::nodes::NodeRegistry&) = nullptr;
    };

    static std::vector<RegistrationEntry>& entries()
    {
        static std::vector<RegistrationEntry> instance;
        return instance;
    }

    static void add(RegistrationEntry entry)
    {
        if (entry.typeId == nullptr || entry.registerFn == nullptr)
            return;
        auto& list = entries();
        for (const auto& existing : list) {
            if (std::string_view(existing.typeId) == std::string_view(entry.typeId))
                return;
        }
        list.push_back(entry);
    }

    static void registerAll(plugit::nodes::NodeRegistry& registry)
    {
        for (const auto& entry : entries()) {
            if (entry.registerFn != nullptr && !registry.contains(entry.typeId))
                entry.registerFn(registry);
        }
    }

    [[nodiscard]] static std::span<const RegistrationEntry> registered() noexcept
    {
        return entries();
    }
};

template <typename NodeT>
struct AutoNodeRegistrar {
    AutoNodeRegistrar(const char* typeId, const char* displayName, const char* category)
    {
        CustomNodeRegistrar::add(CustomNodeRegistrar::RegistrationEntry{
            typeId,
            displayName,
            category,
            +[](plugit::nodes::NodeRegistry& reg) {
                reg.registerType<NodeT>(NodeT::kDisplayName, NodeT::kCategory);
            },
        });
    }
};

} // namespace plugit::sdk

#define PLUGIT_SDK_CONCAT_IMPL(a, b) a##b
#define PLUGIT_SDK_CONCAT(a, b) PLUGIT_SDK_CONCAT_IMPL(a, b)

#define PLUGIT_REGISTER_CUSTOM_NODE_IMPL(ClassName, TypeId, DisplayName, Category, UniqueId) \
    namespace { \
    struct PLUGIT_SDK_CONCAT(PlugitCustomNodeReg_, UniqueId) { \
        static void registerOne(plugit::nodes::NodeRegistry& reg) { \
            reg.registerType<ClassName>(DisplayName, Category); \
        } \
        PLUGIT_SDK_CONCAT(PlugitCustomNodeReg_, UniqueId)() { \
            plugit::sdk::CustomNodeRegistrar::add({TypeId, DisplayName, Category, &registerOne}); \
        } \
    }; \
    const PLUGIT_SDK_CONCAT(PlugitCustomNodeReg_, UniqueId) PLUGIT_SDK_CONCAT(gPlugitCustomNodeReg_, UniqueId){}; \
    } \
    static_assert(sizeof(TypeId) > 1, "Custom Plugit node TypeId must be non-empty");

#define PLUGIT_REGISTER_CUSTOM_NODE(ClassName, TypeId, DisplayName, Category) \
    PLUGIT_REGISTER_CUSTOM_NODE_IMPL(ClassName, TypeId, DisplayName, Category, __COUNTER__)
