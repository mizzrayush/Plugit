#pragma once
#include "plugit/core/datit/DatitCodegen.h"
#include <array>
#include <cstdint>
#include <vector>

namespace plugit::core::datit::opt_detail {

struct RegRef {
    bool isInt = false;
    uint16_t reg = 0;
};

struct OpEffectInfo {
    uint8_t numReads = 0;
    std::array<RegRef, 8> reads{};
    bool writesDst = false;
    bool dstIsInt = false;
    bool hasSideEffect = false;
    bool isPure = false;
    bool isTerminator = false;
    bool usesPackedArgs = false;
    bool canRewriteA = false;
    bool canRewriteB = false;
    bool canRewriteImmReg = false;

    void addRead(bool isIntBank, uint16_t reg) noexcept
    {
        if (numReads < reads.size())
            reads[numReads++] = RegRef{isIntBank, reg};
    }
};

[[nodiscard]] OpEffectInfo describeInstruction(const Instruction& ins, const DatitBytecodeProgram& prog) noexcept;
[[nodiscard]] std::vector<uint8_t> computeBlockLeaders(const DatitBytecodeProgram& prog);
[[nodiscard]] uint32_t internFloatConstOpt(DatitBytecodeProgram& prog, double val);
[[nodiscard]] uint32_t internIntConstOpt(DatitBytecodeProgram& prog, int64_t val);

bool passConstFoldAndStrengthReduce(DatitBytecodeProgram& prog, const std::vector<uint8_t>& leaders);
bool passCopyPropAndLocalCse(DatitBytecodeProgram& prog, const std::vector<uint8_t>& leaders);
bool passControlFlowSimplify(DatitBytecodeProgram& prog);
bool passIntraBlockDce(DatitBytecodeProgram& prog, const std::vector<uint8_t>& leaders);
uint32_t compactNopsAndRemapPcs(DatitBytecodeProgram& prog);

} // namespace plugit::core::datit::opt_detail
