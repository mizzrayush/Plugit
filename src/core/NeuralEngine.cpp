#include "plugit/core/dsp/NeuralModelLoader.h"
#include "plugit/core/dsp/AudioFileDecoder.h"
#include "plugit/core/dsp/DspMath.h"
#include <RTNeural/RTNeural.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <limits>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace plugit::core::dsp {
namespace {

using Json = nlohmann::json;

enum class NeuralActivation : uint8_t {
    Tanh = 0,
    FastTanh,
    Sigmoid,
    ReLU,
    LeakyReLU,
    Hardtanh,
    SiLU,
    GELU,
    PReLU,
    Linear,
};

inline float fastTanhApprox(float x) noexcept
{
    return std::tanh(std::clamp(x, -12.0f, 12.0f));
}

inline float padeTanhApprox(float x) noexcept
{
    const float c = std::clamp(x, -4.97f, 4.97f);
    const float x2 = c * c;
    return c * (27.0f + x2) / (27.0f + 9.0f * x2);
}

inline float fastSigmoid(float x) noexcept
{
    const float c = std::clamp(x, -16.0f, 16.0f);
    return 1.0f / (1.0f + std::exp(-c));
}

[[nodiscard]] inline NeuralActivation parseNeuralActivation(const std::string& act) noexcept
{
    if (act == "Tanh" || act == "tanh") return NeuralActivation::Tanh;
    if (act == "FastTanh" || act == "fast_tanh" || act == "Fasttanh") return NeuralActivation::FastTanh;
    if (act == "Sigmoid" || act == "sigmoid") return NeuralActivation::Sigmoid;
    if (act == "ReLU" || act == "relu") return NeuralActivation::ReLU;
    if (act == "LeakyReLU" || act == "leaky_relu") return NeuralActivation::LeakyReLU;
    if (act == "Hardtanh" || act == "hardtanh" || act == "HardTanh") return NeuralActivation::Hardtanh;
    if (act == "SiLU" || act == "silu" || act == "Swish" || act == "swish") return NeuralActivation::SiLU;
    if (act == "GELU" || act == "gelu") return NeuralActivation::GELU;
    if (act == "PReLU" || act == "prelu") return NeuralActivation::PReLU;
    return NeuralActivation::Linear;
}

inline float applyActivationEnum(float x, NeuralActivation act, float negativeSlope = 0.25f) noexcept
{
    switch (act) {
    case NeuralActivation::Tanh:      return fastTanhApprox(x);
    case NeuralActivation::FastTanh:  return padeTanhApprox(x);
    case NeuralActivation::Sigmoid:   return fastSigmoid(x);
    case NeuralActivation::ReLU:      return x > 0.0f ? x : 0.0f;
    case NeuralActivation::LeakyReLU: return x > 0.0f ? x : 0.01f * x;
    case NeuralActivation::Hardtanh:  return std::clamp(x, -1.0f, 1.0f);
    case NeuralActivation::SiLU:      return x * fastSigmoid(x);
    case NeuralActivation::GELU: {
        constexpr float kSqrt2OverPi = 0.7978845608f;
        const float c = std::clamp(x, -12.0f, 12.0f);
        const float inner = kSqrt2OverPi * (c + 0.044715f * c * c * c);
        return 0.5f * x * (1.0f + std::tanh(std::clamp(inner, -12.0f, 12.0f)));
    }
    case NeuralActivation::PReLU:     return x > 0.0f ? x : negativeSlope * x;
    case NeuralActivation::Linear:
    default:                          return x;
    }
}

bool extractAndValidateWeights(const Json& jWeights, std::vector<float>& out, std::string& errOut)
{
    if (!jWeights.is_array() || jWeights.empty()) {
        errOut = "Neural model JSON missing non-empty 'weights' array.";
        return false;
    }
    if (jWeights.size() > 8000000u) {
        errOut = "Neural model 'weights' exceeds 8M parameter limit.";
        return false;
    }
    out.clear();
    out.reserve(jWeights.size());
    for (size_t i = 0; i < jWeights.size(); ++i) {
        if (!jWeights[i].is_number()) {
            errOut = "Non-numeric entry in 'weights' at index " + std::to_string(i) + ".";
            return false;
        }
        const float w = jWeights[i].get<float>();
        if (!std::isfinite(w)) {
            errOut = "Non-finite NaN/Inf weight at index " + std::to_string(i) + ".";
            return false;
        }
        out.push_back(w);
    }
    return true;
}

void parseCommonMetadata(const Json& j, std::string_view nameHint, NeuralModelMetadata& meta)
{
    meta.modelName = std::string(nameHint);
    if (meta.modelName.empty() && j.contains("metadata") && j["metadata"].is_object()) {
        const auto& m = j["metadata"];
        if (m.contains("name") && m["name"].is_string())
            meta.modelName = m["name"].get<std::string>();
    }
    if (meta.modelName.empty())
        meta.modelName = "Neural Model";

    if (j.contains("sample_rate") && j["sample_rate"].is_number()) {
        const double sr = j["sample_rate"].get<double>();
        if (std::isfinite(sr) && sr >= 8000.0 && sr <= 384000.0)
            meta.sampleRate = sr;
    }

    if (j.contains("metadata") && j["metadata"].is_object()) {
        const auto& m = j["metadata"];
        if (m.contains("input_level_dbu") && m["input_level_dbu"].is_number()) {
            meta.hasCalibration = true;
            meta.inputLevelDbu = m["input_level_dbu"].get<double>();
        }
        if (m.contains("output_level_dbu") && m["output_level_dbu"].is_number()) {
            meta.hasCalibration = true;
            meta.outputLevelDbu = m["output_level_dbu"].get<double>();
        }
        if (m.contains("loudness") && m["loudness"].is_number())
            meta.loudness = m["loudness"].get<double>();
    }
}

// ============================================================================
// 1. WaveNet NAM Engine (pre-allocated dilated causal ring buffers, 0 RT alloc)
// ============================================================================
class WaveNetNeuralEngine final : public INeuralEngine {
public:
    struct Layer {
        int channels = 1;
        int conditionSize = 1;
        int kernelSize = 1;
        int dilation = 1;
        bool gated = false;
        NeuralActivation activation = NeuralActivation::Tanh;

        // Reordered on load from PyTorch [convOutCh][channels][kernelSize] -> [kernelSize][convOutCh][channels]
        std::vector<float> convW;   // [kernelSize][convOutCh][channels]
        std::vector<float> convB;   // [convOutCh]
        std::vector<float> condW;   // [convOutCh][conditionSize]
        std::vector<float> oneXoneW;// [channels][channels]
        std::vector<float> oneXoneB;// [channels]

        size_t ringStride = 1;
        std::vector<float> ring;
        size_t writePos = 0;
        std::vector<float> zBuf;
        std::vector<float> actBuf;
        std::vector<float> nextResidBuf;
    };

    struct LayerArray {
        int inputSize = 1;
        int conditionSize = 1;
        int headSize = 1;
        int channels = 1;
        bool headBias = false;
        std::vector<float> rechannelW; // [channels][inputSize]
        std::vector<float> headRechannelW; // [headSize][channels]
        std::vector<float> headRechannelB; // [headSize] (if headBias)
        std::vector<Layer> layers;
        std::vector<float> inChanBuf;
        std::vector<float> outChanBuf;
    };

    bool build(const Json& j, NeuralModelMetadata& meta, std::string& errOut)
    {
        if (!j.contains("config") || !j["config"].is_object()) {
            errOut = "WaveNet .nam missing 'config' object.";
            return false;
        }
        const auto& cfg = j["config"];
        if (!cfg.contains("layers") || !cfg["layers"].is_array() || cfg["layers"].empty()) {
            errOut = "WaveNet .nam missing non-empty 'config.layers' array.";
            return false;
        }

        std::vector<float> weights;
        if (!extractAndValidateWeights(j.contains("weights") ? j["weights"] : Json{}, weights, errOut))
            return false;

        meta.architecture = "WaveNet";
        meta.archKind = NeuralArchKind::WaveNet;
        meta.weightCount = weights.size();

        size_t cursor = 0;
        auto consume = [&](std::vector<float>& dst, size_t n, const char* what) -> bool {
            if (cursor + n > weights.size()) {
                errOut = std::string("WaveNet weight underflow reading ") + what
                       + " (need " + std::to_string(cursor + n) + ", have " + std::to_string(weights.size()) + ").";
                return false;
            }
            dst.assign(weights.begin() + static_cast<std::ptrdiff_t>(cursor),
                       weights.begin() + static_cast<std::ptrdiff_t>(cursor + n));
            cursor += n;
            return true;
        };

        size_t totalLayers = 0;
        int maxHeadBuf = 1;

        for (const auto& jArr : cfg["layers"]) {
            if (!jArr.is_object()) {
                errOut = "WaveNet layer-array entry is not an object.";
                return false;
            }
            LayerArray arr;
            arr.inputSize = jArr.value("input_size", 1);
            arr.conditionSize = jArr.value("condition_size", 1);
            arr.headSize = jArr.value("head_size", 1);
            arr.channels = jArr.value("channels", 1);
            const int kernelSize = jArr.value("kernel_size", 3);
            const bool gated = jArr.value("gated", false);
            arr.headBias = jArr.value("head_bias", false);
            const std::string act = jArr.value("activation", std::string("Tanh"));

            if (arr.inputSize <= 0 || arr.conditionSize <= 0 || arr.headSize <= 0
                || arr.channels <= 0 || arr.channels > 128 || kernelSize <= 0 || kernelSize > 64) {
                errOut = "WaveNet layer dimensions out of valid range.";
                return false;
            }
            if (!jArr.contains("dilations") || !jArr["dilations"].is_array() || jArr["dilations"].empty()) {
                errOut = "WaveNet layer array missing 'dilations' array.";
                return false;
            }

            if (!consume(arr.rechannelW, static_cast<size_t>(arr.channels * arr.inputSize), "rechannel"))
                return false;

            const int convOutCh = gated ? (arr.channels * 2) : arr.channels;
            for (const auto& jDil : jArr["dilations"]) {
                if (!jDil.is_number_integer()) {
                    errOut = "Invalid dilation value in WaveNet layer.";
                    return false;
                }
                const int d = jDil.get<int>();
                if (d <= 0 || d > 8192) {
                    errOut = "WaveNet dilation out of range: " + std::to_string(d);
                    return false;
                }
                Layer ly;
                ly.channels = arr.channels;
                ly.conditionSize = arr.conditionSize;
                ly.kernelSize = kernelSize;
                ly.dilation = d;
                ly.gated = gated;
                ly.activation = parseNeuralActivation(act);

                std::vector<float> rawConvW;
                if (!consume(rawConvW, static_cast<size_t>(convOutCh * kernelSize * arr.channels), "convW"))
                    return false;
                // PyTorch Conv1d serializes [convOutCh][channels][kernelSize]; transpose once to [kernelSize][convOutCh][channels].
                ly.convW.resize(rawConvW.size(), 0.0f);
                const size_t chSz = static_cast<size_t>(arr.channels);
                const size_t kSz = static_cast<size_t>(kernelSize);
                const size_t ocSz = static_cast<size_t>(convOutCh);
                for (size_t oc = 0; oc < ocSz; ++oc) {
                    for (size_t ic = 0; ic < chSz; ++ic) {
                        for (size_t k = 0; k < kSz; ++k) {
                            ly.convW[(k * ocSz + oc) * chSz + ic] = rawConvW[(oc * chSz + ic) * kSz + k];
                        }
                    }
                }
                if (!consume(ly.convB, static_cast<size_t>(convOutCh), "convB"))
                    return false;
                if (!consume(ly.condW, static_cast<size_t>(convOutCh * arr.conditionSize), "condW"))
                    return false;
                if (!consume(ly.oneXoneW, static_cast<size_t>(arr.channels * arr.channels), "1x1W"))
                    return false;
                if (!consume(ly.oneXoneB, static_cast<size_t>(arr.channels), "1x1B"))
                    return false;

                ly.ringStride = static_cast<size_t>(kernelSize) * static_cast<size_t>(d);
                ly.ring.assign(ly.ringStride * static_cast<size_t>(arr.channels), 0.0f);
                ly.zBuf.assign(static_cast<size_t>(convOutCh), 0.0f);
                ly.actBuf.assign(static_cast<size_t>(arr.channels), 0.0f);
                ly.nextResidBuf.assign(static_cast<size_t>(arr.channels), 0.0f);
                arr.layers.push_back(std::move(ly));
                ++totalLayers;
            }

            if (!consume(arr.headRechannelW, static_cast<size_t>(arr.headSize * arr.channels), "headRechannelW"))
                return false;
            if (arr.headBias) {
                if (!consume(arr.headRechannelB, static_cast<size_t>(arr.headSize), "headRechannelB"))
                    return false;
            }

            arr.inChanBuf.assign(static_cast<size_t>(arr.channels), 0.0f);
            arr.outChanBuf.assign(static_cast<size_t>(arr.channels), 0.0f);
            maxHeadBuf = std::max({maxHeadBuf, arr.channels, arr.headSize, arr.inputSize});
            arrays_.push_back(std::move(arr));
        }

        if (cursor + 1 > weights.size()) {
            errOut = "WaveNet weights missing final 'head_scale' scalar.";
            return false;
        }
        headScale_ = weights[cursor++];
        if (cursor != weights.size()) {
            errOut = "WaveNet weights size mismatch: expected " + std::to_string(cursor)
                   + ", found " + std::to_string(weights.size()) + ".";
            return false;
        }

        headAccum_.assign(static_cast<size_t>(maxHeadBuf), 0.0f);
        nextHeadAccum_.assign(static_cast<size_t>(maxHeadBuf), 0.0f);
        meta.layerCount = totalLayers;
        metadata_ = meta;
        return true;
    }

    void reset() noexcept override
    {
        for (auto& arr : arrays_) {
            for (auto& ly : arr.layers) {
                std::fill(ly.ring.begin(), ly.ring.end(), 0.0f);
                ly.writePos = 0;
            }
        }
    }

    float processSample(float x) noexcept override
    {
        const float cond = std::clamp(sanitizeSample(x), -8.0f, 8.0f);
        std::fill(headAccum_.begin(), headAccum_.end(), 0.0f);
        float layerInputScalar = cond;

        for (size_t aIdx = 0; aIdx < arrays_.size(); ++aIdx) {
            auto& arr = arrays_[aIdx];
            const size_t ch = static_cast<size_t>(arr.channels);

            // Rechannel input -> arr.inChanBuf
            for (size_t c = 0; c < ch; ++c) {
                float acc = 0.0f;
                for (int i = 0; i < arr.inputSize; ++i) {
                    const float srcVal = (aIdx == 0) ? layerInputScalar : headAccum_[static_cast<size_t>(i)];
                    acc += arr.rechannelW[c * static_cast<size_t>(arr.inputSize) + static_cast<size_t>(i)] * srcVal;
                }
                arr.inChanBuf[c] = acc;
            }

            // Copy initial head input into nextHeadAccum_
            std::fill(nextHeadAccum_.begin(), nextHeadAccum_.end(), 0.0f);
            for (size_t c = 0; c < ch && c < headAccum_.size(); ++c)
                nextHeadAccum_[c] = (aIdx > 0) ? headAccum_[c] : 0.0f;

            for (auto& ly : arr.layers) {
                // Push current residual into dilated circular history
                float* slotPtr = &ly.ring[ly.writePos * ch];
                std::copy_n(arr.inChanBuf.data(), ch, slotPtr);

                const int convOutCh = ly.gated ? (ly.channels * 2) : ly.channels;
                for (int oc = 0; oc < convOutCh; ++oc)
                    ly.zBuf[static_cast<size_t>(oc)] = ly.convB[static_cast<size_t>(oc)]
                        + ly.condW[static_cast<size_t>(oc * ly.conditionSize)] * cond;

                // Causal dilated kernel: k = 0..(K-1), where k = K-1 is newest sample (delay = 0)
                for (int k = 0; k < ly.kernelSize; ++k) {
                    const size_t delay = static_cast<size_t>((ly.kernelSize - 1 - k) * ly.dilation);
                    const size_t rIdx = (ly.writePos + ly.ringStride - delay) % ly.ringStride;
                    const float* tapIn = &ly.ring[rIdx * ch];
                    const float* wK = &ly.convW[static_cast<size_t>(k) * static_cast<size_t>(convOutCh) * ch];
                    for (int oc = 0; oc < convOutCh; ++oc) {
                        const float* wRow = &wK[static_cast<size_t>(oc) * ch];
                        float dot = 0.0f;
                        for (size_t ic = 0; ic < ch; ++ic)
                            dot += wRow[ic] * tapIn[ic];
                        ly.zBuf[static_cast<size_t>(oc)] += dot;
                    }
                }

                ly.writePos = (ly.writePos + 1u) % ly.ringStride;

                if (ly.gated) {
                    for (size_t c = 0; c < ch; ++c)
                        ly.actBuf[c] = applyActivationEnum(ly.zBuf[c], ly.activation) * fastSigmoid(ly.zBuf[ch + c]);
                } else {
                    for (size_t c = 0; c < ch; ++c)
                        ly.actBuf[c] = applyActivationEnum(ly.zBuf[c], ly.activation);
                }

                // Accumulate into head sum + 1x1 residual projection -> next layer
                for (size_t c = 0; c < ch; ++c) {
                    nextHeadAccum_[c] += ly.actBuf[c];
                    const float* rRow = &ly.oneXoneW[c * ch];
                    float dot = ly.oneXoneB[c];
                    for (size_t ic = 0; ic < ch; ++ic)
                        dot += rRow[ic] * ly.actBuf[ic];
                    arr.inChanBuf[c] += dot;
                }
            }

            // Head rechannel projection
            for (int hc = 0; hc < arr.headSize; ++hc) {
                float acc = arr.headBias ? arr.headRechannelB[static_cast<size_t>(hc)] : 0.0f;
                const float* hRow = &arr.headRechannelW[static_cast<size_t>(hc) * ch];
                for (size_t ic = 0; ic < ch; ++ic)
                    acc += hRow[ic] * nextHeadAccum_[ic];
                headAccum_[static_cast<size_t>(hc)] = acc;
            }
        }

        return sanitizeSample(headAccum_[0] * headScale_);
    }

    [[nodiscard]] double expectedSampleRate() const noexcept override { return metadata_.sampleRate; }
    [[nodiscard]] const NeuralModelMetadata& metadata() const noexcept override { return metadata_; }

private:
    std::vector<LayerArray> arrays_;
    std::vector<float> headAccum_;
    std::vector<float> nextHeadAccum_;
    float headScale_ = 1.0f;
    NeuralModelMetadata metadata_;
};

// ============================================================================
// 2. LSTM NAM Engine backed by RTNeural::LSTMLayer<float> + Dense<float>
// ============================================================================
class LstmNeuralEngine final : public INeuralEngine {
public:
    bool build(const Json& j, NeuralModelMetadata& meta, std::string& errOut)
    {
        if (!j.contains("config") || !j["config"].is_object()) {
            errOut = "LSTM .nam missing 'config' object.";
            return false;
        }
        const auto& cfg = j["config"];
        const int numLayers = cfg.value("num_layers", 1);
        const int inputSize = cfg.value("input_size", 1);
        const int hiddenSize = cfg.value("hidden_size", 0);
        if (numLayers <= 0 || numLayers > 8 || inputSize <= 0 || hiddenSize <= 0 || hiddenSize > 256) {
            errOut = "LSTM .nam layer dimensions out of valid range.";
            return false;
        }

        std::vector<float> weights;
        if (!extractAndValidateWeights(j.contains("weights") ? j["weights"] : Json{}, weights, errOut))
            return false;

        meta.architecture = "LSTM";
        meta.archKind = NeuralArchKind::LSTM;
        meta.layerCount = static_cast<size_t>(numLayers);
        meta.weightCount = weights.size();

        size_t cursor = 0;
        for (int l = 0; l < numLayers; ++l) {
            const int inDim = (l == 0) ? inputSize : hiddenSize;
            const int numGates = 4 * hiddenSize;
            const size_t matCount = static_cast<size_t>(numGates) * static_cast<size_t>(inDim + hiddenSize);
            const size_t biasCount = static_cast<size_t>(numGates);
            if (cursor + matCount + biasCount > weights.size()) {
                errOut = "LSTM .nam weight underflow on layer " + std::to_string(l) + ".";
                return false;
            }

            std::vector<std::vector<float>> wVals(static_cast<size_t>(inDim),
                                                  std::vector<float>(static_cast<size_t>(numGates), 0.0f));
            std::vector<std::vector<float>> uVals(static_cast<size_t>(hiddenSize),
                                                  std::vector<float>(static_cast<size_t>(numGates), 0.0f));
            for (int r = 0; r < numGates; ++r) {
                for (int c = 0; c < inDim; ++c)
                    wVals[static_cast<size_t>(c)][static_cast<size_t>(r)] = weights[cursor++];
                for (int c = 0; c < hiddenSize; ++c)
                    uVals[static_cast<size_t>(c)][static_cast<size_t>(r)] = weights[cursor++];
            }
            std::vector<float> bVals(static_cast<size_t>(numGates), 0.0f);
            for (int r = 0; r < numGates; ++r)
                bVals[static_cast<size_t>(r)] = weights[cursor++];

            auto lstm = std::make_unique<RTNeural::LSTMLayer<float>>(inDim, hiddenSize);
            lstm->setWVals(wVals);
            lstm->setUVals(uVals);
            lstm->setBVals(bVals);
            lstm->reset();
            layers_.push_back(std::move(lstm));
        }

        const size_t headNeed = static_cast<size_t>(hiddenSize) + 1u;
        if (cursor + headNeed != weights.size()) {
            errOut = "LSTM .nam weight count mismatch for output head.";
            return false;
        }
        head_ = std::make_unique<RTNeural::Dense<float>>(hiddenSize, 1);
        std::vector<std::vector<float>> headW(1, std::vector<float>(static_cast<size_t>(hiddenSize), 0.0f));
        for (int c = 0; c < hiddenSize; ++c)
            headW[0][static_cast<size_t>(c)] = weights[cursor++];
        float headB[1] = {weights[cursor++]};
        head_->setWeights(headW);
        head_->setBias(headB);

        scratchA_.assign(static_cast<size_t>(hiddenSize), 0.0f);
        scratchB_.assign(static_cast<size_t>(hiddenSize), 0.0f);
        metadata_ = meta;
        return true;
    }

    void reset() noexcept override
    {
        for (auto& l : layers_)
            l->reset();
        std::fill(scratchA_.begin(), scratchA_.end(), 0.0f);
        std::fill(scratchB_.begin(), scratchB_.end(), 0.0f);
    }

    float processSample(float x) noexcept override
    {
        float inVal[1] = {std::clamp(sanitizeSample(x), -8.0f, 8.0f)};
        const float* curIn = inVal;
        float* curOut = scratchA_.data();
        for (size_t i = 0; i < layers_.size(); ++i) {
            curOut = (i % 2 == 0) ? scratchA_.data() : scratchB_.data();
            layers_[i]->forward(curIn, curOut);
            curIn = curOut;
        }
        float y = 0.0f;
        head_->forward(curIn, &y);
        return sanitizeSample(y);
    }

    [[nodiscard]] double expectedSampleRate() const noexcept override { return metadata_.sampleRate; }
    [[nodiscard]] const NeuralModelMetadata& metadata() const noexcept override { return metadata_; }

private:
    std::vector<std::unique_ptr<RTNeural::LSTMLayer<float>>> layers_;
    std::unique_ptr<RTNeural::Dense<float>> head_;
    std::vector<float> scratchA_;
    std::vector<float> scratchB_;
    NeuralModelMetadata metadata_;
};

// ============================================================================
// 3. Conv1D NAM Engine (pre-allocated dilated Conv1D stack + residual)
// ============================================================================
class Conv1DNeuralEngine final : public INeuralEngine {
public:
    struct Block {
        int inCh = 1;
        int outCh = 1;
        int kernelSize = 1;
        int dilation = 1;
        NeuralActivation activation = NeuralActivation::Tanh;
        std::vector<float> weight; // [kernelSize][outCh][inCh]
        std::vector<float> bias;   // [outCh]
        size_t ringStride = 1;
        std::vector<float> ring;
        size_t wr = 0;
        std::vector<float> outBuf;
    };

    bool build(const Json& j, NeuralModelMetadata& meta, std::string& errOut)
    {
        if (!j.contains("config") || !j["config"].is_object()) {
            errOut = "Conv1D .nam missing 'config' object.";
            return false;
        }
        const auto& cfg = j["config"];
        const int channels = cfg.value("channels", 0);
        const int numBlocks = cfg.value("num_blocks", 1);
        const int kernelSize = cfg.value("kernel_size", 3);
        const std::string act = cfg.value("activation", std::string("Tanh"));
        if (channels <= 0 || channels > 128 || numBlocks <= 0 || numBlocks > 16 || kernelSize <= 0 || kernelSize > 64) {
            errOut = "Conv1D .nam dimensions out of valid range.";
            return false;
        }
        std::vector<int> dilations;
        if (cfg.contains("dilations") && cfg["dilations"].is_array() && !cfg["dilations"].empty()) {
            for (const auto& d : cfg["dilations"])
                dilations.push_back(std::max(1, d.get<int>()));
        } else {
            for (int b = 0; b < numBlocks; ++b)
                dilations.push_back(1 << std::min(b, 10));
        }

        std::vector<float> weights;
        if (!extractAndValidateWeights(j.contains("weights") ? j["weights"] : Json{}, weights, errOut))
            return false;

        meta.architecture = "Conv1D";
        meta.archKind = NeuralArchKind::Conv1D;
        meta.layerCount = dilations.size();
        meta.weightCount = weights.size();

        size_t cursor = 0;
        for (size_t i = 0; i < dilations.size(); ++i) {
            Block blk;
            blk.inCh = (i == 0) ? 1 : channels;
            blk.outCh = channels;
            blk.kernelSize = kernelSize;
            blk.dilation = dilations[i];
            blk.activation = parseNeuralActivation(act);
            const size_t wn = static_cast<size_t>(blk.outCh * blk.kernelSize * blk.inCh);
            const size_t bn = static_cast<size_t>(blk.outCh);
            if (cursor + wn + bn > weights.size()) {
                errOut = "Conv1D .nam weight underflow.";
                return false;
            }
            blk.weight.assign(wn, 0.0f);
            for (int oc = 0; oc < blk.outCh; ++oc) {
                for (int ic = 0; ic < blk.inCh; ++ic) {
                    for (int k = 0; k < blk.kernelSize; ++k) {
                        blk.weight[(static_cast<size_t>(k * blk.outCh + oc)) * static_cast<size_t>(blk.inCh)
                                   + static_cast<size_t>(ic)]
                            = weights[cursor++];
                    }
                }
            }
            blk.bias.assign(weights.begin() + static_cast<std::ptrdiff_t>(cursor),
                            weights.begin() + static_cast<std::ptrdiff_t>(cursor + bn));
            cursor += bn;
            blk.ringStride = static_cast<size_t>(blk.kernelSize * blk.dilation);
            blk.ring.assign(blk.ringStride * static_cast<size_t>(blk.inCh), 0.0f);
            blk.outBuf.assign(static_cast<size_t>(blk.outCh), 0.0f);
            blocks_.push_back(std::move(blk));
        }

        if (cursor + static_cast<size_t>(channels) + 1u != weights.size()) {
            errOut = "Conv1D .nam output head weight count mismatch.";
            return false;
        }
        headW_.assign(weights.begin() + static_cast<std::ptrdiff_t>(cursor),
                      weights.begin() + static_cast<std::ptrdiff_t>(cursor + static_cast<size_t>(channels)));
        cursor += static_cast<size_t>(channels);
        headB_ = weights[cursor];
        metadata_ = meta;
        return true;
    }

    void reset() noexcept override
    {
        for (auto& b : blocks_) {
            std::fill(b.ring.begin(), b.ring.end(), 0.0f);
            b.wr = 0;
        }
    }

    float processSample(float x) noexcept override
    {
        float scalarIn = std::clamp(sanitizeSample(x), -8.0f, 8.0f);
        const float* inPtr = &scalarIn;
        for (size_t i = 0; i < blocks_.size(); ++i) {
            auto& b = blocks_[i];
            std::copy_n(inPtr, static_cast<size_t>(b.inCh), &b.ring[b.wr * static_cast<size_t>(b.inCh)]);
            for (int oc = 0; oc < b.outCh; ++oc) {
                float acc = b.bias[static_cast<size_t>(oc)];
                for (int k = 0; k < b.kernelSize; ++k) {
                    const size_t delay = static_cast<size_t>((b.kernelSize - 1 - k) * b.dilation);
                    const size_t rIdx = (b.wr + b.ringStride - delay) % b.ringStride;
                    const float* tap = &b.ring[rIdx * static_cast<size_t>(b.inCh)];
                    const float* wr = &b.weight[(static_cast<size_t>(k * b.outCh + oc)) * static_cast<size_t>(b.inCh)];
                    for (int ic = 0; ic < b.inCh; ++ic)
                        acc += wr[ic] * tap[ic];
                }
                b.outBuf[static_cast<size_t>(oc)] = applyActivationEnum(acc, b.activation);
            }
            b.wr = (b.wr + 1u) % b.ringStride;
            inPtr = b.outBuf.data();
        }
        float y = headB_;
        for (size_t c = 0; c < headW_.size(); ++c)
            y += headW_[c] * inPtr[c];
        return sanitizeSample(y);
    }

    [[nodiscard]] double expectedSampleRate() const noexcept override { return metadata_.sampleRate; }
    [[nodiscard]] const NeuralModelMetadata& metadata() const noexcept override { return metadata_; }

private:
    std::vector<Block> blocks_;
    std::vector<float> headW_;
    float headB_ = 0.0f;
    NeuralModelMetadata metadata_;
};

// ============================================================================
// 4. Sequential RTNeural / Keras JSON & AIDA-X `.aidax` Engine
// ============================================================================
class RtNeuralSequentialEngine final : public INeuralEngine {
public:
    bool buildFromRtNeuralJson(const Json& j, NeuralModelMetadata& meta, std::string& errOut)
    {
        if (!j.contains("in_shape") || !j.contains("layers") || !j["layers"].is_array() || j["layers"].empty()) {
            errOut = "RTNeural JSON missing 'in_shape' or 'layers'.";
            return false;
        }
        try {
            model_ = RTNeural::json_parser::parseJson<float>(j, false);
            if (!model_) {
                errOut = "RTNeural::parseJson returned null model.";
                return false;
            }
            model_->reset();
            meta.architecture = "RTNeural";
            meta.archKind = NeuralArchKind::RTNeural;
            meta.layerCount = j["layers"].size();
            metadata_ = meta;
            return true;
        } catch (const std::exception& e) {
            errOut = std::string("RTNeural JSON parse failed: ") + e.what();
            return false;
        }
    }

    bool buildFromAidaX(const Json& j, NeuralModelMetadata& meta, std::string& errOut)
    {
        if (!j.contains("model_data") || !j["model_data"].is_object() || !j.contains("state_dict") || !j["state_dict"].is_object()) {
            errOut = "AIDA-X .aidax missing 'model_data' or 'state_dict'.";
            return false;
        }
        const auto& md = j["model_data"];
        const auto& sd = j["state_dict"];
        const std::string unit = md.value("unit_type", std::string("LSTM"));
        const int hidden = md.value("hidden_size", 0);
        const int inputSize = md.value("input_size", 1);
        inSkip_ = md.value("in_skip", 1);
        if (hidden <= 0 || hidden > 256 || inputSize <= 0 || inputSize > 8) {
            errOut = "AIDA-X hidden/input size out of range.";
            return false;
        }

        try {
            if (unit == "GRU") {
                aidaGru_ = std::make_unique<RTNeural::GRULayer<float>>(inputSize, hidden);
                RTNeural::torch_helpers::loadGRU<float>(sd, "rec.", *aidaGru_, true, 0);
                aidaGru_->reset();
            } else {
                aidaLstm_ = std::make_unique<RTNeural::LSTMLayer<float>>(inputSize, hidden);
                RTNeural::torch_helpers::loadLSTM<float>(sd, "rec.", *aidaLstm_, true, 0);
                aidaLstm_->reset();
            }
            aidaHead_ = std::make_unique<RTNeural::Dense<float>>(hidden, 1);
            RTNeural::torch_helpers::loadDense<float>(sd, "lin.", *aidaHead_, true);
            aidaScratch_.assign(static_cast<size_t>(hidden), 0.0f);
            meta.architecture = std::string("AIDA-X/") + unit;
            meta.archKind = NeuralArchKind::AidaX;
            meta.layerCount = 2;
            metadata_ = meta;
            return true;
        } catch (const std::exception& e) {
            errOut = std::string("AIDA-X weight load error: ") + e.what();
            return false;
        }
    }

    void reset() noexcept override
    {
        if (model_) model_->reset();
        if (aidaLstm_) aidaLstm_->reset();
        if (aidaGru_) aidaGru_->reset();
    }

    float processSample(float x) noexcept override
    {
        const float xc = std::clamp(sanitizeSample(x), -8.0f, 8.0f);
        if (model_) {
            const float inArr[8] = {xc, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
            return sanitizeSample(model_->forward(inArr));
        }
        float out = 0.0f;
        const float inArr[8] = {xc, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
        if (aidaLstm_)
            aidaLstm_->forward(inArr, aidaScratch_.data());
        else if (aidaGru_)
            aidaGru_->forward(inArr, aidaScratch_.data());
        if (aidaHead_)
            aidaHead_->forward(aidaScratch_.data(), &out);
        if (inSkip_ > 0)
            out += xc;
        return sanitizeSample(out);
    }

    [[nodiscard]] double expectedSampleRate() const noexcept override { return metadata_.sampleRate; }
    [[nodiscard]] const NeuralModelMetadata& metadata() const noexcept override { return metadata_; }

private:
    std::unique_ptr<RTNeural::Model<float>> model_;
    std::unique_ptr<RTNeural::LSTMLayer<float>> aidaLstm_;
    std::unique_ptr<RTNeural::GRULayer<float>> aidaGru_;
    std::unique_ptr<RTNeural::Dense<float>> aidaHead_;
    std::vector<float> aidaScratch_;
    int inSkip_ = 1;
    NeuralModelMetadata metadata_;
};

} // namespace

NeuralParseResult NeuralModelLoader::loadFromJsonText(std::string_view jsonText, std::string_view nameHint)
{
    NeuralParseResult res;
    if (jsonText.empty()) {
        res.errorMessage = "Empty neural model payload.";
        return res;
    }

    Json j;
    try {
        j = Json::parse(jsonText.begin(), jsonText.end());
    } catch (const std::exception& e) {
        res.errorMessage = std::string("Malformed neural JSON: ") + e.what();
        return res;
    }

    if (!j.is_object()) {
        res.errorMessage = "Neural JSON root must be an object.";
        return res;
    }

    parseCommonMetadata(j, nameHint, res.metadata);

    const std::string arch = j.contains("architecture") && j["architecture"].is_string()
        ? j["architecture"].get<std::string>() : std::string{};

    if (arch == "WaveNet") {
        auto eng = std::make_shared<WaveNetNeuralEngine>();
        if (!eng->build(j, res.metadata, res.errorMessage))
            return res;
        res.engine = std::move(eng);
        res.valid = true;
        return res;
    }

    if (arch == "LSTM") {
        auto eng = std::make_shared<LstmNeuralEngine>();
        if (!eng->build(j, res.metadata, res.errorMessage))
            return res;
        res.engine = std::move(eng);
        res.valid = true;
        return res;
    }

    if (arch == "Conv1D" || arch == "ConvNet") {
        auto eng = std::make_shared<Conv1DNeuralEngine>();
        if (!eng->build(j, res.metadata, res.errorMessage))
            return res;
        res.engine = std::move(eng);
        res.valid = true;
        return res;
    }

    if (j.contains("model_data") && j.contains("state_dict")) {
        auto eng = std::make_shared<RtNeuralSequentialEngine>();
        if (!eng->buildFromAidaX(j, res.metadata, res.errorMessage))
            return res;
        res.engine = std::move(eng);
        res.valid = true;
        return res;
    }

    if (j.contains("in_shape") && j.contains("layers")) {
        auto eng = std::make_shared<RtNeuralSequentialEngine>();
        if (!eng->buildFromRtNeuralJson(j, res.metadata, res.errorMessage))
            return res;
        res.engine = std::move(eng);
        res.valid = true;
        return res;
    }

    res.errorMessage = arch.empty()
        ? "Unsupported neural model JSON schema (expected .nam, .aidax, or RTNeural layers)."
        : ("Unsupported neural model architecture: " + arch);
    return res;
}

NeuralParseResult NeuralModelLoader::loadFromFile(std::string_view utf8Path)
{
    NeuralParseResult res;
    const auto p = utf8ToPath(utf8Path);
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs) {
        res.errorMessage = "Unable to open neural model file: " + std::string(utf8Path);
        return res;
    }
    std::ostringstream ss;
    ss << ifs.rdbuf();
    const auto hint = pathToUtf8(p.stem());
    return loadFromJsonText(ss.str(), hint);
}

} // namespace plugit::core::dsp
