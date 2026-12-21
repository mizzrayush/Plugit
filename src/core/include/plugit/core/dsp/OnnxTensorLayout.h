#pragma once
#include <cstdint>
#include <sstream>
#include <string>
#include <vector>

namespace plugit::core::dsp {

enum class OnnxIoKind : uint8_t {
    None = 0,
    Audio = 1,
    CvVector = 2,
    Error = 3,
};

struct OnnxIoLayout {
    bool valid = false;
    OnnxIoKind kind = OnnxIoKind::None;
    std::vector<int64_t> inputShape;
    std::vector<int64_t> outputShape;
    size_t inputElementCount = 0;
    size_t outputElementCount = 0;
    uint32_t cvOutCount = 0;
    std::string summary;
    std::string errorMessage;
};

inline std::string formatOnnxShape(const std::vector<int64_t>& shape)
{
    std::ostringstream os;
    os << '[';
    for (size_t i = 0; i < shape.size(); ++i) {
        if (i > 0) os << ',';
        os << shape[i];
    }
    os << ']';
    return os.str();
}

// Pure header-only shape resolver with zero ORT/JUCE dependencies.
// Resolves dynamic dims (<= 0) for ranks 1 [N], 2 [1,N]/[C,N], and 3 [1,C,N],
// and classifies output 0 as Audio (elemCount == channels * frameSize) vs CvVector.
inline OnnxIoLayout resolveOnnxIoLayout(
    const std::vector<int64_t>& inputDims,
    const std::vector<int64_t>& outputDims,
    uint32_t frameSize,
    uint32_t channels)
{
    OnnxIoLayout layout;
    if (frameSize == 0 || (channels != 1u && channels != 2u)) {
        layout.kind = OnnxIoKind::Error;
        layout.errorMessage = "Invalid frameSize or channel count (expected 1 or 2 channels).";
        return layout;
    }

    const size_t rank = inputDims.size();
    if (rank < 1 || rank > 3) {
        layout.kind = OnnxIoKind::Error;
        layout.errorMessage = "Unsupported ONNX input rank " + std::to_string(rank)
            + " (supported: 1 [N], 2 [1,N]/[C,N], 3 [1,C,N]).";
        return layout;
    }

    layout.inputShape = inputDims;
    const int64_t N = static_cast<int64_t>(frameSize);
    const int64_t C = static_cast<int64_t>(channels);

    if (rank == 1) {
        if (layout.inputShape[0] <= 0) layout.inputShape[0] = N;
        if (layout.inputShape[0] != N) {
            layout.kind = OnnxIoKind::Error;
            layout.errorMessage = "Rank-1 input dim mismatch: model expects "
                + std::to_string(layout.inputShape[0]) + ", frameSize is " + std::to_string(N) + ".";
            return layout;
        }
        if (channels != 1u) {
            layout.kind = OnnxIoKind::Error;
            layout.errorMessage = "Rank-1 input [N] requires Mono channels.";
            return layout;
        }
    } else if (rank == 2) {
        // [1, N] or [C, N]
        if (layout.inputShape[1] <= 0) layout.inputShape[1] = N;
        if (layout.inputShape[0] <= 0) {
            layout.inputShape[0] = C;
        } else if (layout.inputShape[0] != 1 && layout.inputShape[0] != 2) {
            layout.kind = OnnxIoKind::Error;
            layout.errorMessage = "Rank-2 input dim 0 must be 1 or 2 (got "
                + std::to_string(layout.inputShape[0]) + ").";
            return layout;
        }
        if (layout.inputShape[0] != C || layout.inputShape[1] != N) {
            layout.kind = OnnxIoKind::Error;
            layout.errorMessage = "Rank-2 input shape mismatch: model resolved to "
                + formatOnnxShape(layout.inputShape) + ", expected [" + std::to_string(C)
                + "," + std::to_string(N) + "].";
            return layout;
        }
    } else {
        // rank == 3: [1, C, N]
        if (layout.inputShape[0] <= 0) layout.inputShape[0] = 1;
        if (layout.inputShape[1] <= 0) layout.inputShape[1] = C;
        if (layout.inputShape[2] <= 0) layout.inputShape[2] = N;
        if (layout.inputShape[0] != 1 || layout.inputShape[1] != C || layout.inputShape[2] != N) {
            layout.kind = OnnxIoKind::Error;
            layout.errorMessage = "Rank-3 input shape mismatch: model resolved to "
                + formatOnnxShape(layout.inputShape) + ", expected [1," + std::to_string(C)
                + "," + std::to_string(N) + "].";
            return layout;
        }
    }

    size_t inCount = 1;
    for (int64_t d : layout.inputShape)
        inCount *= static_cast<size_t>(d);
    layout.inputElementCount = inCount;

    // Resolve output shape conservatively: fill batch=1, channel=C if matching rank 3/2, trailing dynamic=N
    layout.outputShape = outputDims;
    if (!layout.outputShape.empty()) {
        const size_t oRank = layout.outputShape.size();
        if (oRank == 3) {
            if (layout.outputShape[0] <= 0) layout.outputShape[0] = 1;
            if (layout.outputShape[1] <= 0) layout.outputShape[1] = C;
            if (layout.outputShape[2] <= 0) layout.outputShape[2] = N;
        } else if (oRank == 2) {
            if (layout.outputShape[0] <= 0) layout.outputShape[0] = (rank == 2 && layout.outputShape[1] <= 0) ? C : 1;
            if (layout.outputShape[1] <= 0) layout.outputShape[1] = N;
        } else if (oRank == 1) {
            if (layout.outputShape[0] <= 0) layout.outputShape[0] = N;
        } else {
            for (int64_t& d : layout.outputShape) {
                if (d <= 0) d = 1;
            }
        }
    }

    size_t outCount = layout.outputShape.empty() ? 0 : 1;
    for (int64_t d : layout.outputShape) {
        if (d <= 0) {
            outCount = 0;
            break;
        }
        outCount *= static_cast<size_t>(d);
    }
    layout.outputElementCount = outCount;

    const size_t expectedAudio = static_cast<size_t>(frameSize) * static_cast<size_t>(channels);
    if (outCount == expectedAudio && expectedAudio > 0) {
        layout.kind = OnnxIoKind::Audio;
        layout.cvOutCount = 0;
    } else if (outCount > 0) {
        layout.kind = OnnxIoKind::CvVector;
        layout.cvOutCount = static_cast<uint32_t>(outCount > 4 ? 4 : outCount);
    } else {
        // Unknown dynamic output shape; allow run-time resolution as CvVector up to 4
        layout.kind = OnnxIoKind::CvVector;
        layout.cvOutCount = 0;
    }

    layout.valid = true;
    layout.summary = "in " + formatOnnxShape(layout.inputShape)
        + " -> out " + formatOnnxShape(outputDims)
        + (layout.kind == OnnxIoKind::Audio ? " Audio" : " CV");
    return layout;
}

} // namespace plugit::core::dsp
