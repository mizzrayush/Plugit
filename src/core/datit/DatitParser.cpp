#include "plugit/core/datit/DatitParser.h"
#include <algorithm>
#include <utility>

namespace plugit::core::datit {

namespace {

bool isAssignToken(TokenKind k) noexcept
{
    return k == TokenKind::Equal || k == TokenKind::PlusEqual
        || k == TokenKind::MinusEqual || k == TokenKind::StarEqual
        || k == TokenKind::SlashEqual;
}

AssignOp tokenToAssignOp(TokenKind k) noexcept
{
    switch (k) {
    case TokenKind::PlusEqual:  return AssignOp::AddAssign;
    case TokenKind::MinusEqual: return AssignOp::SubAssign;
    case TokenKind::StarEqual:  return AssignOp::MulAssign;
    case TokenKind::SlashEqual: return AssignOp::DivAssign;
    default:                    return AssignOp::Assign;
    }
}

} // namespace

DatitParser::DatitParser(std::span<const Token> tokens, DiagnosticBag& diags)
    : tokens_(tokens)
    , diags_(diags)
{
}

bool DatitParser::isAtEnd() const noexcept
{
    return peek().kind == TokenKind::EndOfFile;
}

const Token& DatitParser::peek(size_t lookahead) const noexcept
{
    if (tokens_.empty()) {
        static const Token kEof{TokenKind::EndOfFile};
        return kEof;
    }
    const size_t idx = std::min(cursor_ + lookahead, tokens_.size() - 1);
    return tokens_[idx];
}

const Token& DatitParser::previous() const noexcept
{
    if (tokens_.empty() || cursor_ == 0)
        return peek();
    return tokens_[cursor_ - 1];
}

const Token& DatitParser::advance() noexcept
{
    if (!isAtEnd())
        ++cursor_;
    return previous();
}

bool DatitParser::check(TokenKind kind) const noexcept
{
    return peek().kind == kind;
}

bool DatitParser::match(TokenKind kind) noexcept
{
    if (!check(kind))
        return false;
    advance();
    return true;
}

bool DatitParser::expect(TokenKind kind, std::string_view message)
{
    if (match(kind))
        return true;
    diags_.error("DAT2001", std::string(message) + " (got " + std::string(tokenKindName(peek().kind)) + ")", peek().span);
    return false;
}

void DatitParser::synchronizeTopLevel() noexcept
{
    while (!isAtEnd()) {
        if (previous().kind == TokenKind::Semicolon || previous().kind == TokenKind::RBrace)
            return;
        switch (peek().kind) {
        case TokenKind::KwIn:
        case TokenKind::KwOut:
        case TokenKind::KwParam:
        case TokenKind::KwState:
        case TokenKind::KwHistory:
        case TokenKind::KwBuffer:
        case TokenKind::KwTable:
        case TokenKind::KwStruct:
        case TokenKind::KwFn:
        case TokenKind::KwFunction:
        case TokenKind::KwInit:
        case TokenKind::KwControl:
        case TokenKind::KwSample:
        case TokenKind::KwShared:
        case TokenKind::KwDelay:
        case TokenKind::KwFeed:
        case TokenKind::KwLatency:
        case TokenKind::KwSpectral:
        case TokenKind::At:
            return;
        default:
            advance();
        }
    }
}

void DatitParser::synchronizeStatement() noexcept
{
    while (!isAtEnd()) {
        if (previous().kind == TokenKind::Semicolon || check(TokenKind::RBrace))
            return;
        switch (peek().kind) {
        case TokenKind::KwLet:
        case TokenKind::KwVar:
        case TokenKind::KwConst:
        case TokenKind::KwIf:
        case TokenKind::KwFor:
        case TokenKind::KwWhile:
        case TokenKind::KwSwitch:
        case TokenKind::KwReturn:
        case TokenKind::KwBreak:
        case TokenKind::KwContinue:
            return;
        default:
            advance();
        }
    }
}

SignalDomain DatitParser::parseSignalDomain()
{
    if (match(TokenKind::KwAudio)) return SignalDomain::Audio;
    if (match(TokenKind::KwCv))    return SignalDomain::CV;
    if (match(TokenKind::KwMidi))  return SignalDomain::Midi;
    if (match(TokenKind::KwData))  return SignalDomain::Data;
    diags_.error("DAT2002", "Expected signal domain ('audio', 'cv', 'midi', or 'data')", peek().span);
    return SignalDomain::Audio;
}

DatitType DatitParser::parseType()
{
    if (match(TokenKind::KwFloat)) return DatitType::floatT();
    if (match(TokenKind::KwInt))   return DatitType::intT();
    if (match(TokenKind::KwBool))  return DatitType::boolT();
    if (match(TokenKind::KwAudio) || match(TokenKind::KwCv))
        return DatitType::floatT();
    if (match(TokenKind::KwBuffer) || match(TokenKind::KwTable)) {
        const bool isTable = (previous().kind == TokenKind::KwTable);
        uint32_t len = 0;
        if (match(TokenKind::LBracket)) {
            if (check(TokenKind::IntLit) && peek().intValue > 0)
                len = static_cast<uint32_t>(advance().intValue);
            else
                diags_.error("DAT2003", "Expected positive integer size in buffer/table type", peek().span);
            expect(TokenKind::RBracket, "Expected ']'");
        }
        return isTable ? DatitType::table(len) : DatitType::buffer(len);
    }
    if (match(TokenKind::Identifier))
        return DatitType::userStruct(previous().lexeme);

    diags_.error("DAT2004", "Expected type name", peek().span);
    return DatitType::error();
}

void DatitParser::parseDirective(ProgramNode& prog)
{
    advance(); // '@'
    if (!check(TokenKind::Identifier)) {
        diags_.error("DAT2005", "Expected directive identifier after '@'", peek().span);
        synchronizeTopLevel();
        return;
    }
    const std::string key = advance().lexeme;
    if (key == "inline") {
        if (check(TokenKind::KwFn) || check(TokenKind::KwFunction)) {
            advance();
            parseFunctionDecl(prog, true);
            return;
        }
        diags_.error("DAT2006", "'@inline' must precede 'fn' or 'function'", previous().span);
        return;
    }

    if (key == "name" && check(TokenKind::StringLit))
        prog.meta.name = advance().lexeme;
    else if (key == "category" && check(TokenKind::StringLit))
        prog.meta.category = advance().lexeme;
    else if (key == "author" && check(TokenKind::StringLit))
        prog.meta.author = advance().lexeme;
    else if (key == "oversample" && check(TokenKind::IntLit)) {
        const int64_t f = advance().intValue;
        prog.meta.oversampleFactor = (f == 2 || f == 4) ? static_cast<uint32_t>(f) : 1;
    } else {
        diags_.warn("DAT2007", "Unknown or malformed directive '@" + key + "'", previous().span);
        if (!isAtEnd() && !check(TokenKind::Semicolon))
            advance();
    }
    match(TokenKind::Semicolon);
}

void DatitParser::parsePortDecl(ProgramNode& prog, bool isOutput)
{
    const SourcePos startPos = previous().span.begin;
    std::vector<std::string> names;
    do {
        if (!check(TokenKind::Identifier)) {
            diags_.error("DAT2008", "Expected port identifier", peek().span);
            synchronizeTopLevel();
            return;
        }
        names.push_back(advance().lexeme);
    } while (match(TokenKind::Comma));

    SignalDomain dom = SignalDomain::Audio;
    if (match(TokenKind::Colon))
        dom = parseSignalDomain();

    expect(TokenKind::Semicolon, "Expected ';' after port declaration");
    const SourceSpan span{startPos, previous().span.end};
    for (auto& name : names) {
        prog.ports.push_back(PortDecl{span, isOutput, std::move(name), dom, 0});
    }
}

void DatitParser::parseBufferOrTableDecl(ProgramNode& prog, bool isTable)
{
    const SourcePos startPos = previous().span.begin;
    do {
        if (!check(TokenKind::Identifier)) {
            diags_.error("DAT2016", "Expected buffer/table identifier", peek().span);
            synchronizeTopLevel();
            return;
        }
        BufferDecl buf;
        buf.isTable = isTable;
        buf.name = advance().lexeme;

        if (match(TokenKind::LBracket)) {
            if (check(TokenKind::IntLit) && peek().intValue > 0)
                buf.capacity = static_cast<uint32_t>(advance().intValue);
            else
                diags_.error("DAT2017", "Buffer/table size must be a positive integer literal", peek().span);
            expect(TokenKind::RBracket, "Expected ']' after buffer size");
        } else if (match(TokenKind::LParen)) {
            if (check(TokenKind::IntLit) && peek().intValue > 0)
                buf.capacity = static_cast<uint32_t>(advance().intValue);
            else
                diags_.error("DAT2017", "Buffer/table size must be a positive integer literal", peek().span);
            expect(TokenKind::RParen, "Expected ')' after buffer size");
        }

        if (match(TokenKind::Equal)) {
            if (match(TokenKind::LBrace)) {
                while (!isAtEnd() && !check(TokenKind::RBrace)) {
                    buf.initElements.push_back(parseExpression());
                    if (!match(TokenKind::Comma)) break;
                }
                expect(TokenKind::RBrace, "Expected '}' after table initializer");
                if (buf.capacity == 0)
                    buf.capacity = static_cast<uint32_t>(buf.initElements.size());
            } else if (check(TokenKind::Identifier)) {
                buf.presetGenerator = advance().lexeme;
                if (match(TokenKind::LParen)) {
                    if (check(TokenKind::IntLit) && peek().intValue > 0) {
                        const uint32_t argLen = static_cast<uint32_t>(advance().intValue);
                        if (buf.capacity == 0) buf.capacity = argLen;
                    }
                    expect(TokenKind::RParen, "Expected ')' after table generator size");
                }
            }
        }

        if (buf.capacity == 0)
            buf.capacity = 4096;

        buf.span = {startPos, previous().span.end};
        prog.buffers.push_back(std::move(buf));
    } while (match(TokenKind::Comma));

    consumeOptionalSemicolon("Expected ';' after buffer/table declaration");
}

void DatitParser::parseStructDecl(ProgramNode& prog)
{
    const SourcePos startPos = previous().span.begin;
    if (!check(TokenKind::Identifier)) {
        diags_.error("DAT2018", "Expected struct name", peek().span);
        synchronizeTopLevel();
        return;
    }
    StructDecl sd;
    sd.name = advance().lexeme;
    if (!expect(TokenKind::LBrace, "Expected '{' to open struct body")) {
        synchronizeTopLevel();
        return;
    }

    while (!isAtEnd() && !check(TokenKind::RBrace)) {
        const SourcePos fStart = peek().span.begin;
        if (!check(TokenKind::Identifier)) {
            diags_.error("DAT2019", "Expected struct field name", peek().span);
            advance();
            continue;
        }
        const std::string fName = advance().lexeme;
        expect(TokenKind::Colon, "Expected ':' after struct field name");
        DatitType fType = parseType();
        ExprPtr defExpr;
        if (match(TokenKind::Equal))
            defExpr = parseExpression();
        match(TokenKind::Semicolon);
        match(TokenKind::Comma);
        sd.fields.push_back(StructFieldDecl{{fStart, previous().span.end}, fName, std::move(fType), std::move(defExpr)});
    }
    expect(TokenKind::RBrace, "Expected '}' after struct fields");
    sd.span = {startPos, previous().span.end};
    prog.structs.push_back(std::move(sd));
}

void DatitParser::parseFunctionDecl(ProgramNode& prog, bool isInline)
{
    const SourcePos startPos = previous().span.begin;
    if (!check(TokenKind::Identifier)) {
        diags_.error("DAT2020", "Expected function name", peek().span);
        synchronizeTopLevel();
        return;
    }
    FunctionDecl fn;
    fn.isInline = isInline;
    fn.name = advance().lexeme;

    if (!expect(TokenKind::LParen, "Expected '(' after function name")) {
        synchronizeTopLevel();
        return;
    }
    while (!isAtEnd() && !check(TokenKind::RParen)) {
        const SourcePos pStart = peek().span.begin;
        if (!check(TokenKind::Identifier)) {
            diags_.error("DAT2021", "Expected parameter name", peek().span);
            break;
        }
        const std::string pName = advance().lexeme;
        DatitType pType = DatitType::floatT();
        if (match(TokenKind::Colon))
            pType = parseType();
        fn.params.push_back(FnParamDecl{{pStart, previous().span.end}, pName, std::move(pType), 0});
        if (!match(TokenKind::Comma))
            break;
    }
    expect(TokenKind::RParen, "Expected ')' after function parameters");

    if (match(TokenKind::Arrow)) {
        if (match(TokenKind::LParen)) {
            fn.returnType = parseType();
            while (match(TokenKind::Comma))
                fn.extraReturnTypes.push_back(parseType());
            expect(TokenKind::RParen, "Expected ')' after tuple return types");
            fn.returnArity = static_cast<uint32_t>(1 + fn.extraReturnTypes.size());
        } else {
            fn.returnType = parseType();
            while (match(TokenKind::Comma))
                fn.extraReturnTypes.push_back(parseType());
            fn.returnArity = static_cast<uint32_t>(1 + fn.extraReturnTypes.size());
        }
    } else {
        fn.returnType = DatitType::floatT();
    }

    const SourcePos bodyStart = peek().span.begin;
    if (!expect(TokenKind::LBrace, "Expected '{' to open function body")) {
        synchronizeTopLevel();
        return;
    }

    BlockStmt blk;
    while (!isAtEnd() && !check(TokenKind::RBrace)) {
        if (match(TokenKind::KwHistory)) {
            fn.hasFunctionState = true;
            parseStateListInto(fn.localStates, true, true);
            continue;
        }
        if (match(TokenKind::KwState)) {
            fn.hasFunctionState = true;
            parseStateListInto(fn.localStates, false, true);
            continue;
        }
        if (match(TokenKind::KwDelay)) {
            fn.hasFunctionState = true;
            parseDelayOrDataDecl(fn.localBuffers, true, false, false, true);
            continue;
        }
        if (match(TokenKind::KwData)) {
            fn.hasFunctionState = true;
            parseDelayOrDataDecl(fn.localBuffers, false, false, true, true);
            continue;
        }
        if (auto st = parseStatement())
            blk.statements.push_back(std::move(st));
        else
            synchronizeStatement();
    }
    expect(TokenKind::RBrace, "Expected '}'");
    auto bodyStmt = std::make_unique<Stmt>();
    bodyStmt->astId = nextAstId();
    bodyStmt->span = {bodyStart, previous().span.end};
    bodyStmt->node = std::move(blk);
    fn.body = std::move(bodyStmt);
    fn.span = {startPos, previous().span.end};
    prog.functions.push_back(std::move(fn));
}

void DatitParser::parseStageBlock(std::vector<StmtPtr>& targetStmts)
{
    if (!expect(TokenKind::LBrace, "Expected '{' to open stage block")) {
        synchronizeTopLevel();
        return;
    }
    while (!isAtEnd() && !check(TokenKind::RBrace)) {
        if (auto stmt = parseStatement())
            targetStmts.push_back(std::move(stmt));
        else
            synchronizeStatement();
    }
    expect(TokenKind::RBrace, "Expected '}' after stage block");
}

ProgramNode DatitParser::parseProgram()
{
    ProgramNode prog;
    while (!isAtEnd()) {
        if (check(TokenKind::At))          { parseDirective(prog); continue; }
        if (match(TokenKind::KwIn))        { parsePortDecl(prog, false); continue; }
        if (match(TokenKind::KwOut))       { parsePortDecl(prog, true); continue; }
        if (match(TokenKind::KwParam))     { parseParamDecl(prog); continue; }
        if (match(TokenKind::KwConst)) {
            if (auto st = parseVarDecl(true, true)) {
                if (auto* vd = std::get_if<VarDeclStmt>(&st->node))
                    prog.consts.push_back(std::move(*vd));
                else if (auto* blk = std::get_if<BlockStmt>(&st->node)) {
                    for (auto& sub : blk->statements) {
                        if (sub) {
                            if (auto* subVd = std::get_if<VarDeclStmt>(&sub->node))
                                prog.consts.push_back(std::move(*subVd));
                        }
                    }
                }
            } else {
                synchronizeTopLevel();
            }
            continue;
        }
        if (match(TokenKind::KwState))     { parseStateOrHistoryDecl(prog, false); continue; }
        if (match(TokenKind::KwHistory))   { parseStateOrHistoryDecl(prog, true); continue; }
        if (match(TokenKind::KwBuffer))    { parseBufferOrTableDecl(prog, false); continue; }
        if (match(TokenKind::KwTable))     { parseBufferOrTableDecl(prog, true); continue; }
        if (match(TokenKind::KwDelay))     { parseDelayOrDataDecl(prog.buffers, true, false, false, false); continue; }
        if (match(TokenKind::KwShared)) {
            if (match(TokenKind::KwData) || match(TokenKind::KwBuffer) || match(TokenKind::KwTable)) {
                parseDelayOrDataDecl(prog.buffers, false, true, true, false);
            } else {
                diags_.error("DAT2016", "Expected 'data' after 'shared'", peek().span);
                synchronizeTopLevel();
            }
            continue;
        }
        if (match(TokenKind::KwData))      { parseDelayOrDataDecl(prog.buffers, false, false, true, false); continue; }
        if (match(TokenKind::KwStruct))    { parseStructDecl(prog); continue; }
        if (match(TokenKind::KwFn) || match(TokenKind::KwFunction)) { parseFunctionDecl(prog, false); continue; }
        if (match(TokenKind::KwSpectral))  { parseSpectralDecl(prog); continue; }
        if (match(TokenKind::KwFeed))      { parseFeedDecl(prog); continue; }
        if (match(TokenKind::KwLatency))   { parseLatencyDecl(prog); continue; }
        if (match(TokenKind::KwInit))      { parseStageBlock(prog.initStmts); continue; }
        if (match(TokenKind::KwControl))   { parseStageBlock(prog.controlStmts); continue; }
        if (match(TokenKind::KwSample))    { parseStageBlock(prog.sampleStmts); continue; }

        // Top-level statements default cleanly to the per-sample execution stage
        if (auto st = parseStatement())
            prog.sampleStmts.push_back(std::move(st));
        else
            synchronizeTopLevel();
    }
    return prog;
}

StmtPtr DatitParser::parseBlock()
{
    const SourcePos startPos = peek().span.begin;
    if (!expect(TokenKind::LBrace, "Expected '{'"))
        return nullptr;

    BlockStmt blk;
    while (!isAtEnd() && !check(TokenKind::RBrace)) {
        if (auto st = parseStatement())
            blk.statements.push_back(std::move(st));
        else
            synchronizeStatement();
    }
    expect(TokenKind::RBrace, "Expected '}'");
    auto out = std::make_unique<Stmt>();
    out->astId = nextAstId();
    out->span = {startPos, previous().span.end};
    out->node = std::move(blk);
    return out;
}

StmtPtr DatitParser::parseStatement()
{
    if (check(TokenKind::LBrace))        return parseBlock();
    if (match(TokenKind::KwLet) || match(TokenKind::KwVar)) return parseVarDecl(false, true);
    if (match(TokenKind::KwConst))       return parseVarDecl(true, true);
    if (match(TokenKind::KwIf))          return parseIfStmt();
    if (match(TokenKind::KwFor))         return parseForStmt();
    if (match(TokenKind::KwWhile))       return parseWhileStmt();
    if (match(TokenKind::KwSwitch))      return parseSwitchStmt();
    if (match(TokenKind::KwReturn))      return parseReturnStmt();
    if (match(TokenKind::KwBreak)) {
        const SourceSpan sp = previous().span;
        consumeOptionalSemicolon("Expected ';' after 'break'");
        return std::make_unique<Stmt>(Stmt{nextAstId(), sp, BreakStmt{}});
    }
    if (match(TokenKind::KwContinue)) {
        const SourceSpan sp = previous().span;
        consumeOptionalSemicolon("Expected ';' after 'continue'");
        return std::make_unique<Stmt>(Stmt{nextAstId(), sp, ContinueStmt{}});
    }
    if (match(TokenKind::Semicolon)) {
        return std::make_unique<Stmt>(Stmt{nextAstId(), previous().span, BlockStmt{}});
    }

    const SourcePos startPos = peek().span.begin;
    ExprPtr lhs = parseExpression();
    if (!lhs) {
        advance();
        return nullptr;
    }

    if (isAssignToken(peek().kind)) {
        const AssignOp op = tokenToAssignOp(advance().kind);
        ExprPtr rhs = parseExpression();
        consumeOptionalSemicolon("Expected ';' after assignment");
        const SourceSpan sp{startPos, previous().span.end};
        return std::make_unique<Stmt>(Stmt{nextAstId(), sp, AssignStmt{op, std::move(lhs), std::move(rhs)}});
    }

    consumeOptionalSemicolon("Expected ';' after expression");
    const SourceSpan sp{startPos, previous().span.end};
    return std::make_unique<Stmt>(Stmt{nextAstId(), sp, ExprStmt{std::move(lhs)}});
}

StmtPtr DatitParser::parseIfStmt()
{
    const SourcePos startPos = previous().span.begin;
    const bool hasParen = match(TokenKind::LParen);
    ExprPtr cond = parseExpression();
    if (hasParen) expect(TokenKind::RParen, "Expected ')' after 'if' condition");

    StmtPtr thenBlk = check(TokenKind::LBrace) ? parseBlock() : parseStatement();
    StmtPtr elseBr;
    if (match(TokenKind::KwElse)) {
        elseBr = match(TokenKind::KwIf) ? parseIfStmt()
               : (check(TokenKind::LBrace) ? parseBlock() : parseStatement());
    }
    return std::make_unique<Stmt>(Stmt{
        nextAstId(), {startPos, previous().span.end},
        IfStmt{std::move(cond), std::move(thenBlk), std::move(elseBr)}});
}

StmtPtr DatitParser::parseWhileStmt()
{
    const SourcePos startPos = previous().span.begin;
    uint32_t maxIter = 2048;
    if (match(TokenKind::At)) {
        if (check(TokenKind::Identifier) && advance().lexeme == "max") {
            expect(TokenKind::LParen, "Expected '(' after '@max'");
            if (check(TokenKind::IntLit) && peek().intValue > 0)
                maxIter = static_cast<uint32_t>(advance().intValue);
            else
                diags_.error("DAT2026", "Expected positive integer iteration bound in '@max(...)'", peek().span);
            expect(TokenKind::RParen, "Expected ')' after '@max' bound");
        }
    }
    const bool hasParen = match(TokenKind::LParen);
    ExprPtr cond = parseExpression();
    if (hasParen) expect(TokenKind::RParen, "Expected ')' after 'while' condition");
    StmtPtr body = check(TokenKind::LBrace) ? parseBlock() : parseStatement();
    return std::make_unique<Stmt>(Stmt{
        nextAstId(), {startPos, previous().span.end},
        WhileStmt{std::move(cond), maxIter, std::move(body)}});
}

int DatitParser::binaryPrecedence(TokenKind kind) noexcept
{
    switch (kind) {
    case TokenKind::PipePipe:       return 2;
    case TokenKind::AmpAmp:         return 3;
    case TokenKind::Pipe:           return 4;
    case TokenKind::Caret:          return 5;
    case TokenKind::Amp:            return 6;
    case TokenKind::EqualEqual:
    case TokenKind::EqualEqualEqual:
    case TokenKind::BangEqual:
    case TokenKind::BangEqualEqual: return 7;
    case TokenKind::Less:
    case TokenKind::LessEqual:
    case TokenKind::Greater:
    case TokenKind::GreaterEqual:   return 8;
    case TokenKind::ShiftLeft:
    case TokenKind::ShiftRight:     return 9;
    case TokenKind::Plus:
    case TokenKind::Minus:          return 10;
    case TokenKind::Star:
    case TokenKind::Slash:
    case TokenKind::Percent:        return 11;
    case TokenKind::StarStar:       return 12;
    default:                        return 0;
    }
}

BinaryOp DatitParser::tokenToBinaryOp(TokenKind kind) noexcept
{
    switch (kind) {
    case TokenKind::Plus:           return BinaryOp::Add;
    case TokenKind::Minus:          return BinaryOp::Sub;
    case TokenKind::Star:           return BinaryOp::Mul;
    case TokenKind::StarStar:       return BinaryOp::Pow;
    case TokenKind::Slash:          return BinaryOp::Div;
    case TokenKind::Percent:        return BinaryOp::Mod;
    case TokenKind::EqualEqual:
    case TokenKind::EqualEqualEqual:return BinaryOp::Eq;
    case TokenKind::BangEqual:
    case TokenKind::BangEqualEqual: return BinaryOp::Neq;
    case TokenKind::Less:           return BinaryOp::Lt;
    case TokenKind::LessEqual:      return BinaryOp::Le;
    case TokenKind::Greater:        return BinaryOp::Gt;
    case TokenKind::GreaterEqual:   return BinaryOp::Ge;
    case TokenKind::AmpAmp:         return BinaryOp::And;
    case TokenKind::PipePipe:       return BinaryOp::Or;
    case TokenKind::Amp:            return BinaryOp::BitAnd;
    case TokenKind::Pipe:           return BinaryOp::BitOr;
    case TokenKind::Caret:          return BinaryOp::BitXor;
    case TokenKind::ShiftLeft:      return BinaryOp::Shl;
    case TokenKind::ShiftRight:     return BinaryOp::Shr;
    default:                        return BinaryOp::Add;
    }
}

ExprPtr DatitParser::parseExpression(int minPrec)
{
    ExprPtr lhs = parseUnary();
    if (!lhs)
        return nullptr;

    while (!isAtEnd()) {
        if (minPrec <= 1 && check(TokenKind::Question)) {
            advance();
            lhs = parseTernary(std::move(lhs));
            continue;
        }
        if (match(TokenKind::KwAs)) {
            const SourcePos s = lhs->span.begin;
            DatitType targetT = parseType();
            const SourceSpan sp{s, previous().span.end};
            lhs = std::make_unique<Expr>(Expr{nextAstId(), sp, {}, {}, false, CastExpr{std::move(targetT), std::move(lhs)}});
            continue;
        }

        const int prec = binaryPrecedence(peek().kind);
        if (prec < minPrec)
            break;

        const Token opTok = advance();
        const int nextMinPrec = (opTok.kind == TokenKind::StarStar) ? prec : (prec + 1);
        ExprPtr rhs = parseExpression(nextMinPrec);
        if (!rhs)
            return lhs;
        const SourceSpan sp = SourceSpan::merge(lhs->span, rhs->span);
        lhs = std::make_unique<Expr>(Expr{
            nextAstId(), sp, {}, {}, false,
            BinaryExpr{tokenToBinaryOp(opTok.kind), std::move(lhs), std::move(rhs)}});
    }
    return lhs;
}

ExprPtr DatitParser::parseTernary(ExprPtr cond)
{
    const SourcePos s = cond->span.begin;
    ExprPtr thenExpr = parseExpression(1);
    expect(TokenKind::Colon, "Expected ':' in ternary '? :' expression");
    ExprPtr elseExpr = parseExpression(1);
    const SourceSpan sp{s, previous().span.end};
    return std::make_unique<Expr>(Expr{
        nextAstId(), sp, {}, {}, false,
        TernaryExpr{std::move(cond), std::move(thenExpr), std::move(elseExpr), true}});
}

ExprPtr DatitParser::parseUnary()
{
    if (check(TokenKind::PlusPlus) || check(TokenKind::MinusMinus)) {
        const Token opTok = advance();
        ExprPtr rhs = parseUnary();
        const SourceSpan sp = rhs ? SourceSpan::merge(opTok.span, rhs->span) : opTok.span;
        return std::make_unique<Expr>(Expr{
            nextAstId(), sp, {}, {}, false,
            UpdateExpr{opTok.kind == TokenKind::PlusPlus, true, std::move(rhs)}});
    }
    if (check(TokenKind::Minus) || check(TokenKind::Bang) || check(TokenKind::Tilde)) {
        const Token opTok = advance();
        UnaryOp op = UnaryOp::Neg;
        if (opTok.kind == TokenKind::Bang)  op = UnaryOp::LogicalNot;
        if (opTok.kind == TokenKind::Tilde) op = UnaryOp::BitNot;
        ExprPtr rhs = parseUnary();
        const SourceSpan sp = rhs ? SourceSpan::merge(opTok.span, rhs->span) : opTok.span;
        return std::make_unique<Expr>(Expr{nextAstId(), sp, {}, {}, false, UnaryExpr{op, std::move(rhs)}});
    }
    ExprPtr base = parsePrimary();
    return base ? parsePostfix(std::move(base)) : nullptr;
}

ExprPtr DatitParser::parsePostfix(ExprPtr base)
{
    while (!isAtEnd()) {
        if (match(TokenKind::LBracket)) {
            const SourcePos s = base->span.begin;
            ExprPtr idx = parseExpression();
            expect(TokenKind::RBracket, "Expected ']'");
            base = std::make_unique<Expr>(Expr{
                nextAstId(), {s, previous().span.end}, {}, {}, false,
                IndexExpr{std::move(base), std::move(idx), 0}});
        } else if (match(TokenKind::Dot)) {
            const SourcePos s = base->span.begin;
            if (!check(TokenKind::Identifier)) {
                diags_.error("DAT2027", "Expected field or method name after '.'", peek().span);
                break;
            }
            const std::string field = advance().lexeme;
            if (match(TokenKind::LParen)) {
                std::vector<ExprPtr> args;
                while (!isAtEnd() && !check(TokenKind::RParen)) {
                    args.push_back(parseExpression());
                    if (!match(TokenKind::Comma)) break;
                }
                expect(TokenKind::RParen, "Expected ')' after method arguments");
                CallExpr call;
                call.callee = field;
                call.args = std::move(args);
                call.receiver = std::move(base);
                call.isMethodCall = true;
                base = std::make_unique<Expr>(Expr{
                    nextAstId(), {s, previous().span.end}, {}, {}, false,
                    std::move(call)});
            } else {
                base = std::make_unique<Expr>(Expr{
                    nextAstId(), {s, previous().span.end}, {}, {}, false,
                    MemberExpr{std::move(base), field, 0}});
            }
        } else if (match(TokenKind::PlusPlus) || match(TokenKind::MinusMinus)) {
            const Token opTok = previous();
            const SourcePos s = base->span.begin;
            base = std::make_unique<Expr>(Expr{
                nextAstId(), {s, opTok.span.end}, {}, {}, false,
                UpdateExpr{opTok.kind == TokenKind::PlusPlus, false, std::move(base)}});
        } else {
            break;
        }
    }
    return base;
}

ExprPtr DatitParser::parseZ1Expr(SourcePos startPos)
{
    expect(TokenKind::LParen, "Expected '(' after 'z1'");
    ExprPtr inExpr = parseExpression();
    ExprPtr initExpr;
    if (match(TokenKind::Comma))
        initExpr = parseExpression();
    expect(TokenKind::RParen, "Expected ')' after z1(...)");
    return std::make_unique<Expr>(Expr{
        nextAstId(), {startPos, previous().span.end}, {}, {}, false,
        Z1Expr{std::move(inExpr), std::move(initExpr), 0}});
}

ExprPtr DatitParser::parsePrevExpr(SourcePos startPos)
{
    expect(TokenKind::LParen, "Expected '(' after 'prev'");
    std::string target;
    if (check(TokenKind::Identifier))
        target = advance().lexeme;
    else
        diags_.error("DAT2028", "Expected history/state identifier inside prev(...)", peek().span);
    expect(TokenKind::RParen, "Expected ')' after prev(...)");
    return std::make_unique<Expr>(Expr{
        nextAstId(), {startPos, previous().span.end}, {}, {}, false,
        PrevExpr{std::move(target), SymbolKind::Unresolved, 0}});
}

ExprPtr DatitParser::parseCallOrCast(std::string name, SourcePos startPos)
{
    std::vector<ExprPtr> args;
    while (!isAtEnd() && !check(TokenKind::RParen)) {
        args.push_back(parseExpression());
        if (!match(TokenKind::Comma)) break;
    }
    expect(TokenKind::RParen, "Expected ')' after call arguments");
    return std::make_unique<Expr>(Expr{
        nextAstId(), {startPos, previous().span.end}, {}, {}, false,
        CallExpr{std::move(name), std::move(args)}});
}

ExprPtr DatitParser::parseStructInit(std::string typeName, SourcePos startPos)
{
    StructInitExpr init;
    init.typeName = std::move(typeName);
    while (!isAtEnd() && !check(TokenKind::RBrace)) {
        if (!check(TokenKind::Identifier)) {
            diags_.error("DAT2029", "Expected struct field name in initializer", peek().span);
            break;
        }
        const std::string field = advance().lexeme;
        expect(TokenKind::Colon, "Expected ':' after struct field name");
        ExprPtr val = parseExpression();
        init.fields.push_back(StructFieldInit{field, std::move(val)});
        if (!match(TokenKind::Comma)) break;
    }
    expect(TokenKind::RBrace, "Expected '}' after struct initializer");
    return std::make_unique<Expr>(Expr{
        nextAstId(), {startPos, previous().span.end}, {}, {}, false, std::move(init)});
}

ExprPtr DatitParser::parsePrimary()
{
    if (match(TokenKind::IntLit)) {
        const auto& t = previous();
        return std::make_unique<Expr>(Expr{
            nextAstId(), t.span, {}, {}, false,
            LiteralExpr{ConstValue::fromInt(t.intValue), t.unit}});
    }
    if (match(TokenKind::FloatLit)) {
        const auto& t = previous();
        return std::make_unique<Expr>(Expr{
            nextAstId(), t.span, {}, {}, false,
            LiteralExpr{ConstValue::fromFloat(t.floatValue), t.unit}});
    }
    if (match(TokenKind::KwTrue) || match(TokenKind::KwFalse)) {
        const auto& t = previous();
        return std::make_unique<Expr>(Expr{
            nextAstId(), t.span, {}, {}, false,
            LiteralExpr{ConstValue::fromBool(t.kind == TokenKind::KwTrue), NumericUnit::None}});
    }
    if (match(TokenKind::KwZ1))   return parseZ1Expr(previous().span.begin);
    if (match(TokenKind::KwPrev)) return parsePrevExpr(previous().span.begin);

    // Functional type casts: float(x), int(x), bool(x)
    if (match(TokenKind::KwFloat) || match(TokenKind::KwInt) || match(TokenKind::KwBool)) {
        const Token& kw = previous();
        DatitType t = DatitType::floatT();
        if (kw.kind == TokenKind::KwInt)  t = DatitType::intT();
        if (kw.kind == TokenKind::KwBool) t = DatitType::boolT();
        expect(TokenKind::LParen, "Expected '(' for type cast");
        ExprPtr inner = parseExpression();
        expect(TokenKind::RParen, "Expected ')' after cast expression");
        return std::make_unique<Expr>(Expr{
            nextAstId(), {kw.span.begin, previous().span.end}, {}, {}, false,
            CastExpr{t, std::move(inner)}});
    }

    if (match(TokenKind::Identifier)) {
        const Token idTok = previous();
        if (match(TokenKind::LParen))
            return parseCallOrCast(idTok.lexeme, idTok.span.begin);
        // Only treat `Name { field: ... }` as StructInit if lookahead matches `Ident :` or `}`
        if (check(TokenKind::LBrace)
            && ((peek(1).kind == TokenKind::Identifier && peek(2).kind == TokenKind::Colon)
                || peek(1).kind == TokenKind::RBrace))
        {
            advance();
            return parseStructInit(idTok.lexeme, idTok.span.begin);
        }
        return std::make_unique<Expr>(Expr{
            nextAstId(), idTok.span, {}, {}, false,
            IdentExpr{idTok.lexeme, SymbolKind::Unresolved, 0}});
    }

    if (match(TokenKind::LParen)) {
        ExprPtr inner = parseExpression();
        expect(TokenKind::RParen, "Expected ')'");
        return inner;
    }

    diags_.error("DAT2030", "Unexpected token in expression: " + std::string(tokenKindName(peek().kind)), peek().span);
    return nullptr;
}

} // namespace plugit::core::datit
