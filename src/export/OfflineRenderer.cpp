#include "plugit/export/OfflineRenderer.h"
#include "plugit/core/BusBank.h"
#include "plugit/core/ExecutionTape.h"
#include "plugit/core/NodeProcessor.h"
#include "plugit/core/dsp/PathSandbox.h"
#include "plugit/model/ShowcasePanelBuilder.h"
#include "plugit/nodes/WavStreamWriter.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <vector>

namespace plugit::exporter {
namespace {

struct StampedMidi {
    uint64_t sampleIndex = 0;
    core::MidiEvent ev{};
};

uint32_t readU32BE(const uint8_t* p) noexcept
{
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16)
         | (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}

uint16_t readU16BE(const uint8_t* p) noexcept
{
    return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}

uint32_t readVarLen(const uint8_t* data, size_t len, size_t& pos) noexcept
{
    uint32_t v = 0;
    for (int k = 0; k < 4 && pos < len; ++k) {
        const uint8_t b = data[pos++];
        v = (v << 7) | (b & 0x7Fu);
        if ((b & 0x80u) == 0) break;
    }
    return v;
}

struct RawTickMidi {
    uint64_t tick = 0;
    uint32_t seq = 0;
    bool isTempo = false;
    uint32_t usPerQuarter = 500000u;
    core::MidiEvent ev{};
};

bool loadMidiEvents(const std::filesystem::path& path, double sr, double defaultBpm,
                    std::vector<StampedMidi>& out, std::string& errOut)
{
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        errOut = "Cannot open MIDI file: " + core::dsp::pathToUtf8(path);
        return false;
    }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    if (bytes.size() < 14 || std::memcmp(bytes.data(), "MThd", 4) != 0) {
        errOut = "Invalid SMF MIDI header: " + core::dsp::pathToUtf8(path);
        return false;
    }
    const uint32_t hdrLen = readU32BE(bytes.data() + 4);
    const uint16_t numTracks = readU16BE(bytes.data() + 10);
    const uint16_t division = readU16BE(bytes.data() + 12);
    if ((division & 0x8000u) != 0u) {
        errOut = "SMPTE time-code SMF MIDI division is not supported (PPQN required).";
        return false;
    }
    const double ppqn = std::max(1.0, static_cast<double>(division & 0x7FFFu));
    const double defaultUsPerQuarter = 60000000.0 / std::max(20.0, defaultBpm);

    std::vector<RawTickMidi> rawEvents;
    uint32_t seq = 0;
    size_t pos = 8u + hdrLen;
    for (uint16_t tr = 0; tr < numTracks && pos + 8 <= bytes.size(); ++tr) {
        if (std::memcmp(bytes.data() + pos, "MTrk", 4) != 0)
            break;
        const uint32_t trkLen = readU32BE(bytes.data() + pos + 4);
        pos += 8;
        const size_t trkEnd = std::min(bytes.size(), pos + static_cast<size_t>(trkLen));
        uint64_t ticks = 0;
        uint8_t runningStatus = 0;
        while (pos < trkEnd) {
            ticks += readVarLen(bytes.data(), trkEnd, pos);
            if (pos >= trkEnd) break;
            uint8_t st = bytes[pos];
            if (st < 0x80u) {
                st = runningStatus;
            } else {
                ++pos;
                if (st < 0xF0u) runningStatus = st;
            }
            if (st == 0xFFu) {
                if (pos >= trkEnd) break;
                const uint8_t metaType = bytes[pos++];
                const uint32_t mLen = readVarLen(bytes.data(), trkEnd, pos);
                if (metaType == 0x51u && mLen == 3u && pos + 3u <= trkEnd) {
                    const uint32_t us = (static_cast<uint32_t>(bytes[pos]) << 16)
                                      | (static_cast<uint32_t>(bytes[pos + 1]) << 8)
                                      | static_cast<uint32_t>(bytes[pos + 2]);
                    if (us > 0)
                        rawEvents.push_back(RawTickMidi{ticks, seq++, true, us, {}});
                }
                pos = std::min(trkEnd, pos + mLen);
            } else if (st == 0xF0u || st == 0xF7u) {
                const uint32_t sLen = readVarLen(bytes.data(), trkEnd, pos);
                pos = std::min(trkEnd, pos + sLen);
            } else {
                const uint8_t kind = st & 0xF0u;
                const uint8_t d1 = (pos < trkEnd) ? bytes[pos++] : 0;
                const uint8_t d2 = (kind != 0xC0u && kind != 0xD0u && pos < trkEnd) ? bytes[pos++] : 0;
                rawEvents.push_back(RawTickMidi{ticks, seq++, false, 0u, core::MidiEvent{st, d1, d2, 0u}});
            }
        }
        pos = trkEnd;
    }

    std::stable_sort(rawEvents.begin(), rawEvents.end(), [](const RawTickMidi& a, const RawTickMidi& b) {
        if (a.tick != b.tick) return a.tick < b.tick;
        if (a.isTempo != b.isTempo) return a.isTempo; // process tempo changes at exact tick first
        return a.seq < b.seq;
    });

    double curUsPerQuarter = defaultUsPerQuarter;
    uint64_t lastTick = 0;
    double elapsedSec = 0.0;
    for (const auto& re : rawEvents) {
        if (re.tick > lastTick) {
            const double deltaTicks = static_cast<double>(re.tick - lastTick);
            elapsedSec += (deltaTicks / ppqn) * (curUsPerQuarter * 1.0e-6);
            lastTick = re.tick;
        }
        if (re.isTempo) {
            curUsPerQuarter = static_cast<double>(std::max<uint32_t>(60000u, re.usPerQuarter));
        } else {
            const uint64_t smp = static_cast<uint64_t>(std::llround(elapsedSec * sr));
            out.push_back(StampedMidi{smp, re.ev});
        }
    }
    return true;
}

nodes::WavStreamWriter::Format toWriterFormat(int bits) noexcept
{
    if (bits == 16) return nodes::WavStreamWriter::Format::Pcm16;
    if (bits == 32) return nodes::WavStreamWriter::Format::Float32;
    return nodes::WavStreamWriter::Format::Pcm24;
}

} // namespace

OfflineRenderResult OfflinePatchRenderer::renderDocument(
    model::PatchDocument& doc,
    nodes::NodeRegistry& registry,
    const OfflineRenderConfig& cfg)
{
    OfflineRenderResult res;
    if (cfg.bitDepth != 16 && cfg.bitDepth != 24 && cfg.bitDepth != 32) {
        res.errorMessage = "Unsupported bit depth (expected 16, 24, or 32).";
        return res;
    }
    const double sr = std::clamp(cfg.sampleRate, 8000.0, 384000.0);
    const double bodySec = std::clamp(cfg.seconds, 0.01, 600.0);
    const double tailSec = std::clamp(cfg.tailSeconds, 0.0, 120.0);
    const uint64_t activeFrames = static_cast<uint64_t>(std::llround(bodySec * sr));
    const uint64_t totalFrames = activeFrames + static_cast<uint64_t>(std::llround(tailSec * sr));
    const int bitDepth = cfg.bitDepth;

    if (cfg.outWav.empty()) {
        res.errorMessage = "Missing --out WAV path.";
        return res;
    }

    std::vector<StampedMidi> midiTimeline;
    if (!cfg.midiFile.empty()) {
        if (!loadMidiEvents(cfg.midiFile, sr, cfg.bpm, midiTimeline, res.errorMessage))
            return res;
    } else if (cfg.autoTriggerMidiIfSynth && doc.exportConfig().isSynth && doc.exportConfig().needsMidiInput) {
        midiTimeline.push_back(StampedMidi{0ull, core::MidiEvent{0x90u, 60u, 110u, 0u}});
        const uint64_t offSample = std::max<uint64_t>(1ull, (activeFrames * 3ull) / 4ull);
        midiTimeline.push_back(StampedMidi{offSample, core::MidiEvent{0x80u, 60u, 0u, 0u}});
    }

    auto compiled = doc.compile(sr, core::kSubBlockSize, registry);
    if (!compiled.success || !compiled.tape) {
        res.errorMessage = compiled.errorMessage.empty() ? "Graph compilation failed." : compiled.errorMessage;
        return res;
    }
    auto waitGraph = [](auto& self, const std::vector<model::NodeModel>& nodes) -> void {
        for (const auto& nm : nodes) {
            if (nm.processor)
                (void)nm.processor->waitForPendingWork(4000);
            if (nm.subgraph != nullptr)
                self(self, nm.subgraph->nodes());
        }
    };
    waitGraph(waitGraph, doc.nodes());

    auto& tape = *compiled.tape;
    for (const auto& step : tape.steps) {
        if (step.kind == core::ExecutionStepKind::ProcessNode && step.processor != nullptr)
            step.processor->reset();
    }

    core::BusBank globalBusBank;
    globalBusBank.reset();

    nodes::WavStreamWriter writer;
    if (!writer.open(cfg.outWav, sr, 2, toWriterFormat(bitDepth), &res.errorMessage))
        return res;

    std::array<float, core::kSubBlockSize> inL{}, inR{}, outL{}, outR{};
    std::array<float, core::kSubBlockSize * 2> interleaved{};
    std::array<core::MidiEvent, 32> subMidi{};

    double sumSq = 0.0;
    float peak = 0.0f;
    uint64_t nanCount = 0;
    size_t midiCursor = 0;

    const auto tStart = std::chrono::steady_clock::now();
    for (uint64_t sampleIdx = 0; sampleIdx < totalFrames; sampleIdx += core::kSubBlockSize) {
        const size_t n = static_cast<size_t>(std::min<uint64_t>(core::kSubBlockSize, totalFrames - sampleIdx));
        inL.fill(0.0f);
        inR.fill(0.0f);
        outL.fill(0.0f);
        outR.fill(0.0f);
        globalBusBank.beginSubBlock();

        size_t subMidiCount = 0;
        while (midiCursor < midiTimeline.size()
               && midiTimeline[midiCursor].sampleIndex < sampleIdx + n
               && subMidiCount < subMidi.size())
        {
            auto ev = midiTimeline[midiCursor].ev;
            const uint64_t evSample = midiTimeline[midiCursor].sampleIndex;
            ev.sampleOffset = (evSample <= sampleIdx)
                ? 0u
                : static_cast<uint32_t>(std::min<uint64_t>(evSample - sampleIdx, n - 1u));
            subMidi[subMidiCount++] = ev;
            ++midiCursor;
        }

        core::ProcessContext ctx{};
        ctx.sampleRate = sr;
        ctx.numSamples = n;
        ctx.samplePosition = sampleIdx;
        ctx.isPlaying = (sampleIdx < activeFrames);
        ctx.bpm = std::max(20.0, cfg.bpm);
        ctx.ppqPosition = (static_cast<double>(sampleIdx) / sr) * (ctx.bpm / 60.0);
        ctx.hasHostPpq = true;
        ctx.globalBusBank = &globalBusBank;
        ctx.deterministicSeed = cfg.seed;
        ctx.hostAudioInLeft = inL.data();
        ctx.hostAudioInRight = inR.data();
        ctx.hostAudioOutLeft = outL.data();
        ctx.hostAudioOutRight = outR.data();
        ctx.hostMidiIn = std::span<const core::MidiEvent>(subMidi.data(), subMidiCount);

        tape.executeSubBlock(ctx);

        for (float v : tape.audioArena) {
            if (!std::isfinite(v))
                ++nanCount;
        }
        for (size_t i = 0; i < n; ++i) {
            float l = outL[i];
            float r = outR[i];
            if (!std::isfinite(l)) { ++nanCount; l = 0.0f; }
            if (!std::isfinite(r)) { ++nanCount; r = 0.0f; }
            peak = std::max(peak, std::max(std::abs(l), std::abs(r)));
            sumSq += static_cast<double>(l) * static_cast<double>(l)
                   + static_cast<double>(r) * static_cast<double>(r);
            interleaved[i * 2] = l;
            interleaved[i * 2 + 1] = r;
        }
        if (!writer.appendInterleaved(interleaved.data(), n)) {
            res.errorMessage = writer.error().empty() ? "WAV write error." : writer.error();
            return res;
        }
    }
    if (!writer.close()) {
        res.errorMessage = writer.error().empty() ? "Failed finalizing WAV output." : writer.error();
        return res;
    }
    const auto tEnd = std::chrono::steady_clock::now();

    res.success = true;
    res.frames = totalFrames;
    res.sampleRate = sr;
    res.channels = 2;
    res.bitDepth = bitDepth;
    res.durationSec = static_cast<double>(totalFrames) / sr;
    res.peak = peak;
    res.rms = totalFrames > 0 ? std::sqrt(sumSq / (2.0 * static_cast<double>(totalFrames))) : 0.0;
    res.nanCount = nanCount;
    res.wallMs = std::max(0.001, std::chrono::duration<double, std::milli>(tEnd - tStart).count());
    res.realtimeFactor = (res.durationSec * 1000.0) / res.wallMs;

    std::ostringstream ss;
    ss << std::fixed << std::setprecision(4)
       << "Rendered " << res.frames << " frames (" << res.durationSec << "s @ "
       << static_cast<int>(sr) << "Hz/" << bitDepth << "b) | peak=" << res.peak
       << " rms=" << res.rms << " nans=" << res.nanCount
       << " rt=" << std::setprecision(1) << res.realtimeFactor << "x -> " << cfg.outWav.string();
    res.summaryLine = ss.str();
    return res;
}

OfflineRenderResult OfflinePatchRenderer::renderPreset(
    const std::string& presetId,
    nodes::NodeRegistry& registry,
    const OfflineRenderConfig& cfg)
{
    model::PatchDocument doc;
    if (!doc.loadFactoryPreset(presetId, registry)) {
        OfflineRenderResult r;
        r.errorMessage = "Unknown factory preset: " + presetId;
        return r;
    }
    return renderDocument(doc, registry, cfg);
}

OfflineRenderResult OfflinePatchRenderer::renderPatchFile(
    const std::filesystem::path& patchPath,
    nodes::NodeRegistry& registry,
    const OfflineRenderConfig& cfg)
{
    model::PatchDocument doc;
    std::string err;
    if (!doc.loadFromFile(patchPath.string(), registry, &err)) {
        OfflineRenderResult r;
        r.errorMessage = err.empty() ? ("Failed loading patch: " + patchPath.string()) : err;
        return r;
    }
    return renderDocument(doc, registry, cfg);
}

std::vector<BatchDemoEntry> OfflinePatchRenderer::renderShowcaseDemos(
    const std::filesystem::path& outDir,
    nodes::NodeRegistry& registry,
    size_t maxCount,
    double seconds,
    double sampleRate,
    int bitDepth)
{
    std::error_code ec;
    std::filesystem::create_directories(outDir, ec);

    std::vector<model::FactoryPresetEntry> showcases;
    model::detail::appendPhase6EShowcasePresets(showcases);
    if (maxCount > 0 && showcases.size() > maxCount)
        showcases.resize(maxCount);

    std::vector<BatchDemoEntry> out;
    out.reserve(showcases.size());
    for (const auto& sc : showcases) {
        OfflineRenderConfig cfg;
        cfg.sampleRate = sampleRate;
        cfg.seconds = seconds;
        cfg.bitDepth = bitDepth;
        cfg.outWav = outDir / (sc.id + ".wav");
        const auto res = renderPreset(sc.id, registry, cfg);
        out.push_back(BatchDemoEntry{sc.id, cfg.outWav, res});
    }
    return out;
}

} // namespace plugit::exporter
