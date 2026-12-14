#include "plugit/core/dsp/SfzParser.h"
#include "plugit/core/dsp/AudioFileDecoder.h"
#include "plugit/core/dsp/PathSandbox.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace plugit::core::dsp {

namespace {

enum class SfzSectionKind : uint8_t {
    None = 0,
    Control,
    Global,
    Master,
    Group,
    Region,
    Curve
};

struct ParseState {
    std::filesystem::path rootDir;
    std::string defaultPath;
    std::unordered_map<std::string, std::string> defines;
    std::vector<std::string> includeStack;
    std::vector<std::string> allowedRoots;

    MultisampleRegion globalTmpl;
    MultisampleRegion masterTmpl;
    bool hasMaster = false;
    MultisampleRegion groupTmpl;
    MultisampleRegion currentRegion;
    SfzSectionKind section = SfzSectionKind::None;
    bool hasPendingRegion = false;
    uint32_t nextRegionId = 1;

    SfzParseResult result;
};

std::string toLowerAscii(std::string_view s)
{
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s)
        out.push_back(static_cast<char>(std::tolower(c)));
    return out;
}

std::string trimAscii(std::string_view s)
{
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a])))
        ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1])))
        --b;
    return std::string(s.substr(a, b - a));
}

bool isSafeRelativeOrAllowed(const std::filesystem::path& baseDir,
                             const std::string& rawToken,
                             const std::vector<std::string>& allowedRoots,
                             std::string& outResolved,
                             std::string& outErr)
{
    if (rawToken.empty()) {
        outErr = "Empty sample path";
        return false;
    }
    if (rawToken.rfind("embedded://", 0) == 0) {
        outResolved = rawToken;
        return true;
    }

    std::string normTok = rawToken;
    std::replace(normTok.begin(), normTok.end(), '\\', '/');
    if (PathSandbox::isSystemOrDevicePath(normTok)) {
        outErr = "Rejected unsafe/system sample path: " + rawToken;
        return false;
    }

    const std::filesystem::path relP = utf8ToPath(normTok);
    std::filesystem::path candidate;
    if (relP.is_absolute()) {
        if (PathSandbox::containsTraversal(normTok)) {
            outErr = "Rejected traversal in path: " + rawToken;
            return false;
        }
        candidate = relP.lexically_normal();
    } else {
        if (PathSandbox::containsTraversal(normTok)) {
            outErr = "Rejected path traversal '..' outside SFZ root: " + rawToken;
            return false;
        }
        candidate = (baseDir / relP).lexically_normal();
    }

    std::error_code ec;
    const auto baseCanon = std::filesystem::weakly_canonical(baseDir, ec);
    const auto candCanon = std::filesystem::weakly_canonical(candidate, ec);
    const std::string candUtf8 = pathToUtf8(candCanon.empty() ? candidate : candCanon);

    std::string sbRes, sbErr;
    if (!PathSandbox::validatePath(candUtf8, sbRes, sbErr, allowedRoots)) {
        outErr = "PathSandbox blocked asset outside allowed roots: " + rawToken + " (" + sbErr + ")";
        return false;
    }

    if (!baseCanon.empty() && !candCanon.empty()) {
        std::string bStr = toLowerAscii(pathToUtf8(baseCanon));
        std::string cStr = toLowerAscii(pathToUtf8(candCanon));
        std::replace(bStr.begin(), bStr.end(), '\\', '/');
        std::replace(cStr.begin(), cStr.end(), '\\', '/');
        if (!bStr.empty() && bStr.back() != '/') bStr.push_back('/');
        if (relP.is_relative() && cStr.rfind(bStr, 0) != 0 && pathToUtf8(candCanon) != pathToUtf8(baseCanon)) {
            outErr = "Relative SFZ asset escapes root directory: " + rawToken;
            return false;
        }
    }

    outResolved = candUtf8;
    return true;
}

void finalizePendingRegion(ParseState& st, const std::filesystem::path& fileDir)
{
    if (!st.hasPendingRegion)
        return;
    st.hasPendingRegion = false;

    if (st.currentRegion.samplePath.empty())
        return;

    std::string combined = st.currentRegion.samplePath;
    if (!st.defaultPath.empty() && combined.rfind("embedded://", 0) != 0) {
        const auto p = utf8ToPath(combined);
        if (p.is_relative()) {
            std::string dp = st.defaultPath;
            std::replace(dp.begin(), dp.end(), '\\', '/');
            if (!dp.empty() && dp.back() != '/')
                dp.push_back('/');
            combined = dp + combined;
        }
    }

    std::string resolved;
    std::string err;
    const std::filesystem::path checkDir = st.rootDir.empty() ? fileDir : st.rootDir;
    if (!isSafeRelativeOrAllowed(checkDir, combined, st.allowedRoots, resolved, err)) {
        st.result.hadUnsafePath = true;
        st.result.diagnostics.push_back(SfzDiagnostic{0, pathToUtf8(fileDir), err, true});
        return;
    }

    st.currentRegion.resolvedPath = resolved;
    st.currentRegion.id = st.nextRegionId++;
    if (st.currentRegion.hikey < st.currentRegion.lokey)
        std::swap(st.currentRegion.lokey, st.currentRegion.hikey);
    if (st.currentRegion.hivel < st.currentRegion.lovel)
        std::swap(st.currentRegion.lovel, st.currentRegion.hivel);
    st.result.referencedSamplePaths.push_back(resolved);
    st.result.bank.regions.push_back(st.currentRegion);
}

void applyOpcode(ParseState& st, const std::string& rawKey, const std::string& rawVal, int lineNo, const std::string& fileLabel)
{
    const std::string k = toLowerAscii(rawKey);
    std::string val = rawVal;
    for (const auto& [dKey, dVal] : st.defines) {
        size_t p = 0;
        while ((p = val.find(dKey, p)) != std::string::npos) {
            val.replace(p, dKey.size(), dVal);
            p += dVal.size();
        }
    }

    if (st.section == SfzSectionKind::Control) {
        if (k == "default_path") {
            st.defaultPath = val;
            st.result.bank.defaultPath = val;
        }
        return;
    }

    MultisampleRegion* target = nullptr;
    if (st.section == SfzSectionKind::Global) target = &st.globalTmpl;
    else if (st.section == SfzSectionKind::Master) target = &st.masterTmpl;
    else if (st.section == SfzSectionKind::Group) target = &st.groupTmpl;
    else if (st.section == SfzSectionKind::Region) target = &st.currentRegion;
    if (!target)
        return;

    auto parseF = [&]() -> float { return static_cast<float>(std::atof(val.c_str())); };
    auto parseI = [&]() -> int { return std::atoi(val.c_str()); };
    auto parseU64 = [&]() -> uint64_t {
        const long long v = std::atoll(val.c_str());
        return v > 0 ? static_cast<uint64_t>(v) : 0ull;
    };

    if (k == "sample") { target->samplePath = val; }
    else if (k == "key") {
        int m = 60;
        if (parseNoteToken(val, m)) {
            target->lokey = m;
            target->hikey = m;
            target->pitchKeycenter = m;
        }
    }
    else if (k == "lokey") { int m = 0; if (parseNoteToken(val, m)) target->lokey = m; }
    else if (k == "hikey") { int m = 127; if (parseNoteToken(val, m)) target->hikey = m; }
    else if (k == "pitch_keycenter") { int m = 60; if (parseNoteToken(val, m)) target->pitchKeycenter = m; }
    else if (k == "lovel") { target->lovel = std::clamp(parseI(), 0, 127); }
    else if (k == "hivel") { target->hivel = std::clamp(parseI(), 0, 127); }
    else if (k == "xfin_lokey") { int m = 0; if (parseNoteToken(val, m)) target->xfinLokey = m; }
    else if (k == "xfin_hikey") { int m = 0; if (parseNoteToken(val, m)) target->xfinHikey = m; }
    else if (k == "xfout_lokey") { int m = 127; if (parseNoteToken(val, m)) target->xfoutLokey = m; }
    else if (k == "xfout_hikey") { int m = 127; if (parseNoteToken(val, m)) target->xfoutHikey = m; }
    else if (k == "xfin_lovel") { target->xfinLovel = std::clamp(parseI(), 0, 127); }
    else if (k == "xfin_hivel") { target->xfinHivel = std::clamp(parseI(), 0, 127); }
    else if (k == "xfout_lovel") { target->xfoutLovel = std::clamp(parseI(), 0, 127); }
    else if (k == "xfout_hivel") { target->xfoutHivel = std::clamp(parseI(), 0, 127); }
    else if (k == "seq_length") { target->seqLength = std::max(1, parseI()); }
    else if (k == "seq_position") { target->seqPosition = std::max(1, parseI()); }
    else if (k == "group") { target->group = std::max(0, parseI()); }
    else if (k == "off_by") { target->offBy = std::max(0, parseI()); }
    else if (k == "off_mode") {
        target->offMode = (toLowerAscii(val) == "normal") ? MultisampleOffMode::Normal : MultisampleOffMode::Fast;
    }
    else if (k == "trigger") {
        const auto lv = toLowerAscii(val);
        if (lv == "release") target->trigger = MultisampleTrigger::Release;
        else if (lv == "first") target->trigger = MultisampleTrigger::First;
        else if (lv == "legato") target->trigger = MultisampleTrigger::Legato;
        else target->trigger = MultisampleTrigger::Attack;
    }
    else if (k == "loop_mode") {
        const auto lv = toLowerAscii(val);
        if (lv == "one_shot") target->loopMode = MultisampleLoopMode::OneShot;
        else if (lv == "loop_continuous") target->loopMode = MultisampleLoopMode::LoopContinuous;
        else if (lv == "loop_sustain") target->loopMode = MultisampleLoopMode::LoopSustain;
        else target->loopMode = MultisampleLoopMode::NoLoop;
    }
    else if (k == "loop_start") { target->loopStart = parseU64(); }
    else if (k == "loop_end") { target->loopEnd = parseU64(); }
    else if (k == "loop_crossfade") { target->loopCrossfadeSamples = static_cast<uint32_t>(std::max(0, parseI())); }
    else if (k == "offset") { target->offset = parseU64(); }
    else if (k == "end") { target->end = parseU64(); }
    else if (k == "tune") { target->tuneCents = std::clamp(parseF(), -2400.0f, 2400.0f); }
    else if (k == "transpose") { target->transpose = std::clamp(parseI(), -60, 60); }
    else if (k == "volume") { target->volumeDb = std::clamp(parseF(), -144.0f, 48.0f); }
    else if (k == "pan") { target->pan = std::clamp(parseF(), -100.0f, 100.0f); }
    else if (k == "amp_veltrack") { target->ampVeltrack = std::clamp(parseF(), -100.0f, 100.0f); }
    else if (k == "pitch_keytrack") { target->pitchKeytrack = std::clamp(parseF(), 0.0f, 1200.0f); }
    else if (k == "output") { target->outputBus = std::clamp(parseI(), 0, 15); }
    else if (k == "ampeg_attack") { target->ahdsr.attackSec = std::clamp(parseF(), 0.0f, 30.0f); }
    else if (k == "ampeg_hold") { target->ahdsr.holdSec = std::clamp(parseF(), 0.0f, 30.0f); }
    else if (k == "ampeg_decay") { target->ahdsr.decaySec = std::clamp(parseF(), 0.0f, 30.0f); }
    else if (k == "ampeg_sustain") { target->ahdsr.sustain = std::clamp(parseF() * 0.01f, 0.0f, 1.0f); }
    else if (k == "ampeg_release") { target->ahdsr.releaseSec = std::clamp(parseF(), 0.0f, 30.0f); }
    else {
        (void)lineNo;
        (void)fileLabel;
    }
}

void parseTextStream(ParseState& st, const std::string& text, const std::filesystem::path& fileDir, const std::string& fileLabel, int depth)
{
    if (depth > SfzParser::kMaxIncludeDepth) {
        st.result.diagnostics.push_back(SfzDiagnostic{0, fileLabel, "Exceeded SFZ #include depth limit", true});
        return;
    }

    std::istringstream iss(text);
    std::string line;
    int lineNo = 0;
    bool inBlockComment = false;

    while (std::getline(iss, line)) {
        ++lineNo;
        // Strip comments (// and /* ... */)
        std::string cleaned;
        cleaned.reserve(line.size());
        for (size_t i = 0; i < line.size();) {
            if (inBlockComment) {
                if (i + 1 < line.size() && line[i] == '*' && line[i + 1] == '/') {
                    inBlockComment = false;
                    i += 2;
                } else {
                    ++i;
                }
            } else if (i + 1 < line.size() && line[i] == '/' && line[i + 1] == '*') {
                inBlockComment = true;
                i += 2;
            } else if (i + 1 < line.size() && line[i] == '/' && line[i + 1] == '/') {
                break;
            } else {
                cleaned.push_back(line[i++]);
            }
        }

        const std::string trimmed = trimAscii(cleaned);
        if (trimmed.empty())
            continue;

        if (trimmed.rfind("#define", 0) == 0) {
            const std::string rest = trimAscii(trimmed.substr(7));
            const size_t sp = rest.find_first_of(" \t");
            if (sp != std::string::npos) {
                const std::string dKey = trimAscii(rest.substr(0, sp));
                const std::string dVal = trimAscii(rest.substr(sp + 1));
                if (!dKey.empty())
                    st.defines[dKey] = dVal;
            }
            continue;
        }

        if (trimmed.rfind("#include", 0) == 0) {
            std::string incTok = trimAscii(trimmed.substr(8));
            if (incTok.size() >= 2 && incTok.front() == '"' && incTok.back() == '"')
                incTok = incTok.substr(1, incTok.size() - 2);
            std::string incPathStr;
            std::string err;
            if (!isSafeRelativeOrAllowed(fileDir, incTok, st.allowedRoots, incPathStr, err)) {
                st.result.hadUnsafePath = true;
                st.result.diagnostics.push_back(SfzDiagnostic{lineNo, fileLabel, err, true});
                continue;
            }
            const auto incFs = utf8ToPath(incPathStr);
            const std::string canonInc = toLowerAscii(incPathStr);
            if (std::find(st.includeStack.begin(), st.includeStack.end(), canonInc) != st.includeStack.end()) {
                st.result.diagnostics.push_back(SfzDiagnostic{lineNo, fileLabel, "Cyclic #include ignored: " + incTok, true});
                continue;
            }
            std::ifstream ifs(incFs, std::ios::binary);
            if (!ifs) {
                st.result.diagnostics.push_back(SfzDiagnostic{lineNo, fileLabel, "Missing #include file: " + incTok, true});
                continue;
            }
            std::string incBody((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
            st.includeStack.push_back(canonInc);
            parseTextStream(st, incBody, incFs.parent_path(), incPathStr, depth + 1);
            st.includeStack.pop_back();
            continue;
        }

        // Tokenize headers <...> and opcodes key=value (supporting spaces in sample= values!)
        size_t pos = 0;
        while (pos < cleaned.size()) {
            while (pos < cleaned.size() && std::isspace(static_cast<unsigned char>(cleaned[pos])))
                ++pos;
            if (pos >= cleaned.size())
                break;

            if (cleaned[pos] == '<') {
                const size_t close = cleaned.find('>', pos + 1);
                if (close == std::string::npos)
                    break;
                const std::string hdr = toLowerAscii(trimAscii(cleaned.substr(pos + 1, close - pos - 1)));
                finalizePendingRegion(st, fileDir);
                if (hdr == "control") st.section = SfzSectionKind::Control;
                else if (hdr == "global") { st.section = SfzSectionKind::Global; st.globalTmpl = MultisampleRegion{}; st.masterTmpl = MultisampleRegion{}; st.hasMaster = false; st.groupTmpl = MultisampleRegion{}; }
                else if (hdr == "master") { st.section = SfzSectionKind::Master; st.masterTmpl = st.globalTmpl; st.hasMaster = true; st.groupTmpl = st.masterTmpl; }
                else if (hdr == "group") { st.section = SfzSectionKind::Group; st.groupTmpl = st.hasMaster ? st.masterTmpl : st.globalTmpl; }
                else if (hdr == "region") {
                    st.section = SfzSectionKind::Region;
                    // Merge global -> group
                    st.currentRegion = st.groupTmpl;
                    st.hasPendingRegion = true;
                } else if (hdr == "curve") {
                    st.section = SfzSectionKind::Curve;
                }
                pos = close + 1;
                continue;
            }

            const size_t eq = cleaned.find('=', pos);
            if (eq == std::string::npos)
                break;
            const std::string key = trimAscii(cleaned.substr(pos, eq - pos));
            size_t valStart = eq + 1;

            // Find where the next opcode `nextKey=` or section `<tag>` starts so spaces in sample filenames survive!
            size_t nextBoundary = cleaned.size();
            for (size_t scan = valStart; scan < cleaned.size(); ++scan) {
                if (cleaned[scan] == '<') {
                    nextBoundary = scan;
                    break;
                }
                if (std::isspace(static_cast<unsigned char>(cleaned[scan]))) {
                    size_t afterSp = scan;
                    while (afterSp < cleaned.size() && std::isspace(static_cast<unsigned char>(cleaned[afterSp])))
                        ++afterSp;
                    if (afterSp < cleaned.size() && cleaned[afterSp] == '<') {
                        nextBoundary = scan;
                        break;
                    }
                    // Look ahead for valid identifier + '='
                    size_t identEnd = afterSp;
                    while (identEnd < cleaned.size() && (std::isalnum(static_cast<unsigned char>(cleaned[identEnd])) || cleaned[identEnd] == '_'))
                        ++identEnd;
                    if (identEnd > afterSp && identEnd < cleaned.size() && cleaned[identEnd] == '=') {
                        nextBoundary = scan;
                        break;
                    }
                }
            }
            const std::string val = trimAscii(cleaned.substr(valStart, nextBoundary - valStart));
            if (!key.empty())
                applyOpcode(st, key, val, lineNo, fileLabel);
            pos = nextBoundary;
        }
    }
}

} // namespace

SfzParseResult SfzParser::parseFile(
    const std::filesystem::path& sfzPath,
    const std::vector<std::string>& allowedRoots)
{
    const std::string utf8 = pathToUtf8(sfzPath);
    std::string sbRes, sbErr;
    if (!PathSandbox::validatePath(utf8, sbRes, sbErr, allowedRoots)) {
        SfzParseResult res;
        res.hadUnsafePath = true;
        res.diagnostics.push_back(SfzDiagnostic{0, utf8, "SFZ path rejected by PathSandbox: " + sbErr, true});
        return res;
    }

    std::ifstream ifs(sfzPath, std::ios::binary);
    if (!ifs) {
        SfzParseResult res;
        res.diagnostics.push_back(SfzDiagnostic{0, utf8, "Failed to open SFZ file", true});
        return res;
    }
    std::string body((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    auto res = parseMemory(body, sfzPath.parent_path(), pathToUtf8(sfzPath.stem()), allowedRoots);
    res.bank.sourcePath = utf8;
    return res;
}

SfzParseResult SfzParser::parseMemory(
    const std::string& sfzText,
    const std::filesystem::path& virtualBaseDir,
    const std::string& bankName,
    const std::vector<std::string>& allowedRoots)
{
    ParseState st;
    st.rootDir = virtualBaseDir;
    st.allowedRoots = allowedRoots;
    st.result.bank.bankName = bankName;
    if (!virtualBaseDir.empty())
        st.includeStack.push_back(toLowerAscii(pathToUtf8(virtualBaseDir / "root.sfz")));

    parseTextStream(st, sfzText, virtualBaseDir, bankName, 0);
    finalizePendingRegion(st, virtualBaseDir);

    st.result.success = !st.result.hadUnsafePath && !st.result.bank.regions.empty();
    return std::move(st.result);
}

} // namespace plugit::core::dsp
