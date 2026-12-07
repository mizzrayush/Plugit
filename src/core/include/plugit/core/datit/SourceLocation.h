#pragma once
#include <algorithm>
#include <cstdint>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace plugit::core::datit {

struct SourcePos {
    uint32_t offset = 0;
    uint32_t line = 1;
    uint32_t column = 1;
};

struct SourceSpan {
    SourcePos begin{};
    SourcePos end{};

    [[nodiscard]] static SourceSpan merge(const SourceSpan& a, const SourceSpan& b) noexcept
    {
        return SourceSpan{
            (a.begin.offset <= b.begin.offset) ? a.begin : b.begin,
            (a.end.offset >= b.end.offset) ? a.end : b.end,
        };
    }

    [[nodiscard]] uint32_t length() const noexcept
    {
        return (end.offset >= begin.offset) ? (end.offset - begin.offset) : 0;
    }
};

enum class DiagnosticSeverity : uint8_t {
    Info = 0,
    Warning = 1,
    Error = 2
};

struct Diagnostic {
    DiagnosticSeverity severity = DiagnosticSeverity::Error;
    std::string code;
    std::string message;
    SourceSpan span{};
    std::string hint;
};

class DiagnosticBag {
public:
    static constexpr size_t kMaxDiagnostics = 128;

    void add(Diagnostic diag)
    {
        if (items_.size() < kMaxDiagnostics)
            items_.push_back(std::move(diag));
    }

    void info(std::string code, std::string msg, SourceSpan span, std::string hint = {})
    {
        add(Diagnostic{DiagnosticSeverity::Info, std::move(code), std::move(msg), span, std::move(hint)});
    }

    void warn(std::string code, std::string msg, SourceSpan span, std::string hint = {})
    {
        add(Diagnostic{DiagnosticSeverity::Warning, std::move(code), std::move(msg), span, std::move(hint)});
    }

    void error(std::string code, std::string msg, SourceSpan span, std::string hint = {})
    {
        add(Diagnostic{DiagnosticSeverity::Error, std::move(code), std::move(msg), span, std::move(hint)});
    }

    void clear() noexcept { items_.clear(); }

    [[nodiscard]] bool hasErrors() const noexcept { return errorCount() > 0; }
    [[nodiscard]] size_t errorCount() const noexcept
    {
        size_t n = 0;
        for (const auto& d : items_)
            if (d.severity == DiagnosticSeverity::Error) ++n;
        return n;
    }

    [[nodiscard]] size_t warningCount() const noexcept
    {
        size_t n = 0;
        for (const auto& d : items_)
            if (d.severity == DiagnosticSeverity::Warning) ++n;
        return n;
    }

    [[nodiscard]] const std::vector<Diagnostic>& items() const noexcept { return items_; }

    [[nodiscard]] std::string format(std::string_view source) const
    {
        std::ostringstream os;
        for (const auto& d : items_) {
            const char* sev = "error";
            if (d.severity == DiagnosticSeverity::Warning) sev = "warning";
            else if (d.severity == DiagnosticSeverity::Info) sev = "info";

            os << d.span.begin.line << ":" << d.span.begin.column << ": " << sev;
            if (!d.code.empty())
                os << " [" << d.code << "]";
            os << ": " << d.message << "\n";

            if (!source.empty() && d.span.begin.line >= 1) {
                const auto lineSlice = extractLine(source, d.span.begin.line);
                if (!lineSlice.empty()) {
                    os << "  | " << lineSlice << "\n  | ";
                    const uint32_t col = std::max<uint32_t>(1, d.span.begin.column);
                    const uint32_t caretLen = std::max<uint32_t>(1, std::min<uint32_t>(d.span.length(), 40));
                    for (uint32_t i = 1; i < col; ++i)
                        os << ((i - 1 < lineSlice.size() && lineSlice[i - 1] == '\t') ? '\t' : ' ');
                    os << '^';
                    for (uint32_t i = 1; i < caretLen; ++i)
                        os << '~';
                    os << "\n";
                }
            }
            if (!d.hint.empty())
                os << "  hint: " << d.hint << "\n";
        }
        return os.str();
    }

private:
    static std::string_view extractLine(std::string_view source, uint32_t targetLine) noexcept
    {
        uint32_t line = 1;
        size_t start = 0;
        for (size_t i = 0; i <= source.size(); ++i) {
            if (i == source.size() || source[i] == '\n') {
                if (line == targetLine) {
                    size_t end = i;
                    if (end > start && source[end - 1] == '\r')
                        --end;
                    return source.substr(start, end - start);
                }
                ++line;
                start = i + 1;
            }
        }
        return {};
    }

    std::vector<Diagnostic> items_;
};

} // namespace plugit::core::datit
