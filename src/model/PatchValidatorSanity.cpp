#include "plugit/model/PatchValidator.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace plugit::model {

namespace {

bool isSynthOrMidiForSanity(std::string_view t) noexcept
{
    return t == "core.midi_in" || t.rfind("seq.", 0) == 0 || t.rfind("poly.", 0) == 0
        || t.rfind("osc.", 0) == 0 || t.rfind("phys.", 0) == 0 || t.rfind("modal.", 0) == 0
        || t.rfind("fm.", 0) == 0 || t.rfind("karplus.", 0) == 0 || t.rfind("drum.", 0) == 0
        || t.rfind("organ.", 0) == 0 || t.rfind("voice.", 0) == 0 || t.rfind("noise.", 0) == 0
        || t == "datit.vm" || t == "mod.poly_module" || t == "mod.parallel_module";
}

void scanStimulusNeeds(const PatchDocument& doc, bool& hasAudioIn, bool& hasMidiOrSynth) noexcept
{
    for (const auto& n : doc.nodes()) {
        if (n.typeId == "core.audio_in")
            hasAudioIn = true;
        if (isSynthOrMidiForSanity(n.typeId))
            hasMidiOrSynth = true;
        if (n.subgraph)
            scanStimulusNeeds(*n.subgraph, hasAudioIn, hasMidiOrSynth);
    }
}

} // namespace

AudioSanityResult PatchValidator::runAudioSanityCheck(
    PatchDocument& doc,
    const nodes::NodeRegistry& registry,
    double sampleRate,
    size_t totalSamples)
{
    AudioSanityResult res;
    auto compiled = doc.compile(sampleRate, core::kSubBlockSize, registry);
    res.compiledOk = compiled.success;
    res.compileError = compiled.errorMessage;
    res.latencySamples = compiled.totalLatencySamples;
    if (!compiled.success || !compiled.tape)
        return res;

    bool hasAudioIn = false;
    bool hasMidiOrSynth = false;
    scanStimulusNeeds(doc, hasAudioIn, hasMidiOrSynth);

    alignas(16) std::array<float, core::kSubBlockSize> inL{}, inR{}, outL{}, outR{};
    std::array<core::MidiEvent, 8> midiEvents{};
    std::array<core::MidiEvent, 32> midiOut{};
    uint32_t midiOutCount = 0;

    double sumSq = 0.0;
    size_t count = 0;
    const size_t baseSteps = std::max<size_t>(1, (totalSamples + core::kSubBlockSize - 1) / core::kSubBlockSize);
    const size_t maxSteps = std::max<size_t>(baseSteps, 32); // Up to 2048 samples for slow-attack / clocked emergence

    for (size_t s = 0; s < maxSteps; ++s) {
        if (s >= baseSteps && res.peakAmplitude >= 1.0e-4f)
            break;
        inL.fill(0.0f);
        inR.fill(0.0f);
        outL.fill(0.0f);
        outR.fill(0.0f);
        if (hasAudioIn) {
            for (size_t i = 0; i < core::kSubBlockSize; ++i) {
                const float ph = static_cast<float>(s * core::kSubBlockSize + i);
                const float stim = 0.18f * std::sin(ph * 0.055f) + ((s == 0 && i == 0) ? 0.35f : 0.0f);
                inL[i] = stim;
                inR[i] = stim * 0.9f;
            }
        }

        core::ProcessContext ctx{};
        ctx.sampleRate = sampleRate;
        ctx.numSamples = core::kSubBlockSize;
        ctx.samplePosition = s * core::kSubBlockSize;
        ctx.isPlaying = true;
        ctx.bpm = 120.0;
        ctx.hostAudioInLeft = inL.data();
        ctx.hostAudioInRight = inR.data();
        ctx.hostAudioIn[0] = inL.data();
        ctx.hostAudioIn[1] = inR.data();
        ctx.hostAudioOutLeft = outL.data();
        ctx.hostAudioOutRight = outR.data();
        ctx.hostAudioOut[0] = outL.data();
        ctx.hostAudioOut[1] = outR.data();
        ctx.hostNumAudioInChannels = 2;
        ctx.hostNumAudioOutChannels = 2;
        midiOutCount = 0;
        ctx.hostMidiOutBuffer = midiOut.data();
        ctx.hostMidiOutCount = &midiOutCount;
        ctx.hostMidiOutCapacity = static_cast<uint32_t>(midiOut.size());

        if (s == 0 && hasMidiOrSynth) {
            midiEvents[0] = core::MidiEvent{0x90, 60, 108, 0};
            midiEvents[1] = core::MidiEvent{0x90, 67, 96, 8};
            ctx.hostMidiIn = std::span<const core::MidiEvent>(midiEvents.data(), 2);
        }

        compiled.tape->executeSubBlock(ctx);

        for (size_t i = 0; i < core::kSubBlockSize; ++i) {
            const float l = outL[i];
            const float r = outR[i];
            if (!std::isfinite(l) || !std::isfinite(r)) {
                res.finiteOutput = false;
                return res;
            }
            const float pk = std::max(std::abs(l), std::abs(r));
            res.peakAmplitude = std::max(res.peakAmplitude, pk);
            sumSq += 0.5 * (static_cast<double>(l) * l + static_cast<double>(r) * r);
            ++count;
        }
    }

    if (count > 0)
        res.rmsLevel = static_cast<float>(std::sqrt(sumSq / static_cast<double>(count)));
    res.nonSilent = (res.rmsLevel >= 1.0e-5f) || (res.peakAmplitude >= 1.0e-4f);
    res.withinBounds = (res.peakAmplitude <= 4.0f);
    return res;
}

std::string PatchValidator::formatCopyableReport(const PatchValidationReport& rep)
{
    std::ostringstream os;
    os << "Plugit Patch Validation Report\n"
       << "Status: " << (rep.valid ? "PASS" : "FAIL")
       << " | Errors: " << rep.errorCount
       << " | Warnings: " << rep.warningCount
       << " | Auto-Fixed: " << rep.autoFixedCount << "\n"
       << "Sanity: compiled=" << (rep.sanity.compiledOk ? "yes" : "no")
       << " | finite=" << (rep.sanity.finiteOutput ? "yes" : "no")
       << " | nonSilent=" << (rep.sanity.nonSilent ? "yes" : "no")
       << " | withinBounds=" << (rep.sanity.withinBounds ? "yes" : "no")
       << " | peak=" << std::fixed << std::setprecision(4) << rep.sanity.peakAmplitude
       << " | rms=" << rep.sanity.rmsLevel
       << " | latency=" << rep.sanity.latencySamples << " samp\n";
    if (!rep.sanity.compileError.empty())
        os << "Compile Error: " << rep.sanity.compileError << "\n";
    for (const auto& d : rep.diagnostics) {
        const char* sev = d.severity == ValidationSeverity::Error ? "ERROR"
            : (d.severity == ValidationSeverity::Warning ? "WARN" : "INFO");
        os << "[" << sev << "] " << d.code;
        if (!d.nodeLabel.empty() || d.nodeId != 0 || d.line1Based != 0) {
            os << " (";
            bool needSep = false;
            if (!d.nodeLabel.empty()) { os << "node=" << d.nodeLabel; needSep = true; }
            if (d.nodeId != 0) { os << (needSep ? " " : "") << "#" << d.nodeId; needSep = true; }
            if (d.line1Based != 0) { os << (needSep ? " " : "") << "line=" << d.line1Based; }
            os << ")";
        }
        os << ": " << d.message << "\n";
    }
    return os.str();
}

std::string PatchValidationReport::toCopyableString() const
{
    return PatchValidator::formatCopyableReport(*this);
}

} // namespace plugit::model
