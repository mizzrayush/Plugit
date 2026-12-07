#pragma once
#include "plugit/core/datit/DatitAst.h"
#include "plugit/core/datit/DatitToken.h"
#include "plugit/core/datit/SourceLocation.h"
#include <span>

namespace plugit::core::datit {

class DatitParser {
public:
    DatitParser(std::span<const Token> tokens, DiagnosticBag& diags);

    [[nodiscard]] ProgramNode parseProgram();

private:
    [[nodiscard]] bool isAtEnd() const noexcept;
    [[nodiscard]] const Token& peek(size_t lookahead = 0) const noexcept;
    [[nodiscard]] const Token& previous() const noexcept;
    const Token& advance() noexcept;
    bool check(TokenKind kind) const noexcept;
    bool match(TokenKind kind) noexcept;
    bool expect(TokenKind kind, std::string_view message);
    void consumeOptionalSemicolon(std::string_view message);
    void synchronizeTopLevel() noexcept;
    void synchronizeStatement() noexcept;

    [[nodiscard]] uint64_t nextAstId() noexcept { return nextAstId_++; }

    // Declarations
    void parseDirective(ProgramNode& prog);
    void parsePortDecl(ProgramNode& prog, bool isOutput);
    void parseParamDecl(ProgramNode& prog);
    void parseStateOrHistoryDecl(ProgramNode& prog, bool isHistory);
    void parseStateListInto(std::vector<StateDecl>& out, bool isHistory, bool insideFunction);
    void parseBufferOrTableDecl(ProgramNode& prog, bool isTable);
    void parseDelayOrDataDecl(std::vector<BufferDecl>& out, bool isDelay, bool isShared, bool isData, bool insideFunction);
    void parseStructDecl(ProgramNode& prog);
    void parseFunctionDecl(ProgramNode& prog, bool isInline);
    void parseSpectralDecl(ProgramNode& prog);
    void parseFeedDecl(ProgramNode& prog);
    void parseLatencyDecl(ProgramNode& prog);
    void parseStageBlock(std::vector<StmtPtr>& targetStmts);

    // Types
    [[nodiscard]] DatitType parseType();
    [[nodiscard]] SignalDomain parseSignalDomain();

    // Statements
    [[nodiscard]] StmtPtr parseStatement();
    [[nodiscard]] StmtPtr parseBlock();
    [[nodiscard]] StmtPtr parseVarDecl(bool isConst, bool requireSemicolon = true);
    [[nodiscard]] StmtPtr parseIfStmt();
    [[nodiscard]] StmtPtr parseForStmt();
    [[nodiscard]] StmtPtr parseWhileStmt();
    [[nodiscard]] StmtPtr parseSwitchStmt();
    [[nodiscard]] StmtPtr parseReturnStmt();

    // Expressions (Pratt Precedence Climbing)
    [[nodiscard]] ExprPtr parseExpression(int minPrec = 1);
    [[nodiscard]] ExprPtr parseTernary(ExprPtr cond);
    [[nodiscard]] ExprPtr parseUnary();
    [[nodiscard]] ExprPtr parsePostfix(ExprPtr base);
    [[nodiscard]] ExprPtr parsePrimary();
    [[nodiscard]] ExprPtr parseZ1Expr(SourcePos startPos);
    [[nodiscard]] ExprPtr parsePrevExpr(SourcePos startPos);
    [[nodiscard]] ExprPtr parseCallOrCast(std::string name, SourcePos startPos);
    [[nodiscard]] ExprPtr parseStructInit(std::string typeName, SourcePos startPos);

    [[nodiscard]] static int binaryPrecedence(TokenKind kind) noexcept;
    [[nodiscard]] static BinaryOp tokenToBinaryOp(TokenKind kind) noexcept;

    std::span<const Token> tokens_;
    DiagnosticBag& diags_;
    size_t cursor_ = 0;
    uint64_t nextAstId_ = 1;
};

} // namespace plugit::core::datit
