#include "plugit/core/datit/DatitLexer.h"
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <unordered_map>

namespace plugit::core::datit {

namespace {

bool isIdentStart(char c) noexcept
{
    const auto u = static_cast<unsigned char>(c);
    return std::isalpha(u) != 0 || c == '_';
}

bool isIdentContinue(char c) noexcept
{
    const auto u = static_cast<unsigned char>(c);
    return std::isalnum(u) != 0 || c == '_';
}

bool isDigit(char c) noexcept { return c >= '0' && c <= '9'; }
bool isHexDigit(char c) noexcept
{
    return isDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}
bool isBinDigit(char c) noexcept { return c == '0' || c == '1'; }

} // namespace

DatitLexer::DatitLexer(std::string_view source, DiagnosticBag& diags)
    : source_(source)
    , diags_(diags)
{
}

char DatitLexer::peek(size_t lookahead) const noexcept
{
    const size_t pos = index_ + lookahead;
    return (pos < source_.size()) ? source_[pos] : '\0';
}

SourcePos DatitLexer::currentPos() const noexcept
{
    return SourcePos{static_cast<uint32_t>(index_), line_, column_};
}

char DatitLexer::advance() noexcept
{
    if (isAtEnd())
        return '\0';
    const char c = source_[index_++];
    if (c == '\n') {
        ++line_;
        column_ = 1;
    } else {
        ++column_;
    }
    return c;
}

bool DatitLexer::match(char expected) noexcept
{
    if (peek() != expected)
        return false;
    advance();
    return true;
}

void DatitLexer::skipBlockComment()
{
    const SourcePos openPos = currentPos();
    advance(); // '/'
    advance(); // '*'
    int depth = 1;

    while (!isAtEnd() && depth > 0) {
        if (peek() == '/' && peek(1) == '*') {
            advance();
            advance();
            ++depth;
        } else if (peek() == '*' && peek(1) == '/') {
            advance();
            advance();
            --depth;
        } else {
            advance();
        }
    }

    if (depth > 0) {
        diags_.error("DAT1001", "Unterminated block comment", SourceSpan{openPos, currentPos()},
                     "Add closing '*/' before end of file.");
    }
}

void DatitLexer::skipWhitespaceAndComments()
{
    while (!isAtEnd()) {
        const char c = peek();
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            advance();
        } else if (c == '/' && peek(1) == '/') {
            advance();
            advance();
            while (!isAtEnd() && peek() != '\n')
                advance();
        } else if (c == '/' && peek(1) == '*') {
            skipBlockComment();
        } else {
            break;
        }
    }
}

NumericUnit DatitLexer::scanOptionalUnitSuffix()
{
    if (!isIdentStart(peek()))
        return NumericUnit::None;

    const size_t start = index_;
    size_t len = 0;
    while (isIdentContinue(peek(len)))
        ++len;

    const std::string_view suffix = source_.substr(start, len);
    NumericUnit unit = NumericUnit::None;
    if (suffix == "Hz" || suffix == "hz")       unit = NumericUnit::Hz;
    else if (suffix == "kHz" || suffix == "khz") unit = NumericUnit::KHz;
    else if (suffix == "ms")                     unit = NumericUnit::Ms;
    else if (suffix == "s")                      unit = NumericUnit::Sec;
    else if (suffix == "dB" || suffix == "db")   unit = NumericUnit::Db;
    else if (suffix == "st")                     unit = NumericUnit::Semitone;

    if (unit != NumericUnit::None) {
        for (size_t i = 0; i < len; ++i)
            advance();
    }
    return unit;
}

Token DatitLexer::scanNumber(SourcePos startPos)
{
    const size_t startOffset = startPos.offset;

    // Hex or Binary integers
    if (peek() == '0' && (peek(1) == 'x' || peek(1) == 'X')) {
        advance();
        advance();
        std::string digits;
        while (isHexDigit(peek()) || peek() == '_') {
            const char c = advance();
            if (c != '_') digits.push_back(c);
        }
        if (digits.empty()) {
            diags_.error("DAT1002", "Invalid hexadecimal integer literal", SourceSpan{startPos, currentPos()});
            return Token{TokenKind::Invalid, {startPos, currentPos()}, std::string(source_.substr(startOffset, index_ - startOffset))};
        }
        const int64_t val = static_cast<int64_t>(std::strtoull(digits.c_str(), nullptr, 16));
        return Token{TokenKind::IntLit, {startPos, currentPos()}, std::string(source_.substr(startOffset, index_ - startOffset)), val, static_cast<double>(val)};
    }

    if (peek() == '0' && (peek(1) == 'b' || peek(1) == 'B')) {
        advance();
        advance();
        std::string digits;
        while (isBinDigit(peek()) || peek() == '_') {
            const char c = advance();
            if (c != '_') digits.push_back(c);
        }
        if (digits.empty()) {
            diags_.error("DAT1003", "Invalid binary integer literal", SourceSpan{startPos, currentPos()});
            return Token{TokenKind::Invalid, {startPos, currentPos()}, std::string(source_.substr(startOffset, index_ - startOffset))};
        }
        const int64_t val = static_cast<int64_t>(std::strtoull(digits.c_str(), nullptr, 2));
        return Token{TokenKind::IntLit, {startPos, currentPos()}, std::string(source_.substr(startOffset, index_ - startOffset)), val, static_cast<double>(val)};
    }

    bool isFloat = false;
    std::string clean;
    while (isDigit(peek()) || peek() == '_') {
        const char c = advance();
        if (c != '_') clean.push_back(c);
    }

    // Decimal fraction — note: do NOT consume '.' if followed by '.' (range '0..16'!)
    if (peek() == '.' && peek(1) != '.' && isDigit(peek(1))) {
        isFloat = true;
        clean.push_back(advance());
        while (isDigit(peek()) || peek() == '_') {
            const char c = advance();
            if (c != '_') clean.push_back(c);
        }
    }

    // Exponent
    if (peek() == 'e' || peek() == 'E') {
        isFloat = true;
        clean.push_back(advance());
        if (peek() == '+' || peek() == '-')
            clean.push_back(advance());
        if (!isDigit(peek())) {
            diags_.error("DAT1004", "Malformed exponent in numeric literal", SourceSpan{startPos, currentPos()});
            return Token{TokenKind::Invalid, {startPos, currentPos()}, std::string(source_.substr(startOffset, index_ - startOffset))};
        }
        while (isDigit(peek()) || peek() == '_') {
            const char c = advance();
            if (c != '_') clean.push_back(c);
        }
    }

    const NumericUnit unit = scanOptionalUnitSuffix();
    if (unit != NumericUnit::None)
        isFloat = true;

    double fVal = std::strtod(clean.c_str(), nullptr);
    switch (unit) {
    case NumericUnit::KHz: fVal *= 1000.0; break;
    case NumericUnit::Ms:  fVal *= 0.001; break;
    case NumericUnit::Db:  fVal = std::pow(10.0, fVal / 20.0); break;
    default: break;
    }

    Token tok;
    tok.span = {startPos, currentPos()};
    tok.lexeme = std::string(source_.substr(startOffset, index_ - startOffset));
    tok.unit = unit;
    if (isFloat) {
        tok.kind = TokenKind::FloatLit;
        tok.floatValue = fVal;
        tok.intValue = static_cast<int64_t>(fVal);
    } else {
        tok.kind = TokenKind::IntLit;
        tok.intValue = std::strtoll(clean.c_str(), nullptr, 10);
        tok.floatValue = static_cast<double>(tok.intValue);
    }
    return tok;
}

Token DatitLexer::scanIdentifierOrKeyword(SourcePos startPos)
{
    const size_t startOffset = startPos.offset;
    while (isIdentContinue(peek()))
        advance();

    const std::string_view word = source_.substr(startOffset, index_ - startOffset);
    const TokenKind kind = lookupKeyword(word);
    return Token{kind, {startPos, currentPos()}, std::string(word)};
}

Token DatitLexer::scanString(SourcePos startPos)
{
    advance(); // opening '"'
    std::string decoded;
    bool closed = false;

    while (!isAtEnd()) {
        const char c = advance();
        if (c == '"') {
            closed = true;
            break;
        }
        if (c == '\n') {
            diags_.error("DAT1005", "Unterminated string literal", SourceSpan{startPos, currentPos()});
            break;
        }
        if (c == '\\') {
            if (isAtEnd()) break;
            const char esc = advance();
            switch (esc) {
            case 'n':  decoded.push_back('\n'); break;
            case 'r':  decoded.push_back('\r'); break;
            case 't':  decoded.push_back('\t'); break;
            case '\\': decoded.push_back('\\'); break;
            case '"':  decoded.push_back('"'); break;
            default:   decoded.push_back(esc); break;
            }
        } else {
            decoded.push_back(c);
        }
    }

    if (!closed) {
        diags_.error("DAT1005", "Unterminated string literal before end of input", SourceSpan{startPos, currentPos()});
        return Token{TokenKind::Invalid, {startPos, currentPos()}, decoded};
    }

    return Token{TokenKind::StringLit, {startPos, currentPos()}, std::move(decoded)};
}

TokenKind DatitLexer::lookupKeyword(std::string_view word) noexcept
{
    static const std::unordered_map<std::string_view, TokenKind> kKeywords = {
        {"in",       TokenKind::KwIn},
        {"out",      TokenKind::KwOut},
        {"param",    TokenKind::KwParam},
        {"state",    TokenKind::KwState},
        {"buffer",   TokenKind::KwBuffer},
        {"table",    TokenKind::KwTable},
        {"history",  TokenKind::KwHistory},
        {"struct",   TokenKind::KwStruct},
        {"fn",       TokenKind::KwFn},
        {"function", TokenKind::KwFunction},
        {"let",      TokenKind::KwLet},
        {"const",    TokenKind::KwConst},
        {"var",      TokenKind::KwVar},
        {"init",     TokenKind::KwInit},
        {"control",  TokenKind::KwControl},
        {"sample",   TokenKind::KwSample},
        {"shared",   TokenKind::KwShared},
        {"delay",    TokenKind::KwDelay},
        {"feed",     TokenKind::KwFeed},
        {"latency",  TokenKind::KwLatency},
        {"spectral", TokenKind::KwSpectral},
        {"step",     TokenKind::KwStep},
        {"if",       TokenKind::KwIf},
        {"else",     TokenKind::KwElse},
        {"for",      TokenKind::KwFor},
        {"while",    TokenKind::KwWhile},
        {"switch",   TokenKind::KwSwitch},
        {"case",     TokenKind::KwCase},
        {"default",  TokenKind::KwDefault},
        {"return",   TokenKind::KwReturn},
        {"break",    TokenKind::KwBreak},
        {"continue", TokenKind::KwContinue},
        {"true",     TokenKind::KwTrue},
        {"false",    TokenKind::KwFalse},
        {"float",    TokenKind::KwFloat},
        {"int",      TokenKind::KwInt},
        {"bool",     TokenKind::KwBool},
        {"audio",    TokenKind::KwAudio},
        {"cv",       TokenKind::KwCv},
        {"midi",     TokenKind::KwMidi},
        {"data",     TokenKind::KwData},
        {"as",       TokenKind::KwAs},
        {"z1",       TokenKind::KwZ1},
        {"prev",     TokenKind::KwPrev},
    };
    if (const auto it = kKeywords.find(word); it != kKeywords.end())
        return it->second;
    return TokenKind::Identifier;
}

std::vector<Token> DatitLexer::tokenize()
{
    std::vector<Token> tokens;
    tokens.reserve(source_.size() / 4 + 16);

    while (true) {
        skipWhitespaceAndComments();
        const SourcePos pos = currentPos();
        if (isAtEnd()) {
            tokens.push_back(Token{TokenKind::EndOfFile, {pos, pos}, ""});
            break;
        }

        const char c = peek();
        if (isDigit(c) || (c == '.' && isDigit(peek(1)))) {
            tokens.push_back(scanNumber(pos));
            continue;
        }
        if (isIdentStart(c)) {
            tokens.push_back(scanIdentifierOrKeyword(pos));
            continue;
        }
        if (c == '"') {
            tokens.push_back(scanString(pos));
            continue;
        }

        advance();
        auto makeSimple = [&](TokenKind kind, size_t len) {
            return Token{kind, {pos, currentPos()}, std::string(source_.substr(pos.offset, len))};
        };

        switch (c) {
        case '@': tokens.push_back(makeSimple(TokenKind::At, 1)); break;
        case '(': tokens.push_back(makeSimple(TokenKind::LParen, 1)); break;
        case ')': tokens.push_back(makeSimple(TokenKind::RParen, 1)); break;
        case '[': tokens.push_back(makeSimple(TokenKind::LBracket, 1)); break;
        case ']': tokens.push_back(makeSimple(TokenKind::RBracket, 1)); break;
        case '{': tokens.push_back(makeSimple(TokenKind::LBrace, 1)); break;
        case '}': tokens.push_back(makeSimple(TokenKind::RBrace, 1)); break;
        case ',': tokens.push_back(makeSimple(TokenKind::Comma, 1)); break;
        case ':': tokens.push_back(makeSimple(TokenKind::Colon, 1)); break;
        case ';': tokens.push_back(makeSimple(TokenKind::Semicolon, 1)); break;
        case '?': tokens.push_back(makeSimple(TokenKind::Question, 1)); break;
        case '^': tokens.push_back(makeSimple(TokenKind::Caret, 1)); break;
        case '~': tokens.push_back(makeSimple(TokenKind::Tilde, 1)); break;
        case '%': tokens.push_back(makeSimple(TokenKind::Percent, 1)); break;

        case '+':
            if (match('+')) tokens.push_back(makeSimple(TokenKind::PlusPlus, 2));
            else if (match('=')) tokens.push_back(makeSimple(TokenKind::PlusEqual, 2));
            else tokens.push_back(makeSimple(TokenKind::Plus, 1));
            break;
        case '*':
            if (match('*')) tokens.push_back(makeSimple(TokenKind::StarStar, 2));
            else if (match('=')) tokens.push_back(makeSimple(TokenKind::StarEqual, 2));
            else tokens.push_back(makeSimple(TokenKind::Star, 1));
            break;
        case '/': tokens.push_back(match('=') ? makeSimple(TokenKind::SlashEqual, 2) : makeSimple(TokenKind::Slash, 1)); break;
        case '-':
            if (match('>')) tokens.push_back(makeSimple(TokenKind::Arrow, 2));
            else if (match('-')) tokens.push_back(makeSimple(TokenKind::MinusMinus, 2));
            else if (match('=')) tokens.push_back(makeSimple(TokenKind::MinusEqual, 2));
            else tokens.push_back(makeSimple(TokenKind::Minus, 1));
            break;
        case '=':
            if (match('=')) tokens.push_back(match('=') ? makeSimple(TokenKind::EqualEqualEqual, 3) : makeSimple(TokenKind::EqualEqual, 2));
            else tokens.push_back(makeSimple(TokenKind::Equal, 1));
            break;
        case '!':
            if (match('=')) tokens.push_back(match('=') ? makeSimple(TokenKind::BangEqualEqual, 3) : makeSimple(TokenKind::BangEqual, 2));
            else tokens.push_back(makeSimple(TokenKind::Bang, 1));
            break;
        case '<':
            if (match('<')) tokens.push_back(makeSimple(TokenKind::ShiftLeft, 2));
            else if (match('=')) tokens.push_back(makeSimple(TokenKind::LessEqual, 2));
            else tokens.push_back(makeSimple(TokenKind::Less, 1));
            break;
        case '>':
            if (match('>')) tokens.push_back(makeSimple(TokenKind::ShiftRight, 2));
            else if (match('=')) tokens.push_back(makeSimple(TokenKind::GreaterEqual, 2));
            else tokens.push_back(makeSimple(TokenKind::Greater, 1));
            break;
        case '&': tokens.push_back(match('&') ? makeSimple(TokenKind::AmpAmp, 2) : makeSimple(TokenKind::Amp, 1)); break;
        case '|': tokens.push_back(match('|') ? makeSimple(TokenKind::PipePipe, 2) : makeSimple(TokenKind::Pipe, 1)); break;
        case '.':
            if (match('.')) {
                tokens.push_back(match('=') ? makeSimple(TokenKind::DotDotEqual, 3) : makeSimple(TokenKind::DotDot, 2));
            } else {
                tokens.push_back(makeSimple(TokenKind::Dot, 1));
            }
            break;
        default:
            diags_.error("DAT1006", std::string("Unexpected character '") + c + "'", SourceSpan{pos, currentPos()});
            tokens.push_back(makeSimple(TokenKind::Invalid, 1));
            break;
        }
    }
    return tokens;
}

} // namespace plugit::core::datit
