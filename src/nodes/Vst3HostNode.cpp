#include "plugit/nodes/Vst3HostNode.h"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace plugit::nodes {

using namespace plugit::core;
using namespace plugit::core::host;

namespace {

// Minimal dependency-free JSON escape & tiny string helpers keep plugit_nodes zero-JSON-header if desired,
// or we can keep deterministic compact JSON string serialization safely.
std::string escapeJson(const std::string& s)
{
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
        case '\\': out += "\\\\"; break;
        case '"':  out += "\\\""; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:   out.push_back(c); break;
        }
    }
    return out;
}

std::string extractJsonStringField(const std::string& jsonStr, const std::string& key)
{
    const std::string needle = "\"" + key + "\"";
    size_t pos = jsonStr.find(needle);
    if (pos == std::string::npos) return {};
    pos = jsonStr.find(':', pos + needle.size());
    if (pos == std::string::npos) return {};
    pos = jsonStr.find('"', pos + 1);
    if (pos == std::string::npos) return {};
    ++pos;
    std::string val;
    while (pos < jsonStr.size()) {
        const char c = jsonStr[pos++];
        if (c == '"') break;
        if (c == '\\' && pos < jsonStr.size()) {
            const char esc = jsonStr[pos++];
            switch (esc) {
            case 'n': val.push_back('\n'); break;
            case 'r': val.push_back('\r'); break;
            case 't': val.push_back('\t'); break;
            default:  val.push_back(esc); break;
            }
        } else {
            val.push_back(c);
        }
    }
    return val;
}

int extractJsonIntField(const std::string& jsonStr, const std::string& key, int fallback)
{
    const std::string needle = "\"" + key + "\"";
    size_t pos = jsonStr.find(needle);
    if (pos == std::string::npos) return fallback;
    pos = jsonStr.find(':', pos + needle.size());
    if (pos == std::string::npos) return fallback;
    ++pos;
    while (pos < jsonStr.size() && (jsonStr[pos] == ' ' || jsonStr[pos] == '\t')) ++pos;
    if (pos >= jsonStr.size()) return fallback;
    return std::atoi(jsonStr.c_str() + pos);
}

uint64_t extractJsonUint64Field(const std::string& jsonStr, const std::string& key, uint64_t fallback)
{
    const std::string needle = "\"" + key + "\"";
    size_t pos = jsonStr.find(needle);
    if (pos == std::string::npos) return fallback;
    pos = jsonStr.find(':', pos + needle.size());
    if (pos == std::string::npos) return fallback;
    ++pos;
    while (pos < jsonStr.size() && (jsonStr[pos] == ' ' || jsonStr[pos] == '\t')) ++pos;
    if (pos >= jsonStr.size()) return fallback;
    return std::strtoull(jsonStr.c_str() + pos, nullptr, 10);
}

std::vector<uint32_t> extractJsonUintArray(const std::string& jsonStr, const std::string& key)
{
    std::vector<uint32_t> out;
    const std::string needle = "\"" + key + "\"";
    size_t pos = jsonStr.find(needle);
    if (pos == std::string::npos) return out;
    pos = jsonStr.find('[', pos + needle.size());
    if (pos == std::string::npos) return out;
    const size_t endPos = jsonStr.find(']', pos);
    if (endPos == std::string::npos) return out;
    std::string inner = jsonStr.substr(pos + 1, endPos - pos - 1);
    std::stringstream ss(inner);
    std::string tok;
    while (std::getline(ss, tok, ',')) {
        if (!tok.empty()) {
            out.push_back(static_cast<uint32_t>(std::strtoul(tok.c_str(), nullptr, 10)));
        }
    }
    return out;
}

} // namespace

Vst3HostNode::Vst3HostNode()
    : bridge_(std::make_shared<Vst3AudioBridge>())
{
    for (auto& p : paramValues_) p.store(0.0f, std::memory_order_relaxed);
    for (auto& r : lastReadbackValues_) r.store(0.0f, std::memory_order_relaxed);
    rebuildDynamicPortsAndParams();
}

std::span<const PortDescriptor> Vst3HostNode::getPorts() const noexcept
{
    return ports_;
}

std::span<const ParameterDescriptor> Vst3HostNode::getParameters() const noexcept
{
    return params_;
}

void Vst3HostNode::prepare(double, size_t)
{
    // Worker preparation is dispatched by Vst3WorkerSupervisor on Message Thread.
}

void Vst3HostNode::reset() noexcept
{
    lastOutputPeak_.store(0.0f, std::memory_order_relaxed);
}

void Vst3HostNode::setParameter(uint32_t paramIndex, float value) noexcept
{
    if (paramIndex == 0) {
        const float clamped = std::clamp(value, 0.0f, 1.0f);
        paramValues_[0].store(clamped, std::memory_order_relaxed);
        bypassed_.store(clamped >= 0.5f, std::memory_order_release);
        return;
    }

    const uint32_t hostedParamOffset = 1u;
    if (paramIndex >= hostedParamOffset && paramIndex < paramCount_.load(std::memory_order_acquire)) {
        const uint32_t pluginParamIdx = paramIndex - hostedParamOffset;
        const float norm = std::clamp(value, 0.0f, 1.0f);
        if (paramIndex < kMaxExposedParams) {
            paramValues_[paramIndex].store(norm, std::memory_order_relaxed);
        }
        if (bridge_) {
            bridge_->pushParamDelta(pluginParamIdx, norm);
        }
    }
}

void Vst3HostNode::processSubBlock(const ProcessContext& ctx,
                                   std::span<const PortView> inputs,
                                   std::span<PortView> outputs) noexcept
{
    const size_t n = std::min<size_t>(ctx.numSamples, kVst3MaxHostBlockFrames);

    // Fixed stack scratch buffers for missing inputs/outputs -> ZERO heap allocs.
    alignas(16) float zeroBuf[kVst3MaxHostBlockFrames]{};
    alignas(16) float sinkBuf[kVst3MaxHostBlockFrames]{};

    const float* inPtrs[4] = { zeroBuf, zeroBuf, zeroBuf, zeroBuf };
    for (size_t ch = 0; ch < 4; ++ch) {
        if (ch < inputs.size() && !inputs[ch].audioOrCv.empty()) {
            inPtrs[ch] = inputs[ch].audioOrCv.data();
        }
    }

    float* outPtrs[4] = { sinkBuf, sinkBuf, sinkBuf, sinkBuf };
    for (size_t ch = 0; ch < 4; ++ch) {
        if (ch < outputs.size() && !outputs[ch].audioOrCv.empty()) {
            outPtrs[ch] = outputs[ch].audioOrCv.data();
        }
    }

    // MIDI In (port index 4).
    std::span<const MidiEvent> midiInSpan{};
    if (inputs.size() > 4 && inputs[4].midiCount != nullptr) {
        const size_t cnt = std::min(*inputs[4].midiCount, inputs[4].midiEvents.size());
        midiInSpan = inputs[4].midiEvents.subspan(0, cnt);
    }

    // Editor In Data pin (port index 5) edge detection -> Message Thread opens/closes native GUI.
    if (inputs.size() > 5 && inputs[5].dataCount != nullptr && *inputs[5].dataCount > 0) {
        const auto& ev = inputs[5].dataEvents[*inputs[5].dataCount - 1];
        const bool reqOpen = (ev.kind == DataAtom::Kind::Bang)
                                 ? !lastEditorInState_.load(std::memory_order_relaxed)
                                 : (ev.numericValue >= 0.5);
        if (ev.kind == DataAtom::Kind::Bang || reqOpen != lastEditorInState_.load(std::memory_order_relaxed)) {
            lastEditorInState_.store(reqOpen, std::memory_order_relaxed);
            pendingEditorOpenVal_.store(reqOpen, std::memory_order_relaxed);
            pendingEditorToggle_.store(true, std::memory_order_release);
        }
    }

    // Gather live CV values from any dynamically paired parameter input pins (inputs[6..]).
    float pairedCvVals[kMaxPairedInPins]{};
    const uint32_t numPairedCv = std::min(pairedInputCount_.load(std::memory_order_acquire), kMaxPairedInPins);
    for (uint32_t i = 0; i < numPairedCv; ++i) {
        const size_t portIdx = 6u + i;
        if (portIdx < inputs.size() && !inputs[portIdx].audioOrCv.empty()) {
            pairedCvVals[i] = inputs[portIdx].audioOrCv[0];
        } else {
            const uint32_t pIdx = pairedInputIndices_[i];
            pairedCvVals[i] = readParamValueSnapshot(pIdx);
        }
    }

    // Output MIDI (port index 4).
    std::span<MidiEvent> midiOutSpan{};
    if (outputs.size() > 4) {
        midiOutSpan = outputs[4].midiEvents;
    }
    size_t midiOutWritten = 0;

    float readbackVals[kVst3MaxPairedParams]{};
    const uint32_t roCount = std::min(pairedRoCount_.load(std::memory_order_acquire), kMaxReadOnlyOutPins);

    if (bridge_) {
        bridge_->processBlockLockFree(
            ctx.sampleRate,
            n,
            ctx.bpm,
            ctx.samplePosition,
            ctx.isPlaying,
            bypassed_.load(std::memory_order_acquire),
            bypassTailMode(),
            unusedOutputMode(),
            inPtrs,
            4,
            outPtrs,
            4,
            midiInSpan,
            midiOutSpan,
            midiOutWritten,
            pairedCvVals,
            pairedInputIndices_.data(),
            numPairedCv,
            readbackVals,
            kVst3MaxPairedParams);
    }

    if (outputs.size() > 4 && outputs[4].midiCount != nullptr) {
        *outputs[4].midiCount = midiOutWritten;
    }

    // Mirror parameter readbacks locally and onto dynamic Read-Only CV output pins (outputs[5..]).
    const auto telem = bridge_ ? bridge_->readTelemetry() : BridgeTelemetrySnapshot{};
    reportedLatencySamples_.store(telem.latencySamples, std::memory_order_release);

    for (uint32_t i = 0; i < kVst3MaxPairedParams; ++i) {
        lastReadbackValues_[i].store(readbackVals[i], std::memory_order_relaxed);
    }

    for (uint32_t i = 0; i < roCount; ++i) {
        const size_t outPortIdx = 5u + i;
        if (outPortIdx < outputs.size() && !outputs[outPortIdx].audioOrCv.empty()) {
            const uint32_t targetParam = pairedRoIndices_[i];
            const float val = (targetParam < kVst3MaxPairedParams) ? readbackVals[targetParam] : 0.0f;
            std::fill_n(outputs[outPortIdx].audioOrCv.data(), n, val);
        }
    }

    float peak = 0.0f;
    for (size_t s = 0; s < n; ++s) {
        peak = std::max(peak, std::max(std::abs(outPtrs[0][s]), std::abs(outPtrs[1][s])));
    }
    lastOutputPeak_.store(peak, std::memory_order_relaxed);
}

bool Vst3HostNode::readVisualTelemetry(NodeVisualTelemetry& out) const noexcept
{
    const auto telem = bridge_ ? bridge_->readTelemetry() : BridgeTelemetrySnapshot{};
    out.primaryValue = lastOutputPeak_.load(std::memory_order_relaxed);
    out.secondaryValue = telem.estimatedCpuFraction;
    out.phase = static_cast<float>(telem.lastRoundTripUs) * 0.001f;
    out.stage = static_cast<int32_t>(telem.workerState);
    out.packedColor = telem.crashTripped ? 0xFFE53935u
                    : (telem.hangTripped ? 0xFFFFB300u
                    : (telem.connected ? 0xFF00E676u : 0xFF78909Cu));
    return true;
}

uint32_t Vst3HostNode::getLatencySamples() const noexcept
{
    return reportedLatencySamples_.load(std::memory_order_acquire);
}

void Vst3HostNode::applyCatalogMetadata(const ScannedVst3Plugin& meta)
{
    metadata_ = meta;
    if (!meta.filePath.empty()) pluginPath_ = meta.filePath;
    if (!meta.pluginUid.empty()) pluginUid_ = meta.pluginUid;
    if (!meta.name.empty()) pluginDisplayName_ = meta.name;
    reportedLatencySamples_.store(static_cast<uint32_t>(std::max(0, meta.initialLatencySamples)),
                                  std::memory_order_release);

    // Seed initial parameter values cleanly if newly loaded.
    const size_t limit = std::min(meta.parameters.size(), static_cast<size_t>(kMaxExposedParams - 1));
    for (size_t i = 0; i < limit; ++i) {
        paramValues_[1u + i].store(meta.parameters[i].currentNormalized, std::memory_order_relaxed);
    }

    rebuildDynamicPortsAndParams();
}

void Vst3HostNode::setPluginPath(std::string path)
{
    pluginPath_ = std::move(path);
}

void Vst3HostNode::setParamPadlocked(uint32_t pluginParamIdx, bool locked) noexcept
{
    if (pluginParamIdx >= kMaxPadlockParams) return;
    const size_t word = static_cast<size_t>(pluginParamIdx >> 6u);
    const uint64_t bit = (1ull << (pluginParamIdx & 63u));
    uint64_t expected = padlockMasks_[word].load(std::memory_order_acquire);
    uint64_t desired = 0;
    do {
        desired = locked ? (expected | bit) : (expected & ~bit);
    } while (!padlockMasks_[word].compare_exchange_weak(expected, desired, std::memory_order_acq_rel));
}

bool Vst3HostNode::isParamPadlocked(uint32_t pluginParamIdx) const noexcept
{
    if (pluginParamIdx >= kMaxPadlockParams) return false;
    const size_t word = static_cast<size_t>(pluginParamIdx >> 6u);
    const uint64_t bit = (1ull << (pluginParamIdx & 63u));
    return (padlockMasks_[word].load(std::memory_order_acquire) & bit) != 0ull;
}

void Vst3HostNode::setPairedInputParamIndices(const std::vector<uint32_t>& indices)
{
    pairedInputIndicesVec_.clear();
    const size_t count = std::min(indices.size(), static_cast<size_t>(kMaxPairedInPins));
    for (size_t i = 0; i < count; ++i) {
        pairedInputIndices_[i] = indices[i];
        pairedInputIndicesVec_.push_back(indices[i]);
    }
    pairedInputCount_.store(static_cast<uint32_t>(count), std::memory_order_release);
    rebuildDynamicPortsAndParams();
}

void Vst3HostNode::setPairedReadOnlyParamIndices(const std::vector<uint32_t>& indices)
{
    pairedRoIndicesVec_.clear();
    const size_t count = std::min(indices.size(), static_cast<size_t>(kMaxReadOnlyOutPins));
    for (size_t i = 0; i < count; ++i) {
        pairedRoIndices_[i] = indices[i];
        pairedRoIndicesVec_.push_back(indices[i]);
    }
    pairedRoCount_.store(static_cast<uint32_t>(count), std::memory_order_release);
    rebuildDynamicPortsAndParams();
}

bool Vst3HostNode::consumeEditorInEdge(bool& outRequestedOpen) noexcept
{
    if (!pendingEditorToggle_.exchange(false, std::memory_order_acq_rel)) {
        return false;
    }
    outRequestedOpen = pendingEditorOpenVal_.load(std::memory_order_acquire);
    return true;
}

float Vst3HostNode::readParamValueSnapshot(uint32_t pluginParamIdx) const noexcept
{
    if (pluginParamIdx < kVst3MaxPairedParams) {
        const float rb = lastReadbackValues_[pluginParamIdx].load(std::memory_order_relaxed);
        if (bridge_ && bridge_->isAttached()) return rb;
    }
    const uint32_t slot = pluginParamIdx + 1u;
    if (slot < kMaxExposedParams) {
        return paramValues_[slot].load(std::memory_order_relaxed);
    }
    return 0.0f;
}

void Vst3HostNode::rebuildDynamicPortsAndParams()
{
    if (bridge_) bridge_->waitForAudioIdle();

    portNameStorage_.clear();
    ports_.clear();
    const size_t totalPorts = 11 + pairedInputIndicesVec_.size() + pairedRoIndicesVec_.size();
    portNameStorage_.reserve(totalPorts);
    ports_.reserve(totalPorts);

    auto pushPort = [&](const std::string& name, SignalType type, bool isOutput) {
        portNameStorage_.push_back(name);
        ports_.push_back(PortDescriptor{portNameStorage_.back().c_str(), type, isOutput});
    };

    // Fixed core ports (inputs 0..5, outputs 0..4).
    pushPort("inL",        SignalType::Audio, false);
    pushPort("inR",        SignalType::Audio, false);
    pushPort("sidechainL", SignalType::Audio, false);
    pushPort("sidechainR", SignalType::Audio, false);
    pushPort("midiIn",     SignalType::Midi,  false);
    pushPort("editorIn",   SignalType::Data,  false);

    // Dynamic paired CV parameter inputs (inputs[6..]).
    for (uint32_t paramIdx : pairedInputIndicesVec_) {
        std::string pname = "cv_" + std::to_string(paramIdx);
        if (paramIdx < metadata_.parameters.size() && !metadata_.parameters[paramIdx].name.empty()) {
            pname = metadata_.parameters[paramIdx].name + " In";
        }
        pushPort(pname, SignalType::CV, false);
    }

    pushPort("outL",    SignalType::Audio, true);
    pushPort("outR",    SignalType::Audio, true);
    pushPort("auxOutL", SignalType::Audio, true);
    pushPort("auxOutR", SignalType::Audio, true);
    pushPort("midiOut", SignalType::Midi,  true);

    // Dynamic Read-Only parameter output pins (outputs[5..]).
    for (uint32_t paramIdx : pairedRoIndicesVec_) {
        std::string pname = "ro_" + std::to_string(paramIdx);
        if (paramIdx < metadata_.parameters.size() && !metadata_.parameters[paramIdx].name.empty()) {
            pname = metadata_.parameters[paramIdx].name + " Out";
        }
        pushPort(pname, SignalType::CV, true);
    }

    // Reconstruct parameters cleanly: [0] = Bypass, [1..K] = mapped hosted parameters.
    const size_t maxHosted = std::min(metadata_.parameters.size(), static_cast<size_t>(kMaxExposedParams - 1));
    const size_t totalParams = 1 + maxHosted;
    paramIdStorage_.clear();
    paramNameStorage_.clear();
    paramUnitStorage_.clear();
    params_.clear();
    paramIdStorage_.reserve(totalParams);
    paramNameStorage_.reserve(totalParams);
    paramUnitStorage_.reserve(totalParams);
    params_.reserve(totalParams);

    auto pushParam = [&](const std::string& id, const std::string& disp, float minV, float maxV,
                         float defV, const std::string& unit, float step) {
        paramIdStorage_.push_back(id);
        paramNameStorage_.push_back(disp);
        paramUnitStorage_.push_back(unit);
        ParameterDescriptor d{};
        d.id = paramIdStorage_.back().c_str();
        d.displayName = paramNameStorage_.back().c_str();
        d.minValue = minV;
        d.maxValue = maxV;
        d.defaultValue = defV;
        d.skew = 1.0f;
        d.unit = paramUnitStorage_.back().c_str();
        d.choiceLabels = "";
        d.step = step;
        params_.push_back(d);
    };

    pushParam("bypass", "Bypass", 0.0f, 1.0f, 0.0f, "", 1.0f);

    for (size_t i = 0; i < maxHosted; ++i) {
        const auto& hp = metadata_.parameters[i];
        const float step = hp.isBoolean ? 1.0f : (hp.isDiscrete && hp.numSteps > 1 ? 1.0f / static_cast<float>(hp.numSteps - 1) : 0.0f);
        pushParam("vst3_p" + std::to_string(hp.index), hp.name, 0.0f, 1.0f, hp.defaultNormalized, hp.label, step);
    }
    paramCount_.store(params_.size(), std::memory_order_release);
}

std::string Vst3HostNode::serializeNodeCustomDataJson() const
{
    std::ostringstream oss;
    oss << "{";
    oss << "\"pluginPath\":\"" << escapeJson(pluginPath_) << "\",";
    oss << "\"pluginUid\":\"" << escapeJson(pluginUid_) << "\",";
    oss << "\"pluginName\":\"" << escapeJson(pluginDisplayName_) << "\",";
    oss << "\"programIndex\":" << currentProgramIndex_ << ",";
    oss << "\"bypassTailMode\":" << static_cast<int>(bypassTailMode()) << ",";
    oss << "\"unusedOutputMode\":" << static_cast<int>(unusedOutputMode()) << ",";
    oss << "\"isolationMode\":" << static_cast<int>(workerIsolationMode()) << ",";
    oss << "\"padlockMask\":" << padlockMask() << ",";
    oss << "\"padlockedIndices\":[";
    bool firstPad = true;
    for (uint32_t pi = 0; pi < kMaxPadlockParams; ++pi) {
        if (isParamPadlocked(pi)) {
            if (!firstPad) oss << ",";
            oss << pi;
            firstPad = false;
        }
    }
    oss << "],";
    oss << "\"pairedInputs\":[";
    for (size_t i = 0; i < pairedInputIndicesVec_.size(); ++i) {
        if (i > 0) oss << ",";
        oss << pairedInputIndicesVec_[i];
    }
    oss << "],\"pairedRoOutputs\":[";
    for (size_t i = 0; i < pairedRoIndicesVec_.size(); ++i) {
        if (i > 0) oss << ",";
        oss << pairedRoIndicesVec_[i];
    }
    oss << "],\"stateChunkBase64\":\"" << escapeJson(stateChunkBase64_) << "\"";
    if (!editorThumbnailBase64_.empty())
        oss << ",\"editorThumbnailBase64\":\"" << escapeJson(editorThumbnailBase64_) << "\"";
    oss << "}";
    return oss.str();
}

bool Vst3HostNode::applyNodeCustomDataJson(const std::string& jsonStr)
{
    if (jsonStr.empty()) return false;
    const std::string path = extractJsonStringField(jsonStr, "pluginPath");
    const std::string uid = extractJsonStringField(jsonStr, "pluginUid");
    const std::string name = extractJsonStringField(jsonStr, "pluginName");
    const std::string b64 = extractJsonStringField(jsonStr, "stateChunkBase64");

    if (!path.empty()) pluginPath_ = path;
    if (!uid.empty()) pluginUid_ = uid;
    if (!name.empty()) pluginDisplayName_ = name;
    stateChunkBase64_ = b64;
    const std::string thumbB64 = extractJsonStringField(jsonStr, "editorThumbnailBase64");
    if (!thumbB64.empty()) editorThumbnailBase64_ = thumbB64;
    currentProgramIndex_ = extractJsonIntField(jsonStr, "programIndex", 0);
    setBypassTailMode(static_cast<BypassTailMode>(
        std::clamp(extractJsonIntField(jsonStr, "bypassTailMode", 1), 0, 1)));
    setUnusedOutputMode(static_cast<UnusedOutputMode>(
        std::clamp(extractJsonIntField(jsonStr, "unusedOutputMode", 0), 0, 1)));
    setWorkerIsolationMode(static_cast<WorkerIsolationMode>(
        std::clamp(extractJsonIntField(jsonStr, "isolationMode", 0), 0, 1)));
    for (auto& w : padlockMasks_) w.store(0ull, std::memory_order_release);
    setPadlockMask(extractJsonUint64Field(jsonStr, "padlockMask", 0ull));
    for (uint32_t pi : extractJsonUintArray(jsonStr, "padlockedIndices"))
        setParamPadlocked(pi, true);

    const auto inPins = extractJsonUintArray(jsonStr, "pairedInputs");
    const auto roPins = extractJsonUintArray(jsonStr, "pairedRoOutputs");
    if (!inPins.empty()) setPairedInputParamIndices(inPins);
    if (!roPins.empty()) setPairedReadOnlyParamIndices(roPins);
    return true;
}

} // namespace plugit::nodes
