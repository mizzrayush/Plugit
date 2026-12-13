#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace plugit::nodes {

// Phase 7 Section C (tasks 7.49 - 7.78): dependency-free RIFF/WAVE writer.
//
// The node layer is pure C++20 by architecture (AGENTS.md section 3), so the
// recorder cannot include JUCE's `WavAudioFormat`. This writer emits the same
// canonical RIFF/WAVE layout for PCM 16, PCM 24 and IEEE-float 32, appends
// interleaved frames on the writer thread only, and patches the sizes on
// close. Above 4 GB of sample data it upgrades the header to RF64 so a long
// take stays readable (7.74).
class WavStreamWriter {
public:
    enum class Format : uint8_t { Pcm16 = 0, Pcm24 = 1, Float32 = 2 };

    // 12 (RIFF/RF64+WAVE) + 36 (JUNK/ds64) + 24 (fmt ) + 8 (data) = 80 bytes.
    static constexpr size_t kReservedHeaderBytes = 80;

    struct HeaderPlan {
        bool rf64 = false;
        uint32_t riffSizeField = 0;   // 0xFFFFFFFF when RF64
        uint16_t audioFormat = 1;     // 1 = PCM, 3 = IEEE float
        uint16_t bitsPerSample = 16;
    };

    // Pure helper so the RF64 decision is unit-testable without a 4 GB file.
    [[nodiscard]] static HeaderPlan planHeader(uint64_t dataBytes, Format format) noexcept
    {
        HeaderPlan plan;
        plan.audioFormat = (format == Format::Float32) ? 3 : 1;
        plan.bitsPerSample = (format == Format::Float32) ? 32
                           : (format == Format::Pcm24 ? 24 : 16);
        constexpr uint64_t kRiffLimit = 0xFFFFFFFFull - 36ull;
        if (dataBytes > kRiffLimit) {
            plan.rf64 = true;
            plan.riffSizeField = 0xFFFFFFFFu;
        } else {
            plan.riffSizeField = static_cast<uint32_t>(dataBytes + 36u);
        }
        return plan;
    }

    // Builds an 80-byte spec-compliant RIFF+JUNK or RF64+ds64 header (7.84).
    [[nodiscard]] static std::array<uint8_t, kReservedHeaderBytes> buildHeaderBytes(
        uint64_t dataBytes, double sampleRate, int channels, Format format) noexcept
    {
        std::array<uint8_t, kReservedHeaderBytes> h{};
        auto put16 = [&h](size_t at, uint16_t v) noexcept {
            h[at] = static_cast<uint8_t>(v & 0xFF);
            h[at + 1] = static_cast<uint8_t>((v >> 8) & 0xFF);
        };
        auto put32 = [&h](size_t at, uint32_t v) noexcept {
            h[at] = static_cast<uint8_t>(v & 0xFF);
            h[at + 1] = static_cast<uint8_t>((v >> 8) & 0xFF);
            h[at + 2] = static_cast<uint8_t>((v >> 16) & 0xFF);
            h[at + 3] = static_cast<uint8_t>((v >> 24) & 0xFF);
        };
        auto put64 = [&h](size_t at, uint64_t v) noexcept {
            for (size_t i = 0; i < 8; ++i)
                h[at + i] = static_cast<uint8_t>((v >> (i * 8)) & 0xFF);
        };

        const uint16_t ch = static_cast<uint16_t>(std::max(1, channels));
        const uint16_t audioFmt = (format == Format::Float32) ? 3 : 1;
        const uint16_t bits = (format == Format::Float32) ? 32 : (format == Format::Pcm24 ? 24 : 16);
        const uint16_t blockAlign = static_cast<uint16_t>(ch * (bits / 8));
        const uint32_t sr = static_cast<uint32_t>(std::max(1.0, sampleRate));
        const uint32_t byteRate = sr * static_cast<uint32_t>(blockAlign);

        constexpr uint64_t kHeaderAfterRiffTag = kReservedHeaderBytes - 8; // 72 bytes
        const bool isRf64 = (dataBytes > (0xFFFFFFFFull - kHeaderAfterRiffTag));

        std::memcpy(h.data(), isRf64 ? "RF64" : "RIFF", 4);
        put32(4, isRf64 ? 0xFFFFFFFFu : static_cast<uint32_t>(dataBytes + kHeaderAfterRiffTag));
        std::memcpy(h.data() + 8, "WAVE", 4);

        if (isRf64) {
            std::memcpy(h.data() + 12, "ds64", 4);
            put32(16, 28);
            put64(20, dataBytes + kHeaderAfterRiffTag); // riffSize64
            put64(28, dataBytes);                       // dataSize64
            put64(36, blockAlign > 0 ? (dataBytes / blockAlign) : 0ull); // sampleCount64
            put32(44, 0u);                              // tableLength
        } else {
            std::memcpy(h.data() + 12, "JUNK", 4);
            put32(16, 28);
        }

        std::memcpy(h.data() + 48, "fmt ", 4);
        put32(52, 16);
        put16(56, audioFmt);
        put16(58, ch);
        put32(60, sr);
        put32(64, byteRate);
        put16(68, blockAlign);
        put16(70, bits);

        std::memcpy(h.data() + 72, "data", 4);
        put32(76, isRf64 ? 0xFFFFFFFFu : static_cast<uint32_t>(dataBytes));
        return h;
    }

    ~WavStreamWriter() { close(); }

    bool open(const std::filesystem::path& path, double sampleRate, int channels, Format format,
              std::string* errOut = nullptr)
    {
        close();
        path_ = path;
        sampleRate_ = sampleRate;
        channels_ = channels;
        format_ = format;
        bytesWritten_ = 0;
        failed_ = false;
        error_.clear();

        std::error_code ec;
        if (path.has_parent_path())
            std::filesystem::create_directories(path.parent_path(), ec);
        if (ec) {
            failed_ = true;
            error_ = "Cannot create recording folder: " + ec.message();
            if (errOut) *errOut = error_;
            return false;
        }

        file_.open(path, std::ios::binary | std::ios::trunc);
        if (!file_) {
            failed_ = true;
            error_ = "Cannot open recording file: " + path.string();
            if (errOut) *errOut = error_;
            return false;
        }
        // Reserve 80 bytes (RIFF + JUNK placeholder so finalizeHeader can upgrade
        // cleanly in-place to RF64 + ds64 above 4 GB without moving audio data).
        headerSize_ = kReservedHeaderBytes;
        std::array<uint8_t, kReservedHeaderBytes> header{};
        header.fill(0);
        file_.write(reinterpret_cast<const char*>(header.data()), static_cast<std::streamsize>(header.size()));
        if (!file_.good()) {
            failed_ = true;
            error_ = "Write error on recording header.";
            if (errOut) *errOut = error_;
            return false;
        }
        return true;
    }

    // Writer thread only. Continues an existing canonical WAV without
    // truncating it. Refuses a file whose fmt chunk does not match (7.61).
    bool openAppend(const std::filesystem::path& path, double sampleRate, int channels, Format format,
                    std::string* errOut = nullptr)
    {
        close();
        std::ifstream probe(path, std::ios::binary);
        if (!probe)
            return open(path, sampleRate, channels, format, errOut);

        std::array<uint8_t, 512> prefix{};
        probe.read(reinterpret_cast<char*>(prefix.data()), static_cast<std::streamsize>(prefix.size()));
        const size_t avail = static_cast<size_t>(probe.gcount());
        if (avail < 44
            || std::memcmp(prefix.data(), "RIFF", 4) != 0
            || std::memcmp(prefix.data() + 8, "WAVE", 4) != 0) {
            failed_ = true;
            error_ = "Existing take is not a canonical WAV.";
            if (errOut) *errOut = error_;
            return false;
        }
        auto rd16 = [&prefix](size_t at) {
            return static_cast<uint16_t>(prefix[at]) | static_cast<uint16_t>(prefix[at + 1] << 8);
        };
        auto rd32 = [&prefix](size_t at) {
            return static_cast<uint32_t>(prefix[at]) | (static_cast<uint32_t>(prefix[at + 1]) << 8)
                | (static_cast<uint32_t>(prefix[at + 2]) << 16) | (static_cast<uint32_t>(prefix[at + 3]) << 24);
        };

        const auto plan = planHeader(0, format);
        bool fmtValid = false;
        size_t dataHeaderOffset = 0;
        uint32_t dataBytes = 0;
        size_t pos = 12;
        while (pos + 8 <= avail) {
            const uint32_t chunkSize = rd32(pos + 4);
            if (std::memcmp(prefix.data() + pos, "fmt ", 4) == 0 && pos + 24 <= avail) {
                fmtValid = (rd16(pos + 10) == static_cast<uint16_t>(channels)
                            && rd16(pos + 8) == plan.audioFormat
                            && rd16(pos + 22) == plan.bitsPerSample
                            && rd32(pos + 12) == static_cast<uint32_t>(sampleRate));
            } else if (std::memcmp(prefix.data() + pos, "data", 4) == 0) {
                dataHeaderOffset = pos + 8;
                dataBytes = chunkSize;
                break;
            }
            const size_t step = 8u + static_cast<size_t>(chunkSize) + (chunkSize & 1u);
            if (step < 8u || pos + step > avail)
                break;
            pos += step;
        }

        if (!fmtValid || dataHeaderOffset == 0) {
            failed_ = true;
            error_ = "Existing take format does not match the current recorder settings.";
            if (errOut) *errOut = error_;
            return false;
        }
        std::error_code ec;
        const auto size = std::filesystem::file_size(path, ec);
        if (ec || size < static_cast<uint64_t>(dataHeaderOffset) + dataBytes) {
            failed_ = true;
            error_ = "Existing take is shorter than its header claims.";
            if (errOut) *errOut = error_;
            return false;
        }

        path_ = path;
        sampleRate_ = sampleRate;
        channels_ = channels;
        format_ = format;
        headerSize_ = dataHeaderOffset;
        bytesWritten_ = dataBytes;
        failed_ = false;
        error_.clear();
        file_.open(path, std::ios::binary | std::ios::in | std::ios::out);
        if (!file_) {
            failed_ = true;
            error_ = "Cannot reopen recording file: " + path.string();
            if (errOut) *errOut = error_;
            return false;
        }
        file_.seekp(static_cast<std::streamoff>(headerSize_ + dataBytes), std::ios::beg);
        return true;
    }

    // Writer thread only. `frames` is interleaved: channels samples per frame.
    bool appendInterleaved(const float* frames, size_t frameCount)
    {
        if (!file_.is_open() || failed_ || frames == nullptr || frameCount == 0)
            return !failed_;

        scratch_.clear();
        const size_t bytesPerSample = (format_ == Format::Pcm16) ? 2 : (format_ == Format::Pcm24 ? 3 : 4);
        scratch_.resize(frameCount * static_cast<size_t>(channels_) * bytesPerSample);

        uint32_t ditherState = ditherState_;
        size_t out = 0;
        const size_t sampleCount = frameCount * static_cast<size_t>(channels_);
        for (size_t i = 0; i < sampleCount; ++i) {
            const float x = frames[i];
            const float finiteX = std::isfinite(x) ? x : 0.0f;
            const float clamped = (finiteX > 1.0f) ? 1.0f : (finiteX < -1.0f ? -1.0f : finiteX);
            if (format_ == Format::Pcm16) {
                // TPDF dither (2 LSB peak) only for 16-bit (7.55).
                ditherState = ditherState * 1664525u + 1013904223u;
                const float d1 = static_cast<float>((ditherState >> 8) & 0xFFFFu) / 65535.0f - 0.5f;
                ditherState = ditherState * 1664525u + 1013904223u;
                const float d2 = static_cast<float>((ditherState >> 8) & 0xFFFFu) / 65535.0f - 0.5f;
                const float scaled = clamped * 32767.0f + (d1 + d2) * 0.5f;
                const int32_t v = static_cast<int32_t>(scaled >= 0.0f ? scaled + 0.5f : scaled - 0.5f);
                const int16_t s = static_cast<int16_t>(std::clamp(v, -32768, 32767));
                scratch_[out++] = static_cast<uint8_t>(s & 0xFF);
                scratch_[out++] = static_cast<uint8_t>((s >> 8) & 0xFF);
            } else if (format_ == Format::Pcm24) {
                int32_t v = static_cast<int32_t>(clamped * 8388607.0f);
                v = std::clamp(v, -8388608, 8388607);
                scratch_[out++] = static_cast<uint8_t>(v & 0xFF);
                scratch_[out++] = static_cast<uint8_t>((v >> 8) & 0xFF);
                scratch_[out++] = static_cast<uint8_t>((v >> 16) & 0xFF);
            } else {
                // Float32 preserves full >0 dBFS headroom (7.84).
                uint32_t bits = 0;
                static_assert(sizeof(float) == 4, "float must be 32 bit");
                std::memcpy(&bits, &finiteX, sizeof(bits));
                scratch_[out++] = static_cast<uint8_t>(bits & 0xFF);
                scratch_[out++] = static_cast<uint8_t>((bits >> 8) & 0xFF);
                scratch_[out++] = static_cast<uint8_t>((bits >> 16) & 0xFF);
                scratch_[out++] = static_cast<uint8_t>((bits >> 24) & 0xFF);
            }
        }
        ditherState_ = ditherState;

        file_.write(reinterpret_cast<const char*>(scratch_.data()), static_cast<std::streamsize>(scratch_.size()));
        if (!file_.good()) {
            failed_ = true;
            error_ = "Disk full or short write while recording.";
            return false;
        }
        bytesWritten_ += scratch_.size();
        return true;
    }

    // Writer thread only. Patches the sizes and closes the file.
    bool close()
    {
        if (!file_.is_open())
            return !failed_;
        finalizeHeader();
        file_.close();
        return !failed_;
    }

    void abortTake() { close(); }

    [[nodiscard]] bool ok() const noexcept { return !failed_; }
    [[nodiscard]] bool isOpen() const noexcept { return file_.is_open(); }
    [[nodiscard]] const std::string& error() const noexcept { return error_; }
    [[nodiscard]] uint64_t bytesWritten() const noexcept { return bytesWritten_; }
    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

private:
    void finalizeHeader()
    {
        file_.seekp(0, std::ios::beg);
        if (headerSize_ == kReservedHeaderBytes) {
            const auto h = buildHeaderBytes(bytesWritten_, sampleRate_, channels_, format_);
            file_.write(reinterpret_cast<const char*>(h.data()), static_cast<std::streamsize>(h.size()));
            file_.flush();
            return;
        }

        // Legacy 44-byte file opened via openAppend().
        const auto plan = planHeader(bytesWritten_, format_);
        const uint16_t blockAlign = static_cast<uint16_t>(channels_ * (plan.bitsPerSample / 8));
        const uint32_t byteRate = static_cast<uint32_t>(sampleRate_ * static_cast<double>(blockAlign));

        std::array<uint8_t, 44> h{};
        auto put32 = [&h](size_t at, uint32_t v) {
            h[at] = static_cast<uint8_t>(v & 0xFF);
            h[at + 1] = static_cast<uint8_t>((v >> 8) & 0xFF);
            h[at + 2] = static_cast<uint8_t>((v >> 16) & 0xFF);
            h[at + 3] = static_cast<uint8_t>((v >> 24) & 0xFF);
        };
        auto put16 = [&h](size_t at, uint16_t v) {
            h[at] = static_cast<uint8_t>(v & 0xFF);
            h[at + 1] = static_cast<uint8_t>((v >> 8) & 0xFF);
        };

        std::memcpy(h.data(), "RIFF", 4);
        put32(4, plan.riffSizeField);
        std::memcpy(h.data() + 8, "WAVEfmt ", 8);
        put32(16, 16);
        put16(20, plan.audioFormat);
        put16(22, static_cast<uint16_t>(channels_));
        put32(24, static_cast<uint32_t>(sampleRate_));
        put32(28, byteRate);
        put16(32, blockAlign);
        put16(34, plan.bitsPerSample);
        std::memcpy(h.data() + 36, "data", 4);
        put32(40, static_cast<uint32_t>(bytesWritten_));

        file_.write(reinterpret_cast<const char*>(h.data()), static_cast<std::streamsize>(h.size()));
        file_.flush();
    }

    std::ofstream file_;
    std::filesystem::path path_;
    std::vector<uint8_t> scratch_;
    size_t headerSize_ = kReservedHeaderBytes;
    uint64_t bytesWritten_ = 0;
    double sampleRate_ = 48000.0;
    int channels_ = 2;
    Format format_ = Format::Pcm24;
    uint32_t ditherState_ = 0x12345678u;
    bool failed_ = false;
    std::string error_;
};

} // namespace plugit::nodes
