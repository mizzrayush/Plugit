#pragma once
#include "plugit/core/datit/DatitAst.h"
#include "plugit/core/datit/SourceLocation.h"
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace plugit::core::datit {

struct SymbolEntry {
    std::string name;
    SymbolKind kind = SymbolKind::Unresolved;
    DatitType type{};
    uint32_t slot = 0;
    bool isMutable = false;
    std::optional<ConstValue> constValue;
};

class DatitAnalyzer {
public:
    static constexpr uint32_t kMaxParams = 32;
    static constexpr uint32_t kMaxFeeds = 8;
    static constexpr uint32_t kMaxDynamicIo = 16;
    static constexpr uint32_t kMaxBufferCapacity = 16777216u; // 16,777,216 samples total per node
    static constexpr int64_t kMaxStaticLoopIterations = 65536;

    explicit DatitAnalyzer(DiagnosticBag& diags);

    bool analyze(ProgramNode& program);

    // Helper passes implemented in DatitAnalyzerV2.cpp
    static void discoverDynamicIoPorts(ProgramNode& program);
    static void desugarMathAndVariadics(Expr& expr);
    bool checkNoRecursion(const ProgramNode& program);
    void specializeStatefulFunctions(ProgramNode& program);
    static void markBlockRateHoistable(ProgramNode& program);
    static std::optional<double> evalConstExprAtSampleRate(const Expr& expr, double sampleRate, const ProgramNode& prog);

private:
    void pushScope();
    void popScope();
    bool declareSymbol(SymbolEntry entry, SourceSpan span);
    [[nodiscard]] const SymbolEntry* lookupSymbol(std::string_view name) const noexcept;
    [[nodiscard]] const StructDecl* findStruct(std::string_view name) const noexcept;
    [[nodiscard]] const FunctionDecl* findFunction(std::string_view name) const noexcept;
    [[nodiscard]] const SpectralDecl* findSpectral(std::string_view name) const noexcept;

    void registerBuiltins();
    void registerDeclarations(ProgramNode& program);
    void analyzeFunction(FunctionDecl& fn);
    void analyzeSpectral(SpectralDecl& sp);
    void analyzeFeed(FeedDecl& fd);
    void analyzeLatency(ProgramNode& program);

    void analyzeStmt(Stmt& stmt, bool inSampleOrControlStage);
    void analyzeBlock(BlockStmt& blk, bool createNewScope, bool inSampleOrControlStage);
    void analyzeVarDecl(VarDeclStmt& decl, SourceSpan span);
    void analyzeTupleVarDecl(TupleVarDeclStmt& decl, SourceSpan span);
    void analyzeAssign(AssignStmt& assign, SourceSpan span);
    void analyzeFor(ForRangeStmt& loop, SourceSpan span, bool inSampleOrControlStage);
    void analyzeCFor(CForStmt& loop, SourceSpan span, bool inSampleOrControlStage);
    void analyzeWhile(WhileStmt& loop, SourceSpan span, bool inSampleOrControlStage);
    void analyzeSwitch(SwitchStmt& sw, SourceSpan span, bool inSampleOrControlStage);

    DatitType analyzeExpr(Expr& expr);
    DatitType analyzeBinary(BinaryExpr& bin, Expr& owner);
    DatitType analyzeCall(CallExpr& call, Expr& owner);
    DatitType analyzeMethodCall(CallExpr& call, Expr& owner);
    void tryFoldBuiltinCall(CallExpr& call, Expr& owner);
    void assignLValueWritabilityCheck(const Expr& target, SourceSpan span);

    [[nodiscard]] static DatitType widenNumeric(const DatitType& a, const DatitType& b) noexcept;
    [[nodiscard]] static std::optional<ConstValue> evalBinaryConst(
        BinaryOp op, const ConstValue& a, const ConstValue& b,
        const DatitType& resultType, DiagnosticBag& diags, SourceSpan span);

    DiagnosticBag& diags_;
    const ProgramNode* currentProgram_ = nullptr;
    std::vector<std::unordered_map<std::string, SymbolEntry>> scopes_;
    std::unordered_map<std::string, size_t> structIndex_;
    std::unordered_map<std::string, size_t> functionIndex_;
    std::unordered_map<std::string, size_t> spectralIndex_;

    std::optional<DatitType> currentReturnType_;
    FunctionDecl* currentFunction_ = nullptr;
    bool inSpectralScope_ = false;
    bool inLatencyExpr_ = false;
    bool inFeedScope_ = false;
    int loopDepth_ = 0;
    int switchDepth_ = 0;

    uint32_t nextLocalSlot_ = 0;
    uint32_t nextZ1Slot_ = 0;
    uint32_t nextStatefulSlot_ = 0;
    uint32_t nextSpectralCallSlot_ = 0;
};

} // namespace plugit::core::datit
