#include "OnnxRuntimeLoader.h"
#include "plugit/core/dsp/AudioFileDecoder.h"
#include <algorithm>
#include <filesystem>
#include <mutex>

#if PLUGIT_HAS_ONNX && defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#define ORT_API_MANUAL_INIT
#include <onnxruntime_cxx_api.h>
#endif

namespace plugit::nodes::onnx {

#if PLUGIT_HAS_ONNX && defined(_WIN32)

namespace {

std::mutex g_ortInitMutex;
bool g_ortInitialized = false;
Ort::Env* g_ortEnv = nullptr; // Intentionally leaked to avoid exit-time CRT/thread teardown hangs.

std::wstring moduleDirectoryOfSelf()
{
    HMODULE hSelf = nullptr;
    if (!GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&ensureOnnxRuntimeLoaded),
            &hSelf)
        || hSelf == nullptr) {
        return {};
    }
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const DWORD len = GetModuleFileNameW(hSelf, path.data(), static_cast<DWORD>(path.size()));
        if (len == 0)
            return {};
        if (len < path.size() - 1) {
            path.resize(len);
            break;
        }
        path.resize(path.size() * 2);
    }
    const std::filesystem::path p(path);
    return p.parent_path().wstring();
}

void populateSessionMeta(Ort::Session& session, OnnxSessionHandle& out)
{
    Ort::AllocatorWithDefaultOptions alloc;
    if (session.GetInputCount() > 0) {
        auto inName = session.GetInputNameAllocated(0, alloc);
        out.inputName = inName ? inName.get() : "";
        auto inInfo = session.GetInputTypeInfo(0);
        auto tInfo = inInfo.GetTensorTypeAndShapeInfo();
        out.inputDims = tInfo.GetShape();
    }
    if (session.GetOutputCount() > 0) {
        auto outName = session.GetOutputNameAllocated(0, alloc);
        out.outputName = outName ? outName.get() : "";
        auto outInfo = session.GetOutputTypeInfo(0);
        auto tInfo = outInfo.GetTensorTypeAndShapeInfo();
        out.outputDims = tInfo.GetShape();
    }
}

using OrtAppendDmlFn = OrtStatus*(ORT_API_CALL*)(OrtSessionOptions* options, int device_id);

OrtAppendDmlFn findDirectMlAppendFn() noexcept
{
    HMODULE hDll = GetModuleHandleW(L"onnxruntime.dll");
    if (hDll == nullptr)
        return nullptr;
    return reinterpret_cast<OrtAppendDmlFn>(
        GetProcAddress(hDll, "OrtSessionOptionsAppendExecutionProvider_DML"));
}

Ort::SessionOptions makeSessionOptions(int threads, bool tryDirectMl, bool& outDmlRequested)
{
    outDmlRequested = false;
    Ort::SessionOptions opts;
    opts.SetIntraOpNumThreads(std::clamp(threads, 1, 4));
    opts.SetInterOpNumThreads(1);
    opts.SetExecutionMode(ExecutionMode::ORT_SEQUENTIAL);
    opts.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
    if (tryDirectMl) {
        if (auto appendDml = findDirectMlAppendFn()) {
            // DirectML execution provider requires memory pattern disabled & sequential execution.
            opts.DisableMemPattern();
            OrtStatus* st = appendDml(opts, 0);
            if (st == nullptr) {
                outDmlRequested = true;
            } else {
                Ort::GetApi().ReleaseStatus(st);
            }
        }
    }
    return opts;
}

} // namespace

struct OnnxSessionHandle::Impl {
    std::unique_ptr<Ort::Session> session;
    Ort::MemoryInfo memInfo{Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault)};
};

OnnxSessionHandle::OnnxSessionHandle() = default;
OnnxSessionHandle::~OnnxSessionHandle() = default;
OnnxSessionHandle::OnnxSessionHandle(OnnxSessionHandle&&) noexcept = default;
OnnxSessionHandle& OnnxSessionHandle::operator=(OnnxSessionHandle&&) noexcept = default;

bool isDirectMlAvailable()
{
    std::string ignored;
    if (!ensureOnnxRuntimeLoaded(ignored))
        return false;
    return findDirectMlAppendFn() != nullptr;
}

bool ensureOnnxRuntimeLoaded(std::string& errOut)
{
    std::lock_guard<std::mutex> lock(g_ortInitMutex);
    if (g_ortInitialized && g_ortEnv != nullptr)
        return true;

    // Never call bare LoadLibraryW (which could pick up an older System32\onnxruntime.dll).
    HMODULE hDll = GetModuleHandleW(L"onnxruntime.dll");
    if (hDll == nullptr) {
        const std::wstring selfDir = moduleDirectoryOfSelf();
        if (selfDir.empty()) {
            errOut = "onnxruntime.dll not found next to the plugin/app";
            return false;
        }
        const std::filesystem::path dllPath = std::filesystem::path(selfDir) / L"onnxruntime.dll";
        hDll = LoadLibraryExW(dllPath.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (hDll == nullptr) {
            errOut = "onnxruntime.dll not found next to the plugin/app";
            return false;
        }
    }

    try {
        Ort::InitApi();
        if (g_ortEnv == nullptr)
            g_ortEnv = new Ort::Env(ORT_LOGGING_LEVEL_WARNING, "plugit");
        g_ortInitialized = true;
        errOut.clear();
        return true;
    } catch (const Ort::Exception& e) {
        errOut = std::string("ONNX Runtime init error: ") + e.what();
        return false;
    } catch (...) {
        errOut = "ONNX Runtime init failed with unknown exception.";
        return false;
    }
}

bool OnnxSessionHandle::runFloat(
    std::span<const int64_t> inputShape,
    std::span<const float> inputData,
    std::vector<float>& outputData,
    std::string& errOut)
{
    if (!impl || !impl->session) {
        errOut = "ONNX session is not initialized.";
        return false;
    }
    try {
        const char* inNames[] = {inputName.c_str()};
        const char* outNames[] = {outputName.c_str()};
        Ort::Value inTensor = Ort::Value::CreateTensor<float>(
            impl->memInfo,
            const_cast<float*>(inputData.data()),
            inputData.size(),
            inputShape.data(),
            inputShape.size());

        auto outTensors = impl->session->Run(
            Ort::RunOptions{nullptr},
            inNames, &inTensor, 1,
            outNames, 1);

        if (outTensors.empty() || !outTensors[0].IsTensor()) {
            errOut = "ONNX model returned no tensor output.";
            return false;
        }
        const auto info = outTensors[0].GetTensorTypeAndShapeInfo();
        const size_t elemCount = info.GetElementCount();
        const float* outPtr = outTensors[0].GetTensorData<float>();
        if (outPtr == nullptr && elemCount > 0) {
            errOut = "ONNX output tensor is not float32.";
            return false;
        }
        outputData.assign(outPtr, outPtr + elemCount);
        errOut.clear();
        return true;
    } catch (const Ort::Exception& e) {
        errOut = std::string("ONNX inference error: ") + e.what();
        return false;
    } catch (...) {
        errOut = "ONNX inference failed with unknown exception.";
        return false;
    }
}

std::unique_ptr<OnnxSessionHandle> createSessionFromFile(
    const std::string& utf8Path,
    int threads,
    std::string& errOut,
    OnnxDevicePreference devicePref)
{
    if (!ensureOnnxRuntimeLoaded(errOut))
        return nullptr;

    try {
        const auto fsPath = core::dsp::utf8ToPath(utf8Path);
        auto handle = std::make_unique<OnnxSessionHandle>();
        handle->impl = std::make_unique<OnnxSessionHandle::Impl>();
        const bool wantDml = (devicePref != OnnxDevicePreference::Cpu);
        bool usedDml = false;
        if (wantDml) {
            bool dmlAttached = false;
            auto dmlOpts = makeSessionOptions(threads, true, dmlAttached);
            if (dmlAttached) {
                try {
                    handle->impl->session = std::make_unique<Ort::Session>(*g_ortEnv, fsPath.c_str(), dmlOpts);
                    usedDml = true;
                } catch (...) {
                    handle->impl->session.reset();
                }
            }
        }
        if (!handle->impl->session) {
            bool ignored = false;
            auto cpuOpts = makeSessionOptions(threads, false, ignored);
            handle->impl->session = std::make_unique<Ort::Session>(*g_ortEnv, fsPath.c_str(), cpuOpts);
        }
        handle->activeProvider = usedDml ? "DirectML GPU" : "CPU";
        populateSessionMeta(*handle->impl->session, *handle);
        handle->modelName = core::dsp::pathToUtf8(fsPath.filename());
        if (handle->inputName.empty() || handle->outputName.empty()) {
            errOut = "ONNX model must expose at least one input and one output tensor.";
            return nullptr;
        }
        errOut.clear();
        return handle;
    } catch (const Ort::Exception& e) {
        errOut = std::string("ONNX load error: ") + e.what();
        return nullptr;
    } catch (...) {
        errOut = "ONNX load failed with unknown exception.";
        return nullptr;
    }
}

std::unique_ptr<OnnxSessionHandle> createSessionFromMemory(
    std::span<const uint8_t> modelBytes,
    const std::string& displayName,
    int threads,
    std::string& errOut,
    OnnxDevicePreference devicePref)
{
    if (!ensureOnnxRuntimeLoaded(errOut))
        return nullptr;

    if (modelBytes.empty()) {
        errOut = "Embedded ONNX model bytes are empty.";
        return nullptr;
    }
    try {
        auto handle = std::make_unique<OnnxSessionHandle>();
        handle->impl = std::make_unique<OnnxSessionHandle::Impl>();
        const bool wantDml = (devicePref != OnnxDevicePreference::Cpu);
        bool usedDml = false;
        if (wantDml) {
            bool dmlAttached = false;
            auto dmlOpts = makeSessionOptions(threads, true, dmlAttached);
            if (dmlAttached) {
                try {
                    handle->impl->session = std::make_unique<Ort::Session>(
                        *g_ortEnv, modelBytes.data(), modelBytes.size(), dmlOpts);
                    usedDml = true;
                } catch (...) {
                    handle->impl->session.reset();
                }
            }
        }
        if (!handle->impl->session) {
            bool ignored = false;
            auto cpuOpts = makeSessionOptions(threads, false, ignored);
            handle->impl->session = std::make_unique<Ort::Session>(
                *g_ortEnv, modelBytes.data(), modelBytes.size(), cpuOpts);
        }
        handle->activeProvider = usedDml ? "DirectML GPU" : "CPU";
        populateSessionMeta(*handle->impl->session, *handle);
        handle->modelName = core::dsp::pathToUtf8(core::dsp::utf8ToPath(displayName).filename());
        if (handle->inputName.empty() || handle->outputName.empty()) {
            errOut = "ONNX model must expose at least one input and one output tensor.";
            return nullptr;
        }
        errOut.clear();
        return handle;
    } catch (const Ort::Exception& e) {
        errOut = std::string("ONNX load error: ") + e.what();
        return nullptr;
    } catch (...) {
        errOut = "ONNX load failed with unknown exception.";
        return nullptr;
    }
}

#else

struct OnnxSessionHandle::Impl {};

OnnxSessionHandle::OnnxSessionHandle() = default;
OnnxSessionHandle::~OnnxSessionHandle() = default;
OnnxSessionHandle::OnnxSessionHandle(OnnxSessionHandle&&) noexcept = default;
OnnxSessionHandle& OnnxSessionHandle::operator=(OnnxSessionHandle&&) noexcept = default;

bool isDirectMlAvailable()
{
    return false;
}

bool ensureOnnxRuntimeLoaded(std::string& errOut)
{
    errOut = "Built without PLUGIT_ENABLE_ONNX";
    return false;
}

bool OnnxSessionHandle::runFloat(
    std::span<const int64_t>,
    std::span<const float>,
    std::vector<float>&,
    std::string& errOut)
{
    errOut = "Built without PLUGIT_ENABLE_ONNX";
    return false;
}

std::unique_ptr<OnnxSessionHandle> createSessionFromFile(
    const std::string&, int, std::string& errOut, OnnxDevicePreference)
{
    errOut = "Built without PLUGIT_ENABLE_ONNX";
    return nullptr;
}

std::unique_ptr<OnnxSessionHandle> createSessionFromMemory(
    std::span<const uint8_t>, const std::string&, int, std::string& errOut, OnnxDevicePreference)
{
    errOut = "Built without PLUGIT_ENABLE_ONNX";
    return nullptr;
}

#endif

} // namespace plugit::nodes::onnx
