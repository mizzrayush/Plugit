#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <span>
#include <string>
#include <vector>

namespace plugit::core::dsp {

struct DecodedWavBuffer {
    bool valid = false;
    uint32_t sampleRate = 48000;
    uint16_t numChannels = 1;
    std::vector<float> left;
    std::vector<float> right;
};

// Pure C++20 RIFF/WAVE reader supporting 8-bit unsigned PCM, 16/24-bit signed PCM, and 32-bit IEEE float.
class WavLoader {
public:
    static uint16_t readU16(const uint8_t* p) noexcept
    {
        return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
    }

    static uint32_t readU32(const uint8_t* p) noexcept
    {
        return static_cast<uint32_t>(p[0])
             | (static_cast<uint32_t>(p[1]) << 8)
             | (static_cast<uint32_t>(p[2]) << 16)
             | (static_cast<uint32_t>(p[3]) << 24);
    }

    [[nodiscard]] static DecodedWavBuffer decodeFromMemory(std::span<const uint8_t> bytes)
    {
        DecodedWavBuffer out;
        if (bytes.size() < 44) return out;
        if (std::memcmp(bytes.data(), "RIFF", 4) != 0 || std::memcmp(bytes.data() + 8, "WAVE", 4) != 0)
            return out;

        uint16_t audioFormat = 0, channels = 0, bitsPerSample = 0;
        uint32_t sr = 48000;
        size_t dataOffset = 0, dataSize = 0;
        bool hasFmt = false, hasData = false;

        size_t pos = 12;
        while (pos + 8 <= bytes.size()) {
            const uint8_t* hdr = bytes.data() + pos;
            const uint32_t chunkSize = readU32(hdr + 4);
            const size_t bodyPos = pos + 8;
            if (bodyPos + chunkSize > bytes.size()) break;

            if (std::memcmp(hdr, "fmt ", 4) == 0 && chunkSize >= 16) {
                audioFormat = readU16(bytes.data() + bodyPos);
                channels = readU16(bytes.data() + bodyPos + 2);
                sr = readU32(bytes.data() + bodyPos + 4);
                bitsPerSample = readU16(bytes.data() + bodyPos + 14);
                hasFmt = true;
            } else if (std::memcmp(hdr, "data", 4) == 0) {
                dataOffset = bodyPos;
                dataSize = chunkSize;
                hasData = true;
            }
            pos = bodyPos + chunkSize + (chunkSize & 1u);
        }

        if (!hasFmt || !hasData || channels == 0 || (audioFormat != 1 && audioFormat != 3))
            return out;

        const size_t bytesPerSmp = std::max<size_t>(1, bitsPerSample / 8);
        const size_t frameStride = bytesPerSmp * channels;
        const size_t totalFrames = dataSize / frameStride;
        if (totalFrames == 0) return out;

        out.sampleRate = std::clamp(sr, 4000u, 384000u);
        out.numChannels = std::min<uint16_t>(channels, 2);
        out.left.resize(totalFrames);
        out.right.resize(totalFrames);

        auto decodeSample = [&](const uint8_t* ptr) -> float {
            if (audioFormat == 3 && bitsPerSample == 32) {
                float f = 0.0f;
                std::memcpy(&f, ptr, 4);
                return std::isfinite(f) ? f : 0.0f;
            }
            if (bitsPerSample == 16) {
                const int16_t v = static_cast<int16_t>(readU16(ptr));
                return static_cast<float>(v) / 32768.0f;
            }
            if (bitsPerSample == 24) {
                int32_t v = static_cast<int32_t>(ptr[0])
                          | (static_cast<int32_t>(ptr[1]) << 8)
                          | (static_cast<int32_t>(static_cast<int8_t>(ptr[2])) << 16);
                return static_cast<float>(v) / 8388608.0f;
            }
            if (bitsPerSample == 8) {
                return (static_cast<float>(ptr[0]) - 128.0f) / 128.0f;
            }
            return 0.0f;
        };

        for (size_t f = 0; f < totalFrames; ++f) {
            const uint8_t* base = bytes.data() + dataOffset + f * frameStride;
            const float l = decodeSample(base);
            const float r = (channels >= 2) ? decodeSample(base + bytesPerSmp) : l;
            out.left[f] = l;
            out.right[f] = r;
        }
        out.valid = true;
        return out;
    }

    [[nodiscard]] static DecodedWavBuffer loadFromFile(const std::string& path)
    {
        std::ifstream ifs(path, std::ios::binary);
        if (!ifs) return {};
        std::vector<uint8_t> data((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        return decodeFromMemory(data);
    }
};

} // namespace plugit::core::dsp
