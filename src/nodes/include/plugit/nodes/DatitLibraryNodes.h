#pragma once
#include "plugit/core/NodeProcessor.h"
#include "plugit/core/datit/DatitCompiler.h"
#include "plugit/core/datit/DatitVm.h"
#include "plugit/nodes/NodeRegistry.h"
#include <array>
#include <atomic>
#include <memory>
#include <span>
#include <string_view>

namespace plugit::nodes {

struct DatitModuleSpec {
    const char* typeId;
    const char* displayName;
    const char* category;
    const char* source;
};

// Reusable compiled-bytecode-backed NodeProcessor for all 80+ built-in Datit DSP library modules.
class DatitLibraryNode final : public core::NodeProcessor {
public:
    explicit DatitLibraryNode(DatitModuleSpec spec);
    ~DatitLibraryNode() override = default;

    [[nodiscard]] const char* getTypeId() const noexcept override { return spec_.typeId; }
    [[nodiscard]] std::span<const core::PortDescriptor> getPorts() const noexcept override;
    [[nodiscard]] std::span<const core::ParameterDescriptor> getParameters() const noexcept override;

    void prepare(double sampleRate, size_t maxSubBlockSize) override;
    void reset() noexcept override;
    void setParameter(uint32_t paramIndex, float plainOrNormalizedValue) noexcept override;

    void processSubBlock(
        const core::ProcessContext& ctx,
        std::span<const core::PortView> inputs,
        std::span<core::PortView> outputs) noexcept override;

    [[nodiscard]] std::string_view getProgramSource() const noexcept override { return spec_.source; }

private:
    struct CachedEntry;
    static std::shared_ptr<const CachedEntry> getOrCompileEntry(const DatitModuleSpec& spec);

    static constexpr size_t kMaxLibParams = 16;
    DatitModuleSpec spec_;
    std::shared_ptr<const CachedEntry> entry_;
    std::shared_ptr<const core::datit::DatitBytecodeProgram> program_;
    core::datit::DatitVmInstance vm_;
    std::array<std::atomic<float>, kMaxLibParams> macroParams_{};
    std::array<float, kMaxLibParams> appliedParams_{};

    std::array<float, core::kSubBlockSize> in0_{}, in1_{}, in2_{}, in3_{};
    std::array<float, core::kSubBlockSize> out0_{}, out1_{};
};

std::span<const DatitModuleSpec> getDatitLibraryBank1() noexcept; // 20 Modules: Filters, EQs & Synths
std::span<const DatitModuleSpec> getDatitLibraryBank2() noexcept; // 20 Modules: Chaos, Drums & Saturators
std::span<const DatitModuleSpec> getDatitLibraryBank3() noexcept; // 20 Modules: Space, Mod FX & Dynamics
std::span<const DatitModuleSpec> getDatitLibraryBank4() noexcept; // 20 Modules: Mastering, Analysis & Modulators

void registerDatitModuleById(NodeRegistry& registry, std::string_view typeId);
void registerDatitLibraryNodes(NodeRegistry& registry);

} // namespace plugit::nodes
