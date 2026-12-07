#pragma once
#include "plugit/core/datit/DatitToken.h"
#include "plugit/core/datit/SourceLocation.h"
#include <string_view>
#include <vector>

namespace plugit::core::datit {

class DatitLexer {
public:
    explicit DatitLexer(std::string_view source, DiagnosticBag& diags);

    [[nodiscard]] std::vector<Token> tokenize();

private:
    [[nodiscard]] bool isAtEnd() const noexcept { return index_ >= source_.size(); }
    [[nodiscard]] char peek(size_t lookahead = 0) const noexcept;
    [[nodiscard]] SourcePos currentPos() const noexcept;
    char advance() noexcept;
    bool match(char expected) noexcept;

    void skipWhitespaceAndComments();
    void skipBlockComment();

    Token scanNumber(SourcePos startPos);
    Token scanIdentifierOrKeyword(SourcePos startPos);
    Token scanString(SourcePos startPos);
    NumericUnit scanOptionalUnitSuffix();

    static TokenKind lookupKeyword(std::string_view word) noexcept;

    std::string_view source_;
    DiagnosticBag& diags_;
    size_t index_ = 0;
    uint32_t line_ = 1;
    uint32_t column_ = 1;
};

} // namespace plugit::core::datit
