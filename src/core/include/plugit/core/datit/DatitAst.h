#pragma once
#include "plugit/core/datit/DatitToken.h"
#include "plugit/core/datit/DatitType.h"
#include "plugit/core/datit/SourceLocation.h"
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace plugit::core::datit {

struct ConstValue {
    enum class Kind : uint8_t { Bool = 0, Int = 1, Float = 2 };
    Kind kind = Kind::Float;
    bool boolVal = false;
    int64_t intVal = 0;
    double floatVal = 0.0;

    static ConstValue fromBool(bool v) noexcept { return {Kind::Bool, v, v ? 1 : 0, v ? 1.0 : 0.0}; }
    static ConstValue fromInt(int64_t v) noexcept { return {Kind::Int, v != 0, v, static_cast<double>(v)}; }
    static ConstValue fromFloat(double v) noexcept { return {Kind::Float, v != 0.0, static_cast<int64_t>(v), v}; }

    [[nodiscard]] double asFloat() const noexcept
    {
        if (kind == Kind::Int) return static_cast<double>(intVal);
        if (kind == Kind::Bool) return boolVal ? 1.0 : 0.0;
        return floatVal;
    }
    [[nodiscard]] int64_t asInt() const noexcept
    {
        if (kind == Kind::Int) return intVal;
        if (kind == Kind::Bool) return boolVal ? 1 : 0;
        return static_cast<int64_t>(floatVal);
    }
    [[nodiscard]] bool asBool() const noexcept
    {
        if (kind == Kind::Bool) return boolVal;
        if (kind == Kind::Int) return intVal != 0;
        return floatVal != 0.0;
    }
};

enum class UnaryOp : uint8_t { Neg, LogicalNot, BitNot };

enum class BinaryOp : uint8_t {
    Add, Sub, Mul, Div, Mod, Pow,
    Eq, Neq, Lt, Le, Gt, Ge,
    And, Or,
    BitAnd, BitOr, BitXor, Shl, Shr
};

enum class AssignOp : uint8_t { Assign, AddAssign, SubAssign, MulAssign, DivAssign };

enum class SymbolKind : uint8_t {
    Unresolved = 0,
    Local,
    Const,
    Param,
    PortIn,
    PortOut,
    State,
    History,
    Buffer,
    Table,
    Delay,
    SharedData,
    Spectral,
    SpectralVar,
    Feed,
    Function,
    BuiltinConst,
    StructType
};

struct Expr;
struct Stmt;
using ExprPtr = std::unique_ptr<Expr>;
using StmtPtr = std::unique_ptr<Stmt>;

struct LiteralExpr {
    ConstValue value{};
    NumericUnit unit = NumericUnit::None;
};

struct IdentExpr {
    std::string name;
    SymbolKind resolvedKind = SymbolKind::Unresolved;
    uint32_t resolvedSlot = 0;
};

struct UnaryExpr {
    UnaryOp op = UnaryOp::Neg;
    ExprPtr operand;
};

struct BinaryExpr {
    BinaryOp op = BinaryOp::Add;
    ExprPtr lhs;
    ExprPtr rhs;
};

struct TernaryExpr {
    ExprPtr cond;
    ExprPtr thenExpr;
    ExprPtr elseExpr;
    bool isEager = false; // Nucli/Datit v2 eager '?' evaluates both branches cleanly
};

struct UpdateExpr {
    bool isIncrement = true;
    bool isPrefix = true;
    ExprPtr target;
};

struct CastExpr {
    DatitType targetType;
    ExprPtr expr;
};

struct CallExpr {
    std::string callee;
    std::vector<ExprPtr> args;
    bool isBuiltin = false;
    bool isStatefulBuiltin = false;
    uint32_t resolvedSlot = 0;

    // v2 method call / spectral / multi-return extensions
    ExprPtr receiver;
    bool isMethodCall = false;
    bool isSpectralCall = false;
    bool isSharedTarget = false;
    SymbolKind resolvedReceiverKind = SymbolKind::Unresolved;
    uint32_t resolvedReceiverSlot = 0;
    std::vector<DatitType> returnTypes;
};

struct Z1Expr {
    ExprPtr input;
    ExprPtr initialValue; // Optional
    uint32_t resolvedZ1Slot = 0;
};

struct PrevExpr {
    std::string targetName;
    SymbolKind resolvedKind = SymbolKind::Unresolved;
    uint32_t resolvedSlot = 0;
};

struct IndexExpr {
    ExprPtr target;
    ExprPtr index;
    uint32_t resolvedCapacity = 0;
};

struct MemberExpr {
    ExprPtr object;
    std::string fieldName;
    uint32_t resolvedFieldIndex = 0;
};

struct StructFieldInit {
    std::string fieldName;
    ExprPtr value;
};

struct StructInitExpr {
    std::string typeName;
    std::vector<StructFieldInit> fields;
};

struct Expr {
    uint64_t astId = 0;
    SourceSpan span{};
    DatitType type{};
    std::optional<ConstValue> foldedConst;
    bool isBlockRateHoistable = false;
    std::variant<
        LiteralExpr,
        IdentExpr,
        UnaryExpr,
        BinaryExpr,
        TernaryExpr,
        UpdateExpr,
        CastExpr,
        CallExpr,
        Z1Expr,
        PrevExpr,
        IndexExpr,
        MemberExpr,
        StructInitExpr
    > node;
};

struct BlockStmt {
    std::vector<StmtPtr> statements;
    bool createsScope = true;
};

struct VarDeclStmt {
    bool isConst = false;
    std::string name;
    std::optional<DatitType> declaredType;
    ExprPtr initializer;
    uint32_t resolvedSlot = 0;
    bool isBlockRateHoistable = false;
};

struct TupleVarDeclStmt {
    bool isConst = false;
    std::vector<std::string> names;
    std::vector<uint32_t> resolvedSlots;
    std::vector<DatitType> resolvedTypes;
    ExprPtr initializer;
};

struct AssignStmt {
    AssignOp op = AssignOp::Assign;
    ExprPtr target;
    ExprPtr value;
};

struct ExprStmt {
    ExprPtr expr;
};

struct IfStmt {
    ExprPtr cond;
    StmtPtr thenBranch;
    StmtPtr elseBranch; // Optional BlockStmt or IfStmt
};

struct ForRangeStmt {
    std::string varName;
    ExprPtr startExpr;
    ExprPtr endExpr;
    bool inclusive = false;
    uint32_t resolvedVarSlot = 0;
    int64_t verifiedMaxIterations = 1024;
    StmtPtr body;
};

struct CForStmt {
    StmtPtr init;
    ExprPtr cond;
    StmtPtr step;
    StmtPtr body;
    uint32_t maxIterations = 2048;
};

struct WhileStmt {
    ExprPtr cond;
    uint32_t maxIterations = 2048;
    StmtPtr body;
};

struct SwitchCase {
    std::vector<ExprPtr> matchValues; // Empty when isDefault == true
    bool isDefault = false;
    std::vector<StmtPtr> body;
};

struct SwitchStmt {
    ExprPtr discriminant;
    std::vector<SwitchCase> cases;
};

struct ReturnStmt {
    ExprPtr value; // Optional
    std::vector<ExprPtr> extraValues; // Multi-return `return lo, hi;`
};

struct BreakStmt {};
struct ContinueStmt {};

struct Stmt {
    uint64_t astId = 0;
    SourceSpan span{};
    std::variant<
        BlockStmt,
        VarDeclStmt,
        TupleVarDeclStmt,
        AssignStmt,
        ExprStmt,
        IfStmt,
        ForRangeStmt,
        CForStmt,
        WhileStmt,
        SwitchStmt,
        ReturnStmt,
        BreakStmt,
        ContinueStmt
    > node;
};

struct PortDecl {
    SourceSpan span{};
    bool isOutput = false;
    std::string name;
    SignalDomain domain = SignalDomain::Audio;
    uint32_t resolvedSlot = 0;
};

struct ParamDecl {
    SourceSpan span{};
    std::string name;
    double minVal = 0.0;
    double maxVal = 1.0;
    double defaultVal = 0.5;
    double skew = 1.0;
    double step = 0.0; // > 0 quantizes parameter to discrete steps
    std::string unit;
    uint32_t resolvedSlot = 0;
};

struct StateDecl {
    SourceSpan span{};
    bool isHistory = false;
    std::string name;
    std::optional<DatitType> declaredType;
    ExprPtr initializer; // Optional
    DatitType resolvedType{};
    uint32_t resolvedSlot = 0;
};

struct BufferDecl {
    SourceSpan span{};
    bool isTable = false;
    bool isDelay = false;
    bool isShared = false;
    bool isData = false;
    std::string name;
    uint32_t capacity = 0;
    ExprPtr capacityExpr; // Optional dynamic/constant capacity expression (e.g. samplerate * 2)
    double capacityPerHz = 0.0;
    double capacityBaseOffset = 0.0;
    bool scalesWithSampleRate = false;
    std::string presetGenerator; // Optional: e.g. "sine"
    std::vector<ExprPtr> initElements;
    uint32_t resolvedSlot = 0;
};

struct StructFieldDecl {
    SourceSpan span{};
    std::string name;
    DatitType type;
    ExprPtr defaultValue;
};

struct StructDecl {
    SourceSpan span{};
    std::string name;
    std::vector<StructFieldDecl> fields;
};

struct FnParamDecl {
    SourceSpan span{};
    std::string name;
    DatitType type;
    uint32_t resolvedSlot = 0;
};

struct FunctionDecl {
    SourceSpan span{};
    bool isInline = false;
    std::string name;
    std::vector<FnParamDecl> params;
    DatitType returnType = DatitType::voidT();
    std::vector<DatitType> extraReturnTypes;
    uint32_t returnArity = 1;
    std::vector<StateDecl> localStates;
    std::vector<BufferDecl> localBuffers;
    StmtPtr body;
    uint32_t resolvedFnIndex = 0;
    bool hasFunctionState = false;
};

struct SpectralDecl {
    SourceSpan span{};
    std::string name;
    uint32_t frameSize = 1024;
    uint32_t overlap = 4;
    std::vector<StmtPtr> body;
    uint32_t resolvedDeclIndex = 0;
};

struct FeedDecl {
    SourceSpan span{};
    std::string name;
    std::vector<StmtPtr> body;
    uint32_t resolvedFeedIndex = 0;
};

struct ProgramMetadata {
    std::string name{"Custom Datit DSP"};
    std::string category{"Custom"};
    std::string author;
    uint32_t oversampleFactor = 1;
};

struct ProgramNode {
    ProgramMetadata meta{};
    std::vector<PortDecl> ports;
    std::vector<ParamDecl> params;
    std::vector<VarDeclStmt> consts;
    std::vector<StateDecl> states;
    std::vector<BufferDecl> buffers;
    std::vector<StructDecl> structs;
    std::vector<FunctionDecl> functions;
    std::vector<SpectralDecl> spectrals;
    std::vector<FeedDecl> feeds;
    ExprPtr latencyExpr;
    uint32_t evaluatedConstantLatency = 0;
    bool usesDynamicIo = false;

    std::vector<StmtPtr> initStmts;
    std::vector<StmtPtr> controlStmts;
    std::vector<StmtPtr> sampleStmts;

    uint32_t totalZ1Slots = 0;
    uint32_t totalStatefulIntrinsicSlots = 0;
    uint32_t totalSpectralCallSlots = 0;
    uint32_t totalLocalSlots = 0;
};

class DatitAstPrinter {
public:
    [[nodiscard]] static std::string print(const ProgramNode& prog);
    [[nodiscard]] static std::string printExpr(const Expr& expr);
};

} // namespace plugit::core::datit
