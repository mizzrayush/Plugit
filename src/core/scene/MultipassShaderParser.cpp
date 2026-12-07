#include "plugit/core/scene/MultipassShaderParser.h"
#include <algorithm>
#include <cctype>
#include <sstream>

namespace plugit::core::scene {

namespace {

std::string trimLine(std::string_view s)
{
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r'))
        ++a;
    size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r'))
        --b;
    return std::string(s.substr(a, b - a));
}

bool matchPassDirective(std::string_view line, std::string& outName, std::string& outErr)
{
    const std::string t = trimLine(line);
    if (t.rfind("#pass", 0) != 0)
        return false;
    std::string rest = trimLine(std::string_view(t).substr(5));
    if (rest == "A" || rest == "BufferA" || rest == "bufferA") {
        outName = "A";
        return true;
    }
    if (rest == "B" || rest == "BufferB" || rest == "bufferB") {
        outName = "B";
        return true;
    }
    if (rest == "Image" || rest == "image" || rest == "Main") {
        outName = "Image";
        return true;
    }
    outErr = "Unknown #pass target '" + rest + "' (expected A, B, or Image)";
    return false;
}

bool checkBalancedBraces(std::string_view code, uint32_t startLine, std::string& err, uint32_t& errLine)
{
    int braceDepth = 0;
    uint32_t line = startLine;
    uint32_t lastOpenLine = startLine;
    bool inLineComment = false;
    bool inBlockComment = false;

    for (size_t i = 0; i < code.size(); ++i) {
        const char c = code[i];
        const char next = (i + 1 < code.size()) ? code[i + 1] : '\0';
        if (c == '\n') {
            ++line;
            inLineComment = false;
            continue;
        }
        if (inLineComment) continue;
        if (inBlockComment) {
            if (c == '*' && next == '/') { inBlockComment = false; ++i; }
            continue;
        }
        if (c == '/' && next == '/') { inLineComment = true; ++i; continue; }
        if (c == '/' && next == '*') { inBlockComment = true; ++i; continue; }
        if (c == '{') {
            if (braceDepth == 0) lastOpenLine = line;
            ++braceDepth;
        } else if (c == '}') {
            --braceDepth;
            if (braceDepth < 0) {
                err = "Unmatched closing '}' in shader pass";
                errLine = line;
                return false;
            }
        }
    }
    if (braceDepth != 0) {
        err = "Unclosed '{' in shader pass";
        errLine = lastOpenLine;
        return false;
    }
    return true;
}

} // namespace

std::string MultipassShaderParser::synthesizePassGlsl(std::string_view passCode, std::string_view passName)
{
    std::ostringstream os;
    os << "#version 330 core\n";
    if (passName == "A") os << "#define PASS_A 1\n";
    else if (passName == "B") os << "#define PASS_B 1\n";
    else os << "#define PASS_IMAGE 1\n";
    os << "in vec2 vUv;\n"
       << "out vec4 fragColorOut;\n"
       << "uniform vec2 iResolution;\n"
       << "uniform float iTime;\n"
       << "uniform float iTimeDelta;\n"
       << "uniform int iFrame;\n"
       << "uniform vec4 iMouse;\n"
       << "uniform float iRms;\n"
       << "uniform float iPeak;\n"
       << "uniform float u_fft[64];\n"
       << "uniform sampler2D iBufferA;\n"
       << "uniform sampler2D iBufferB;\n"
       << "uniform sampler2D iWave;\n"
       << "uniform sampler2D iImage0;\n"
       << "uniform sampler2D iImage1;\n"
       << "uniform float P[60];\n"
       << "uniform vec4 keyMask[8];\n"
       << "#define MouseX (iMouse.x / max(1.0, iResolution.x))\n"
       << "#define MouseY (iMouse.y / max(1.0, iResolution.y))\n";
    for (int i = 0; i < 60; ++i)
        os << "#define P" << (i + 1) << " P[" << i << "]\n";
    os << "vec4 readA(vec2 uv) { return texture(iBufferA, uv); }\n"
       << "vec4 readB(vec2 uv) { return texture(iBufferB, uv); }\n"
       << "vec4 readWave(int ch, float x) { return texture(iWave, vec2(clamp(x, 0.0, 1.0), ch == 0 ? 0.25 : 0.75)); }\n"
       << "bool keyDown(int code) { int c = clamp(code, 0, 255); return mod(floor(keyMask[c / 32][0] / exp2(float(c % 32))), 2.0) >= 1.0; }\n"
       << "// Pass: " << passName << "\n";

    os << passCode << "\n";
    if (passCode.find("mainImage") != std::string_view::npos && passCode.find("void main(") == std::string_view::npos) {
        os << "\nvoid main() {\n"
           << "    vec4 c = vec4(0.0, 0.0, 0.0, 1.0);\n"
           << "    mainImage(c, vUv * iResolution);\n"
           << "    fragColorOut = c;\n"
           << "}\n";
    }
    return os.str();
}

ParsedMultipassShader MultipassShaderParser::parse(std::string_view source)
{
    ParsedMultipassShader result;
    if (source.empty()) {
        result.valid = false;
        result.errorMessage = "Empty shader source";
        result.errorLine1Based = 1;
        return result;
    }

    std::vector<ShaderPassSection> rawPasses;
    std::string sharedHeader;
    ShaderPassSection current;
    current.passName = "Image";
    current.userStartLine1Based = 1;
    bool explicitPassSeen = false;
    std::ostringstream curBuf;

    uint32_t lineNo = 1;
    size_t pos = 0;
    while (pos <= source.size()) {
        const size_t nl = source.find('\n', pos);
        const std::string_view line = (nl == std::string_view::npos)
            ? source.substr(pos)
            : source.substr(pos, nl - pos);

        std::string matchedName, dirErr;
        if (matchPassDirective(line, matchedName, dirErr)) {
            if (explicitPassSeen) {
                current.userCode = curBuf.str();
                rawPasses.push_back(std::move(current));
            } else {
                sharedHeader = curBuf.str();
            }
            curBuf.str("");
            curBuf.clear();
            explicitPassSeen = true;
            current = ShaderPassSection{};
            current.passName = matchedName;
            current.userStartLine1Based = lineNo + 1;
        } else if (!dirErr.empty()) {
            result.valid = false;
            result.errorMessage = dirErr;
            result.errorLine1Based = lineNo;
            return result;
        } else {
            curBuf << line;
            if (nl != std::string_view::npos) curBuf << '\n';
        }

        if (nl == std::string_view::npos) break;
        pos = nl + 1;
        ++lineNo;
    }

    current.userCode = curBuf.str();
    rawPasses.push_back(std::move(current));

    for (auto& sec : rawPasses) {
        if (explicitPassSeen && !sharedHeader.empty())
            sec.userCode = sharedHeader + "\n" + sec.userCode;
        std::string bErr;
        uint32_t bLine = 1;
        if (!checkBalancedBraces(sec.userCode, sec.userStartLine1Based, bErr, bLine)) {
            result.valid = false;
            result.errorMessage = bErr;
            result.errorLine1Based = bLine;
            return result;
        }
        sec.synthesizedGlsl = synthesizePassGlsl(sec.userCode, sec.passName);
        const auto nlPos = sec.synthesizedGlsl.find("// Pass: ");
        const uint32_t headerLines = (nlPos != std::string::npos)
            ? static_cast<uint32_t>(std::count(sec.synthesizedGlsl.begin(), sec.synthesizedGlsl.begin() + static_cast<std::ptrdiff_t>(nlPos), '\n') + 1)
            : kPreambleLineCount;
        sec.preambleLineCount = headerLines;
        if (sec.passName == "A") result.hasPassA = true;
        if (sec.passName == "B") result.hasPassB = true;
        if (sec.passName == "Image") result.hasPassImage = true;
        result.passes.push_back(std::move(sec));
    }

    // Auto-display Buffer A if #pass Image was omitted (5.77)
    if (!result.hasPassImage && result.hasPassA) {
        result.autoDisplayBufferA = true;
        ShaderPassSection autoImg;
        autoImg.passName = "Image";
        autoImg.userStartLine1Based = 1;
        autoImg.preambleLineCount = kPreambleLineCount;
        autoImg.userCode = "void mainImage(out vec4 fragColor, in vec2 fragCoord) { fragColor = readA(fragCoord / iResolution); }\n";
        autoImg.synthesizedGlsl = synthesizePassGlsl(autoImg.userCode, "Image");
        result.passes.push_back(std::move(autoImg));
    }

    return result;
}

uint32_t MultipassShaderParser::mapGlslErrorLineToUserLine(
    const ShaderPassSection& pass,
    uint32_t glslLine1Based) noexcept
{
    if (glslLine1Based <= pass.preambleLineCount)
        return pass.userStartLine1Based;
    return pass.userStartLine1Based + (glslLine1Based - pass.preambleLineCount - 1u);
}

} // namespace plugit::core::scene
