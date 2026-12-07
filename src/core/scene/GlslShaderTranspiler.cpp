#include "plugit/core/scene/GlslShaderTranspiler.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <sstream>

namespace plugit::core::scene {
namespace {

std::string trimView(std::string_view s)
{
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r')) ++a;
    size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r')) --b;
    return std::string(s.substr(a, b - a));
}

std::string toLowerCopy(std::string_view s)
{
    std::string out(s);
    for (char& ch : out)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

std::string normalizePassDirectives(std::string_view userSource)
{
    std::ostringstream os;
    size_t start = 0;
    bool first = true;
    while (start <= userSource.size()) {
        size_t end = userSource.find('\n', start);
        const bool atEnd = (end == std::string_view::npos);
        if (atEnd) end = userSource.size();
        const std::string_view rawLine = userSource.substr(start, end - start);
        const std::string trimmed = trimView(rawLine);
        const std::string low = toLowerCopy(trimmed);

        if (!first) os << '\n';
        first = false;

        if (low == "// @buffer a" || low == "//@buffer a" || low == "// buffer a" || low == "// [buffer a]") {
            os << "#pass A";
        } else if (low == "// @buffer b" || low == "//@buffer b" || low == "// buffer b" || low == "// [buffer b]") {
            os << "#pass B";
        } else if (low == "// @image" || low == "//@image" || low == "// image" || low == "// [image]") {
            os << "#pass Image";
        } else {
            os << rawLine;
        }

        if (atEnd) break;
        start = end + 1;
    }
    return os.str();
}

bool containsWord(std::string_view haystack, std::string_view word) noexcept
{
    if (word.empty() || haystack.size() < word.size()) return false;
    auto isIdentChar = [](char ch) noexcept {
        return std::isalnum(static_cast<unsigned char>(ch)) != 0 || ch == '_';
    };
    size_t pos = 0;
    while ((pos = haystack.find(word, pos)) != std::string_view::npos) {
        const bool leftOk = (pos == 0) || !isIdentChar(haystack[pos - 1]);
        const bool rightOk = (pos + word.size() >= haystack.size()) || !isIdentChar(haystack[pos + word.size()]);
        if (leftOk && rightOk) return true;
        pos += word.size();
    }
    return false;
}

bool hasMainFunction(std::string_view code) noexcept
{
    return containsWord(code, "main");
}

bool hasMainImageFunction(std::string_view code) noexcept
{
    return containsWord(code, "mainImage");
}

std::string buildSharedVertexGlsl()
{
    return
        "#version 330 core\n"
        "layout(location = 0) in vec2 aPos;\n"
        "out vec2 vUv;\n"
        "void main()\n"
        "{\n"
        "    vUv = aPos * 0.5 + 0.5;\n"
        "    gl_Position = vec4(aPos, 0.0, 1.0);\n"
        "}\n";
}

std::pair<std::string, uint32_t> buildFragmentPreamble(std::string_view passName)
{
    std::ostringstream os;
    os << "#version 330 core\n"
       << "// Plugit Multipass GLSL 330 Pass: " << passName << "\n";
    if (passName == "A") os << "#define PASS_A 1\n";
    else if (passName == "B") os << "#define PASS_B 1\n";
    else os << "#define PASS_IMAGE 1\n";
    os << "in vec2 vUv;\n"
       << "out vec4 outFragColor;\n"
       << "uniform vec3 iResolution;\n"
       << "uniform float iTime;\n"
       << "uniform float iTimeDelta;\n"
       << "uniform float iFrameRate;\n"
       << "uniform int iFrame;\n"
       << "uniform vec4 iDate;\n"
       << "uniform vec4 iMouse;\n"
       << "uniform float iBeat;\n"
       << "uniform float iBpm;\n"
       << "uniform float iBar;\n"
       << "uniform float iBarPhase;\n"
       << "uniform float iPlaying;\n"
       << "uniform float iSampleRate;\n"
       << "uniform float iAudioRms;\n"
       << "uniform float iAudioPeak;\n"
       << "uniform float iParam[60];\n"
       << "uniform vec4 iZoneRect[32];\n"
       << "uniform vec4 iZoneState[32];\n"
       << "uniform int iZoneCount;\n"
       << "uniform ivec4 iKeyBits;\n"
       << "uniform sampler2D iChannel0;\n"
       << "uniform sampler2D iChannel1;\n"
       << "uniform sampler2D iWave;\n"
       << "uniform sampler2D iBufferA;\n"
       << "uniform sampler2D iBufferB;\n"
       << "#define ZoneCount iZoneCount\n"
       << "#define MouseX (iMouse.x / max(1.0, iResolution.x))\n"
       << "#define MouseY (iMouse.y / max(1.0, iResolution.y))\n";
    for (int i = 0; i < 60; ++i)
        os << "#define P" << (i + 1) << " iParam[" << i << "]\n";
    os << "float zoneValue(int i) { return (i >= 0 && i < iZoneCount) ? iZoneState[i].x : 0.0; }\n"
       << "float zoneHover(int i) { return (i >= 0 && i < iZoneCount) ? iZoneState[i].y : 0.0; }\n"
       << "float zonePressed(int i) { return (i >= 0 && i < iZoneCount) ? iZoneState[i].z : 0.0; }\n"
       << "vec4 zoneRect(int i) { return (i >= 0 && i < iZoneCount) ? iZoneRect[i] : vec4(0.0); }\n"
       << "bool inZone(int i, vec2 uv) { vec4 r = zoneRect(i); return uv.x >= r.x && uv.x <= (r.x + r.z) && uv.y >= r.y && uv.y <= (r.y + r.w); }\n"
       << "vec2 zoneUV(int i, vec2 uv) { vec4 r = zoneRect(i); return clamp((uv - r.xy) / max(vec2(1e-5), r.zw), vec2(0.0), vec2(1.0)); }\n"
       << "bool keyDown(int code) { int c = clamp(code, 0, 127); int w = iKeyBits[c >> 5]; return ((w >> (c & 31)) & 1) != 0; }\n"
       << "vec4 readA(vec2 uv) { return texture(iBufferA, clamp(uv, vec2(0.0), vec2(1.0))); }\n"
       << "vec4 readB(vec2 uv) { return texture(iBufferB, clamp(uv, vec2(0.0), vec2(1.0))); }\n"
       << "vec4 texelAt(sampler2D t, ivec2 xy) { return texelFetch(t, clamp(xy, ivec2(0), max(ivec2(0), textureSize(t, 0) - ivec2(1))), 0); }\n"
       << "float waveL(float x) { return texture(iWave, vec2(clamp(x, 0.0, 1.0), 0.25)).r * 2.0 - 1.0; }\n"
       << "float waveR(float x) { return texture(iWave, vec2(clamp(x, 0.0, 1.0), 0.25)).g * 2.0 - 1.0; }\n"
       << "float fftAt(float x) { return texture(iWave, vec2(clamp(x, 0.0, 1.0), 0.75)).r; }\n";
    const std::string pre = os.str();
    const uint32_t lines = static_cast<uint32_t>(std::count(pre.begin(), pre.end(), '\n'));
    return {pre, lines};
}

std::string stripLeadingVersion(std::string_view code)
{
    std::ostringstream os;
    size_t start = 0;
    bool first = true;
    while (start <= code.size()) {
        size_t end = code.find('\n', start);
        const bool atEnd = (end == std::string_view::npos);
        if (atEnd) end = code.size();
        const std::string_view line = code.substr(start, end - start);
        const std::string trimmed = trimView(line);
        if (!first) os << '\n';
        first = false;
        if (trimmed.rfind("#version", 0) == 0)
            os << "// (stripped version directive)";
        else
            os << line;
        if (atEnd) break;
        start = end + 1;
    }
    return os.str();
}

uint64_t scanParamMask(std::string_view code) noexcept
{
    uint64_t mask = 0;
    for (int k = 0; k < 60; ++k) {
        const std::string bracket = "iParam[" + std::to_string(k) + "]";
        if (code.find(bracket) != std::string_view::npos)
            mask |= (1ULL << k);
    }
    return mask;
}

bool checkParensAndComments(std::string_view code, uint32_t startLine, std::string_view stage, std::vector<GlslCompileDiagnostic>& diags)
{
    int parenDepth = 0;
    uint32_t line = startLine;
    uint32_t lastOpenParenLine = startLine;
    bool inLine = false, inBlock = false;
    uint32_t blockStartLine = startLine;

    for (size_t i = 0; i < code.size(); ++i) {
        const char c = code[i];
        const char next = (i + 1 < code.size()) ? code[i + 1] : '\0';
        if (c == '\n') {
            ++line;
            inLine = false;
            continue;
        }
        if (inLine) continue;
        if (inBlock) {
            if (c == '*' && next == '/') { inBlock = false; ++i; }
            continue;
        }
        if (c == '/' && next == '/') { inLine = true; ++i; continue; }
        if (c == '/' && next == '*') { inBlock = true; blockStartLine = line; ++i; continue; }
        if (c == '(') {
            if (parenDepth == 0) lastOpenParenLine = line;
            ++parenDepth;
        } else if (c == ')') {
            --parenDepth;
            if (parenDepth < 0) {
                diags.push_back({std::string(stage), line, 1u, true, "Unmatched closing ')'"});
                return false;
            }
        }
    }
    if (inBlock) {
        diags.push_back({std::string(stage), blockStartLine, 1u, true, "Unclosed /* ... */ block comment"});
        return false;
    }
    if (parenDepth != 0) {
        diags.push_back({std::string(stage), lastOpenParenLine, 1u, true, "Unclosed '(' parenthesis"});
        return false;
    }
    return true;
}

} // namespace

TranspiledMultipassProgram GlslShaderTranspiler::transpile(std::string_view userSource)
{
    TranspiledMultipassProgram out;
    const std::string normalized = normalizePassDirectives(userSource);
    const ParsedMultipassShader parsed = MultipassShaderParser::parse(normalized);
    if (!parsed.valid) {
        out.valid = false;
        out.diagnostics.push_back({
            "Image",
            std::max(1u, parsed.errorLine1Based),
            1u,
            true,
            parsed.errorMessage.empty() ? "Multipass parse error." : parsed.errorMessage
        });
        return out;
    }

    out.usesBufferA = parsed.hasPassA;
    out.usesBufferB = parsed.hasPassB;

    const std::string sharedVert = buildSharedVertexGlsl();
    for (const auto& sec : parsed.passes) {
        const std::string body = stripLeadingVersion(sec.userCode);
        if (!checkParensAndComments(body, sec.userStartLine1Based, sec.passName, out.diagnostics)) {
            out.valid = false;
            return out;
        }

        if (containsWord(body, "iBufferA") || containsWord(body, "readA")) out.usesBufferA = true;
        if (containsWord(body, "iBufferB") || containsWord(body, "readB")) out.usesBufferB = true;
        if (containsWord(body, "iWave") || containsWord(body, "waveL") || containsWord(body, "waveR") || containsWord(body, "fftAt"))
            out.usesWave = true;
        if (containsWord(body, "iMouse")) out.usesMouse = true;
        if (out.usesWave || containsWord(body, "iAudioRms") || containsWord(body, "iAudioPeak") || containsWord(body, "iChannel0"))
            out.usesAudio = true;
        out.usedParamsMask |= scanParamMask(body);

        const auto [preamble, preLines] = buildFragmentPreamble(sec.passName);
        std::ostringstream frag;
        frag << preamble << body << '\n';
        if (hasMainImageFunction(body) && !hasMainFunction(body)) {
            frag << "\nvoid main()\n"
                 << "{\n"
                 << "    vec4 col = vec4(0.0, 0.0, 0.0, 1.0);\n"
                 << "    mainImage(col, gl_FragCoord.xy);\n"
                 << "    outFragColor = col;\n"
                 << "}\n";
        } else if (!hasMainFunction(body)) {
            out.valid = false;
            out.diagnostics.push_back({
                sec.passName,
                sec.userStartLine1Based,
                1u,
                true,
                "Shader pass must define either void mainImage(out vec4 fragColor, in vec2 fragCoord) or void main()."
            });
            return out;
        }

        TranspiledPassGlsl pass;
        pass.passName = sec.passName;
        pass.vertexGlsl = sharedVert;
        pass.fragmentGlsl = frag.str();
        pass.userStartLine1Based = sec.userStartLine1Based;
        pass.preambleLines = preLines;
        out.passes.push_back(std::move(pass));
    }

    return out;
}

std::vector<GlslCompileDiagnostic> GlslShaderTranspiler::parseDriverErrorLog(
    const TranspiledPassGlsl& pass,
    std::string_view driverLog)
{
    std::vector<GlslCompileDiagnostic> out;
    std::istringstream iss{std::string(driverLog)};
    std::string line;
    while (std::getline(iss, line)) {
        const std::string trimmed = trimView(line);
        if (trimmed.empty()) continue;

        uint32_t glslLine = 0;
        // Match NVIDIA "0(123) : error..." or Mesa/Intel "0:123(1): error..." or "ERROR: 0:123: ..."
        for (size_t i = 0; i < trimmed.size(); ++i) {
            if ((trimmed[i] == ':' || trimmed[i] == '(') && i + 1 < trimmed.size() && std::isdigit(static_cast<unsigned char>(trimmed[i + 1]))) {
                const uint32_t parsedVal = static_cast<uint32_t>(std::strtoul(trimmed.c_str() + i + 1, nullptr, 10));
                if (parsedVal > 0 && parsedVal < 100000u) {
                    glslLine = parsedVal;
                    if (trimmed[i] == '(' || trimmed.find("ERROR", 0) != std::string::npos || trimmed.find("error", 0) != std::string::npos)
                        break;
                }
            }
        }
        uint32_t mappedLine = pass.userStartLine1Based;
        if (glslLine > pass.preambleLines)
            mappedLine = pass.userStartLine1Based + (glslLine - pass.preambleLines) - 1u;

        const bool isWarn = (toLowerCopy(trimmed).find("warning") != std::string::npos)
                         && (toLowerCopy(trimmed).find("error") == std::string::npos);
        out.push_back({pass.passName, mappedLine, 1u, !isWarn, trimmed});
    }
    return out;
}

void GlslShaderTranspiler::packWaveTexture4096x2(
    const VisualTelemetryFrame& tele,
    std::span<uint8_t> rgbaOut) noexcept
{
    if (rgbaOut.size() < kWaveTexByteSize)
        return;

    // Row 0: 4096 stereo waveform samples mapped [-1, +1] -> [0, 255]
    constexpr size_t kWaveCount = 128;
    for (int x = 0; x < kWaveTexWidth; ++x) {
        const float pos = (static_cast<float>(x) / static_cast<float>(kWaveTexWidth - 1)) * static_cast<float>(kWaveCount - 1);
        const size_t i0 = std::min<size_t>(kWaveCount - 1, static_cast<size_t>(pos));
        const size_t i1 = std::min<size_t>(kWaveCount - 1, i0 + 1u);
        const float frac = pos - static_cast<float>(i0);
        const float s = tele.waveformSamples[i0] * (1.0f - frac) + tele.waveformSamples[i1] * frac;
        const float clamped = std::clamp(s, -1.0f, 1.0f);
        const uint8_t b = static_cast<uint8_t>(std::clamp((clamped * 0.5f + 0.5f) * 255.0f + 0.5f, 0.0f, 255.0f));
        const size_t px = static_cast<size_t>(x) * 4u;
        rgbaOut[px + 0u] = b;
        rgbaOut[px + 1u] = b;
        rgbaOut[px + 2u] = b;
        rgbaOut[px + 3u] = 255u;
    }

    // Row 1: 4096 interpolated log-frequency FFT magnitudes [0, 1] -> [0, 255]
    constexpr size_t kSpecCount = 64;
    const size_t row1Base = static_cast<size_t>(kWaveTexWidth) * 4u;
    for (int x = 0; x < kWaveTexWidth; ++x) {
        const float pos = (static_cast<float>(x) / static_cast<float>(kWaveTexWidth - 1)) * static_cast<float>(kSpecCount - 1);
        const size_t i0 = std::min<size_t>(kSpecCount - 1, static_cast<size_t>(pos));
        const size_t i1 = std::min<size_t>(kSpecCount - 1, i0 + 1u);
        const float frac = pos - static_cast<float>(i0);
        const float mag = std::clamp(tele.spectrumBins[i0] * (1.0f - frac) + tele.spectrumBins[i1] * frac, 0.0f, 1.0f);
        const uint8_t b = static_cast<uint8_t>(std::clamp(mag * 255.0f + 0.5f, 0.0f, 255.0f));
        const size_t px = row1Base + static_cast<size_t>(x) * 4u;
        rgbaOut[px + 0u] = b;
        rgbaOut[px + 1u] = b;
        rgbaOut[px + 2u] = b;
        rgbaOut[px + 3u] = 255u;
    }
}

} // namespace plugit::core::scene
