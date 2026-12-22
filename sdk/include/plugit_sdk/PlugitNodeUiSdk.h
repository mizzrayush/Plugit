#pragma once

// Plugit Opt-In Native C++ Node UI SDK (JUCE GUI Layer)
// Separate from PlugitNodeSdk.h so pure C++20 DSP nodes remain 100% JUCE-free.

#include "plugit/core/NodeProcessor.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>

namespace plugit::sdk {

struct CustomUiContext {
    uint64_t nodeId = 0;
    std::string typeId;
    std::function<float(uint32_t paramIndex)> getParam;
    std::function<void(uint32_t paramIndex, float plainValue)> setParam;
    std::function<void(uint32_t paramIndex)> beginGesture;
    std::function<void(uint32_t paramIndex)> endGesture;
    std::function<bool(plugit::core::NodeVisualTelemetry& out)> readTelemetry;
};

class CustomNodeUiRegistry {
public:
    using FactoryFn = std::function<std::unique_ptr<juce::Component>(const CustomUiContext&)>;

    static CustomNodeUiRegistry& instance()
    {
        static CustomNodeUiRegistry reg;
        return reg;
    }

    void registerFactory(std::string_view typeId, FactoryFn factory)
    {
        if (typeId.empty() || !factory)
            return;
        factories_[std::string(typeId)] = std::move(factory);
    }

    void unregisterFactory(std::string_view typeId)
    {
        factories_.erase(std::string(typeId));
    }

    [[nodiscard]] bool hasFactory(std::string_view typeId) const
    {
        return factories_.find(std::string(typeId)) != factories_.end();
    }

    [[nodiscard]] std::unique_ptr<juce::Component> create(std::string_view typeId, const CustomUiContext& ctx) const
    {
        auto it = factories_.find(std::string(typeId));
        if (it == factories_.end() || !it->second)
            return nullptr;
        return it->second(ctx);
    }

private:
    std::unordered_map<std::string, FactoryFn> factories_;
};

} // namespace plugit::sdk

#define PLUGIT_UI_SDK_CONCAT_IMPL(a, b) a##b
#define PLUGIT_UI_SDK_CONCAT(a, b) PLUGIT_UI_SDK_CONCAT_IMPL(a, b)

#define PLUGIT_REGISTER_CUSTOM_NODE_UI_IMPL(ComponentClass, TypeId, UniqueId) \
    namespace { \
    struct PLUGIT_UI_SDK_CONCAT(PlugitCustomNodeUiReg_, UniqueId) { \
        PLUGIT_UI_SDK_CONCAT(PlugitCustomNodeUiReg_, UniqueId)() { \
            plugit::sdk::CustomNodeUiRegistry::instance().registerFactory( \
                TypeId, \
                [](const plugit::sdk::CustomUiContext& ctx) -> std::unique_ptr<juce::Component> { \
                    return std::make_unique<ComponentClass>(ctx); \
                }); \
        } \
    }; \
    const PLUGIT_UI_SDK_CONCAT(PlugitCustomNodeUiReg_, UniqueId) PLUGIT_UI_SDK_CONCAT(gPlugitCustomNodeUiReg_, UniqueId){}; \
    }

#define PLUGIT_REGISTER_CUSTOM_NODE_UI(ComponentClass, TypeId) \
    PLUGIT_REGISTER_CUSTOM_NODE_UI_IMPL(ComponentClass, TypeId, __COUNTER__)
