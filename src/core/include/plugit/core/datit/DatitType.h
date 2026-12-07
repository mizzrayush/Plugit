#pragma once
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace plugit::core::datit {

enum class TypeKind : uint8_t {
    Error = 0,
    Void,
    Float,
    Int,
    Bool,
    Buffer,
    Table,
    Delay,
    Struct
};

enum class SignalDomain : uint8_t {
    None = 0,
    Audio,
    CV,
    Midi,
    Data
};

struct DatitType {
    TypeKind kind = TypeKind::Error;
    uint32_t length = 0;        // For Buffer / Table
    std::string structName;     // For Struct

    static DatitType error()  { return DatitType{TypeKind::Error}; }
    static DatitType voidT()  { return DatitType{TypeKind::Void}; }
    static DatitType floatT() { return DatitType{TypeKind::Float}; }
    static DatitType intT()   { return DatitType{TypeKind::Int}; }
    static DatitType boolT()  { return DatitType{TypeKind::Bool}; }
    static DatitType buffer(uint32_t len) { return DatitType{TypeKind::Buffer, len}; }
    static DatitType table(uint32_t len)  { return DatitType{TypeKind::Table, len}; }
    static DatitType delay(uint32_t len)  { return DatitType{TypeKind::Delay, len}; }
    static DatitType userStruct(std::string name) { return DatitType{TypeKind::Struct, 0, std::move(name)}; }

    [[nodiscard]] bool isError() const noexcept   { return kind == TypeKind::Error; }
    [[nodiscard]] bool isNumeric() const noexcept { return kind == TypeKind::Float || kind == TypeKind::Int; }
    [[nodiscard]] bool isScalar() const noexcept  { return kind == TypeKind::Float || kind == TypeKind::Int || kind == TypeKind::Bool; }

    [[nodiscard]] bool operator==(const DatitType& o) const noexcept
    {
        return kind == o.kind && length == o.length && structName == o.structName;
    }
    [[nodiscard]] bool operator!=(const DatitType& o) const noexcept { return !(*this == o); }

    [[nodiscard]] bool canImplicitlyConvertTo(const DatitType& target) const noexcept
    {
        if (*this == target)
            return true;
        if (kind == TypeKind::Int && target.kind == TypeKind::Float)
            return true;
        return false;
    }

    [[nodiscard]] std::string toString() const;
};

[[nodiscard]] constexpr std::string_view signalDomainName(SignalDomain d) noexcept
{
    switch (d) {
    case SignalDomain::Audio: return "audio";
    case SignalDomain::CV:    return "cv";
    case SignalDomain::Midi:  return "midi";
    case SignalDomain::Data:  return "data";
    default:                  return "none";
    }
}

enum class BuiltinKind : uint8_t {
    PureMath = 0,
    ConstantFoldable = 1,
    StatefulDsp = 2
};

struct BuiltinSignature {
    std::string_view name;
    BuiltinKind kind;
    TypeKind returnType;
    uint8_t minArgs;
    uint8_t maxArgs;
    std::span<const TypeKind> argTypes;
    std::string_view docSummary;
};

class BuiltinCatalog {
public:
    [[nodiscard]] static const std::vector<BuiltinSignature>& all();
    [[nodiscard]] static const BuiltinSignature* find(std::string_view name) noexcept;
};

} // namespace plugit::core::datit
