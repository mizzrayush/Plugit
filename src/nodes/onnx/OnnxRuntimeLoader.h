#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace plugit::nodes::onnx {

enum class OnnxDevicePreference : int {
    Auto = 0,
    Cpu = 1,
    DirectMl = 2
};

bool ensureOnnxRuntimeLoaded(std::string& errOut);
bool isDirectMlAvailable();

struct OnnxSessionHandle {
    struct Impl;
    std::unique_ptr<Impl> impl;
    std::string inputName;
    std::string outputName;
    std::vector<int64_t> inputDims;
    std::vector<int64_t> outputDims;
    std::string modelName;
    std::string activeProvider{"CPU"};

    OnnxSessionHandle();
    ~OnnxSessionHandle();
    OnnxSessionHandle(OnnxSessionHandle&&) noexcept;
    OnnxSessionHandle& operator=(OnnxSessionHandle&&) noexcept;
    OnnxSessionHandle(const OnnxSessionHandle&) = delete;
    OnnxSessionHandle& operator=(const OnnxSessionHandle&) = delete;

    [[nodiscard]] bool valid() const noexcept { return impl != nullptr; }

    bool runFloat(
        std::span<const int64_t> inputShape,
        std::span<const float> inputData,
        std::vector<float>& outputData,
        std::string& errOut);
};

std::unique_ptr<OnnxSessionHandle> createSessionFromFile(
    const std::string& utf8Path,
    int threads,
    std::string& errOut,
    OnnxDevicePreference devicePref = OnnxDevicePreference::Auto);

std::unique_ptr<OnnxSessionHandle> createSessionFromMemory(
    std::span<const uint8_t> modelBytes,
    const std::string& displayName,
    int threads,
    std::string& errOut,
    OnnxDevicePreference devicePref = OnnxDevicePreference::Auto);

} // namespace plugit::nodes::onnx
