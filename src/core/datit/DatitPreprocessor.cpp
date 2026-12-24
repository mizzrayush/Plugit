#include "plugit/core/datit/DatitPreprocessor.h"
#include <algorithm>
#include <fstream>
#include <sstream>
#include <unordered_set>

namespace plugit::core::datit {

namespace {

constexpr std::string_view kStdFilters = R"(// Built-in Datit Standard Library: std/filters.datit
fn onepole_lp(x: float, prev: float, coeff: float) -> float {
    return prev + coeff * (x - prev);
}

fn dc_block(x: float, x1: float, y1: float) -> float {
    return x - x1 + 0.995 * y1;
}
)";

constexpr std::string_view kStdWaveshapers = R"(// Built-in Datit Standard Library: std/waveshapers.datit
fn soft_clip(x: float, drive: float) -> float {
    let d = x * drive;
    return d / (1.0 + abs(d));
}

fn fold_wave(x: float, amount: float) -> float {
    let s = x * amount;
    return sin(s * 1.5707963);
}
)";

constexpr std::string_view kStdEnvelopes = R"(// Built-in Datit Standard Library: std/envelopes.datit
fn ar_step(gate: float, env: float, atk: float, rel: float) -> float {
    let target = gate > 0.5 ? 1.0 : 0.0;
    let coeff = target > env ? atk : rel;
    return env + coeff * (target - env);
}
)";

constexpr std::string_view kStdOscillators = R"(// Built-in Datit Standard Library: std/oscillators.datit
fn wrap_phase(p: float) -> float {
    let w = p - floor(p);
    return w < 0.0 ? (w + 1.0) : w;
}

fn tri_from_phase(p: float) -> float {
    return 1.0 - 4.0 * abs(wrap_phase(p) - 0.5);
}
)";

std::string parseIncludeTarget(std::string_view line)
{
    size_t i = 0;
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
    constexpr std::string_view kDir = "#include";
    if (line.compare(i, kDir.size(), kDir) != 0)
        return {};
    i += kDir.size();
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
    if (i >= line.size() || (line[i] != '"' && line[i] != '<'))
        return {};
    const char closeCh = (line[i] == '"') ? '"' : '>';
    ++i;
    const size_t start = i;
    while (i < line.size() && line[i] != closeCh) ++i;
    if (i >= line.size())
        return {};
    return std::string(line.substr(start, i - start));
}

bool readFileText(const std::filesystem::path& path, std::string& out)
{
    std::ifstream is(path, std::ios::binary);
    if (!is) return false;
    std::ostringstream ss;
    ss << is.rdbuf();
    out = ss.str();
    return true;
}

std::string expandRecursive(
    std::string_view source,
    const std::vector<std::filesystem::path>& searchDirs,
    DiagnosticBag& diagnostics,
    std::unordered_set<std::string>& activeStack,
    int depth)
{
    if (depth > DatitPreprocessor::kMaxIncludeDepth) {
        diagnostics.error("DAT0101", "Maximum #include recursion depth (8) exceeded", SourceSpan{});
        return {};
    }

    std::string result;
    result.reserve(source.size());
    size_t pos = 0;
    uint32_t lineNo = 1;

    while (pos < source.size()) {
        const size_t nl = source.find('\n', pos);
        const size_t end = (nl == std::string_view::npos) ? source.size() : nl;
        const std::string_view rawLine = source.substr(pos, end - pos);
        const std::string target = parseIncludeTarget(rawLine);

        if (!target.empty()) {
            if (activeStack.contains(target)) {
                diagnostics.error("DAT0102", "Circular #include detected: '" + target + "'", SourceSpan{{0, lineNo, 1}, {0, lineNo, 1}});
            } else {
                std::string included;
                bool found = false;
                if (const auto builtin = DatitPreprocessor::lookupBuiltinHeader(target); !builtin.empty()) {
                    included.assign(builtin);
                    found = true;
                } else {
                    for (const auto& dir : searchDirs) {
                        const auto candidate = dir / target;
                        std::error_code ec;
                        if (std::filesystem::exists(candidate, ec) && readFileText(candidate, included)) {
                            found = true;
                            break;
                        }
                    }
                }
                if (!found) {
                    diagnostics.error("DAT0103", "Could not resolve #include \"" + target + "\"", SourceSpan{{0, lineNo, 1}, {0, lineNo, 1}});
                } else {
                    activeStack.insert(target);
                    result += expandRecursive(included, searchDirs, diagnostics, activeStack, depth + 1);
                    if (!result.empty() && result.back() != '\n')
                        result.push_back('\n');
                    activeStack.erase(target);
                }
            }
        } else {
            result.append(rawLine);
            if (nl != std::string_view::npos)
                result.push_back('\n');
        }

        if (nl == std::string_view::npos)
            break;
        pos = nl + 1;
        ++lineNo;
    }

    return result;
}

} // namespace

std::string_view DatitPreprocessor::lookupBuiltinHeader(std::string_view includePath) noexcept
{
    if (includePath == "std/filters.datit") return kStdFilters;
    if (includePath == "std/waveshapers.datit") return kStdWaveshapers;
    if (includePath == "std/envelopes.datit") return kStdEnvelopes;
    if (includePath == "std/oscillators.datit") return kStdOscillators;
    return {};
}

std::vector<std::string> DatitPreprocessor::builtinHeaderNames()
{
    return {
        "std/filters.datit",
        "std/waveshapers.datit",
        "std/envelopes.datit",
        "std/oscillators.datit",
    };
}

std::string DatitPreprocessor::expand(
    std::string_view source,
    const std::vector<std::filesystem::path>& searchDirs,
    DiagnosticBag& diagnostics)
{
    if (source.find("#include") == std::string_view::npos)
        return std::string(source);
    std::unordered_set<std::string> activeStack;
    return expandRecursive(source, searchDirs, diagnostics, activeStack, 0);
}

} // namespace plugit::core::datit
