// Phase 7 Section C (tasks 7.49 - 7.78): util.recorder.
// Every take is read back from disk: RIFF header, sample rate, channel count,
// bit depth, frame count and non-silent content after a known signal.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "AllocGuard.h"
#include "plugit/nodes/CoreNodes.h"
#include "plugit/nodes/RecorderNode.h"
#include "plugit/nodes/SelectiveNodes.h"
#include <array>
#include <cmath>
#include <cstring>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>
#include <string>
#include <vector>

using namespace plugit::core;
using namespace plugit::nodes;

namespace {

struct WavInfo {
    bool ok = false;
    uint16_t audioFormat = 0;
    uint16_t channels = 0;
    uint32_t sampleRate = 0;
    uint16_t bits = 0;
    uint32_t dataBytes = 0;
    uint64_t frames = 0;
    std::vector<std::vector<float>> channelSamples; // deinterleaved, decoded

    [[nodiscard]] float peak(size_t ch = 0) const
    {
        float p = 0.0f;
        for (float v : channelSamples[ch])
            p = std::max(p, std::abs(v));
        return p;
    }
};

uint32_t rd32(const std::vector<uint8_t>& b, size_t at)
{
    return static_cast<uint32_t>(b[at]) | (static_cast<uint32_t>(b[at + 1]) << 8)
        | (static_cast<uint32_t>(b[at + 2]) << 16) | (static_cast<uint32_t>(b[at + 3]) << 24);
}
uint16_t rd16(const std::vector<uint8_t>& b, size_t at)
{
    return static_cast<uint16_t>(b[at]) | static_cast<uint16_t>(b[at + 1] << 8);
}

WavInfo readWav(const std::filesystem::path& path)
{
    WavInfo info;
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return info;
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.size() < 44)
        return info;
    if (std::memcmp(bytes.data(), "RIFF", 4) != 0 || std::memcmp(bytes.data() + 8, "WAVE", 4) != 0)
        return info;

    size_t pos = 12;
    while (pos + 8 <= bytes.size()) {
        char id[5]{};
        std::memcpy(id, bytes.data() + pos, 4);
        const uint32_t size = rd32(bytes, pos + 4);
        if (std::strcmp(id, "fmt ") == 0 && pos + 24 <= bytes.size()) {
            info.audioFormat = rd16(bytes, pos + 8);
            info.channels = rd16(bytes, pos + 10);
            info.sampleRate = rd32(bytes, pos + 12);
            info.bits = rd16(bytes, pos + 22);
        } else if (std::strcmp(id, "data") == 0) {
            info.dataBytes = std::min<uint32_t>(size, static_cast<uint32_t>(bytes.size() - pos - 8));
            const size_t frameBytes = static_cast<size_t>(info.channels) * (info.bits / 8u);
            if (frameBytes != 0)
                info.frames = info.dataBytes / frameBytes;
            info.channelSamples.assign(info.channels, {});
            for (size_t f = 0; f < info.frames; ++f) {
                for (size_t c = 0; c < info.channels; ++c) {
                    const size_t at = pos + 8 + f * frameBytes + c * (info.bits / 8u);
                    float v = 0.0f;
                    if (info.bits == 16) {
                        const int16_t s = static_cast<int16_t>(rd16(bytes, at));
                        v = static_cast<float>(s) / 32768.0f;
                    } else if (info.bits == 24) {
                        int32_t s = static_cast<int32_t>(bytes[at])
                            | (static_cast<int32_t>(bytes[at + 1]) << 8)
                            | (static_cast<int32_t>(bytes[at + 2]) << 16);
                        if (s & 0x800000)
                            s |= ~0xFFFFFF;
                        v = static_cast<float>(s) / 8388608.0f;
                    } else if (info.bits == 32) {
                        uint32_t u = rd32(bytes, at);
                        std::memcpy(&v, &u, sizeof(v));
                    }
                    info.channelSamples[c].push_back(v);
                }
            }
            info.ok = true;
            return info;
        }
        pos += 8 + size + (size & 1u);
    }
    return info;
}

// ---------------------------------------------------------------------------
// Harness: 12 inputs, 4 outputs of 64 samples, driven block by block.
// ---------------------------------------------------------------------------
struct Harness {
    RecorderNode node;
    std::array<std::array<float, kSubBlockSize>, 12> inStorage{};
    std::array<std::array<float, kSubBlockSize>, 4> outStorage{};
    std::array<PortView, 12> inputs{};
    std::array<PortView, 4> outputs{};
    ProcessContext ctx{};

    Harness()
    {
        for (size_t i = 0; i < inputs.size(); ++i)
            inputs[i] = PortView{Sig(i), std::span<float>(inStorage[i])};
        for (size_t i = 0; i < outputs.size(); ++i)
            outputs[i] = PortView{SignalType::CV, std::span<float>(outStorage[i])};
        ctx.sampleRate = 48000.0;
        ctx.numSamples = kSubBlockSize;
    }

    static SignalType Sig(size_t i) { return i < 8 ? SignalType::Audio : SignalType::CV; }

    void setGates(bool arm, bool record, bool stop = false, float punch = 0.0f)
    {
        for (size_t i = 8; i < 12; ++i)
            std::fill(inStorage[i].begin(), inStorage[i].end(), 0.0f);
        std::fill(inStorage[8].begin(), inStorage[8].end(), arm ? 1.0f : 0.0f);
        std::fill(inStorage[9].begin(), inStorage[9].end(), record ? 1.0f : 0.0f);
        std::fill(inStorage[10].begin(), inStorage[10].end(), stop ? 1.0f : 0.0f);
        std::fill(inStorage[11].begin(), inStorage[11].end(), punch);
    }

    // Feeds one sub-block of a 1 kHz sine at -6 dBFS on every channel.
    void renderSine(float phaseStart, size_t frames, bool punchFirstNOnly = false, size_t punchN = 0)
    {
        for (size_t c = 0; c < 8; ++c) {
            for (size_t i = 0; i < frames; ++i) {
                const double phase = 2.0 * 3.141592653589793 * 1000.0
                    * (static_cast<double>(phaseStart + i) / 48000.0);
                inStorage[c][i] = 0.5f * static_cast<float>(std::sin(phase));
            }
        }
        if (punchFirstNOnly) {
            for (size_t i = 0; i < frames; ++i)
                inStorage[11][i] = (i < punchN) ? 1.0f : 0.0f;
        }
        ctx.numSamples = frames;
        node.processSubBlock(ctx, std::span<const PortView>(inputs),
                             std::span<PortView>(outputs));
    }
};

std::filesystem::path waitForPath(RecorderNode& node, int timeoutMs = 2000)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        auto path = node.lastFilePath();
        if (!path.empty())
            return path;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return node.lastFilePath();
}

std::filesystem::path freshDir(const std::string& name)
{
    const auto dir = std::filesystem::temp_directory_path() / ("plugit_p7_" + name);
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    return dir;
}

} // namespace

// --------------------------------------------------------------------------- 7.49 / 7.50 / 7.51

TEST_CASE("Phase 7: util.recorder registers with its port and parameter contract (7.49, 7.50, 7.51)",
          "[phase7][recorder]")
{
    NodeRegistry reg;
    registerAllBuiltinNodes(reg);
    REQUIRE(reg.contains("util.recorder"));
    const auto* meta = reg.find("util.recorder");
    REQUIRE(meta != nullptr);
    REQUIRE(meta->displayName == "Recorder");
    REQUIRE(meta->category == "Utility");
    REQUIRE(meta->ports.size() == 17);
    REQUIRE(std::string(meta->ports[0].name) == "In 1");
    REQUIRE(std::string(meta->ports[7].name) == "In 8");
    REQUIRE(std::string(meta->ports[8].name) == "Arm");
    REQUIRE(std::string(meta->ports[12].name) == "Recording");
    REQUIRE(std::string(meta->ports[16].name) == "File");

    REQUIRE(meta->parameters.size() == 6);
    REQUIRE(std::string(meta->parameters[0].choiceLabels) == "16|24|32f");
    REQUIRE(meta->parameters[1].minValue == 1.0f);
    REQUIRE(meta->parameters[1].maxValue == 8.0f);
    REQUIRE(meta->parameters[1].defaultValue == 2.0f);
    REQUIRE(std::string(meta->parameters[4].choiceLabels) == "Append|Overwrite");

    const auto instance = reg.create("util.recorder");
    REQUIRE(instance != nullptr);
    REQUIRE(std::string(instance->getTypeId()) == "util.recorder");
}

// --------------------------------------------------------------------------- 7.54 / 7.55 / 7.56 / 7.57

TEST_CASE("Phase 7: recorder writes a readable 24-bit stereo 1 kHz take with correct length and peak (7.54, 7.55, 7.56, 7.57)",
          "[phase7][recorder]")
{
    const auto dir = freshDir("stereo24");
    Harness h;
    h.node.prepare(48000.0, kSubBlockSize);
    h.node.setDestination(dir, "tone");
    h.node.setParameter(0, 1.0f); // 24-bit
    h.node.setParameter(1, 2.0f); // stereo
    h.setGates(true, true);

    size_t phase = 0;
    constexpr size_t kBlocks = 48000 / kSubBlockSize; // 1 second
    for (size_t b = 0; b < kBlocks; ++b) {
        h.renderSine(static_cast<float>(phase), kSubBlockSize);
        phase += kSubBlockSize;
    }
    h.setGates(true, true, true);
    h.renderSine(static_cast<float>(phase), kSubBlockSize, false);
    REQUIRE(h.node.waitForIdle(4000));
    REQUIRE_FALSE(h.node.isRecording());

    const auto path = h.node.lastFilePath();
    REQUIRE_FALSE(path.empty());
    const auto info = readWav(path);
    REQUIRE(info.ok);
    REQUIRE(info.audioFormat == 1);
    REQUIRE(info.channels == 2);
    REQUIRE(info.sampleRate == 48000);
    REQUIRE(info.bits == 24);
    REQUIRE(info.frames >= 48000 - 2 * kSubBlockSize);
    REQUIRE(info.frames <= 48000 + 2 * kSubBlockSize);
    REQUIRE(info.peak(0) > 0.45f);
    REQUIRE(info.peak(0) < 0.55f);
    REQUIRE(info.peak(1) > 0.45f);

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

TEST_CASE("Phase 7: 8-channel 32-float take keeps every channel separate (7.56)",
          "[phase7][recorder]")
{
    const auto dir = freshDir("ch8");
    Harness h;
    h.node.prepare(48000.0, kSubBlockSize);
    h.node.setDestination(dir, "multichannel");
    h.node.setParameter(0, 2.0f); // 32f
    h.node.setParameter(1, 8.0f);
    h.setGates(true, true);

    // Each input pin carries its own DC value: 0.1, 0.2 ... 0.8.
    for (size_t c = 0; c < 8; ++c)
        std::fill(h.inStorage[c].begin(), h.inStorage[c].end(), 0.1f * static_cast<float>(c + 1));
    for (size_t b = 0; b < 8; ++b) {
        h.ctx.numSamples = kSubBlockSize;
        h.node.processSubBlock(h.ctx, std::span<const PortView>(h.inputs),
                               std::span<PortView>(h.outputs));
    }
    h.setGates(true, true, true);
    h.ctx.numSamples = kSubBlockSize;
    h.node.processSubBlock(h.ctx, std::span<const PortView>(h.inputs), std::span<PortView>(h.outputs));
    REQUIRE(h.node.waitForIdle(4000));

    const auto info = readWav(h.node.lastFilePath());
    REQUIRE(info.ok);
    REQUIRE(info.bits == 32);
    REQUIRE(info.audioFormat == 3);
    REQUIRE(info.channels == 8);
    REQUIRE(info.frames > 0);
    for (size_t c = 0; c < 8; ++c)
        REQUIRE(info.channelSamples[c][0] == Catch::Approx(0.1f * static_cast<float>(c + 1)).margin(1.0e-5));

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

// --------------------------------------------------------------------------- 7.60

TEST_CASE("Phase 7: a 1000-sample punch window produces exactly 1000 frames (7.60)",
          "[phase7][recorder]")
{
    const auto dir = freshDir("punch");
    Harness h;
    h.node.prepare(48000.0, kSubBlockSize);
    h.node.setDestination(dir, "punch");
    h.node.setParameter(0, 2.0f); // 32f keeps the frame count exact
    h.node.setParameter(1, 1.0f);
    h.node.setParameter(2, 1.0f); // punch gate on
    h.setGates(true, true, false);

    size_t written = 0;
    while (written < 1000) {
        const size_t n = std::min<size_t>(kSubBlockSize, 1000 - written);
        h.renderSine(static_cast<float>(written), n, true, n);
        written += n;
    }
    // Punch low again, then stop.
    h.setGates(true, true, false, 0.0f);
    h.renderSine(1000.0f, kSubBlockSize, false);
    h.setGates(true, true, true, 0.0f);
    h.renderSine(1064.0f, kSubBlockSize, false);
    REQUIRE(h.node.waitForIdle(4000));

    const auto info = readWav(h.node.lastFilePath());
    REQUIRE(info.ok);
    REQUIRE(info.frames == 1000);
    REQUIRE(info.channels == 1);

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

// --------------------------------------------------------------------------- 7.59 / 7.62 / 7.69

TEST_CASE("Phase 7: a short write ends the take cleanly and keeps a readable partial file (7.59)",
          "[phase7][recorder]")
{
    const auto dir = freshDir("shortwrite");
    Harness h;
    h.node.prepare(48000.0, kSubBlockSize);
    h.node.setDestination(dir, "diskfull");
    h.node.setParameter(0, 1.0f);
    h.node.setParameter(1, 2.0f);
    h.node.setTestByteLimit(4096);
    h.setGates(true, true);

    for (size_t b = 0; b < 100; ++b)
        h.renderSine(static_cast<float>(b * kSubBlockSize), kSubBlockSize);
    REQUIRE(h.node.waitForIdle(4000));

    REQUIRE(h.node.hasWriteError());
    REQUIRE_FALSE(h.node.isRecording());
    const auto info = readWav(h.node.lastFilePath());
    REQUIRE(info.ok);
    REQUIRE(info.frames > 0);
    REQUIRE(info.frames < 48000);

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

TEST_CASE("Phase 7: the duration guard auto-stops and finalizes the take (7.62)",
          "[phase7][recorder]")
{
    const auto dir = freshDir("autostop");
    Harness h;
    h.node.prepare(48000.0, kSubBlockSize);
    h.node.setDestination(dir, "auto");
    h.node.setParameter(0, 2.0f);
    h.node.setParameter(1, 1.0f);
    h.node.setMaxDurationSecondsForTest(0.05);
    h.setGates(true, true);

    for (size_t b = 0; b < 200; ++b)
        h.renderSine(static_cast<float>(b * kSubBlockSize), kSubBlockSize);
    REQUIRE(h.node.waitForIdle(4000));
    REQUIRE_FALSE(h.node.isRecording());

    const auto info = readWav(h.node.lastFilePath());
    REQUIRE(info.ok);
    REQUIRE(info.frames >= 2400);          // 0.05 s at 48 kHz
    REQUIRE(info.frames < 48000 / 2);      // stopped long before 1 s

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

TEST_CASE("Phase 7: an unusable destination folder falls back instead of failing (7.69)",
          "[phase7][recorder]")
{
    const auto dir = freshDir("fallback");
    // A regular file cannot be used as a directory.
    const auto blocked = dir / "not_a_folder";
    { std::ofstream out(blocked); out << "x"; }

    Harness h;
    h.node.prepare(48000.0, kSubBlockSize);
    h.node.setDestination(blocked, "fallback");
    h.node.setParameter(0, 0.0f);
    h.node.setParameter(1, 1.0f);
    h.setGates(true, true);
    h.renderSine(0.0f, kSubBlockSize);
    h.setGates(true, true, true);
    h.renderSine(64.0f, kSubBlockSize);
    REQUIRE(h.node.waitForIdle(4000));

    const auto path = h.node.lastFilePath();
    REQUIRE_FALSE(path.empty());
    REQUIRE(path.parent_path() != blocked);
    const auto info = readWav(path);
    REQUIRE(info.ok);
    REQUIRE(info.frames > 0);

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

// --------------------------------------------------------------------------- 7.65 / 7.66 / 7.70

TEST_CASE("Phase 7: the recorder audio path allocates nothing in every state (7.65)",
          "[phase7][recorder]")
{
    Harness h;
    h.node.prepare(48000.0, kSubBlockSize);
    h.node.setDestination(std::filesystem::temp_directory_path() / "plugit_p7_alloc", "alloc");
    h.node.setParameter(1, 2.0f);

    auto run = [&](bool arm, bool record, bool stop, float punch) {
        h.setGates(arm, record, stop, punch);
        plugit::testing::ScopedNoAllocs guard;
        h.renderSine(0.0f, kSubBlockSize);
        REQUIRE(guard.count() == 0);
    };
    run(false, false, false, 0.0f); // idle
    run(true, false, false, 0.0f);  // armed
    run(true, true, false, 0.0f);   // recording
    run(true, false, false, 0.0f);  // stop edge
    h.setGates(true, true, false);
    h.renderSine(0.0f, kSubBlockSize);
    h.node.waitForIdle(4000);

    std::error_code ec;
    std::filesystem::remove_all(std::filesystem::temp_directory_path() / "plugit_p7_alloc", ec);
}

TEST_CASE("Phase 7: two recorder nodes write two distinct files (7.70)",
          "[phase7][recorder]")
{
    const auto dir = freshDir("multi");
    Harness a, b;
    a.node.prepare(48000.0, kSubBlockSize);
    b.node.prepare(48000.0, kSubBlockSize);
    a.node.setDestination(dir, "alpha");
    b.node.setDestination(dir, "beta");
    a.node.setParameter(1, 1.0f);
    b.node.setParameter(1, 1.0f);
    a.setGates(true, true);
    b.setGates(true, true);
    for (int i = 0; i < 32; ++i) {
        a.renderSine(static_cast<float>(i * 64), kSubBlockSize);
        b.renderSine(static_cast<float>(i * 64) + 100.0f, kSubBlockSize);
    }
    a.setGates(true, true, true);
    b.setGates(true, true, true);
    a.renderSine(0.0f, kSubBlockSize);
    b.renderSine(0.0f, kSubBlockSize);
    REQUIRE(a.node.waitForIdle(4000));
    REQUIRE(b.node.waitForIdle(4000));

    REQUIRE(a.node.lastFilePath() != b.node.lastFilePath());
    const auto ia = readWav(a.node.lastFilePath());
    const auto ib = readWav(b.node.lastFilePath());
    REQUIRE(ia.ok);
    REQUIRE(ib.ok);
    REQUIRE(ia.frames > 0);
    REQUIRE(ib.frames > 0);

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

TEST_CASE("Phase 7: a sample-rate change finalizes the old take and writes the new rate (7.57)",
          "[phase7][recorder]")
{
    const auto dir = freshDir("rates");
    Harness h;
    h.node.prepare(48000.0, kSubBlockSize);
    h.node.setDestination(dir, "rate");
    h.node.setParameter(1, 1.0f);
    h.setGates(true, true);
    for (int i = 0; i < 8; ++i)
        h.renderSine(static_cast<float>(i * 64), kSubBlockSize);
    const auto firstPath = waitForPath(h.node);

    // prepare() stops the running take and starts a new worker with 96 kHz.
    h.node.prepare(96000.0, kSubBlockSize);
    REQUIRE_FALSE(h.node.isRecording());
    h.ctx.sampleRate = 96000.0;
    h.setGates(true, false);
    h.renderSine(0.0f, kSubBlockSize);
    h.setGates(true, true);
    for (int i = 0; i < 8; ++i)
        h.renderSine(static_cast<float>(i * 64), kSubBlockSize);
    h.setGates(true, true, true);
    h.renderSine(0.0f, kSubBlockSize);
    REQUIRE(h.node.waitForIdle(4000));

    const auto secondPath = h.node.lastFilePath();
    REQUIRE_FALSE(firstPath.empty());
    REQUIRE(secondPath != firstPath);
    const auto first = readWav(firstPath);
    const auto second = readWav(secondPath);
    REQUIRE(first.ok);
    REQUIRE(second.ok);
    REQUIRE(first.sampleRate == 48000);
    REQUIRE(second.sampleRate == 96000);

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

// --------------------------------------------------------------------------- 7.74

TEST_CASE("Phase 7: the WAV writer switches to RF64 above 4 GB and stays canonical below it (7.74)",
          "[phase7][recorder]")
{
    const auto small = WavStreamWriter::planHeader(1024u * 1024u, WavStreamWriter::Format::Pcm24);
    REQUIRE_FALSE(small.rf64);
    REQUIRE(small.riffSizeField == 1024u * 1024u + 36u);
    REQUIRE(small.bitsPerSample == 24);

    const auto big = WavStreamWriter::planHeader(5ull * 1024ull * 1024ull * 1024ull,
                                                 WavStreamWriter::Format::Float32);
    REQUIRE(big.rf64);
    REQUIRE(big.riffSizeField == 0xFFFFFFFFu);
    REQUIRE(big.audioFormat == 3);
    REQUIRE(big.bitsPerSample == 32);
}

// --------------------------------------------------------------------------- 7.64

TEST_CASE("Phase 7: Follow Transport starts and stops the take with the playhead (7.64)",
          "[phase7][recorder]")
{
    const auto dir = freshDir("transport");
    Harness h;
    h.node.prepare(48000.0, kSubBlockSize);
    h.node.setDestination(dir, "transport");
    h.node.setParameter(1, 1.0f);
    h.node.setParameter(3, 1.0f); // follow transport
    h.setGates(false, false);

    h.ctx.isPlaying = false;
    h.renderSine(0.0f, kSubBlockSize);
    REQUIRE_FALSE(h.node.isRecording());

    h.ctx.isPlaying = true;
    h.renderSine(0.0f, kSubBlockSize);
    REQUIRE(h.node.isRecording());

    for (int i = 0; i < 16; ++i)
        h.renderSine(static_cast<float>(i * 64), kSubBlockSize);
    h.ctx.isPlaying = false;
    h.renderSine(0.0f, kSubBlockSize);
    REQUIRE(h.node.waitForIdle(4000));
    REQUIRE_FALSE(h.node.isRecording());

    const auto info = readWav(h.node.lastFilePath());
    REQUIRE(info.ok);
    REQUIRE(info.frames > 0);

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

// --------------------------------------------------------------------------- 7.55 / 7.58 / 7.63 / 7.66 / 7.73

namespace {

double toneSnrDb(const std::vector<float>& x, double sampleRate, double freq)
{
    const double n = static_cast<double>(x.size());
    double mean = 0.0;
    for (float v : x)
        mean += v;
    mean /= n;
    double ys = 0.0, yc = 0.0, ss = 0.0, cc = 0.0, sc = 0.0;
    for (size_t i = 0; i < x.size(); ++i) {
        const double w = 2.0 * 3.141592653589793 * freq * static_cast<double>(i) / sampleRate;
        const double s = std::sin(w), c = std::cos(w);
        const double y = static_cast<double>(x[i]) - mean;
        ys += y * s; yc += y * c;
        ss += s * s; cc += c * c; sc += s * c;
    }
    const double det = ss * cc - sc * sc;
    if (std::abs(det) < 1.0e-12)
        return 0.0;
    const double a = (ys * cc - yc * sc) / det;
    const double b = (yc * ss - ys * sc) / det;
    double noise = 0.0;
    for (size_t i = 0; i < x.size(); ++i) {
        const double w = 2.0 * 3.141592653589793 * freq * static_cast<double>(i) / sampleRate;
        const double fit = mean + a * std::sin(w) + b * std::cos(w);
        const double e = static_cast<double>(x[i]) - fit;
        noise += e * e;
    }
    const double signal = std::sqrt((a * a + b * b) * 0.5);
    const double noiseRms = std::sqrt(noise / n);
    if (noiseRms <= 0.0)
        return 200.0;
    return 20.0 * std::log10(signal / noiseRms);
}

} // namespace

TEST_CASE("Phase 7: 16, 24 and 32f takes clear their SNR gates (7.55)",
          "[phase7][recorder]")
{
    const auto dir = freshDir("snr");
    const double gates[] = { 80.0, 100.0, 115.0 };
    for (int depth = 0; depth < 3; ++depth) {
        Harness h;
        h.node.prepare(48000.0, kSubBlockSize);
        h.node.setDestination(dir, "snr");
        h.node.setParameter(0, static_cast<float>(depth));
        h.node.setParameter(1, 1.0f);
        h.setGates(true, true);
        for (int b = 0; b < 375; ++b) // 0.5 s
            h.renderSine(static_cast<float>(b * 64), kSubBlockSize);
        h.setGates(true, true, true);
        h.renderSine(0.0f, kSubBlockSize);
        REQUIRE(h.node.waitForIdle(4000));

        const auto info = readWav(h.node.lastFilePath());
        REQUIRE(info.ok);
        REQUIRE(info.channels == 1);
        REQUIRE(info.frames > 20000);
        const double snr = toneSnrDb(info.channelSamples[0], info.sampleRate, 1000.0);
        INFO("depth index " << depth << " SNR " << snr << " dB");
        REQUIRE(snr >= gates[depth]);
    }

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

TEST_CASE("Phase 7: generated take names are portable on Windows (7.58)",
          "[phase7][recorder]")
{
    const auto dir = freshDir("names");
    Harness h;
    h.node.prepare(48000.0, kSubBlockSize);
    h.node.setDestination(dir, "bad:name*");
    h.node.setParameter(1, 1.0f);

    for (int take = 0; take < 2; ++take) {
        h.setGates(true, true);
        for (int b = 0; b < 4; ++b)
            h.renderSine(static_cast<float>(b * 64), kSubBlockSize);
        h.setGates(true, true, true);
        h.renderSine(0.0f, kSubBlockSize);
        REQUIRE(h.node.waitForIdle(4000));
        REQUIRE(readWav(h.node.lastFilePath()).ok);
    }

    // The illegal characters are replaced in the generated take name.
    REQUIRE(h.node.lastFilePath().filename().string().find("bad_name_") == 0);
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

TEST_CASE("Phase 7: telemetry pins report recording, elapsed and remaining (7.63)",
          "[phase7][recorder]")
{
    const auto dir = freshDir("telemetry");
    Harness h;
    h.node.prepare(48000.0, kSubBlockSize);
    h.node.setDestination(dir, "tele");
    h.node.setParameter(1, 1.0f);
    h.setGates(true, true);

    float lastElapsed = -1.0f;
    for (int b = 0; b < 10; ++b) {
        h.renderSine(static_cast<float>(b * 64), kSubBlockSize);
        REQUIRE(h.outputs[0].audioOrCv[0] == 1.0f);
        const float elapsed = h.outputs[1].audioOrCv[0];
        REQUIRE(elapsed >= lastElapsed);
        lastElapsed = elapsed;
        REQUIRE(h.outputs[2].audioOrCv[0] > 0.0f);
    }
    REQUIRE(lastElapsed > 0.0f);

    h.setGates(true, true, true);
    h.renderSine(0.0f, kSubBlockSize);
    REQUIRE(h.node.waitForIdle(4000));

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

TEST_CASE("Phase 7: a second prepareToPlay finalizes the first take and starts clean (7.66)",
          "[phase7][recorder]")
{
    const auto dir = freshDir("reprepare");
    Harness h;
    h.node.prepare(48000.0, kSubBlockSize);
    h.node.setDestination(dir, "re");
    h.node.setParameter(1, 1.0f);
    h.setGates(true, true);
    for (int b = 0; b < 4; ++b)
        h.renderSine(static_cast<float>(b * 64), kSubBlockSize);
    h.node.prepare(48000.0, kSubBlockSize);
    REQUIRE_FALSE(h.node.isRecording());
    const auto first = waitForPath(h.node);
    REQUIRE_FALSE(first.empty());
    REQUIRE(readWav(first).ok);

    h.setGates(true, false);
    h.renderSine(0.0f, kSubBlockSize);
    h.setGates(true, true);
    for (int b = 0; b < 4; ++b)
        h.renderSine(static_cast<float>(b * 64), kSubBlockSize);
    h.setGates(true, true, true);
    h.renderSine(0.0f, kSubBlockSize);
    REQUIRE(h.node.waitForIdle(4000));
    const auto second = waitForPath(h.node);
    REQUIRE(second == first); // default Append keeps the session take file
    REQUIRE(readWav(second).ok);

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

TEST_CASE("Phase 7: destroying a recorder mid-take leaves a finalised file (7.73)",
          "[phase7][recorder]")
{
    const auto dir = freshDir("destroy");
    std::filesystem::path path;
    {
        Harness h;
        h.node.prepare(48000.0, kSubBlockSize);
        h.node.setDestination(dir, "destroy");
        h.node.setParameter(1, 1.0f);
        h.setGates(true, true);
        for (int b = 0; b < 16; ++b)
            h.renderSine(static_cast<float>(b * 64), kSubBlockSize);
        path = waitForPath(h.node);
        REQUIRE(h.node.isRecording());
        REQUIRE_FALSE(path.empty());
        // h and node are destroyed here; h.node's destructor joins the writer.
    }

    const auto info = readWav(path);
    REQUIRE(info.ok);
    REQUIRE(info.frames > 0);

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

// --------------------------------------------------------------------------- 7.61

TEST_CASE("Phase 7: Append extends the take file and Overwrite replaces it (7.61)",
          "[phase7][recorder]")
{
    const auto dir = freshDir("loopmode");
    Harness h;
    h.node.prepare(48000.0, kSubBlockSize);
    h.node.setDestination(dir, "loop");
    h.node.setParameter(0, 2.0f); // float32 for exact samples
    h.node.setParameter(1, 1.0f);
    h.node.setParameter(4, 0.0f); // Append

    auto recordPass = [&](float dc) {
        h.setGates(true, false);
        h.renderSine(0.0f, kSubBlockSize);
        for (size_t c = 0; c < 8; ++c)
            std::fill(h.inStorage[c].begin(), h.inStorage[c].end(), dc);
        h.setGates(true, true);
        for (int b = 0; b < 10; ++b) {
            h.ctx.numSamples = kSubBlockSize;
            h.node.processSubBlock(h.ctx, std::span<const PortView>(h.inputs),
                                   std::span<PortView>(h.outputs));
        }
        h.setGates(true, true, true);
        h.renderSine(0.0f, kSubBlockSize);
        REQUIRE(h.node.waitForIdle(4000));
    };

    recordPass(0.1f);
    const auto firstPath = waitForPath(h.node);
    auto appendInfo = readWav(firstPath);
    REQUIRE(appendInfo.ok);
    REQUIRE(appendInfo.frames == 10 * kSubBlockSize);

    recordPass(0.3f);
    REQUIRE(waitForPath(h.node) == firstPath);
    appendInfo = readWav(firstPath);
    REQUIRE(appendInfo.ok);
    REQUIRE(appendInfo.frames == 20 * kSubBlockSize);
    REQUIRE(appendInfo.channelSamples[0].front() == Catch::Approx(0.1f).margin(1.0e-6));
    REQUIRE(appendInfo.channelSamples[0].back() == Catch::Approx(0.3f).margin(1.0e-6));

    h.node.setParameter(4, 1.0f); // Overwrite
    recordPass(0.5f);
    REQUIRE(waitForPath(h.node) == firstPath);
    const auto overwriteInfo = readWav(firstPath);
    REQUIRE(overwriteInfo.ok);
    REQUIRE(overwriteInfo.frames == 10 * kSubBlockSize);
    REQUIRE(overwriteInfo.channelSamples[0].front() == Catch::Approx(0.5f).margin(1.0e-6));
    REQUIRE(overwriteInfo.channelSamples[0].back() == Catch::Approx(0.5f).margin(1.0e-6));

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}
