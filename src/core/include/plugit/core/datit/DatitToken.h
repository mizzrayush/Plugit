#pragma once
#include "plugit/core/datit/SourceLocation.h"
#include <cstdint>
#include <string>
#include <string_view>

namespace plugit::core::datit {

enum class NumericUnit : uint8_t {
    None = 0,
    Hz,
    KHz,
    Ms,
    Sec,
    Db,
    Semitone
};

enum class TokenKind : uint16_t {
    EndOfFile = 0,
    Invalid,

    // Literals & Identifiers
    Identifier,
    IntLit,
    FloatLit,
    StringLit,

    // Directives (@name, @category, @oversample, @max, @inline)
    At,

    // Declaration & Structure Keywords
    KwIn,
    KwOut,
    KwParam,
    KwState,
    KwBuffer,
    KwTable,
    KwHistory,
    KwStruct,
    KwFn,
    KwFunction,
    KwLet,
    KwConst,
    KwVar,
    KwInit,
    KwControl,
    KwSample,
    KwShared,
    KwDelay,
    KwFeed,
    KwLatency,
    KwSpectral,
    KwStep,

    // Control Flow & Bool Literals
    KwIf,
    KwElse,
    KwFor,
    KwWhile,
    KwSwitch,
    KwCase,
    KwDefault,
    KwDoIn, // contextual 'in' in 'for i in 0..N' uses KwIn cleanly
    KwReturn,
    KwBreak,
    KwContinue,
    KwTrue,
    KwFalse,

    // Primitive Type & Signal Keywords
    KwFloat,
    KwInt,
    KwBool,
    KwAudio,
    KwCv,
    KwMidi,
    KwData,
    KwAs,
    KwZ1,
    KwPrev,

    // Operators
    Plus,          // +
    Minus,         // -
    Star,          // *
    StarStar,      // **
    Slash,         // /
    Percent,       // %
    PlusPlus,      // ++
    MinusMinus,    // --
    PlusEqual,     // +=
    MinusEqual,    // -=
    StarEqual,     // *=
    SlashEqual,    // /=
    Equal,         // =
    EqualEqual,    // ==
    EqualEqualEqual, // ===
    BangEqual,     // !=
    BangEqualEqual,  // !==
    Less,          // <
    LessEqual,     // <=
    Greater,       // >
    GreaterEqual,  // >=
    AmpAmp,        // &&
    PipePipe,      // ||
    Bang,          // !
    Amp,           // &
    Pipe,          // |
    Caret,         // ^
    Tilde,         // ~
    ShiftLeft,     // <<
    ShiftRight,    // >>
    Question,      // ?
    Arrow,         // ->
    DotDot,        // ..
    DotDotEqual,   // ..=

    // Punctuation
    LParen,        // (
    RParen,        // )
    LBracket,      // [
    RBracket,      // ]
    LBrace,        // {
    RBrace,        // }
    Comma,         // ,
    Colon,         // :
    Semicolon,     // ;
    Dot            // .
};

struct Token {
    TokenKind kind = TokenKind::Invalid;
    SourceSpan span{};
    std::string lexeme;
    int64_t intValue = 0;
    double floatValue = 0.0;
    NumericUnit unit = NumericUnit::None;

    [[nodiscard]] bool isKeyword() const noexcept
    {
        return kind >= TokenKind::KwIn && kind <= TokenKind::KwPrev;
    }
};

[[nodiscard]] constexpr std::string_view tokenKindName(TokenKind k) noexcept
{
    switch (k) {
    case TokenKind::EndOfFile:    return "<eof>";
    case TokenKind::Invalid:      return "<invalid>";
    case TokenKind::Identifier:   return "identifier";
    case TokenKind::IntLit:       return "int literal";
    case TokenKind::FloatLit:     return "float literal";
    case TokenKind::StringLit:    return "string literal";
    case TokenKind::At:           return "'@'";
    case TokenKind::KwIn:         return "'in'";
    case TokenKind::KwOut:        return "'out'";
    case TokenKind::KwParam:      return "'param'";
    case TokenKind::KwState:      return "'state'";
    case TokenKind::KwBuffer:     return "'buffer'";
    case TokenKind::KwTable:      return "'table'";
    case TokenKind::KwHistory:    return "'history'";
    case TokenKind::KwStruct:     return "'struct'";
    case TokenKind::KwFn:         return "'fn'";
    case TokenKind::KwFunction:   return "'function'";
    case TokenKind::KwLet:        return "'let'";
    case TokenKind::KwConst:      return "'const'";
    case TokenKind::KwVar:        return "'var'";
    case TokenKind::KwInit:       return "'init'";
    case TokenKind::KwControl:    return "'control'";
    case TokenKind::KwSample:     return "'sample'";
    case TokenKind::KwShared:     return "'shared'";
    case TokenKind::KwDelay:      return "'delay'";
    case TokenKind::KwFeed:       return "'feed'";
    case TokenKind::KwLatency:    return "'latency'";
    case TokenKind::KwSpectral:   return "'spectral'";
    case TokenKind::KwStep:       return "'step'";
    case TokenKind::KwIf:         return "'if'";
    case TokenKind::KwElse:       return "'else'";
    case TokenKind::KwFor:        return "'for'";
    case TokenKind::KwWhile:      return "'while'";
    case TokenKind::KwSwitch:     return "'switch'";
    case TokenKind::KwCase:       return "'case'";
    case TokenKind::KwDefault:    return "'default'";
    case TokenKind::KwReturn:     return "'return'";
    case TokenKind::KwBreak:      return "'break'";
    case TokenKind::KwContinue:   return "'continue'";
    case TokenKind::KwTrue:       return "'true'";
    case TokenKind::KwFalse:      return "'false'";
    case TokenKind::KwFloat:      return "'float'";
    case TokenKind::KwInt:        return "'int'";
    case TokenKind::KwBool:       return "'bool'";
    case TokenKind::KwAudio:      return "'audio'";
    case TokenKind::KwCv:         return "'cv'";
    case TokenKind::KwMidi:       return "'midi'";
    case TokenKind::KwData:       return "'data'";
    case TokenKind::KwAs:         return "'as'";
    case TokenKind::KwZ1:         return "'z1'";
    case TokenKind::KwPrev:       return "'prev'";
    case TokenKind::Plus:         return "'+'";
    case TokenKind::Minus:        return "'-'";
    case TokenKind::Star:         return "'*'";
    case TokenKind::StarStar:     return "'**'";
    case TokenKind::Slash:        return "'/'";
    case TokenKind::Percent:      return "'%'";
    case TokenKind::PlusPlus:     return "'++'";
    case TokenKind::MinusMinus:   return "'--'";
    case TokenKind::PlusEqual:    return "'+='";
    case TokenKind::MinusEqual:   return "'-='";
    case TokenKind::StarEqual:    return "'*='";
    case TokenKind::SlashEqual:   return "'/='";
    case TokenKind::Equal:        return "'='";
    case TokenKind::EqualEqual:   return "'=='";
    case TokenKind::EqualEqualEqual: return "'==='";
    case TokenKind::BangEqual:    return "'!='";
    case TokenKind::BangEqualEqual: return "'!=='";
    case TokenKind::Less:         return "'<'";
    case TokenKind::LessEqual:    return "'<='";
    case TokenKind::Greater:      return "'>'";
    case TokenKind::GreaterEqual: return "'>='";
    case TokenKind::AmpAmp:       return "'&&'";
    case TokenKind::PipePipe:     return "'||'";
    case TokenKind::Bang:         return "'!'";
    case TokenKind::Amp:          return "'&'";
    case TokenKind::Pipe:         return "'|'";
    case TokenKind::Caret:        return "'^'";
    case TokenKind::Tilde:        return "'~'";
    case TokenKind::ShiftLeft:    return "'<<'";
    case TokenKind::ShiftRight:   return "'>>'";
    case TokenKind::Question:     return "'?'";
    case TokenKind::Arrow:        return "'->'";
    case TokenKind::DotDot:       return "'..'";
    case TokenKind::DotDotEqual:  return "'..='";
    case TokenKind::LParen:       return "'('";
    case TokenKind::RParen:       return "')'";
    case TokenKind::LBracket:     return "'['";
    case TokenKind::RBracket:     return "']'";
    case TokenKind::LBrace:       return "'{'";
    case TokenKind::RBrace:       return "'}'";
    case TokenKind::Comma:        return "','";
    case TokenKind::Colon:        return "':'";
    case TokenKind::Semicolon:    return "';'";
    case TokenKind::Dot:          return "'.'";
    default:                      return "<token>";
    }
}

[[nodiscard]] constexpr std::string_view unitSuffixName(NumericUnit u) noexcept
{
    switch (u) {
    case NumericUnit::Hz:       return "Hz";
    case NumericUnit::KHz:      return "kHz";
    case NumericUnit::Ms:       return "ms";
    case NumericUnit::Sec:      return "s";
    case NumericUnit::Db:       return "dB";
    case NumericUnit::Semitone: return "st";
    default:                    return "";
    }
}

} // namespace plugit::core::datit
