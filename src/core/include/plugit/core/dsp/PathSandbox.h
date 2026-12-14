#pragma once
#include "plugit/core/dsp/AudioFileDecoder.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace plugit::core::dsp {

// Phase 7 Section E (7.111, 7.115): Pure C++20 path sandbox & read-only metadata probe.
// Enforces traversal/device/system-directory rejection with zero JUCE dependencies.
class PathSandbox {
public:
    static bool containsTraversal(std::string_view raw) noexcept
    {
        size_t i = 0;
        while (i < raw.size()) {
            while (i < raw.size() && (raw[i] == '/' || raw[i] == '\\'))
                ++i;
            const size_t start = i;
            while (i < raw.size() && raw[i] != '/' && raw[i] != '\\')
                ++i;
            if (i - start == 2 && raw[start] == '.' && raw[start + 1] == '.')
                return true;
        }
        return false;
    }

    static bool isSystemOrDevicePath(std::string_view rawOrCanon)
    {
        std::string lower;
        lower.reserve(rawOrCanon.size());
        for (unsigned char c : rawOrCanon)
            lower.push_back(c == '\\' ? '/' : static_cast<char>(std::tolower(c)));

        if (lower.rfind("//?/", 0) == 0 || lower.rfind("//./", 0) == 0 || lower.rfind("//", 0) == 0)
            return true;

        auto hasSysSeg = [&](std::string_view seg) -> bool {
            size_t pos = lower.find(seg);
            while (pos != std::string::npos) {
                const size_t endPos = pos + seg.size();
                if (endPos == lower.size() || lower[endPos] == '/')
                    return true;
                pos = lower.find(seg, endPos);
            }
            return false;
        };
        if (hasSysSeg(":/windows") || hasSysSeg(":/program files")
            || hasSysSeg(":/programdata") || hasSysSeg(":/system32"))
            return true;
        if (lower.rfind("/etc/", 0) == 0 || lower.rfind("/usr/", 0) == 0
            || lower.rfind("/bin/", 0) == 0 || lower.rfind("/sbin/", 0) == 0
            || lower.rfind("/system/", 0) == 0)
            return true;
        return false;
    }

    static std::string resolveRelativeAssetPath(std::string_view rawPath)
    {
        if (rawPath.empty())
            return {};
        const std::filesystem::path p = utf8ToPath(rawPath);
        if (p.is_absolute())
            return pathToUtf8(p.lexically_normal());

        std::error_code ec;
        if (std::filesystem::exists(p, ec))
            return pathToUtf8(std::filesystem::weakly_canonical(p, ec));

        auto cur = std::filesystem::current_path(ec);
        for (int up = 0; up < 6 && !cur.empty(); ++up) {
            const auto candidate = cur / p;
            if (std::filesystem::exists(candidate, ec))
                return pathToUtf8(std::filesystem::weakly_canonical(candidate, ec));
            cur = cur.parent_path();
        }
        return pathToUtf8(p.lexically_normal());
    }

    // Validates path safety. When `allowedRoots` is non-empty, the canonical path
    // must reside inside one of those roots (strict host/plugin sandbox mode).
    static bool validatePath(std::string_view rawPath,
                             std::string& resolvedOut,
                             std::string& errOut,
                             std::span<const std::string> allowedRoots = {})
    {
        resolvedOut.clear();
        errOut.clear();
        if (rawPath.empty()) {
            errOut = "Missing path";
            return false;
        }
        if (rawPath.rfind("embedded://", 0) == 0) {
            resolvedOut = std::string(rawPath);
            return true;
        }
        if (containsTraversal(rawPath)) {
            errOut = "Access denied: path traversal ('..') is blocked by sandbox policy.";
            return false;
        }
        if (isSystemOrDevicePath(rawPath)) {
            errOut = "Access denied: system or device path is blocked by sandbox policy.";
            return false;
        }

        const std::string resolved = resolveRelativeAssetPath(rawPath);
        if (isSystemOrDevicePath(resolved)) {
            errOut = "Access denied: system directory is blocked by sandbox policy.";
            return false;
        }

        if (!allowedRoots.empty()) {
            std::error_code ec;
            auto normLower = [](const std::filesystem::path& pt) {
                const auto u8 = pt.lexically_normal().generic_u8string();
                std::string s(reinterpret_cast<const char*>(u8.data()), u8.size());
                for (auto& ch : s)
                    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                while (s.size() > 3 && s.back() == '/')
                    s.pop_back();
                return s;
            };
            const std::filesystem::path resolvedPath = utf8ToPath(resolved);
            const std::filesystem::path tgt = std::filesystem::weakly_canonical(resolvedPath, ec);
            const std::string tgtStr = normLower(ec ? resolvedPath : tgt);

            bool matched = false;
            for (const auto& root : allowedRoots) {
                if (root.empty())
                    continue;
                const std::filesystem::path rootPath = utf8ToPath(root);
                const std::filesystem::path rp = std::filesystem::weakly_canonical(rootPath, ec);
                const std::string rootStr = normLower(ec ? rootPath : rp);
                if (tgtStr == rootStr
                    || (tgtStr.size() > rootStr.size()
                        && tgtStr.compare(0, rootStr.size(), rootStr) == 0
                        && tgtStr[rootStr.size()] == '/')) {
                    matched = true;
                    break;
                }
            }
            if (!matched) {
                errOut = "Access denied: path is outside allowed project/plugin data roots.";
                return false;
            }
        }

        resolvedOut = resolved;
        return true;
    }

    static std::string plugitUserDataDir()
    {
        if (const char* appData = std::getenv("APPDATA"); appData && *appData)
            return pathToUtf8(std::filesystem::path(appData) / "Plugit");
        if (const char* home = std::getenv("HOME"); home && *home)
            return pathToUtf8(std::filesystem::path(home) / ".plugit");
        return {};
    }
};

struct AudioFileMetadata {
    bool valid = false;
    bool exists = false;
    bool unreadable = false;
    std::string name;
    std::string resolvedPath;
    std::string extension;
    uint64_t sizeBytes = 0;
    double sizeMb = 0.0;
    double modifiedEpochSec = 0.0;
    uint32_t sampleRate = 0;
    uint16_t channels = 0;
    double lengthSec = 0.0;
    std::string error;
};

// Phase 7 Section E (7.107): Read-only audio & generic file metadata probe.
class AudioFileMetaProbe {
public:
    static AudioFileMetadata probe(std::string_view rawPath,
                                   std::span<const std::string> allowedRoots = {})
    {
        AudioFileMetadata meta;
        if (rawPath.empty()) {
            meta.error = "Missing File";
            return meta;
        }
        std::string resolved;
        std::string sbErr;
        if (!PathSandbox::validatePath(rawPath, resolved, sbErr, allowedRoots)) {
            meta.unreadable = true;
            meta.error = sbErr;
            return meta;
        }
        meta.resolvedPath = resolved;

        if (resolved.rfind("embedded://", 0) == 0) {
            const auto bytes = EmbeddedAudioRegistry::findAsset(resolved);
            if (bytes.empty()) {
                meta.error = "Missing File";
                return meta;
            }
            meta.exists = true;
            meta.valid = true;
            meta.name = pathToUtf8(utf8ToPath(resolved).filename());
            meta.extension = lowerExt(meta.name);
            meta.sizeBytes = bytes.size();
            meta.sizeMb = static_cast<double>(bytes.size()) / (1024.0 * 1024.0);
            probeAudioHeaderBytes(bytes, meta);
            return meta;
        }

        std::error_code ec;
        const std::filesystem::path p = utf8ToPath(resolved);
        const auto st = std::filesystem::status(p, ec);
        if (ec || !std::filesystem::exists(st)) {
            if (ec == std::errc::permission_denied) {
                meta.unreadable = true;
                meta.error = "Access denied";
            } else {
                meta.error = "Missing File";
            }
            return meta;
        }
        if (!std::filesystem::is_regular_file(st)) {
            meta.unreadable = true;
            meta.error = "Unreadable file";
            return meta;
        }

        std::ifstream ifs(p, std::ios::binary);
        if (!ifs) {
            meta.unreadable = true;
            meta.error = "Unreadable file";
            return meta;
        }

        meta.exists = true;
        meta.valid = true;
        meta.name = pathToUtf8(p.filename());
        meta.extension = lowerExt(pathToUtf8(p.extension()));

        const auto fsize = std::filesystem::file_size(p, ec);
        if (!ec) {
            meta.sizeBytes = static_cast<uint64_t>(fsize);
            meta.sizeMb = static_cast<double>(fsize) / (1024.0 * 1024.0);
        }
        const auto ftime = std::filesystem::last_write_time(p, ec);
        if (!ec) {
            const auto sysTp = std::chrono::time_point_cast<std::chrono::seconds>(
                ftime - std::filesystem::file_time_type::clock::now() + std::chrono::system_clock::now());
            meta.modifiedEpochSec = static_cast<double>(sysTp.time_since_epoch().count());
        }

        if (!probeStreamHeaders(ifs, meta)) {
            // Fall back to cached decode only for compressed codecs (e.g. OGG/MP3) when header-only probe didn't match.
            if (meta.extension == ".flac" || meta.extension == ".ogg" || meta.extension == ".mp3") {
                std::string decErr;
                if (auto clip = AudioClipCache::loadOrGet(resolved, decErr); clip && clip->valid) {
                    meta.sampleRate = clip->sampleRate;
                    meta.channels = clip->numChannels;
                    meta.lengthSec = clip->durationSeconds();
                }
            }
        }
        return meta;
    }

private:
    static std::string lowerExt(std::string s)
    {
        for (auto& c : s)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    }

    static bool probeStreamHeaders(std::ifstream& ifs, AudioFileMetadata& out)
    {
        std::array<uint8_t, 12> sig{};
        ifs.read(reinterpret_cast<char*>(sig.data()), 12);
        if (ifs.gcount() < 12)
            return false;

        // RIFF / RF64 WAV streaming chunk walker (handles arbitrary metadata/bext/JUNK chunks without RAM decode).
        if ((std::memcmp(sig.data(), "RIFF", 4) == 0 || std::memcmp(sig.data(), "RF64", 4) == 0)
            && std::memcmp(sig.data() + 8, "WAVE", 4) == 0)
        {
            uint16_t ch = 0, bits = 0;
            uint32_t sr = 0;
            uint64_t ds64Data = 0, dataBytes = 0;
            bool hasFmt = false, hasData = false;
            for (int iter = 0; iter < 512 && ifs; ++iter) {
                uint8_t chdr[8]{};
                ifs.read(reinterpret_cast<char*>(chdr), 8);
                if (ifs.gcount() < 8)
                    break;
                const uint32_t csz = audio_decode_detail::rdU32LE(chdr + 4);
                const auto chunkBodyPos = ifs.tellg();
                if (std::memcmp(chdr, "ds64", 4) == 0 && csz >= 16) {
                    uint8_t ds[16]{};
                    ifs.read(reinterpret_cast<char*>(ds), 16);
                    if (ifs.gcount() == 16)
                        ds64Data = audio_decode_detail::rdU64LE(ds + 8);
                } else if (std::memcmp(chdr, "fmt ", 4) == 0 && csz >= 16) {
                    uint8_t fmt[16]{};
                    ifs.read(reinterpret_cast<char*>(fmt), 16);
                    if (ifs.gcount() == 16) {
                        ch = audio_decode_detail::rdU16LE(fmt + 2);
                        sr = audio_decode_detail::rdU32LE(fmt + 4);
                        bits = audio_decode_detail::rdU16LE(fmt + 14);
                        hasFmt = true;
                    }
                } else if (std::memcmp(chdr, "data", 4) == 0) {
                    dataBytes = (csz == 0xFFFFFFFFu && ds64Data > 0) ? ds64Data : static_cast<uint64_t>(csz);
                    hasData = true;
                    break;
                }
                if (chunkBodyPos == std::ifstream::pos_type(-1))
                    break;
                const std::streamoff skipTo = static_cast<std::streamoff>(chunkBodyPos)
                    + static_cast<std::streamoff>(static_cast<uint64_t>(csz) + (csz & 1u));
                ifs.seekg(skipTo, std::ios::beg);
            }
            if (hasFmt && hasData && ch > 0 && sr > 0 && bits >= 8) {
                const uint64_t frames = dataBytes / (static_cast<uint64_t>(ch) * (bits / 8u));
                out.channels = ch;
                out.sampleRate = sr;
                out.lengthSec = static_cast<double>(frames) / static_cast<double>(sr);
                return true;
            }
            return false;
        }

        // AIFF / AIFC FORM COMM streaming chunk walker (zero RAM decode).
        if (std::memcmp(sig.data(), "FORM", 4) == 0
            && (std::memcmp(sig.data() + 8, "AIFF", 4) == 0 || std::memcmp(sig.data() + 8, "AIFC", 4) == 0))
        {
            for (int iter = 0; iter < 512 && ifs; ++iter) {
                uint8_t chdr[8]{};
                ifs.read(reinterpret_cast<char*>(chdr), 8);
                if (ifs.gcount() < 8)
                    break;
                const uint32_t csz = audio_decode_detail::rdU32BE(chdr + 4);
                const auto chunkBodyPos = ifs.tellg();
                if (std::memcmp(chdr, "COMM", 4) == 0 && csz >= 18) {
                    uint8_t comm[18]{};
                    ifs.read(reinterpret_cast<char*>(comm), 18);
                    if (ifs.gcount() == 18) {
                        const uint16_t ch = audio_decode_detail::rdU16BE(comm);
                        const uint32_t frames = audio_decode_detail::rdU32BE(comm + 2);
                        const uint32_t sr = static_cast<uint32_t>(std::round(
                            std::max(1.0, audio_decode_detail::decodeIeee80BE(comm + 8))));
                        if (ch > 0 && sr > 0) {
                            out.channels = ch;
                            out.sampleRate = sr;
                            out.lengthSec = static_cast<double>(frames) / static_cast<double>(sr);
                            return true;
                        }
                    }
                    return false;
                }
                if (chunkBodyPos == std::ifstream::pos_type(-1))
                    break;
                const std::streamoff skipTo = static_cast<std::streamoff>(chunkBodyPos)
                    + static_cast<std::streamoff>(static_cast<uint64_t>(csz) + (csz & 1u));
                ifs.seekg(skipTo, std::ios::beg);
            }
            return false;
        }

        // Fallback to first 512 bytes for FLAC STREAMINFO
        ifs.clear();
        ifs.seekg(0, std::ios::beg);
        std::array<uint8_t, 512> hdr{};
        ifs.read(reinterpret_cast<char*>(hdr.data()), static_cast<std::streamsize>(hdr.size()));
        const auto got = static_cast<size_t>(std::max<std::streamsize>(0, ifs.gcount()));
        return probeAudioHeaderBytes(std::span<const uint8_t>(hdr.data(), got), out);
    }

    static bool probeAudioHeaderBytes(std::span<const uint8_t> hdr, AudioFileMetadata& out) noexcept
    {
        if (hdr.size() < 16)
            return false;
        // RIFF / RF64 WAV
        if ((std::memcmp(hdr.data(), "RIFF", 4) == 0 || std::memcmp(hdr.data(), "RF64", 4) == 0)
            && std::memcmp(hdr.data() + 8, "WAVE", 4) == 0) {
            uint16_t ch = 0, bits = 0;
            uint32_t sr = 0;
            uint64_t ds64Data = 0, dataBytes = 0;
            bool hasFmt = false, hasData = false;
            size_t pos = 12;
            while (pos + 8 <= hdr.size()) {
                const uint32_t csz = audio_decode_detail::rdU32LE(hdr.data() + pos + 4);
                const size_t body = pos + 8;
                if (std::memcmp(hdr.data() + pos, "ds64", 4) == 0 && body + 16 <= hdr.size()) {
                    ds64Data = audio_decode_detail::rdU64LE(hdr.data() + body + 8);
                } else if (std::memcmp(hdr.data() + pos, "fmt ", 4) == 0 && body + 16 <= hdr.size()) {
                    ch = audio_decode_detail::rdU16LE(hdr.data() + body + 2);
                    sr = audio_decode_detail::rdU32LE(hdr.data() + body + 4);
                    bits = audio_decode_detail::rdU16LE(hdr.data() + body + 14);
                    hasFmt = true;
                } else if (std::memcmp(hdr.data() + pos, "data", 4) == 0) {
                    dataBytes = (csz == 0xFFFFFFFFu && ds64Data > 0) ? ds64Data : static_cast<uint64_t>(csz);
                    hasData = true;
                    break;
                }
                const size_t step = 8u + static_cast<size_t>(csz) + (csz & 1u);
                if (step < 8u) break;
                pos += step;
            }
            if (hasFmt && hasData && ch > 0 && sr > 0 && bits >= 8) {
                const uint64_t frames = dataBytes / (static_cast<uint64_t>(ch) * (bits / 8u));
                out.channels = ch;
                out.sampleRate = sr;
                out.lengthSec = static_cast<double>(frames) / static_cast<double>(sr);
                return true;
            }
        }
        // FLAC fLaC + STREAMINFO (34 bytes starting at offset 8)
        if (hdr.size() >= 42 && std::memcmp(hdr.data(), "fLaC", 4) == 0) {
            const uint8_t* si = hdr.data() + 8;
            const uint32_t sr = (static_cast<uint32_t>(si[10]) << 12)
                              | (static_cast<uint32_t>(si[11]) << 4)
                              | (static_cast<uint32_t>(si[12] >> 4));
            const uint16_t ch = static_cast<uint16_t>(((si[12] >> 1) & 0x07u) + 1u);
            const uint64_t frames = (static_cast<uint64_t>(si[13] & 0x0Fu) << 32)
                                  | (static_cast<uint64_t>(si[14]) << 24)
                                  | (static_cast<uint64_t>(si[15]) << 16)
                                  | (static_cast<uint64_t>(si[16]) << 8)
                                  | static_cast<uint64_t>(si[17]);
            if (sr > 0 && ch > 0) {
                out.sampleRate = sr;
                out.channels = ch;
                out.lengthSec = static_cast<double>(frames) / static_cast<double>(sr);
                return true;
            }
        }
        return false;
    }
};

} // namespace plugit::core::dsp
