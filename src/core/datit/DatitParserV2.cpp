#include "plugit/core/datit/DatitParser.h"
#include <algorithm>
#include <utility>

namespace plugit::core::datit {

namespace {

bool isAssignTokenKind(TokenKind k) noexcept
{
    return k == TokenKind::Equal || k == TokenKind::PlusEqual
        || k == TokenKind::MinusEqual || k == TokenKind::StarEqual
        || k == TokenKind::SlashEqual;
}

double parseSignedNumericToken(const Token& tok, bool neg) noexcept
{
    const double v = (tok.kind == TokenKind::IntLit) ? static_cast<double>(tok.intValue) : tok.floatValue;
    return neg ? -v : v;
}

} // namespace

void DatitParser::consumeOptionalSemicolon(std::string_view message)
{
    if (match(TokenKind::Semicolon))
        return;
    if (isAtEnd() || check(TokenKind::RBrace))
        return;
    if (peek().span.begin.line > previous().span.end.line)
        return;
    diags_.error("DAT2001", std::string(message) + " (got " + std::string(tokenKindName(peek().kind)) + ")", peek().span);
}

void DatitParser::parseParamDecl(ProgramNode& prog)
{
    const SourcePos startPos = previous().span.begin;
    if (!check(TokenKind::Identifier)) {
        diags_.error("DAT2009", "Expected parameter name", peek().span);
        synchronizeTopLevel();
        return;
    }

    ParamDecl p;
    p.name = advance().lexeme;
    bool explicitRange = false;

    // Form 1 (v1 attribute parens): param drive(min=1.0, max=12.0, default=1.5, step=0.1, unit="dB")
    // Guard with lookahead: check for `ident/default/step = ...` inside parens so `(min .. max)` falls through cleanly!
    if (check(TokenKind::LParen) && peek(2).kind == TokenKind::Equal) {
        advance(); // '('
        while (!isAtEnd() && !check(TokenKind::RParen)) {
            if (!check(TokenKind::Identifier) && !check(TokenKind::KwDefault) && !check(TokenKind::KwStep)) {
                diags_.error("DAT2010", "Expected parameter attribute key", peek().span);
                break;
            }
            const std::string attr = advance().lexeme;
            expect(TokenKind::Equal, "Expected '=' after parameter attribute");

            if (attr == "unit") {
                if (check(TokenKind::StringLit))
                    p.unit = advance().lexeme;
                else
                    diags_.error("DAT2011", "Expected string literal for param 'unit'", peek().span);
            } else {
                const bool neg = match(TokenKind::Minus);
                if (!check(TokenKind::IntLit) && !check(TokenKind::FloatLit)) {
                    diags_.error("DAT2012", "Expected numeric value for param attribute '" + attr + "'", peek().span);
                } else {
                    const double val = parseSignedNumericToken(advance(), neg);
                    if (attr == "min")          { p.minVal = val; explicitRange = true; }
                    else if (attr == "max")     { p.maxVal = val; explicitRange = true; }
                    else if (attr == "default") { p.defaultVal = val; }
                    else if (attr == "skew")    { p.skew = std::max(0.05, val); }
                    else if (attr == "step")    { p.step = std::max(0.0, val); }
                    else diags_.warn("DAT2013", "Unknown param attribute '" + attr + "'", previous().span);
                }
            }
            if (!match(TokenKind::Comma))
                break;
        }
        expect(TokenKind::RParen, "Expected ')' after parameter attributes");
    }

    // Form 2 (colon range): param freq: 20..20000 = 440;
    if (match(TokenKind::Colon)) {
        const bool negMin = match(TokenKind::Minus);
        if (check(TokenKind::IntLit) || check(TokenKind::FloatLit)) {
            p.minVal = parseSignedNumericToken(advance(), negMin);
            explicitRange = true;
        }
        expect(TokenKind::DotDot, "Expected '..' in param range");
        const bool negMax = match(TokenKind::Minus);
        if (check(TokenKind::IntLit) || check(TokenKind::FloatLit)) {
            p.maxVal = parseSignedNumericToken(advance(), negMax);
        }
    }

    // Default value (`= 8` or `= 1200`)
    if (match(TokenKind::Equal)) {
        const bool neg = match(TokenKind::Minus);
        if (check(TokenKind::IntLit) || check(TokenKind::FloatLit))
            p.defaultVal = parseSignedNumericToken(advance(), neg);
        else
            diags_.error("DAT2014", "Expected numeric default value after '='", peek().span);
    }

    // Form 3 (Nucli v2 post-default range + optional step): param bits = 8 (1 .. 16 step 1);
    if (match(TokenKind::LParen)) {
        const bool negMin = match(TokenKind::Minus);
        if (check(TokenKind::IntLit) || check(TokenKind::FloatLit)) {
            p.minVal = parseSignedNumericToken(advance(), negMin);
            explicitRange = true;
        } else {
            diags_.error("DAT2012", "Expected min bound inside param range '(min .. max)'", peek().span);
        }
        expect(TokenKind::DotDot, "Expected '..' in param range '(min .. max)'");
        const bool negMax = match(TokenKind::Minus);
        if (check(TokenKind::IntLit) || check(TokenKind::FloatLit)) {
            p.maxVal = parseSignedNumericToken(advance(), negMax);
        } else {
            diags_.error("DAT2012", "Expected max bound inside param range '(min .. max)'", peek().span);
        }
        if (match(TokenKind::KwStep)) {
            if (check(TokenKind::IntLit) || check(TokenKind::FloatLit))
                p.step = std::max(0.0, parseSignedNumericToken(advance(), false));
            else
                diags_.error("DAT2012", "Expected positive numeric step size after 'step'", peek().span);
        }
        expect(TokenKind::RParen, "Expected ')' after param range");
    }

    if (!explicitRange) {
        p.minVal = std::min(0.0, p.defaultVal);
        p.maxVal = std::max(1.0, p.defaultVal);
    }

    consumeOptionalSemicolon("Expected ';' after param declaration");
    p.span = {startPos, previous().span.end};
    prog.params.push_back(std::move(p));
}

void DatitParser::parseStateListInto(std::vector<StateDecl>& out, bool isHistory, bool /*insideFunction*/)
{
    const SourcePos startPos = previous().span.begin;
    do {
        if (!check(TokenKind::Identifier)) {
            diags_.error("DAT2015", "Expected state/history variable name", peek().span);
            synchronizeTopLevel();
            return;
        }
        StateDecl st;
        st.isHistory = isHistory;
        st.name = advance().lexeme;
        if (match(TokenKind::Colon))
            st.declaredType = parseType();
        if (match(TokenKind::Equal))
            st.initializer = parseExpression();
        st.span = {startPos, previous().span.end};
        out.push_back(std::move(st));
    } while (match(TokenKind::Comma));

    consumeOptionalSemicolon("Expected ';' after state/history declaration");
}

void DatitParser::parseStateOrHistoryDecl(ProgramNode& prog, bool isHistory)
{
    parseStateListInto(prog.states, isHistory, false);
}

void DatitParser::parseDelayOrDataDecl(std::vector<BufferDecl>& out, bool isDelay, bool isShared, bool isData, bool /*insideFunction*/)
{
    const SourcePos startPos = previous().span.begin;
    do {
        if (!check(TokenKind::Identifier)) {
            diags_.error("DAT2016", "Expected delay/data identifier", peek().span);
            synchronizeTopLevel();
            return;
        }
        BufferDecl buf;
        buf.isDelay = isDelay;
        buf.isShared = isShared;
        buf.isData = isData;
        buf.isTable = false;
        buf.name = advance().lexeme;

        if (match(TokenKind::LParen) || match(TokenKind::LBracket)) {
            const TokenKind closeTok = (previous().kind == TokenKind::LParen) ? TokenKind::RParen : TokenKind::RBracket;
            buf.capacityExpr = parseExpression();
            if (buf.capacityExpr) {
                if (const auto* lit = std::get_if<LiteralExpr>(&buf.capacityExpr->node)) {
                    if (lit->value.asInt() > 0)
                        buf.capacity = static_cast<uint32_t>(std::min<int64_t>(lit->value.asInt(), 16777216LL));
                }
            }
            expect(closeTok, closeTok == TokenKind::RParen ? "Expected ')' after size" : "Expected ']' after size");
        }
        if (!buf.capacityExpr && buf.capacity == 0)
            buf.capacity = 4096;

        buf.span = {startPos, previous().span.end};
        out.push_back(std::move(buf));
    } while (match(TokenKind::Comma));

    consumeOptionalSemicolon("Expected ';' after delay/data declaration");
}

void DatitParser::parseSpectralDecl(ProgramNode& prog)
{
    const SourcePos startPos = previous().span.begin;
    if (!check(TokenKind::Identifier)) {
        diags_.error("DAT2020", "Expected spectral callback name", peek().span);
        synchronizeTopLevel();
        return;
    }
    SpectralDecl sp;
    sp.name = advance().lexeme;
    sp.resolvedDeclIndex = static_cast<uint32_t>(prog.spectrals.size());

    expect(TokenKind::LParen, "Expected '(' after spectral name");
    if (check(TokenKind::IntLit) && peek().intValue > 0)
        sp.frameSize = static_cast<uint32_t>(advance().intValue);
    else
        diags_.error("DAT2017", "Expected spectral frameSize integer", peek().span);

    expect(TokenKind::Comma, "Expected ',' between frameSize and overlap");
    if (check(TokenKind::IntLit) && peek().intValue > 0)
        sp.overlap = static_cast<uint32_t>(advance().intValue);
    else
        diags_.error("DAT2017", "Expected spectral overlap factor (4 or 8)", peek().span);

    expect(TokenKind::RParen, "Expected ')' after spectral parameters");
    parseStageBlock(sp.body);
    sp.span = {startPos, previous().span.end};
    prog.spectrals.push_back(std::move(sp));
}

void DatitParser::parseFeedDecl(ProgramNode& prog)
{
    const SourcePos startPos = previous().span.begin;
    if (!check(TokenKind::Identifier)) {
        diags_.error("DAT2020", "Expected feed source name", peek().span);
        synchronizeTopLevel();
        return;
    }
    FeedDecl fd;
    fd.name = advance().lexeme;
    fd.resolvedFeedIndex = static_cast<uint32_t>(prog.feeds.size());
    parseStageBlock(fd.body);
    fd.span = {startPos, previous().span.end};
    prog.feeds.push_back(std::move(fd));
}

void DatitParser::parseLatencyDecl(ProgramNode& prog)
{
    const SourcePos startPos = previous().span.begin;
    ExprPtr expr = parseExpression();
    consumeOptionalSemicolon("Expected ';' after latency declaration");
    if (expr)
        expr->span = {startPos, previous().span.end};
    prog.latencyExpr = std::move(expr);
}

StmtPtr DatitParser::parseVarDecl(bool isConst, bool requireSemicolon)
{
    const SourcePos startPos = previous().span.begin;
    if (!check(TokenKind::Identifier)) {
        diags_.error("DAT2022", "Expected variable name", peek().span);
        return nullptr;
    }

    const std::string firstName = advance().lexeme;
    std::optional<DatitType> firstType;
    if (match(TokenKind::Colon))
        firstType = parseType();

    // Multi-variable or tuple destructuring:
    // Case A: `let x = 0, y = 1;` -> BlockStmt of VarDeclStmts
    // Case B: `let lo, hi = fn(...);` OR `let x, y = 0;` -> TupleVarDeclStmt (or BlockStmt)
    if (!firstType.has_value() && check(TokenKind::Comma)) {
        std::vector<std::string> names;
        names.push_back(firstName);
        while (match(TokenKind::Comma)) {
            if (!check(TokenKind::Identifier)) {
                diags_.error("DAT2022", "Expected variable name in declaration list", peek().span);
                break;
            }
            names.push_back(advance().lexeme);
        }
        ExprPtr initExpr;
        if (match(TokenKind::Equal))
            initExpr = parseExpression();
        else if (isConst)
            diags_.error("DAT2023", "'const' declaration requires an initializer", peek().span);

        if (requireSemicolon)
            consumeOptionalSemicolon("Expected ';' after variable declaration");
        const SourceSpan sp{startPos, previous().span.end};
        TupleVarDeclStmt tv;
        tv.isConst = isConst;
        tv.names = std::move(names);
        tv.initializer = std::move(initExpr);
        return std::make_unique<Stmt>(Stmt{nextAstId(), sp, std::move(tv)});
    }

    ExprPtr firstInit;
    if (match(TokenKind::Equal))
        firstInit = parseExpression();
    else if (isConst)
        diags_.error("DAT2023", "'const' declaration requires an initializer", peek().span);

    if (match(TokenKind::Comma)) {
        BlockStmt multi;
        multi.createsScope = false;
        VarDeclStmt d0;
        d0.isConst = isConst;
        d0.name = firstName;
        d0.declaredType = firstType;
        d0.initializer = std::move(firstInit);
        multi.statements.push_back(std::make_unique<Stmt>(Stmt{nextAstId(), {startPos, previous().span.end}, std::move(d0)}));

        do {
            if (!check(TokenKind::Identifier)) {
                diags_.error("DAT2022", "Expected variable name after ','", peek().span);
                break;
            }
            VarDeclStmt dk;
            dk.isConst = isConst;
            dk.name = advance().lexeme;
            if (match(TokenKind::Colon))
                dk.declaredType = parseType();
            if (match(TokenKind::Equal))
                dk.initializer = parseExpression();
            else if (isConst)
                diags_.error("DAT2023", "'const' declaration requires an initializer", peek().span);
            multi.statements.push_back(std::make_unique<Stmt>(Stmt{nextAstId(), {startPos, previous().span.end}, std::move(dk)}));
        } while (match(TokenKind::Comma));

        if (requireSemicolon)
            consumeOptionalSemicolon("Expected ';' after variable declaration");
        return std::make_unique<Stmt>(Stmt{nextAstId(), {startPos, previous().span.end}, std::move(multi)});
    }

    if (requireSemicolon)
        consumeOptionalSemicolon("Expected ';' after variable declaration");

    VarDeclStmt decl;
    decl.isConst = isConst;
    decl.name = firstName;
    decl.declaredType = std::move(firstType);
    decl.initializer = std::move(firstInit);
    return std::make_unique<Stmt>(Stmt{nextAstId(), {startPos, previous().span.end}, std::move(decl)});
}

StmtPtr DatitParser::parseForStmt()
{
    const SourcePos startPos = previous().span.begin;

    // C-style / JS-style: `for (let i = 0; i < N; i++) { ... }`
    if (match(TokenKind::LParen)) {
        StmtPtr initStmt;
        if (!check(TokenKind::Semicolon)) {
            if (match(TokenKind::KwLet) || match(TokenKind::KwVar))
                initStmt = parseVarDecl(false, false);
            else {
                ExprPtr e = parseExpression();
                if (e && isAssignTokenKind(peek().kind)) {
                    const auto opTok = advance();
                    AssignOp op = AssignOp::Assign;
                    if (opTok.kind == TokenKind::PlusEqual) op = AssignOp::AddAssign;
                    else if (opTok.kind == TokenKind::MinusEqual) op = AssignOp::SubAssign;
                    else if (opTok.kind == TokenKind::StarEqual) op = AssignOp::MulAssign;
                    else if (opTok.kind == TokenKind::SlashEqual) op = AssignOp::DivAssign;
                    ExprPtr rhs = parseExpression();
                    initStmt = std::make_unique<Stmt>(Stmt{nextAstId(), e->span, AssignStmt{op, std::move(e), std::move(rhs)}});
                } else if (e) {
                    initStmt = std::make_unique<Stmt>(Stmt{nextAstId(), e->span, ExprStmt{std::move(e)}});
                }
            }
        }
        expect(TokenKind::Semicolon, "Expected ';' after 'for' initializer");

        ExprPtr condExpr;
        if (!check(TokenKind::Semicolon))
            condExpr = parseExpression();
        expect(TokenKind::Semicolon, "Expected ';' after 'for' condition");

        StmtPtr stepStmt;
        if (!check(TokenKind::RParen)) {
            ExprPtr sExpr = parseExpression();
            if (sExpr && (check(TokenKind::Equal) || check(TokenKind::PlusEqual) || check(TokenKind::MinusEqual)
                          || check(TokenKind::StarEqual) || check(TokenKind::SlashEqual)))
            {
                const auto opTok = advance();
                AssignOp op = AssignOp::Assign;
                if (opTok.kind == TokenKind::PlusEqual) op = AssignOp::AddAssign;
                else if (opTok.kind == TokenKind::MinusEqual) op = AssignOp::SubAssign;
                else if (opTok.kind == TokenKind::StarEqual) op = AssignOp::MulAssign;
                else if (opTok.kind == TokenKind::SlashEqual) op = AssignOp::DivAssign;
                ExprPtr rhs = parseExpression();
                stepStmt = std::make_unique<Stmt>(Stmt{nextAstId(), sExpr->span, AssignStmt{op, std::move(sExpr), std::move(rhs)}});
            } else if (sExpr) {
                stepStmt = std::make_unique<Stmt>(Stmt{nextAstId(), sExpr->span, ExprStmt{std::move(sExpr)}});
            }
        }
        expect(TokenKind::RParen, "Expected ')' after 'for' clauses");
        StmtPtr body = check(TokenKind::LBrace) ? parseBlock() : parseStatement();
        return std::make_unique<Stmt>(Stmt{
            nextAstId(), {startPos, previous().span.end},
            CForStmt{std::move(initStmt), std::move(condExpr), std::move(stepStmt), std::move(body), 65536}});
    }

    // Legacy v1 range form: `for i in 0..16 { ... }`
    if (!check(TokenKind::Identifier)) {
        diags_.error("DAT2024", "Expected loop variable name after 'for'", peek().span);
        return nullptr;
    }
    ForRangeStmt loop;
    loop.varName = advance().lexeme;
    expect(TokenKind::KwIn, "Expected 'in' after 'for' loop variable");
    loop.startExpr = parseExpression();
    if (match(TokenKind::DotDotEqual))
        loop.inclusive = true;
    else if (match(TokenKind::DotDot))
        loop.inclusive = false;
    else
        diags_.error("DAT2025", "Expected '..' or '..=' in 'for' range", peek().span);

    loop.endExpr = parseExpression();
    loop.body = parseBlock();
    return std::make_unique<Stmt>(Stmt{nextAstId(), {startPos, previous().span.end}, std::move(loop)});
}

StmtPtr DatitParser::parseSwitchStmt()
{
    const SourcePos startPos = previous().span.begin;
    const bool hasParen = match(TokenKind::LParen);
    ExprPtr disc = parseExpression();
    if (hasParen) expect(TokenKind::RParen, "Expected ')' after 'switch' expression");
    if (!expect(TokenKind::LBrace, "Expected '{' after 'switch' expression"))
        return nullptr;

    SwitchStmt sw;
    sw.discriminant = std::move(disc);

    while (!isAtEnd() && !check(TokenKind::RBrace)) {
        if (!check(TokenKind::KwCase) && !check(TokenKind::KwDefault)) {
            diags_.error("DAT2031", "Expected 'case' or 'default' inside 'switch'", peek().span);
            synchronizeStatement();
            if (!check(TokenKind::KwCase) && !check(TokenKind::KwDefault) && !check(TokenKind::RBrace))
                advance();
            continue;
        }

        SwitchCase sc;
        while (check(TokenKind::KwCase) || check(TokenKind::KwDefault)) {
            if (match(TokenKind::KwCase)) {
                sc.matchValues.push_back(parseExpression());
                expect(TokenKind::Colon, "Expected ':' after case value");
            } else {
                advance(); // default
                sc.isDefault = true;
                expect(TokenKind::Colon, "Expected ':' after 'default'");
            }
        }
        while (!isAtEnd() && !check(TokenKind::KwCase) && !check(TokenKind::KwDefault) && !check(TokenKind::RBrace)) {
            if (auto st = parseStatement())
                sc.body.push_back(std::move(st));
            else
                synchronizeStatement();
        }
        sw.cases.push_back(std::move(sc));
    }
    expect(TokenKind::RBrace, "Expected '}' to close 'switch'");
    return std::make_unique<Stmt>(Stmt{nextAstId(), {startPos, previous().span.end}, std::move(sw)});
}

StmtPtr DatitParser::parseReturnStmt()
{
    const SourcePos startPos = previous().span.begin;
    ReturnStmt ret;
    const bool isEmptyEnd = check(TokenKind::Semicolon) || check(TokenKind::RBrace) || isAtEnd()
        || (peek().span.begin.line > previous().span.end.line);
    if (!isEmptyEnd) {
        ret.value = parseExpression();
        while (match(TokenKind::Comma)) {
            ret.extraValues.push_back(parseExpression());
        }
    }
    consumeOptionalSemicolon("Expected ';' after 'return'");
    return std::make_unique<Stmt>(Stmt{nextAstId(), {startPos, previous().span.end}, std::move(ret)});
}

} // namespace plugit::core::datit
