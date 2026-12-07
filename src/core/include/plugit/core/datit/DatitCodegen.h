#pragma once
#include "plugit/core/datit/DatitAst.h"
#include "plugit/core/datit/DatitBytecode.h"
#include "plugit/core/datit/SourceLocation.h"
#include <unordered_map>
#include <vector>

namespace plugit::core::datit {

class DatitCodegen {
public:
    DatitCodegen(const ProgramNode& program, DiagnosticBag& diags);

    [[nodiscard]] DatitBytecodeProgram generate(bool enableOptimizer = true);

private:
    struct ValueLoc {
        bool isIntBank = false; // true = Int/Bool register, false = Float register
        uint16_t reg = 0;
    };

    struct LoopContext {
        uint32_t continuePc = 0;
        std::vector<uint32_t> breakPatches;
        std::vector<uint32_t> continuePatches;
    };

    uint16_t allocFloatReg();
    uint16_t allocFloatBlock(uint16_t count);
    uint16_t allocIntReg();
    uint16_t allocIntBlock(uint16_t count);

    uint32_t internFloatConst(double v);
    uint32_t internIntConst(int64_t v);

    uint32_t emit(Instruction ins, SourceSpan span = {});
    void patchJump(uint32_t insPc, uint32_t targetPc);

    void prepareDescriptors(DatitBytecodeProgram& prog);
    void emitInitStage(DatitBytecodeProgram& prog);
    void emitFunctions(DatitBytecodeProgram& prog);
    void emitSpectrals(DatitBytecodeProgram& prog);
    void emitFeeds(DatitBytecodeProgram& prog);
    void emitLatencyStage(DatitBytecodeProgram& prog);

    void emitStmt(const Stmt& stmt);
    void emitVarDecl(const VarDeclStmt& decl, SourceSpan span);
    void emitTupleVarDecl(const TupleVarDeclStmt& decl, SourceSpan span);
    void emitAssign(const AssignStmt& assign, SourceSpan span);
    void emitIf(const IfStmt& ifStmt, SourceSpan span);
    void emitFor(const ForRangeStmt& loop, SourceSpan span);
    void emitCFor(const CForStmt& loop, SourceSpan span);
    void emitWhile(const WhileStmt& loop, SourceSpan span);
    void emitSwitch(const SwitchStmt& sw, SourceSpan span);

    ValueLoc emitExpr(const Expr& expr);
    ValueLoc emitToFloatReg(const Expr& expr);
    ValueLoc emitToIntReg(const Expr& expr);
    ValueLoc emitToBoolReg(const Expr& expr);
    ValueLoc emitBinary(const BinaryExpr& bin, const Expr& owner);
    ValueLoc emitUpdate(const UpdateExpr& upd, const Expr& owner);
    ValueLoc emitCall(const CallExpr& call, const Expr& owner);
    ValueLoc emitMethodCall(const CallExpr& call, const Expr& owner);
    ValueLoc emitBuiltinCall(const CallExpr& call, const Expr& owner);

    void storeToLValue(const Expr& target, ValueLoc val, bool isIntVal, SourceSpan span);

    bool resolveStructStateOffset(const Expr& expr, uint32_t& baseSlotOut, bool& isStateOut) const;
    [[nodiscard]] static OpCode simpleMathUnaryOp(std::string_view name) noexcept;
    [[nodiscard]] uint16_t allocTypedSlot(const DatitType& t, uint16_t countNeeded);

    const ProgramNode& program_;
    DiagnosticBag& diags_;
    DatitBytecodeProgram out_;

    std::unordered_map<uint32_t, uint32_t> stateSlotToFlatOffset_;
    std::unordered_map<uint32_t, uint32_t> hoistedLocalToStateSlot_;
    std::unordered_map<uint32_t, uint32_t> historySlotToFlat_;
    std::unordered_map<uint32_t, uint32_t> localSlotToFlat_;
    std::unordered_map<std::string, uint32_t> structFieldCounts_;
    uint32_t nextFlatLocalSlot_ = 0;

    std::unordered_map<double, uint32_t> floatConstCache_;
    std::unordered_map<int64_t, uint32_t> intConstCache_;

    uint16_t curFloatReg_ = 0;
    uint16_t curIntReg_ = 0;
    uint16_t peakFloatReg_ = 8;
    uint16_t peakIntReg_ = 8;

    struct BreakTarget {
        bool isSwitch = false;
        std::vector<uint32_t> breakPatches;
    };
    std::vector<LoopContext> loopStack_;
    std::vector<std::vector<uint32_t>> switchBreakStack_;
    std::vector<bool> breakScopeIsSwitch_;
    bool inFunction_ = false;
    bool emittingControlHoist_ = false;
    bool emittingFeed_ = false;
    uint32_t audioSpectralMaxLatencySamples_ = 0;
    DatitType currentFnReturnType_{};
};

class DatitBytecodeOptimizer {
public:
    static void optimize(DatitBytecodeProgram& program);
};

} // namespace plugit::core::datit
