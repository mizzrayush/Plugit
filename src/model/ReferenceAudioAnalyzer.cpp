#include "plugit/model/ReferenceAudioAnalyzer.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <sstream>
#include <vector>

namespace plugit::model {

namespace {

uint16_t readU16(const uint8_t* p) noexcept { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t readU32(const uint8_t* p) noexcept
{
    return static_cast<uint32_t>(p[0])
         | (static_cast<uint32_t>(p[1]) << 8)
         | (static_cast<uint32_t>(p[2]) << 16)
         | (static_cast<uint32_t>(p[3]) << 24);
}

} // namespace

AudioReferenceFeatures ReferenceAudioAnalyzer::analyzeStereoSamples(
    const float* left, const float* right, size_t numFrames, double sampleRateHz)
{
    AudioReferenceFeatures f;
    if (!left || numFrames == 0 || sampleRateHz < 8000.0)
        return f;

    f.durationSec = static_cast<double>(numFrames) / sampleRateHz;
    double sumSq = 0.0;
    double midSq = 0.0, sideSq = 0.0;
    float peak = 0.0f;
    size_t peakIdx = 0;
    size_t zeroCrossings = 0;
    float prevM = 0.0f;

    for (size_t i = 0; i < numFrames; ++i) {
        const float l = left[i];
        const float r = right ? right[i] : l;
        const float m = 0.5f * (l + r);
        const float s = 0.5f * (l - r);
        sumSq += m * m;
        midSq += m * m;
        sideSq += s * s;
        const float a = std::max(std::abs(l), std::abs(r));
        if (a > peak) { peak = a; peakIdx = i; }
        if (i > 0 && ((prevM >= 0.0f && m < 0.0f) || (prevM < 0.0f && m >= 0.0f)))
            ++zeroCrossings;
        prevM = m;
    }

    f.rms = static_cast<float>(std::sqrt(sumSq / static_cast<double>(numFrames)));
    f.peak = peak;
    f.crestFactor = (f.rms > 1.0e-6f) ? (f.peak / f.rms) : 1.0f;
    const double zcrHz = (static_cast<double>(zeroCrossings) * 0.5) / std::max(0.01, f.durationSec);
    f.brightnessNorm = static_cast<float>(std::clamp(zcrHz / 4000.0, 0.0, 1.0));
    f.attackTimeMs = static_cast<float>(std::min(2000.0, static_cast<double>(peakIdx) * 1000.0 / sampleRateHz));
    f.stereoWidth = static_cast<float>(std::clamp(std::sqrt(sideSq / (midSq + 1.0e-9)), 0.0, 1.0));

    std::ostringstream oss;
    oss << (f.brightnessNorm > 0.55f ? "bright " : (f.brightnessNorm < 0.22f ? "warm dark " : "balanced "))
        << (f.attackTimeMs < 25.0f ? "snappy pluck/percussive " : (f.attackTimeMs > 180.0f ? "slow swelling pad " : "medium attack "))
        << (f.stereoWidth > 0.35f ? "wide stereo " : "focused mono ")
        << (f.crestFactor > 4.5f ? "dynamic transient" : "compressed/sustained")
        << " (dur " << std::round(f.durationSec * 10.0) / 10.0 << "s, peak " << std::round(f.peak * 100.0f) / 100.0f << ")";
    f.descriptorSummary = oss.str();
    f.valid = true;
    return f;
}

AudioReferenceFeatures ReferenceAudioAnalyzer::analyzeWavFile(const std::filesystem::path& path)
{
    std::ifstream is(path, std::ios::binary);
    if (!is) return {};
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(is)), std::istreambuf_iterator<char>());
    if (bytes.size() < 44) return {};
    if (std::string(reinterpret_cast<const char*>(bytes.data()), 4) != "RIFF"
        || std::string(reinterpret_cast<const char*>(bytes.data() + 8), 4) != "WAVE")
        return {};

    uint16_t audioFmt = 0, channels = 0, bits = 0;
    uint32_t sampleRate = 48000;
    size_t dataOff = 0, dataLen = 0;

    size_t pos = 12;
    while (pos + 8 <= bytes.size()) {
        const std::string id(reinterpret_cast<const char*>(bytes.data() + pos), 4);
        const uint32_t sz = readU32(bytes.data() + pos + 4);
        pos += 8;
        if (pos + sz > bytes.size()) break;
        if (id == "fmt " && sz >= 16) {
            audioFmt = readU16(bytes.data() + pos);
            channels = readU16(bytes.data() + pos + 2);
            sampleRate = readU32(bytes.data() + pos + 4);
            bits = readU16(bytes.data() + pos + 14);
        } else if (id == "data") {
            dataOff = pos;
            dataLen = sz;
            break;
        }
        pos += sz + (sz & 1u);
    }

    if (channels == 0 || dataLen == 0 || (audioFmt != 1 && audioFmt != 3))
        return {};
    if (audioFmt == 3 && bits != 32)
        return {};
    if (audioFmt == 1 && bits != 8 && bits != 16 && bits != 24)
        return {};
    const size_t bytesPerSample = std::max<size_t>(1, bits / 8);
    const size_t frameBytes = bytesPerSample * channels;
    const size_t frames = std::min<size_t>(dataLen / frameBytes, static_cast<size_t>(sampleRate) * 10);

    std::vector<float> left(frames, 0.0f), right(frames, 0.0f);
    for (size_t i = 0; i < frames; ++i) {
        auto decode = [&](size_t ch) -> float {
            const uint8_t* p = bytes.data() + dataOff + i * frameBytes + ch * bytesPerSample;
            if (audioFmt == 3 && bits == 32) {
                float v = 0.0f;
                std::memcpy(&v, p, 4);
                return std::isfinite(v) ? v : 0.0f;
            }
            if (bits == 8) {
                return (static_cast<float>(p[0]) - 128.0f) / 128.0f;
            }
            if (bits == 16) {
                const int16_t s = static_cast<int16_t>(readU16(p));
                return static_cast<float>(s) / 32768.0f;
            }
            if (bits == 24) {
                int32_t s = static_cast<int32_t>(p[0])
                    | (static_cast<int32_t>(p[1]) << 8)
                    | (static_cast<int32_t>(p[2]) << 16);
                if (s & 0x00800000)
                    s |= static_cast<int32_t>(0xFF000000);
                return static_cast<float>(s) / 8388608.0f;
            }
            return 0.0f;
        };
        left[i] = decode(0);
        right[i] = (channels >= 2) ? decode(1) : left[i];
    }
    return analyzeStereoSamples(left.data(), right.data(), frames, static_cast<double>(sampleRate));
}

} // namespace plugit::model
