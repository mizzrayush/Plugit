#pragma once
#include <array>
#include <string_view>

namespace plugit::editor {

struct NodeHelpDoc6B {
    std::string_view typeId;
    std::string_view summary;
    std::array<const char*, 4> steps;
};

[[nodiscard]] const NodeHelpDoc6B* findNodeHelpDoc6B(std::string_view typeId) noexcept;
[[nodiscard]] const NodeHelpDoc6B* findNodeHelpDoc6BPart2(std::string_view typeId) noexcept;

} // namespace plugit::editor
