#pragma once
#include "plugit/core/NodeProcessor.h"
#include <cstddef>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace plugit::nodes {

struct NodeMetadata {
    std::string typeId;
    std::string displayName;
    std::string category;
    std::vector<core::PortDescriptor> ports;
    std::vector<core::ParameterDescriptor> parameters;
};

class NodeRegistry {
public:
    using FactoryFn = std::function<std::unique_ptr<core::NodeProcessor>()>;

    struct Entry {
        NodeMetadata meta;
        FactoryFn factory;
    };

    void registerNode(NodeMetadata meta, FactoryFn factory);

    template <typename NodeT>
    void registerType(std::string displayName, std::string category)
    {
        NodeT proto;
        auto portsSpan = proto.getPorts();
        auto paramsSpan = proto.getParameters();
        NodeMetadata meta{
            .typeId = proto.getTypeId(),
            .displayName = std::move(displayName),
            .category = std::move(category),
            .ports = std::vector<core::PortDescriptor>(portsSpan.begin(), portsSpan.end()),
            .parameters = std::vector<core::ParameterDescriptor>(paramsSpan.begin(), paramsSpan.end()),
        };
        registerNode(std::move(meta), []() -> std::unique_ptr<core::NodeProcessor> {
            return std::make_unique<NodeT>();
        });
    }

    [[nodiscard]] std::unique_ptr<core::NodeProcessor> create(std::string_view typeId) const;
    [[nodiscard]] const NodeMetadata* find(std::string_view typeId) const noexcept;
    [[nodiscard]] bool contains(std::string_view typeId) const noexcept;
    [[nodiscard]] size_t count() const noexcept { return orderedTypeIds_.size(); }
    [[nodiscard]] std::vector<const NodeMetadata*> allMetadata() const;

private:
    const char* internString(const char* s);

    std::shared_ptr<std::deque<std::string>> stringPool_ = std::make_shared<std::deque<std::string>>();
    std::unordered_map<std::string, Entry> entries_;
    std::vector<std::string> orderedTypeIds_;
};

} // namespace plugit::nodes
