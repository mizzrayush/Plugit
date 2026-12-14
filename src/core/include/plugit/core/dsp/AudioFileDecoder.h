#pragma once
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace plugit::core::dsp {

// Convert UTF-8 std::string_view <-> std::filesystem::path portably (crucial on MSVC Windows).
[[nodiscard]] inline std::filesystem::path utf8ToPath(std::string_view utf8)
{
    if (utf8.empty())
        return {};
    std::u8string u8;
    u8.resize(utf8.size());
    std::memcpy(u8.data(), utf8.data(), utf8.size());
    return std::filesystem::path(std::move(u8));
}

[[nodiscard]] inline std::string pathToUtf8(const std::filesystem::path& p)
{
    const auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

// Phase 7 Section D (7.89, 7.96, 7.98): immutable decoded audio buffer shared
// across AudioPlayerNode instances and PolyContainer voices without duplication.
struct DecodedAudioClip {
    uint32_t sampleRate = 48000;
    uint16_t numChannels = 2;
    std::vector<float> left;
    std::vector<float> right;
    std::array<float, 128> waveformThumb{};
    std::string sourcePath;
    bool valid = false;

    [[nodiscard]] size_t numFrames() const noexcept
    {
        return std::min(left.size(), right.size());
    }

    [[nodiscard]] double durationSeconds() const noexcept
    {
        return (sampleRate > 0 && numFrames() > 0)
            ? static_cast<double>(numFrames()) / static_cast<double>(sampleRate)
            : 0.0;
    }

    void buildWaveformThumb() noexcept
    {
        waveformThumb.fill(0.0f);
        const size_t n = numFrames();
        if (n == 0)
            return;
        for (size_t bin = 0; bin < waveformThumb.size(); ++bin) {
            const size_t b0 = (bin * n) / waveformThumb.size();
            const size_t b1 = std::max(b0 + 1, ((bin + 1) * n) / waveformThumb.size());
            float peak = 0.0f;
            float signedAtPeak = 0.0f;
            const size_t step = std::max<size_t>(1, (b1 - b0) / 64);
            for (size_t i = b0; i < b1 && i < n; i += step) {
                const float mono = 0.5f * (left[i] + right[i]);
                const float a = std::isfinite(mono) ? std::abs(mono) : 0.0f;
                if (a > peak) {
                    peak = a;
                    signedAtPeak = (mono >= 0.0f) ? a : -a;
                }
            }
            waveformThumb[bin] = signedAtPeak;
        }
    }
};

// Static/embedded binary asset registry populated at startup by exported plugins
// (ManifestCodegen -> EmbeddedPatchData.cpp -> ExportedPluginEntry.cpp).
class EmbeddedAudioRegistry {
public:
    static void registerAsset(std::string uri, std::span<const uint8_t> bytes)
    {
        std::lock_guard<std::mutex> lock(mutex());
        assets()[std::move(uri)] = bytes;
    }

    static void unregisterAsset(const std::string& uri)
    {
        std::lock_guard<std::mutex> lock(mutex());
        assets().erase(uri);
    }

    [[nodiscard]] static std::span<const uint8_t> findAsset(const std::string& uri)
    {
        std::lock_guard<std::mutex> lock(mutex());
        const auto it = assets().find(uri);
        return (it != assets().end()) ? it->second : std::span<const uint8_t>{};
    }

private:
    static std::mutex& mutex()
    {
        static std::mutex m;
        return m;
    }

    static std::unordered_map<std::string, std::span<const uint8_t>>& assets()
    {
        static std::unordered_map<std::string, std::span<const uint8_t>> map;
        return map;
    }
};

namespace audio_decode_detail {

inline uint16_t rdU16LE(const uint8_t* p) noexcept
{
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t rdU32LE(const uint8_t* p) noexcept
{
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8)
        | (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

inline uint64_t rdU64LE(const uint8_t* p) noexcept
{
    uint64_t v = 0;
    for (size_t i = 0; i < 8; ++i)
        v |= static_cast<uint64_t>(p[i]) << (i * 8);
    return v;
}

inline uint16_t rdU16BE(const uint8_t* p) noexcept
{
    return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}

inline uint32_t rdU32BE(const uint8_t* p) noexcept
{
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16)
        | (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}

inline double decodeIeee80BE(const uint8_t* p) noexcept
{
    const int sign = (p[0] & 0x80) ? -1 : 1;
    const int expon = ((p[0] & 0x7F) << 8) | p[1];
    uint32_t hi = rdU32BE(p + 2);
    uint32_t lo = rdU32BE(p + 6);
    if (expon == 0 && hi == 0 && lo == 0)
        return 0.0;
    if (expon == 0x7FFF)
        return 48000.0;
    const int e = expon - 16383;
    const double frac = std::ldexp(static_cast<double>(hi), e - 31)
                      + std::ldexp(static_cast<double>(lo), e - 63);
    return sign * frac;
}

inline bool decodeWavBytes(std::span<const uint8_t> bytes, DecodedAudioClip& out, std::string& errOut)
{
    if (bytes.size() < 44) {
        errOut = "Unsupported or truncated WAV header.";
        return false;
    }
    const bool isRiff = std::memcmp(bytes.data(), "RIFF", 4) == 0;
    const bool isRf64 = std::memcmp(bytes.data(), "RF64", 4) == 0;
    if ((!isRiff && !isRf64) || std::memcmp(bytes.data() + 8, "WAVE", 4) != 0) {
        errOut = "Unsupported audio container.";
        return false;
    }

    uint16_t audioFmt = 0, channels = 0, bits = 0;
    uint32_t sr = 0;
    uint64_t ds64DataSize = 0;
    size_t dataOffset = 0;
    uint64_t dataBytes = 0;
    bool hasFmt = false, hasData = false;

    size_t pos = 12;
    while (pos + 8 <= bytes.size()) {
        const uint8_t* hdr = bytes.data() + pos;
        const uint32_t chunkSize = rdU32LE(hdr + 4);
        const size_t body = pos + 8;
        if (std::memcmp(hdr, "ds64", 4) == 0 && chunkSize >= 24 && body + 24 <= bytes.size()) {
            ds64DataSize = rdU64LE(bytes.data() + body + 8);
        } else if (std::memcmp(hdr, "fmt ", 4) == 0 && chunkSize >= 16 && body + 16 <= bytes.size()) {
            audioFmt = rdU16LE(bytes.data() + body);
            channels = rdU16LE(bytes.data() + body + 2);
            sr = rdU32LE(bytes.data() + body + 4);
            bits = rdU16LE(bytes.data() + body + 14);
            if (audioFmt == 0xFFFEu && chunkSize >= 40 && body + 26 <= bytes.size())
                audioFmt = rdU16LE(bytes.data() + body + 24);
            hasFmt = true;
        } else if (std::memcmp(hdr, "data", 4) == 0) {
            dataOffset = body;
            dataBytes = (isRf64 && chunkSize == 0xFFFFFFFFu && ds64DataSize > 0)
                ? ds64DataSize
                : static_cast<uint64_t>(chunkSize);
            dataBytes = std::min<uint64_t>(dataBytes, bytes.size() - body);
            hasData = true;
            break;
        }
        const size_t step = 8u + static_cast<size_t>(chunkSize) + (chunkSize & 1u);
        if (step < 8u || pos + step > bytes.size())
            break;
        pos += step;
    }

    if (!hasFmt || !hasData || channels == 0 || (audioFmt != 1 && audioFmt != 3) || sr == 0) {
        errOut = "Unsupported WAV encoding.";
        return false;
    }
    if (bits != 8 && bits != 16 && bits != 24 && bits != 32 && bits != 64) {
        errOut = "Unsupported WAV bit depth.";
        return false;
    }

    const size_t bytesPerSmp = bits / 8u;
    const size_t stride = bytesPerSmp * channels;
    const size_t totalFrames = static_cast<size_t>(dataBytes / stride);
    if (totalFrames == 0) {
        errOut = "WAV contains zero audio frames.";
        return false;
    }

    out.sampleRate = std::clamp(sr, 4000u, 384000u);
    out.numChannels = std::min<uint16_t>(channels, 2);
    out.left.resize(totalFrames);
    out.right.resize(totalFrames);

    auto readSample = [&](const uint8_t* ptr) noexcept -> float {
        if (audioFmt == 3 && bits == 32) {
            float f = 0.0f;
            std::memcpy(&f, ptr, 4);
            return std::isfinite(f) ? f : 0.0f;
        }
        if (audioFmt == 3 && bits == 64) {
            double d = 0.0;
            std::memcpy(&d, ptr, 8);
            return std::isfinite(d) ? static_cast<float>(d) : 0.0f;
        }
        if (bits == 16)
            return static_cast<float>(static_cast<int16_t>(rdU16LE(ptr))) / 32768.0f;
        if (bits == 24) {
            const int32_t v = static_cast<int32_t>(ptr[0]) | (static_cast<int32_t>(ptr[1]) << 8)
                            | (static_cast<int32_t>(static_cast<int8_t>(ptr[2])) << 16);
            return static_cast<float>(v) / 8388608.0f;
        }
        if (bits == 32)
            return static_cast<float>(static_cast<double>(static_cast<int32_t>(rdU32LE(ptr))) / 2147483648.0);
        return (static_cast<float>(ptr[0]) - 128.0f) / 128.0f;
    };

    for (size_t f = 0; f < totalFrames; ++f) {
        const uint8_t* base = bytes.data() + dataOffset + f * stride;
        const float l = readSample(base);
        const float r = (channels >= 2) ? readSample(base + bytesPerSmp) : l;
        out.left[f] = l;
        out.right[f] = r;
    }
    out.valid = true;
    out.buildWaveformThumb();
    return true;
}

inline bool decodeAiffBytes(std::span<const uint8_t> bytes, DecodedAudioClip& out, std::string& errOut)
{
    if (bytes.size() < 46 || std::memcmp(bytes.data(), "FORM", 4) != 0)
        return false;
    const bool isAiff = std::memcmp(bytes.data() + 8, "AIFF", 4) == 0;
    const bool isAifc = std::memcmp(bytes.data() + 8, "AIFC", 4) == 0;
    if (!isAiff && !isAifc)
        return false;

    uint16_t channels = 0, bits = 0;
    uint32_t frameCount = 0, sr = 0;
    bool littleEndian = false, isFloat = false;
    size_t ssndOffset = 0, ssndBytes = 0;
    bool hasComm = false, hasSsnd = false;

    size_t pos = 12;
    while (pos + 8 <= bytes.size()) {
        const uint8_t* hdr = bytes.data() + pos;
        const uint32_t chunkSize = rdU32BE(hdr + 4);
        const size_t body = pos + 8;
        if (std::memcmp(hdr, "COMM", 4) == 0 && chunkSize >= 18 && body + 18 <= bytes.size()) {
            channels = rdU16BE(bytes.data() + body);
            frameCount = rdU32BE(bytes.data() + body + 2);
            bits = rdU16BE(bytes.data() + body + 6);
            sr = static_cast<uint32_t>(std::round(std::max(1.0, decodeIeee80BE(bytes.data() + body + 8))));
            if (isAifc && chunkSize >= 22 && body + 22 <= bytes.size()) {
                const uint8_t* comp = bytes.data() + body + 18;
                if (std::memcmp(comp, "NONE", 4) == 0) {
                    littleEndian = false;
                } else if (std::memcmp(comp, "sowt", 4) == 0) {
                    littleEndian = true;
                } else if (std::memcmp(comp, "fl32", 4) == 0 || std::memcmp(comp, "FL32", 4) == 0) {
                    isFloat = true;
                } else {
                    errOut = "Unsupported compressed AIFC codec.";
                    return false;
                }
            }
            hasComm = true;
        } else if (std::memcmp(hdr, "SSND", 4) == 0 && chunkSize >= 8 && body + 8 <= bytes.size()) {
            const uint32_t offsetField = rdU32BE(bytes.data() + body);
            ssndOffset = body + 8u + offsetField;
            if (ssndOffset <= bytes.size()) {
                ssndBytes = std::min<size_t>(chunkSize - 8u - offsetField, bytes.size() - ssndOffset);
                hasSsnd = true;
            }
        }
        const size_t step = 8u + static_cast<size_t>(chunkSize) + (chunkSize & 1u);
        if (step < 8u || pos + step > bytes.size())
            break;
        pos += step;
    }

    if (!hasComm || !hasSsnd || channels == 0 || sr == 0 || (bits != 8 && bits != 16 && bits != 24 && bits != 32)) {
        errOut = "Invalid or unsupported AIFF stream.";
        return false;
    }

    const size_t bytesPerSmp = bits / 8u;
    const size_t stride = bytesPerSmp * channels;
    const size_t totalFrames = std::min<size_t>(frameCount, ssndBytes / stride);
    if (totalFrames == 0) {
        errOut = "AIFF contains zero audio frames.";
        return false;
    }

    out.sampleRate = std::clamp(sr, 4000u, 384000u);
    out.numChannels = std::min<uint16_t>(channels, 2);
    out.left.resize(totalFrames);
    out.right.resize(totalFrames);

    auto readSample = [&](const uint8_t* p) noexcept -> float {
        if (isFloat && bits == 32) {
            uint32_t u = littleEndian ? rdU32LE(p) : rdU32BE(p);
            float f = 0.0f;
            std::memcpy(&f, &u, 4);
            return std::isfinite(f) ? f : 0.0f;
        }
        if (bits == 16) {
            const int16_t v = static_cast<int16_t>(littleEndian ? rdU16LE(p) : rdU16BE(p));
            return static_cast<float>(v) / 32768.0f;
        }
        if (bits == 24) {
            const int32_t v = littleEndian
                ? (static_cast<int32_t>(p[0]) | (static_cast<int32_t>(p[1]) << 8)
                   | (static_cast<int32_t>(static_cast<int8_t>(p[2])) << 16))
                : ((static_cast<int32_t>(static_cast<int8_t>(p[0])) << 16)
                   | (static_cast<int32_t>(p[1]) << 8) | static_cast<int32_t>(p[2]));
            return static_cast<float>(v) / 8388608.0f;
        }
        if (bits == 32) {
            const int32_t v = static_cast<int32_t>(littleEndian ? rdU32LE(p) : rdU32BE(p));
            return static_cast<float>(static_cast<double>(v) / 2147483648.0);
        }
        return static_cast<float>(static_cast<int8_t>(p[0])) / 128.0f;
    };

    for (size_t f = 0; f < totalFrames; ++f) {
        const uint8_t* base = bytes.data() + ssndOffset + f * stride;
        const float l = readSample(base);
        const float r = (channels >= 2) ? readSample(base + bytesPerSmp) : l;
        out.left[f] = l;
        out.right[f] = r;
    }
    out.valid = true;
    out.buildWaveformThumb();
    return true;
}

} // namespace audio_decode_detail

class AudioClipCodecRegistry {
public:
    using FileDecodeFn = bool(*)(const std::string& path, DecodedAudioClip& out, std::string& errOut);
    using MemoryDecodeFn = bool(*)(std::span<const uint8_t> bytes, const std::string& hintName,
                                   DecodedAudioClip& out, std::string& errOut);

    static void setExternalDecoder(FileDecodeFn fileFn, MemoryDecodeFn memFn) noexcept
    {
        std::lock_guard<std::mutex> lock(mutex());
        externalFileFn() = fileFn;
        externalMemFn() = memFn;
    }

    static bool decodeFromMemory(std::span<const uint8_t> bytes, const std::string& hintName,
                                 DecodedAudioClip& out, std::string& errOut)
    {
        out = DecodedAudioClip{};
        out.sourcePath = hintName;

        MemoryDecodeFn memFn = nullptr;
        {
            std::lock_guard<std::mutex> lock(mutex());
            memFn = externalMemFn();
        }
        if (memFn != nullptr && memFn(bytes, hintName, out, errOut) && out.valid) {
            out.sourcePath = hintName;
            if (out.waveformThumb == std::array<float, 128>{})
                out.buildWaveformThumb();
            return true;
        }
        if (audio_decode_detail::decodeWavBytes(bytes, out, errOut))
            return true;
        if (audio_decode_detail::decodeAiffBytes(bytes, out, errOut))
            return true;
        if (errOut.empty())
            errOut = "Unsupported or unreadable audio format: " + hintName;
        return false;
    }

    static bool decodeFromFile(const std::string& path, DecodedAudioClip& out, std::string& errOut)
    {
        out = DecodedAudioClip{};
        out.sourcePath = path;

        if (path.rfind("embedded://", 0) == 0) {
            const auto span = EmbeddedAudioRegistry::findAsset(path);
            if (span.empty()) {
                errOut = "Missing embedded audio asset: " + path;
                return false;
            }
            return decodeFromMemory(span, path, out, errOut);
        }

        FileDecodeFn fileFn = nullptr;
        {
            std::lock_guard<std::mutex> lock(mutex());
            fileFn = externalFileFn();
        }
        if (fileFn != nullptr && fileFn(path, out, errOut) && out.valid) {
            out.sourcePath = path;
            out.buildWaveformThumb();
            return true;
        }

        std::ifstream ifs(utf8ToPath(path), std::ios::binary);
        if (!ifs) {
            errOut = "Missing File";
            return false;
        }
        std::vector<uint8_t> data((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        return decodeFromMemory(data, path, out, errOut);
    }

private:
    static std::mutex& mutex()
    {
        static std::mutex m;
        return m;
    }
    static FileDecodeFn& externalFileFn()
    {
        static FileDecodeFn fn = nullptr;
        return fn;
    }
    static MemoryDecodeFn& externalMemFn()
    {
        static MemoryDecodeFn fn = nullptr;
        return fn;
    }
};

// Shared immutable clip cache so polyphonic voices or multiple players reading
// the same source file share one buffer in RAM (7.98). Coalesces concurrent loads.
class AudioClipCache {
public:
    static std::shared_ptr<const DecodedAudioClip> loadOrGet(const std::string& path, std::string& errOut)
    {
        std::string key = path;
        if (path.rfind("embedded://", 0) != 0) {
            std::error_code ec;
            const auto wp = utf8ToPath(path);
            const auto canon = std::filesystem::weakly_canonical(wp, ec);
            if (!ec) {
                const auto u8 = canon.generic_u8string();
                key.assign(reinterpret_cast<const char*>(u8.data()), u8.size());
            }
            const auto sz = std::filesystem::file_size(wp, ec);
            const auto mt = std::filesystem::last_write_time(wp, ec);
            if (!ec) {
                key += "#" + std::to_string(sz) + "#"
                     + std::to_string(mt.time_since_epoch().count());
            }
        }

        std::shared_ptr<InFlightLoad> leader;
        std::shared_ptr<InFlightLoad> follower;
        {
            std::lock_guard<std::mutex> lock(mutex());
            if (const auto it = cache().find(key); it != cache().end()) {
                if (auto existing = it->second.lock())
                    return existing;
            }
            if (const auto fit = inFlight().find(key); fit != inFlight().end()) {
                follower = fit->second;
            } else {
                leader = std::make_shared<InFlightLoad>();
                inFlight()[key] = leader;
            }
        }

        if (follower) {
            std::unique_lock<std::mutex> waitLock(follower->mtx);
            follower->cv.wait(waitLock, [&follower]() { return follower->done; });
            if (!follower->clip && !follower->err.empty())
                errOut = follower->err;
            return follower->clip;
        }

        std::shared_ptr<const DecodedAudioClip> shared;
        std::string localErr;
        try {
            auto decoded = std::make_shared<DecodedAudioClip>();
            if (AudioClipCodecRegistry::decodeFromFile(path, *decoded, localErr) && decoded->valid)
                shared = decoded;
        } catch (...) {
            shared.reset();
            if (localErr.empty())
                localErr = "Audio decode failed.";
        }

        {
            std::lock_guard<std::mutex> lock(mutex());
            if (shared) {
                if (cache().size() > 256) {
                    for (auto it = cache().begin(); it != cache().end();) {
                        if (it->second.expired()) it = cache().erase(it);
                        else ++it;
                    }
                }
                cache()[key] = shared;
            }
            inFlight().erase(key);
        }

        {
            std::lock_guard<std::mutex> doneLock(leader->mtx);
            leader->clip = shared;
            leader->err = localErr;
            leader->done = true;
        }
        leader->cv.notify_all();

        if (!shared && !localErr.empty())
            errOut = std::move(localErr);
        return shared;
    }

private:
    struct InFlightLoad {
        std::mutex mtx;
        std::condition_variable cv;
        bool done = false;
        std::shared_ptr<const DecodedAudioClip> clip;
        std::string err;
    };

    static std::mutex& mutex()
    {
        static std::mutex m;
        return m;
    }
    static std::unordered_map<std::string, std::weak_ptr<const DecodedAudioClip>>& cache()
    {
        static std::unordered_map<std::string, std::weak_ptr<const DecodedAudioClip>> map;
        return map;
    }
    static std::unordered_map<std::string, std::shared_ptr<InFlightLoad>>& inFlight()
    {
        static std::unordered_map<std::string, std::shared_ptr<InFlightLoad>> map;
        return map;
    }
};

} // namespace plugit::core::dsp
