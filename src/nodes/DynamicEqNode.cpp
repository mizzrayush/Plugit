#include "plugit/nodes/DynamicEqNode.h"
#include "plugit/nodes/SelectiveNodes.h"
#include <algorithm>
#include <cmath>
#include <complex>
#include <string>
#include <vector>

namespace plugit::nodes {

using namespace plugit::core;
using namespace plugit::core::dsp;

namespace {

struct DynEqParamTable {
    std::vector<std::string> ids;
    std::vector<std::string> names;
    std::vector<ParameterDescriptor> descs;

    DynEqParamTable()
    {
        ids.reserve(DynamicEqNode::kTotalParams);
        names.reserve(DynamicEqNode::kTotalParams);
        descs.reserve(DynamicEqNode::kTotalParams);

        auto add = [&](std::string id, std::string name, float lo, float hi, float def, float skew,
                       const char* unit, const char* choices, float step) {
            ids.push_back(std::move(id));
            names.push_back(std::move(name));
            descs.push_back(ParameterDescriptor{"", "", lo, hi, def, skew, unit, choices, step});
        };

        static constexpr float kDefaultFreqs[24] = {
            30.0f, 55.0f, 90.0f, 140.0f, 220.0f, 340.0f, 520.0f, 800.0f,
            1200.0f, 1800.0f, 2600.0f, 3800.0f, 5500.0f, 8000.0f, 11500.0f, 16000.0f,
            40.0f, 120.0f, 300.0f, 700.0f, 1500.0f, 3200.0f, 6800.0f, 13000.0f
        };

        for (size_t b = 0; b < DynamicEqNode::kNumBands; ++b) {
            const std::string pfx = "b" + std::to_string(b) + "_";
            const std::string lbl = "Band " + std::to_string(b + 1) + " ";
            add(pfx + "en",     lbl + "Enable",      0.0f, 1.0f, 0.0f, 1.0f, "", "Off|On", 1.0f);
            add(pfx + "type",   lbl + "Type",        0.0f, 7.0f, 0.0f, 1.0f, "",
                "Bell|LowShelf|HighShelf|LowCut|HighCut|Notch|BandPass|TiltShelf", 1.0f);
            add(pfx + "freq",   lbl + "Freq",        20.0f, 20000.0f, kDefaultFreqs[b], 0.3f, "Hz", "", 0.0f);
            add(pfx + "gain",   lbl + "Gain",        -24.0f, 24.0f, 0.0f, 1.0f, "dB", "", 0.0f);
            add(pfx + "q",      lbl + "Q",           0.1f, 18.0f, 1.0f, 0.5f, "", "", 0.0f);
            add(pfx + "dyn",    lbl + "Dyn Range",   -24.0f, 24.0f, 0.0f, 1.0f, "dB", "", 0.0f);
            add(pfx + "thresh", lbl + "Dyn Thresh",  -60.0f, 0.0f, -18.0f, 1.0f, "dB", "", 0.0f);
            add(pfx + "mode",   lbl + "Stereo Mode", 0.0f, 4.0f, 0.0f, 1.0f, "", "Stereo|Left|Right|Mid|Side", 1.0f);
            add(pfx + "solo",   lbl + "Solo",        0.0f, 1.0f, 0.0f, 1.0f, "", "Off|On", 1.0f);
            add(pfx + "slope",  lbl + "Slope",       0.0f, 5.0f, 1.0f, 1.0f, "",
                "6 dB/oct|12 dB/oct|18 dB/oct|24 dB/oct|36 dB/oct|48 dB/oct", 1.0f);
        }

        add("outGain",  "Output Gain", -24.0f, 24.0f, 0.0f, 1.0f, "dB", "", 0.0f);
        add("mix",      "Dry/Wet",     0.0f, 1.0f, 1.0f, 1.0f, "", "", 0.0f);
        add("autoGain", "Auto Gain",   0.0f, 1.0f, 0.0f, 1.0f, "", "Off|On", 1.0f);

        for (size_t i = 0; i < descs.size(); ++i) {
            descs[i].id = ids[i].c_str();
            descs[i].displayName = names[i].c_str();
        }
    }
};

const DynEqParamTable& sharedParamTable()
{
    static const DynEqParamTable kTable;
    return kTable;
}

void radix2Fft(std::vector<std::complex<float>>& buf)
{
    const size_t n = buf.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j)
            std::swap(buf[i], buf[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const float ang = -2.0f * static_cast<float>(kDynEqPi) / static_cast<float>(len);
        const std::complex<float> wLen(std::cos(ang), std::sin(ang));
        for (size_t i = 0; i < n; i += len) {
            std::complex<float> w(1.0f, 0.0f);
            for (size_t j = 0; j < len / 2; ++j) {
                const auto u = buf[i + j];
                const auto v = buf[i + j + len / 2] * w;
                buf[i + j] = u + v;
                buf[i + j + len / 2] = u - v;
                w *= wLen;
            }
        }
    }
}

} // namespace

DynamicEqNode::DynamicEqNode()
{
    const auto descs = getParameters();
    for (size_t b = 0; b < kNumBands; ++b) {
        const size_t base = b * kParamsPerBand;
        params_[b].freqHz.store(descs[base + 2].defaultValue, std::memory_order_relaxed);
        params_[b].q.store(1.0f, std::memory_order_relaxed);
        params_[b].dynThreshDb.store(-18.0f, std::memory_order_relaxed);
        params_[b].slope.store(1, std::memory_order_relaxed);
    }
}

std::span<const PortDescriptor> DynamicEqNode::getPorts() const noexcept
{
    static constexpr PortDescriptor kPorts[] = {
        {"In L",  SignalType::Audio, false},
        {"In R",  SignalType::Audio, false},
        {"SC L",  SignalType::Audio, false},
        {"SC R",  SignalType::Audio, false},
        {"Out L", SignalType::Audio, true},
        {"Out R", SignalType::Audio, true},
    };
    return kPorts;
}

std::span<const ParameterDescriptor> DynamicEqNode::getParameters() const noexcept
{
    return sharedParamTable().descs;
}

void DynamicEqNode::prepare(double sampleRate, size_t)
{
    sampleRate_.store(std::max(8000.0, sampleRate), std::memory_order_relaxed);
    reset();
}

void DynamicEqNode::reset() noexcept
{
    for (auto& d : dsp_)
        d.reset();
    soloFilterL_.reset();
    soloFilterR_.reset();
    specPreRing_.fill(0.0f);
    specPostRing_.fill(0.0f);
    specScRing_.fill(0.0f);
    specWritePos_.store(0, std::memory_order_relaxed);
}

void DynamicEqNode::setParameter(uint32_t paramIndex, float value) noexcept
{
    if (!std::isfinite(value))
        return;

    if (paramIndex < kOutGainParamIdx) {
        const size_t b = paramIndex / kParamsPerBand;
        const size_t f = paramIndex % kParamsPerBand;
        auto& bp = params_[b];
        switch (f) {
        case 0: bp.enabled.store(value >= 0.5f, std::memory_order_relaxed); break;
        case 1: bp.type.store(std::clamp(static_cast<int>(std::round(value)), 0, 7), std::memory_order_relaxed); break;
        case 2: bp.freqHz.store(std::clamp(value, 20.0f, 20000.0f), std::memory_order_relaxed); break;
        case 3: bp.gainDb.store(std::clamp(value, -24.0f, 24.0f), std::memory_order_relaxed); break;
        case 4: bp.q.store(std::clamp(value, 0.1f, 18.0f), std::memory_order_relaxed); break;
        case 5: bp.dynRangeDb.store(std::clamp(value, -24.0f, 24.0f), std::memory_order_relaxed); break;
        case 6: bp.dynThreshDb.store(std::clamp(value, -60.0f, 0.0f), std::memory_order_relaxed); break;
        case 7: bp.stereoMode.store(std::clamp(static_cast<int>(std::round(value)), 0, 4), std::memory_order_relaxed); break;
        case 8: bp.solo.store(value >= 0.5f, std::memory_order_relaxed); break;
        case 9: bp.slope.store(std::clamp(static_cast<int>(std::round(value)), 0, 5), std::memory_order_relaxed); break;
        default: break;
        }
        return;
    }

    if (paramIndex == kOutGainParamIdx)
        outGainDb_.store(std::clamp(value, -24.0f, 24.0f), std::memory_order_relaxed);
    else if (paramIndex == kMixParamIdx)
        mix_.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
    else if (paramIndex == kAutoGainParamIdx)
        autoGain_.store(value >= 0.5f, std::memory_order_relaxed);
}

void DynamicEqNode::processSubBlock(
    const ProcessContext& ctx,
    std::span<const PortView> inputs,
    std::span<PortView> outputs) noexcept
{
    const size_t n = std::min(ctx.numSamples, kSubBlockSize);
    if (outputs.size() < 2)
        return;
    float* outL = outputs[0].audioOrCv.data();
    float* outR = outputs[1].audioOrCv.data();
    const float* inL = (!inputs.empty() && inputs[0].audioOrCv.size() >= n) ? inputs[0].audioOrCv.data() : nullptr;
    const float* inR = (inputs.size() > 1 && inputs[1].audioOrCv.size() >= n) ? inputs[1].audioOrCv.data() : inL;
    const float* scL = (inputs.size() > 2 && inputs[2].audioOrCv.size() >= n) ? inputs[2].audioOrCv.data() : inL;
    const float* scR = (inputs.size() > 3 && inputs[3].audioOrCv.size() >= n) ? inputs[3].audioOrCv.data() : scL;

    const double sr = sampleRate_.load(std::memory_order_relaxed);
    const float attCoeff = std::exp(-1.0f / std::max(1.0f, static_cast<float>(sr) * 0.008f));
    const float relCoeff = std::exp(-1.0f / std::max(1.0f, static_cast<float>(sr) * 0.090f));
    const float mix = mix_.load(std::memory_order_relaxed);
    const float dryMix = 1.0f - mix;
    const bool useAutoGain = autoGain_.load(std::memory_order_relaxed);

    std::array<DynEqBandParams, kNumBands> localBands{};
    int soloIdx = -1;
    float autoGainDbComp = 0.0f;
    for (size_t b = 0; b < kNumBands; ++b) {
        auto& bp = params_[b];
        auto& dst = localBands[b];
        dst.enabled = bp.enabled.load(std::memory_order_relaxed);
        dst.type = static_cast<DynEqBandType>(bp.type.load(std::memory_order_relaxed));
        dst.freqHz = bp.freqHz.load(std::memory_order_relaxed);
        dst.gainDb = bp.gainDb.load(std::memory_order_relaxed);
        dst.q = bp.q.load(std::memory_order_relaxed);
        dst.dynRangeDb = bp.dynRangeDb.load(std::memory_order_relaxed);
        dst.dynThreshDb = bp.dynThreshDb.load(std::memory_order_relaxed);
        dst.stereoMode = static_cast<DynEqStereoMode>(bp.stereoMode.load(std::memory_order_relaxed));
        dst.solo = bp.solo.load(std::memory_order_relaxed);
        dst.slope = static_cast<DynEqSlope>(bp.slope.load(std::memory_order_relaxed));
        if (dst.enabled && dst.solo && soloIdx < 0)
            soloIdx = static_cast<int>(b);
        if (dst.enabled && useAutoGain && dst.type == DynEqBandType::Bell)
            autoGainDbComp -= dst.gainDb * 0.28f;
    }

    const float outLin = std::pow(10.0f, std::clamp(outGainDb_.load(std::memory_order_relaxed) + autoGainDbComp, -24.0f, 24.0f) / 20.0f);
    DynEqBiquadCoeffs soloCoeffs{};
    if (soloIdx >= 0) {
        const auto& sb = localBands[static_cast<size_t>(soloIdx)];
        soloCoeffs = computeDynEqCoeffs(DynEqBandType::BandPass, sb.freqHz, 0.0, std::max(0.7f, sb.q), sr);
    }

    uint32_t wPos = specWritePos_.load(std::memory_order_relaxed);
    for (size_t s = 0; s < n; ++s) {
        const float dL = inL ? inL[s] : 0.0f;
        const float dR = inR ? inR[s] : 0.0f;
        const float extScL = scL ? scL[s] : dL;
        const float extScR = scR ? scR[s] : dR;

        float l = dL;
        float r = dR;

        if (soloIdx >= 0) {
            l = static_cast<float>(soloFilterL_.process(soloCoeffs, l));
            r = static_cast<float>(soloFilterR_.process(soloCoeffs, r));
        } else {
            for (size_t b = 0; b < kNumBands; ++b) {
                if (localBands[b].enabled) {
                    dsp_[b].processStereoSample(localBands[b], l, r, extScL, extScR, attCoeff, relCoeff, sr);
                }
            }
        }

        const float yL = std::isfinite((dL * dryMix + l * mix) * outLin) ? (dL * dryMix + l * mix) * outLin : 0.0f;
        const float yR = std::isfinite((dR * dryMix + r * mix) * outLin) ? (dR * dryMix + r * mix) * outLin : 0.0f;
        outL[s] = yL;
        outR[s] = yR;

        const size_t ri = wPos & (kSpectrumRingSize - 1u);
        specPreRing_[ri] = 0.5f * (dL + dR);
        specPostRing_[ri] = 0.5f * (yL + yR);
        specScRing_[ri] = 0.5f * (extScL + extScR);
        ++wPos;
    }

    specWritePos_.store(wPos, std::memory_order_release);
    for (size_t b = 0; b < kNumBands; ++b)
        params_[b].liveDynGainDb.store(dsp_[b].currentDynGainDb, std::memory_order_relaxed);
}

void DynamicEqNode::readBandSnapshot(std::array<DynEqBandSnapshot, kNumBands>& out) const noexcept
{
    for (size_t b = 0; b < kNumBands; ++b) {
        const auto& bp = params_[b];
        auto& dst = out[b];
        dst.params.enabled = bp.enabled.load(std::memory_order_relaxed);
        dst.params.type = static_cast<DynEqBandType>(bp.type.load(std::memory_order_relaxed));
        dst.params.freqHz = bp.freqHz.load(std::memory_order_relaxed);
        dst.params.gainDb = bp.gainDb.load(std::memory_order_relaxed);
        dst.params.q = bp.q.load(std::memory_order_relaxed);
        dst.params.dynRangeDb = bp.dynRangeDb.load(std::memory_order_relaxed);
        dst.params.dynThreshDb = bp.dynThreshDb.load(std::memory_order_relaxed);
        dst.params.stereoMode = static_cast<DynEqStereoMode>(bp.stereoMode.load(std::memory_order_relaxed));
        dst.params.solo = bp.solo.load(std::memory_order_relaxed);
        dst.params.slope = static_cast<DynEqSlope>(bp.slope.load(std::memory_order_relaxed));
        dst.activeDynGainDb = bp.liveDynGainDb.load(std::memory_order_relaxed);
    }
}

void DynamicEqNode::readGlobalParams(float& outGainDb, float& mix, bool& autoGain) const noexcept
{
    outGainDb = outGainDb_.load(std::memory_order_relaxed);
    mix = mix_.load(std::memory_order_relaxed);
    autoGain = autoGain_.load(std::memory_order_relaxed);
}

int DynamicEqNode::findNextFreeBand() const noexcept
{
    for (size_t b = 0; b < kNumBands; ++b) {
        if (!params_[b].enabled.load(std::memory_order_relaxed))
            return static_cast<int>(b);
    }
    return -1;
}

size_t DynamicEqNode::readSpectrumDb(
    DynEqSpectrumSource source,
    std::span<float> binsOut,
    float tiltDbPerOct) const noexcept
{
    if (binsOut.empty())
        return 0;
    const auto& ring = (source == DynEqSpectrumSource::Pre) ? specPreRing_
                     : (source == DynEqSpectrumSource::Sidechain) ? specScRing_
                     : specPostRing_;
    try {
        std::vector<std::complex<float>> fft(kSpectrumRingSize);
        const uint32_t wPos = specWritePos_.load(std::memory_order_acquire);
        for (size_t i = 0; i < kSpectrumRingSize; ++i) {
            const float x = ring[(wPos + i) & (kSpectrumRingSize - 1u)];
            const float win = 0.5f * (1.0f - std::cos(2.0f * static_cast<float>(kDynEqPi) * static_cast<float>(i)
                                                      / static_cast<float>(kSpectrumRingSize - 1u)));
            fft[i] = std::complex<float>(x * win, 0.0f);
        }
        radix2Fft(fft);

        const double sr = sampleRate_.load(std::memory_order_relaxed);
        const size_t half = kSpectrumRingSize / 2;
        const float norm = 2.0f / static_cast<float>(kSpectrumRingSize);
        const size_t outN = binsOut.size();
        for (size_t i = 0; i < outN; ++i) {
            const double t = static_cast<double>(i) / static_cast<double>(std::max<size_t>(1, outN - 1));
            const double freq = 20.0 * std::pow(1000.0, t);
            const size_t k = std::clamp(static_cast<size_t>(std::round(freq * static_cast<double>(kSpectrumRingSize) / sr)),
                                        size_t{1}, half - 1);
            const float mag = std::abs(fft[k]) * norm;
            const float tilt = tiltDbPerOct * static_cast<float>(std::log2(freq / 1000.0));
            binsOut[i] = std::clamp(20.0f * std::log10(std::max(mag, 1.0e-5f)) + tilt, -90.0f, 6.0f);
        }
        return outN;
    } catch (...) {
        return 0;
    }
}

void register_flt_dynamic_eq_24(NodeRegistry& reg)
{
    reg.registerType<DynamicEqNode>("Dynamic EQ 24", "Filters");
}

} // namespace plugit::nodes
