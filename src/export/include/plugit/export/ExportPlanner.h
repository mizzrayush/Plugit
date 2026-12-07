#pragma once

namespace plugit::exporter {

class ExportPlanner {
public:
    ExportPlanner() = default;
    [[nodiscard]] bool isReady() const noexcept;
};

} // namespace plugit::exporter
