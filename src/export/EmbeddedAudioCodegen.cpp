#include "EmbeddedAudioCodegen.h"
#include "plugit/core/dsp/AudioFileDecoder.h"
#include "plugit/core/dsp/SfzParser.h"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <unordered_map>

namespace plugit::exporter {
namespace {

std::string sanitizeAssetSegment(const std::string& raw)
{
    std::string out;
    out.reserve(raw.size());
    for (unsigned char c : raw) {
        if (std::isalnum(c) || c == '.' || c == '_' || c == '-')
            out.push_back(static_cast<char>(c));
        else
            out.push_back('_');
    }
    return out.empty() ? std::string("clip.wav") : out;
}

std::string escapeCppLiteral(const std::string& s)
{
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '\\') out += "\\\\";
        else if (c == '"') out += "\\\"";
        else if (c == '\n') out += "\\n";
        else out.push_back(c);
    }
    return out;
}

std::filesystem::path resolveReadableAssetPath(const std::string& raw, const std::filesystem::path& sdkRootDir)
{
    std::error_code ec;
    const std::filesystem::path p = core::dsp::utf8ToPath(raw);
    if (std::filesystem::is_regular_file(p, ec))
        return p;
    if (!sdkRootDir.empty() && p.is_relative()) {
        const auto rel = sdkRootDir / p;
        if (std::filesystem::is_regular_file(rel, ec))
            return rel;
    }
    return {};
}

bool isEmbeddableAudioNodeType(std::string_view tid) noexcept
{
    return tid == "util.audio_player"
        || tid == "fx.convolver"
        || tid == "fx.ir_loader"
        || tid == "gen.sampler"
        || tid == "osc.wavetable_user"
        || tid == "fx.neural_amp"
        || tid == "ml.onnx_runtime"
        || tid == "gen.multisampler";
}

} // namespace

bool collectEmbeddedAudioAssets(
    nlohmann::json& graphObj,
    const std::filesystem::path& sdkRootDir,
    std::vector<EmbeddedAudioAsset>& outAssets,
    std::string& errOut,
    bool embedUserAudio)
{
    if (!embedUserAudio)
        return true;

    std::unordered_map<std::string, std::string> dedup;
    std::size_t totalBytes = 0;

    auto visit = [&](auto& self, nlohmann::json& obj) -> bool {
        if (!obj.is_object() || !obj.contains("nodes") || !obj["nodes"].is_array())
            return true;
        for (auto& jn : obj["nodes"]) {
            const std::string tid = jn.value("typeId", "");
            if (isEmbeddableAudioNodeType(tid)
                && jn.contains("state") && jn["state"].is_object())
            {
                std::string rawPath;
                if (jn["state"].contains("source") && jn["state"]["source"].is_string())
                    rawPath = jn["state"]["source"].get<std::string>();
                if (rawPath.empty() && jn["state"].contains("assetPath") && jn["state"]["assetPath"].is_string())
                    rawPath = jn["state"]["assetPath"].get<std::string>();
                if (rawPath.empty() && tid == "gen.multisampler"
                    && jn["state"].contains("sfzText") && jn["state"]["sfzText"].is_string()) {
                    const auto sfzRaw = jn["state"]["sfzText"].get<std::string>();
                    if (!sfzRaw.empty())
                        rawPath = (sfzRaw.rfind("sfz:", 0) == 0) ? sfzRaw : ("sfz:" + sfzRaw);
                }

                if (!rawPath.empty() && tid == "gen.multisampler") {
                    const std::string extLower = [&]() {
                        auto s = core::dsp::utf8ToPath(rawPath).extension().string();
                        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                        return s;
                    }();
                    // Companion .plugsamplepack stays external; compact .sfz or sfz: inline kit embeds samples + SFZ manifest
                    if (extLower == ".plugsamplepack")
                        continue;
                    if (rawPath.rfind("embedded://", 0) != 0) {
                        core::dsp::SfzParseResult parsed;
                        std::filesystem::path baseDir = sdkRootDir;
                        if (rawPath.rfind("sfz:", 0) == 0) {
                            parsed = core::dsp::SfzParser::parseMemory(rawPath.substr(4), baseDir, "Multisampler");
                        } else {
                            const auto resolvedSfz = resolveReadableAssetPath(rawPath, sdkRootDir);
                            if (resolvedSfz.empty()) {
                                errOut = "Cannot embed multisampler SFZ; file not found: " + rawPath;
                                return false;
                            }
                            parsed = core::dsp::SfzParser::parseFile(resolvedSfz);
                            baseDir = resolvedSfz.parent_path();
                        }
                        if (!parsed.success) {
                            errOut = "Cannot parse multisampler SFZ for export embedding";
                            return false;
                        }
                        for (auto& reg : parsed.bank.regions) {
                            const std::string sampKey = !reg.resolvedPath.empty() ? reg.resolvedPath : reg.samplePath;
                            if (sampKey.rfind("embedded://", 0) == 0) {
                                reg.samplePath = sampKey;
                                continue;
                            }
                            auto resolvedSamp = resolveReadableAssetPath(sampKey, baseDir);
                            if (resolvedSamp.empty())
                                resolvedSamp = resolveReadableAssetPath(reg.samplePath, sdkRootDir);
                            if (resolvedSamp.empty()) {
                                errOut = "Cannot embed multisampler sample; file not found: " + sampKey;
                                return false;
                            }
                            std::error_code ec;
                            const auto canon = core::dsp::pathToUtf8(std::filesystem::weakly_canonical(resolvedSamp, ec));
                            const std::string key = canon.empty() ? core::dsp::pathToUtf8(resolvedSamp) : canon;
                            auto it = dedup.find(key);
                            std::string sampUri;
                            if (it != dedup.end()) {
                                sampUri = it->second;
                            } else {
                                std::ifstream ifs(resolvedSamp, std::ios::binary);
                                if (!ifs) { errOut = "Cannot read multisampler sample: " + key; return false; }
                                std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
                                if (bytes.empty()) { errOut = "Empty multisampler sample: " + key; return false; }
                                if (totalBytes + bytes.size() > kMaxEmbeddedAudioAssetTotalBytes) {
                                    errOut = "Embedded multisampler exceeds 32 MB limit; pack as external .plugsamplepack instead.";
                                    return false;
                                }
                                totalBytes += bytes.size();
                                sampUri = "embedded://multisampler/samples/" + std::to_string(outAssets.size()) + "/"
                                        + sanitizeAssetSegment(core::dsp::pathToUtf8(resolvedSamp.filename()));
                                dedup.emplace(key, sampUri);
                                outAssets.push_back(EmbeddedAudioAsset{sampUri, std::move(bytes)});
                            }
                            reg.samplePath = sampUri;
                            reg.resolvedPath = sampUri;
                        }
                        const std::string sfzText = parsed.bank.exportToSfz();
                        const std::string sfzUri = "embedded://multisampler/" + std::to_string(outAssets.size()) + "/bank.sfz";
                        std::vector<uint8_t> sfzBytes(sfzText.begin(), sfzText.end());
                        if (totalBytes + sfzBytes.size() > kMaxEmbeddedAudioAssetTotalBytes) {
                            errOut = "Embedded multisampler SFZ exceeds 32 MB limit.";
                            return false;
                        }
                        totalBytes += sfzBytes.size();
                        outAssets.push_back(EmbeddedAudioAsset{sfzUri, std::move(sfzBytes)});
                        jn["state"]["source"] = sfzUri;
                        jn["state"]["assetPath"] = sfzUri;
                        jn["state"].erase("sfzText");
                    }
                } else if (!rawPath.empty() && rawPath.rfind("embedded://", 0) != 0) {
                    const auto resolved = resolveReadableAssetPath(rawPath, sdkRootDir);
                    if (resolved.empty()) {
                        errOut = "Cannot embed audio for " + tid + "; file not found: " + rawPath;
                        return false;
                    }
                    std::error_code ec;
                    const auto canon = core::dsp::pathToUtf8(std::filesystem::weakly_canonical(resolved, ec));
                    const std::string resolvedUtf8 = core::dsp::pathToUtf8(resolved);
                    const std::string key = canon.empty() ? resolvedUtf8 : canon;
                    auto it = dedup.find(key);
                    std::string uri;
                    if (it != dedup.end()) {
                        uri = it->second;
                    } else {
                        std::ifstream ifs(resolved, std::ios::binary);
                        if (!ifs) {
                            errOut = "Cannot read audio asset for export: " + resolvedUtf8;
                            return false;
                        }
                        std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(ifs)),
                                                   std::istreambuf_iterator<char>());
                        if (bytes.empty()) {
                            errOut = "Audio asset is empty: " + resolvedUtf8;
                            return false;
                        }
                        if (totalBytes + bytes.size() > kMaxEmbeddedAudioAssetTotalBytes) {
                            errOut = (tid == "ml.onnx_runtime")
                                ? "Embedded ONNX model exceeds the 32 MB export limit; switch runtimeAssetPolicy to 'user_supplied' instead."
                                : "Embedded audio assets exceed the 32 MB export limit.";
                            return false;
                        }
                        totalBytes += bytes.size();
                        const std::string uriPrefix = (tid == "util.audio_player")
                            ? "embedded://audio_player/"
                            : ((tid == "fx.neural_amp")
                                ? "embedded://neural_amp/"
                                : ((tid == "ml.onnx_runtime") ? "embedded://onnx_model/" : "embedded://audio_asset/"));
                        uri = uriPrefix + std::to_string(outAssets.size()) + "/"
                            + sanitizeAssetSegment(core::dsp::pathToUtf8(resolved.filename()));
                        dedup.emplace(key, uri);
                        outAssets.push_back(EmbeddedAudioAsset{uri, std::move(bytes)});
                    }
                    jn["state"]["source"] = uri;
                    jn["state"]["assetPath"] = uri;
                }
            }
            if (jn.contains("subgraph") && jn["subgraph"].is_object()) {
                if (!self(self, jn["subgraph"]))
                    return false;
            }
        }
        return true;
    };

    return visit(visit, graphObj);
}

std::string renderEmbeddedAudioAssetsSection(std::span<const EmbeddedAudioAsset> assets)
{
    std::ostringstream os;
    os << "\nstruct EmbeddedAudioAssetSpan {\n"
       << "    const char* uri;\n"
       << "    const std::uint8_t* data;\n"
       << "    std::size_t size;\n"
       << "};\n\n";

    for (std::size_t idx = 0; idx < assets.size(); ++idx) {
        const auto& bytes = assets[idx].bytes;
        os << "inline constexpr std::uint8_t kEmbeddedAudioAsset_" << idx << "[" << bytes.size() << "] = {\n";
        os << std::hex << std::setfill('0');
        for (std::size_t i = 0; i < bytes.size(); ++i) {
            if (i % 16 == 0) os << "    ";
            os << "0x" << std::setw(2) << static_cast<unsigned>(bytes[i]);
            if (i + 1 < bytes.size()) os << ", ";
            if (i % 16 == 15 || i + 1 == bytes.size()) os << "\n";
        }
        os << std::dec << "};\n\n";
    }

    if (assets.empty()) {
        os << "std::span<const EmbeddedAudioAssetSpan> getEmbeddedAudioAssets() noexcept\n{\n"
           << "    return {};\n}\n\n";
    } else {
        os << "inline constexpr std::array<EmbeddedAudioAssetSpan, " << assets.size() << "> kEmbeddedAudioAssets = {{\n";
        for (std::size_t idx = 0; idx < assets.size(); ++idx) {
            os << "    {\"" << escapeCppLiteral(assets[idx].uri) << "\", "
               << "kEmbeddedAudioAsset_" << idx << ", sizeof(kEmbeddedAudioAsset_" << idx << ")},\n";
        }
        os << "}};\n\n"
           << "std::span<const EmbeddedAudioAssetSpan> getEmbeddedAudioAssets() noexcept\n{\n"
           << "    return kEmbeddedAudioAssets;\n}\n\n";
    }
    return os.str();
}

} // namespace plugit::exporter
