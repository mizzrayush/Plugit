#include "plugit/editor/LocalGgufClient.h"
#include "plugit/editor/LocalGgufLoraOrchestrator.h"
#include "plugit/model/AiGenerationPolicy.h"
#include "plugit/model/McpDocsIndex.h"
#include "plugit/nodes/CoreNodes.h"
#include <juce_events/juce_events.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <thread>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dxgi.h>
#endif

#if PLUGIT_HAS_LOCAL_LLM
#include "llama.h"
#endif

namespace plugit::editor {

namespace {

std::filesystem::path utf8ToFsPath(std::string_view s)
{
    if (s.empty())
        return {};
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()),
                                                reinterpret_cast<const char8_t*>(s.data() + s.size())));
}

std::string fsPathToUtf8(const std::filesystem::path& p)
{
    const auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

std::string formatFileSizeShort(uint64_t bytes)
{
    std::ostringstream os;
    if (bytes >= 1024ull * 1024ull * 1024ull)
        os << std::fixed << std::setprecision(2) << (static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0)) << " GB";
    else if (bytes >= 1024ull * 1024ull)
        os << std::fixed << std::setprecision(1) << (static_cast<double>(bytes) / (1024.0 * 1024.0)) << " MB";
    else if (bytes >= 1024ull)
        os << (bytes / 1024ull) << " KB";
    else
        os << bytes << " B";
    return os.str();
}

void detectPrimaryGpuAdapter(std::string& outName, uint64_t& outVramMb)
{
    outName = "CPU / No Hardware GPU";
    outVramMb = 0;
#if defined(_WIN32)
    IDXGIFactory1* factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory))) || factory == nullptr)
        return;

    uint64_t bestMem = 0;
    std::string bestName;
    for (UINT idx = 0;; ++idx) {
        IDXGIAdapter1* adapter = nullptr;
        if (factory->EnumAdapters1(idx, &adapter) == DXGI_ERROR_NOT_FOUND)
            break;
        if (adapter != nullptr) {
            DXGI_ADAPTER_DESC1 desc{};
            if (SUCCEEDED(adapter->GetDesc1(&desc))) {
                const bool isSw = (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0;
                const uint64_t memBytes = static_cast<uint64_t>(desc.DedicatedVideoMemory > 0
                    ? desc.DedicatedVideoMemory
                    : desc.SharedSystemMemory);
                if (!isSw && (bestName.empty() || memBytes > bestMem)) {
                    bestMem = memBytes;
                    char mbBuf[256]{};
                    WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, mbBuf, static_cast<int>(sizeof(mbBuf)), nullptr, nullptr);
                    bestName = mbBuf;
                }
            }
            adapter->Release();
        }
    }
    factory->Release();
    if (!bestName.empty()) {
        outName = std::move(bestName);
        outVramMb = bestMem / (1024ull * 1024ull);
    }
#endif
}

#if PLUGIT_HAS_LOCAL_LLM
struct CachedLoraSlot {
    llama_adapter_lora* adapter = nullptr;
    std::string loadedPath;
};

struct CachedLlamaSession {
    std::mutex mu;
    std::atomic<bool> shuttingDown{false};
    std::unique_ptr<juce::ThreadPool> pool;
    bool backendInited = false;
    llama_model* model = nullptr;
    std::string loadedPath;
    int loadedGpuLayers = -1;
    std::array<CachedLoraSlot, 4> loraSlots{};
    std::atomic<bool> modelLoaded{false};
    std::atomic<uint64_t> activitySeq{0};
    std::atomic<int> inFlightRequests{0};

    juce::ThreadPool* getOrCreatePool()
    {
        if (shuttingDown.load(std::memory_order_acquire))
            return nullptr;
        if (!pool)
            pool = std::make_unique<juce::ThreadPool>(1);
        return pool.get();
    }

    void clearAdaptersLocked()
    {
        for (auto& slot : loraSlots) {
            if (slot.adapter != nullptr) {
                llama_adapter_lora_free(slot.adapter);
                slot.adapter = nullptr;
            }
            slot.loadedPath.clear();
        }
    }

    ~CachedLlamaSession()
    {
        shuttingDown.store(true, std::memory_order_release);
        bool allWorkersStopped = true;
        if (pool) {
            allWorkersStopped = pool->removeAllJobs(true, 1000);
            if (allWorkersStopped)
                pool.reset();
            else
                pool.release(); // Process exit (e.g. ExitProcess killed worker mid-I/O): avoid CRT teardown hang/crash
        }
        if (allWorkersStopped && mu.try_lock()) {
            clearAdaptersLocked();
            if (model != nullptr) {
                llama_model_free(model);
                model = nullptr;
                modelLoaded.store(false, std::memory_order_release);
            }
            if (backendInited) {
                llama_backend_free();
                backendInited = false;
            }
            mu.unlock();
        }
    }
};

CachedLlamaSession& cachedSession()
{
    static CachedLlamaSession kSess;
    return kSess;
}

llama_adapter_lora* resolveOrLoadLoraLocked(
    CachedLlamaSession& sess,
    const StudioPreferences& prefs,
    LocalLoraRole role)
{
    if (role == LocalLoraRole::None || !prefs.assistLocalMultiLoraEnabled || sess.model == nullptr)
        return nullptr;

    const int idx = static_cast<int>(role) - 1;
    if (idx < 0 || idx >= static_cast<int>(sess.loraSlots.size()))
        return nullptr;

    const auto loraPath = LocalGgufClient::resolveLoraDirectory(prefs) / LocalGgufLoraOrchestrator::loraFileName(role);
    const auto info = LocalGgufClient::inspectLoraAdapterFile(role, loraPath);
    auto& slot = sess.loraSlots[static_cast<size_t>(idx)];
    if (!info.ready) {
        if (slot.adapter != nullptr) {
            llama_adapter_lora_free(slot.adapter);
            slot.adapter = nullptr;
        }
        slot.loadedPath.clear();
        return nullptr;
    }

    const std::string pathUtf8 = fsPathToUtf8(loraPath);
    if (slot.adapter != nullptr && slot.loadedPath == pathUtf8)
        return slot.adapter;

    // Keep at most ONE LoRA adapter resident in RAM at any time so multi-stage
    // runs (DSP -> UI) don't pin multiple adapters simultaneously.
    sess.clearAdaptersLocked();

    slot.adapter = llama_adapter_lora_init(sess.model, pathUtf8.c_str());
    if (slot.adapter != nullptr)
        slot.loadedPath = pathUtf8;
    return slot.adapter;
}

void querySystemMemoryStatus(uint64_t& outAvailPhysMb, uint32_t& outMemoryLoadPct) noexcept
{
    outAvailPhysMb = 0;
    outMemoryLoadPct = 0;
#if defined(_WIN32)
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms)) {
        outAvailPhysMb = static_cast<uint64_t>(ms.ullAvailPhys / (1024ull * 1024ull));
        outMemoryLoadPct = static_cast<uint32_t>(ms.dwMemoryLoad);
    }
#endif
}

void scheduleIdleUnloadIfQuiet(uint64_t seqAtFinish)
{
    auto& sess = cachedSession();
    if (sess.shuttingDown.load(std::memory_order_acquire))
        return;
    if (juce::MessageManager::getInstanceWithoutCreating() == nullptr)
        return;

    uint64_t availMb = 0;
    uint32_t memLoadPct = 0;
    querySystemMemoryStatus(availMb, memLoadPct);
    const int delayMs = LocalGgufClient::computeIdleUnloadDelayMs(availMb, memLoadPct);

    juce::MessageManager::callAsync([delayMs, seqAtFinish]() {
        auto& s = cachedSession();
        if (s.shuttingDown.load(std::memory_order_acquire))
            return;
        juce::Timer::callAfterDelay(delayMs, [seqAtFinish]() {
            auto& sessInner = cachedSession();
            if (sessInner.shuttingDown.load(std::memory_order_acquire))
                return;
            if (sessInner.inFlightRequests.load(std::memory_order_acquire) != 0)
                return;
            if (sessInner.activitySeq.load(std::memory_order_acquire) != seqAtFinish)
                return;
            if (!sessInner.modelLoaded.load(std::memory_order_acquire))
                return;
            if (auto* pool = sessInner.getOrCreatePool()) {
                pool->addJob([seqAtFinish]() {
                    auto& sJob = cachedSession();
                    std::lock_guard<std::mutex> lock(sJob.mu);
                    if (sJob.shuttingDown.load(std::memory_order_acquire))
                        return;
                    if (sJob.inFlightRequests.load(std::memory_order_acquire) != 0)
                        return;
                    if (sJob.activitySeq.load(std::memory_order_acquire) != seqAtFinish)
                        return;
                    sJob.clearAdaptersLocked();
                    if (sJob.model != nullptr) {
                        llama_model_free(sJob.model);
                        sJob.model = nullptr;
                        sJob.loadedPath.clear();
                        sJob.loadedGpuLayers = -1;
                        sJob.modelLoaded.store(false, std::memory_order_release);
                    }
                });
            }
        });
    });
}
#endif

} // namespace

std::filesystem::path LocalGgufClient::defaultModelPath()
{
    const auto exeDir = utf8ToFsPath(
        juce::File::getSpecialLocation(juce::File::currentExecutableFile)
            .getParentDirectory().getFullPathName().toStdString());
    std::vector<std::filesystem::path> candidates = {
        exeDir / "assets" / "models" / "model.gguf",
        exeDir.parent_path() / "assets" / "models" / "model.gguf",
        std::filesystem::current_path() / "assets" / "models" / "model.gguf"
    };
#ifdef PLUGIT_REPO_ROOT
    if constexpr (sizeof(PLUGIT_REPO_ROOT) > 1)
        candidates.push_back(utf8ToFsPath(PLUGIT_REPO_ROOT) / "assets" / "models" / "model.gguf");
#endif
    std::error_code ec;
    for (const auto& c : candidates) {
        if (!c.empty() && std::filesystem::exists(c, ec) && std::filesystem::is_regular_file(c, ec))
            return c;
    }
    return exeDir / "assets" / "models" / "model.gguf";
}

std::filesystem::path LocalGgufClient::resolveModelPath(const StudioPreferences& prefs)
{
    if (!prefs.assistLocalModelPath.empty())
        return utf8ToFsPath(prefs.assistLocalModelPath);
    return defaultModelPath();
}

GgufFileInfo LocalGgufClient::inspectModelFile(const std::filesystem::path& path)
{
    GgufFileInfo info;
    info.resolvedPath = fsPathToUtf8(path);
    std::error_code ec;
    if (path.empty() || !std::filesystem::exists(path, ec) || !std::filesystem::is_regular_file(path, ec)) {
        info.diagnostic = "Missing model.gguf at " + info.resolvedPath;
        return info;
    }

    info.exists = true;
    info.sizeBytes = std::filesystem::file_size(path, ec);
    if (ec || info.sizeBytes < 24) {
        info.diagnostic = "Truncated GGUF file (" + formatFileSizeShort(info.sizeBytes) + ").";
        return info;
    }

    std::ifstream in(path, std::ios::binary);
    if (!in) {
        info.diagnostic = "Unable to open GGUF file: " + info.resolvedPath;
        return info;
    }

    char magic[4]{};
    in.read(magic, 4);
    info.validMagic = (std::memcmp(magic, "GGUF", 4) == 0);
    if (!info.validMagic) {
        info.diagnostic = "Invalid GGUF header (expected 'GGUF' magic).";
        return info;
    }

    in.read(reinterpret_cast<char*>(&info.version), sizeof(info.version));
    in.read(reinterpret_cast<char*>(&info.tensorCount), sizeof(info.tensorCount));
    in.read(reinterpret_cast<char*>(&info.kvCount), sizeof(info.kvCount));

    constexpr uint64_t kMinRealModelBytes = 1024ull * 1024ull;
    info.isPlaceholder = (info.tensorCount == 0) || (info.sizeBytes < kMinRealModelBytes);
    if (info.isPlaceholder) {
        info.diagnostic = "Placeholder model.gguf (" + formatFileSizeShort(info.sizeBytes)
            + ") — replace assets/models/model.gguf with a trained GGUF model (~1 GB)";
    } else {
        info.diagnostic = "GGUF v" + std::to_string(info.version) + " ready ("
            + formatFileSizeShort(info.sizeBytes) + ", " + std::to_string(info.tensorCount) + " tensors)";
    }
    return info;
}

LocalLlmHardwareStatus LocalGgufClient::probeHardwareStatus(const StudioPreferences& prefs)
{
    LocalLlmHardwareStatus st;
    const unsigned hw = std::thread::hardware_concurrency();
    st.cpuThreads = (prefs.assistLocalThreads > 0)
        ? prefs.assistLocalThreads
        : static_cast<int>(std::clamp(hw > 0 ? hw / 2u : 4u, 2u, 16u));

    detectPrimaryGpuAdapter(st.detectedGpuName, st.detectedGpuVramMb);

#if PLUGIT_HAS_LOCAL_LLM
    st.compiledWithLlama = true;
    st.compiledWithGpuOffload = llama_supports_gpu_offload();
#ifdef PLUGIT_LLM_GPU_BACKEND
    st.gpuBackend = PLUGIT_LLM_GPU_BACKEND;
#else
    st.gpuBackend = st.compiledWithGpuOffload ? "GPU" : "CPU";
#endif
#else
    st.compiledWithLlama = false;
    st.compiledWithGpuOffload = false;
    st.gpuBackend = "CPU";
#endif

    const bool forceCpu = (prefs.assistLocalGpuMode == "CPU");
    const bool hasEnoughVram = (st.detectedGpuVramMb == 0 || st.detectedGpuVramMb >= 1536ull);
    const bool autoGpuOk = (prefs.assistLocalGpuMode != "Auto") || hasEnoughVram;
    st.willUseGpu = !forceCpu && autoGpuOk && st.compiledWithGpuOffload;
    st.effectiveGpuLayers = st.willUseGpu ? std::clamp(prefs.assistLocalGpuLayers, 0, 999) : 0;

    std::ostringstream os;
    if (st.willUseGpu) {
        os << st.gpuBackend << " GPU Offload (" << st.detectedGpuName;
        if (st.detectedGpuVramMb > 0)
            os << ", " << st.detectedGpuVramMb << " MB";
        os << ", " << st.effectiveGpuLayers << " layers)";
    } else if (!forceCpu && !st.compiledWithGpuOffload) {
        os << "CPU (" << st.cpuThreads << " thr AVX2) · GPU: " << st.detectedGpuName;
    } else {
        os << "CPU Mode (" << st.cpuThreads << " thr AVX2)";
    }
    st.summaryText = os.str();
    return st;
}

bool LocalGgufClient::isRealModelReady(const StudioPreferences& prefs)
{
#if PLUGIT_HAS_LOCAL_LLM
    const auto info = inspectModelFile(resolveModelPath(prefs));
    return info.exists && info.validMagic && !info.isPlaceholder;
#else
    (void)prefs;
    return false;
#endif
}

namespace {

struct JsonBraceTracker {
    bool started = false;
    bool inString = false;
    bool escaped = false;
    bool complete = false;
    int depth = 0;

    void feed(std::string_view chunk) noexcept
    {
        if (complete)
            return;
        for (const char ch : chunk) {
            if (!started) {
                if (ch == '{') {
                    started = true;
                    depth = 1;
                }
                continue;
            }
            if (inString) {
                if (escaped) {
                    escaped = false;
                } else if (ch == '\\') {
                    escaped = true;
                } else if (ch == '"') {
                    inString = false;
                }
                continue;
            }
            if (ch == '"') {
                inString = true;
            } else if (ch == '{') {
                ++depth;
            } else if (ch == '}') {
                if (--depth <= 0) {
                    depth = 0;
                    complete = true;
                    return;
                }
            }
        }
    }
};

void dispatchCompleteAsync(
    const std::shared_ptr<std::atomic<bool>>& cancelFlag,
    std::function<void(ByokResponse)> onComplete,
    ByokResponse r)
{
    if (cancelFlag && cancelFlag->load(std::memory_order_acquire))
        return;
    if (juce::MessageManager::getInstanceWithoutCreating() == nullptr)
        return;
    juce::MessageManager::callAsync([r = std::move(r), cancelFlag, cb = std::move(onComplete)]() mutable {
        if (cancelFlag && cancelFlag->load(std::memory_order_acquire))
            return;
        if (cb)
            cb(std::move(r));
    });
}

} // namespace

bool LocalGgufClient::hasCompleteTopLevelJsonObject(std::string_view text)
{
    JsonBraceTracker tracker;
    tracker.feed(text);
    return tracker.complete;
}

int LocalGgufClient::resolveMaxGenerationTokens(
    const StudioPreferences& prefs,
    const model::AssistExecutionOptions& options) noexcept
{
    if (prefs.assistLocalMaxTokensOverride > 0)
        return std::clamp(prefs.assistLocalMaxTokensOverride, 1024, 12288);

    if (options.scope == model::AssistEditScope::CreateNew) {
        return (options.effort == model::AssistEffortTier::Quick) ? 2560
            : (options.effort == model::AssistEffortTier::Crafted ? 3584 : 3072);
    }
    if (options.scope == model::AssistEditScope::UiAndShaderOnly)
        return (options.effort == model::AssistEffortTier::Crafted) ? 2048 : 1536;

    return (options.effort == model::AssistEffortTier::Quick) ? 1536
        : (options.effort == model::AssistEffortTier::Crafted ? 2560 : 2048);
}

std::string LocalGgufClient::buildLocalSystemInstructions(
    const model::AssistExecutionOptions& options,
    std::string_view prompt,
    bool existingSceneUsesWebView)
{
    std::ostringstream sys;
    if (options.scope == model::AssistEditScope::UiAndShaderOnly) {
        if (existingSceneUsesWebView || model::AiGenerationPolicy::promptExplicitlyRequestsWebView(prompt)) {
            sys << "You are Plugit UI & Shader Designer. Modify ONLY visuals of the provided scene slice.\n"
                << "Output strictly valid JSON matching {\"partial\":true,\"scene\":{\"panelTitle\":\"...\",\"backgroundColor\":4279046684,"
                << "\"accentColor\":4280472558,\"lookMode\":\"...\",\"knobStyle\":\"...\",\"customFragmentShader\":\"...\","
                << "\"webUiHtml\":\"...\",\"webUiCss\":\"...\",\"webUiJs\":\"...\"}}\n"
                << "Preserve existing node wiring and widget param bindings.\n";
        } else {
            sys << "You are Plugit UI & Shader Designer. Modify ONLY visuals of the provided native scene slice.\n"
                << "Output strictly valid JSON matching {\"partial\":true,\"scene\":{\"panelTitle\":\"...\",\"backgroundColor\":4278653710,"
                << "\"accentColor\":4279286145,\"lookMode\":\"...\",\"knobStyle\":\"...\",\"meterStyle\":\"needle_vu\","
                << "\"customFragmentShader\":\"...\",\"widgetUpdates\":[{\"id\":1,\"kind\":\"LevelMeter\",\"widgetStyle\":\"needle_vu\"}]}}\n"
                << "Do NOT output webUiHtml, webUiCss, webUiJs, or set useWebViewUi true. Preserve all existing widgets and bindings unless explicitly asked to change one.\n";
        }
    } else if (options.scope == model::AssistEditScope::BackendDspOnly) {
        sys << "You are Plugit DSP & Backend Architect. Build or modify ONLY DSP nodes, cables, and params for existing uiControls.\n"
            << "Output valid JSON: {\"partial\":true,\"addNodes\":[],\"addCables\":[],\"paramUpdates\":[],\"widgetBindings\":[{\"id\":1,\"targetNodeId\":2,\"targetParamName\":\"mix\"}]}\n"
            << "Or {\"graph\":{\"nodes\":[...],\"cables\":[...]},\"widgetBindings\":[...]}. Do NOT change UI layout, colors, or shaders.\n";
    } else if (options.scope == model::AssistEditScope::ModifyCurrent) {
        sys << "You are Plugit Patch Modifier. Output ONLY strictly valid JSON delta on the open patch:\n"
            << "{\"partial\":true,\"paramUpdates\":[{\"nodeId\":1,\"params\":{\"cutoff\":1400}}],"
            << "\"addNodes\":[],\"addCables\":[],\"removeNodeIds\":[],\"scene\":{}}\n"
            << "Keep untouched nodes and cables intact.\n";
    } else {
        sys << "You are Plugit Studio AI. Output ONLY strictly valid JSON matching Plugit PatchDocument schema:\n"
            << "{\"schemaVersion\":1,\"meta\":{\"name\":\"...\",\"pluginRole\":\"instrument|effect\"},"
            << "\"graph\":{\"nodes\":[{\"id\":1,\"typeId\":\"...\",\"label\":\"...\",\"pos\":{\"x\":100,\"y\":100},\"params\":{}}],"
            << "\"cables\":[{\"id\":2,\"signalType\":\"Audio|CV|Midi|Data\",\"srcNodeId\":1,\"srcPort\":0,\"dstNodeId\":2,\"dstPort\":0}]},"
            << "\"scene\":{\"width\":920,\"height\":520,\"backgroundColor\":4279046684,\"accentColor\":4280472558,"
            << "\"panelTitle\":\"...\",\"customFragmentShader\":\"\",\"widgets\":[]}}\n"
            << "Rules: root needs core.audio_out; poly synths use core.midi_in -> mod.poly_module (with poly.voice_info + poly.audio_out).\n";
    }

    if (options.applyStyle && (options.activeStyle.styleFileFound || options.activeStyle.referenceAnalysis.valid)) {
        sys << "Style(" << options.activeStyle.folderName << "): look=" << options.activeStyle.lookMode
            << ", knobs=" << options.activeStyle.knobStyle << ", meters=" << options.activeStyle.meterStyle << ".\n";
    }

    if (options.scope != model::AssistEditScope::UiAndShaderOnly) {
        nodes::NodeRegistry tmpReg;
        nodes::registerAllBuiltinNodes(tmpReg);

        std::string pLow(prompt);
        for (char& ch : pLow)
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        const auto hasWord = [&](std::string_view w) { return pLow.find(w) != std::string::npos; };

        std::vector<std::string> seen;
        std::vector<std::string> hintLines;
        auto addHint = [&](std::string_view tid) {
            if (seen.size() >= 12)
                return;
            for (const auto& s : seen)
                if (s == tid) return;
            const auto* meta = tmpReg.find(tid);
            if (!meta)
                return;
            seen.emplace_back(tid);
            std::ostringstream ls;
            ls << "- " << meta->typeId << " (";
            size_t pcount = 0;
            for (const auto& p : meta->ports) {
                if (!p.isOutput && pcount < 4) {
                    ls << (pcount > 0 ? ", " : "") << p.name;
                    ++pcount;
                }
            }
            for (const auto& p : meta->ports) {
                if (p.isOutput && pcount < 4) {
                    ls << (pcount > 0 ? ", " : "") << p.name;
                    ++pcount;
                }
            }
            ls << ")";
            hintLines.push_back(ls.str());
        };

        const bool wantGame = hasWord("game") || hasWord("3d") || hasWord("arena") || hasWord("collect")
            || hasWord("platform") || hasWord("jump") || hasWord("player");
        const bool wantInstrument = !wantGame && (hasWord("synth") || hasWord("poly") || hasWord("key")
            || hasWord("lead") || hasWord("pad") || hasWord("bass") || hasWord("piano")
            || hasWord("organ") || hasWord("pluck") || hasWord("arp") || hasWord("fm"));
        const bool wantFx = !wantGame && !wantInstrument && (hasWord("fx") || hasWord("effect")
            || hasWord("reverb") || hasWord("delay") || hasWord("echo") || hasWord("chorus")
            || hasWord("saturat") || hasWord("dist") || hasWord("compress") || hasWord("tape"));
        const bool wantDatit = hasWord("datit");

        if (wantGame) {
            for (const char* t : {"scene3d.view", "scene.root", "scene3d.sky", "scene3d.physics",
                                  "scene3d.world", "scene3d.character", "scene3d.enemy", "scene3d.item",
                                  "scene3d.light", "scene3d.camera"})
                addHint(t);
        } else if (wantFx) {
            addHint("core.audio_in");
            if (hasWord("echo") || hasWord("delay")) addHint("fx.ping_pong_delay");
            if (hasWord("tape") || hasWord("warm") || hasWord("saturat")) addHint("fx.tape_sat");
            if (hasWord("fold") || hasWord("shatter") || hasWord("dist")) addHint("fx.wavefolder_pro");
            if (hasWord("shimmer") || hasWord("space") || hasWord("cosmic")) addHint("fx.shimmer_fdn");
            if (hasWord("reverb") || hasWord("cathedral")) addHint("fx.fdn_reverb");
            if (hasWord("chorus")) addHint("fx.chorus");
            if (hasWord("granul") || hasWord("cloud")) addHint("fx.granular_clouds");
            if (seen.size() < 4) {
                addHint("fx.ping_pong_delay");
                addHint("fx.tape_sat");
                addHint("fx.shimmer_fdn");
            }
            addHint("core.audio_out");
        } else {
            addHint("core.midi_in");
            addHint("mod.poly_module");
            addHint("poly.voice_info");
            if (wantDatit)
                addHint("datit.vm");
            else if (hasWord("wavetable"))
                addHint("osc.wavetable");
            else if (hasWord("fm") || hasWord("bell"))
                addHint("osc.fm2");
            else if (hasWord("supersaw") || hasWord("brass") || hasWord("trance"))
                addHint("osc.supersaw");
            else if (hasWord("analog") || hasWord("subtract"))
                addHint("osc.basic");
            else
                addHint("osc.wavetable");
            addHint("flt.moog_ladder_nl");
            addHint("mod.adsr");
            addHint("util.gain");
            addHint("poly.audio_out");
            if (hasWord("tape") || hasWord("saturat") || hasWord("warm"))
                addHint("fx.tape_sat");
            if (hasWord("delay") || hasWord("echo"))
                addHint("fx.ping_pong_delay");
            if (hasWord("reverb") || hasWord("space") || hasWord("nebula") || hasWord("cosmic") || hasWord("shimmer"))
                addHint("fx.shimmer_fdn");
            else if (seen.size() < 10)
                addHint("fx.tape_sat");
            addHint("core.audio_out");
        }

        if (seen.size() < 11) {
            const auto hits = model::McpDocsIndex::searchAll(tmpReg, prompt, "node", 10);
            for (const auto& h : hits) {
                if (h.id != "util.null_audio_out" && h.id != "util.null_audio")
                    addHint(h.id);
            }
        }

        if (!hintLines.empty()) {
            sys << "Built-in Nodes:\n";
            for (const auto& line : hintLines)
                sys << line << "\n";
        }
    }
    return sys.str();
}

#if PLUGIT_HAS_LOCAL_LLM
struct SinglePassOutcome {
    bool completed = false;
    bool cancelled = false;
    bool hitEog = false;
    bool usedGrammar = false;
    int generatedTokens = 0;
    int genBudget = 0;
    LocalLoraRole appliedLora = LocalLoraRole::None;
    std::string rawGenerated;
    std::string error;
};

std::atomic<uint32_t> g_localSampleSeedSeq{0};

SinglePassOutcome runSingleInferenceLocked(
    CachedLlamaSession& sess,
    const StudioPreferences& prefs,
    const LocalLlmHardwareStatus& hw,
    LocalLoraRole requestedLora,
    model::AssistEditScope scope,
    const std::string& sysInstr,
    const std::string& userMsgText,
    int maxGen,
    const std::string& grammarText,
    std::string_view progressPrefix,
    const std::shared_ptr<std::atomic<bool>>& cancelFlag,
    const std::function<void(std::string)>& progress)
{
    SinglePassOutcome out;
    out.genBudget = maxGen;
    const llama_vocab* vocab = llama_model_get_vocab(sess.model);
    if (vocab == nullptr) {
        out.error = "Local GGUF model missing vocabulary.";
        return out;
    }

    const std::string fullPrompt =
        "<|im_start|>system\n" + sysInstr + "<|im_end|>\n"
        "<|im_start|>user\n" + userMsgText + "<|im_end|>\n"
        "<|im_start|>assistant\n";

    std::vector<llama_token> promptTokens(fullPrompt.size() + 32);
    const int32_t nPrompt = llama_tokenize(
        vocab, fullPrompt.c_str(), static_cast<int32_t>(fullPrompt.size()),
        promptTokens.data(), static_cast<int32_t>(promptTokens.size()), true, true);
    if (nPrompt <= 0) {
        out.error = "Failed to tokenize prompt for local GGUF model.";
        return out;
    }
    promptTokens.resize(static_cast<size_t>(nPrompt));

    const int desiredCtx = std::max(prefs.assistLocalContextSize, nPrompt + maxGen + 64);
    const int ctxSize = std::clamp(desiredCtx, 1024, 16384);
    if (nPrompt + 32 >= ctxSize) {
        out.error = "Prompt exceeds local context window (" + std::to_string(nPrompt) + " tokens).";
        return out;
    }

    llama_context_params cparams = llama_context_default_params();
    cparams.n_ctx = static_cast<uint32_t>(ctxSize);
    cparams.n_batch = 512;
    cparams.n_threads = hw.cpuThreads;
    cparams.n_threads_batch = hw.cpuThreads;

    llama_context* ctx = llama_init_from_model(sess.model, cparams);
    if (ctx == nullptr && sess.loadedGpuLayers > 0) {
        // Retry once with CPU offload disabled if GPU context creation failed (e.g. VRAM OOM).
        sess.clearAdaptersLocked();
        llama_model_free(sess.model);
        sess.model = nullptr;
        sess.modelLoaded.store(false, std::memory_order_release);
        llama_model_params cpuMparams = llama_model_default_params();
        cpuMparams.n_gpu_layers = 0;
        sess.model = llama_model_load_from_file(sess.loadedPath.c_str(), cpuMparams);
        if (sess.model != nullptr) {
            sess.loadedGpuLayers = 0;
            sess.modelLoaded.store(true, std::memory_order_release);
            ctx = llama_init_from_model(sess.model, cparams);
            vocab = llama_model_get_vocab(sess.model);
        }
    }
    if (ctx == nullptr) {
        out.error = "Failed to create llama_context for local model.";
        return out;
    }

    llama_adapter_lora* loraAdapter = resolveOrLoadLoraLocked(sess, prefs, requestedLora);
    if (loraAdapter != nullptr) {
        float scale = 1.0f;
        if (llama_set_adapters_lora(ctx, &loraAdapter, 1, &scale) == 0)
            out.appliedLora = requestedLora;
    } else {
        llama_set_adapters_lora(ctx, nullptr, 0, nullptr);
    }

    const int32_t nVocab = llama_vocab_n_tokens(vocab);
    const auto profile = model::AiGenerationPolicy::samplingProfileFor(scope, prefs.assistLocalMaxTokensOverride);
    const uint32_t sampleSeed = 42u + g_localSampleSeedSeq.fetch_add(1u, std::memory_order_relaxed);

    auto sparams = llama_sampler_chain_default_params();
    llama_sampler* smpl = llama_sampler_chain_init(sparams);
    llama_sampler_chain_add(smpl, llama_sampler_init_top_k(profile.topK));
    llama_sampler_chain_add(smpl, llama_sampler_init_top_p(profile.topP, 1));
    llama_sampler_chain_add(smpl, llama_sampler_init_min_p(profile.minP, 1));
    llama_sampler_chain_add(smpl, llama_sampler_init_penalties(
        nVocab, profile.penaltyLastN, profile.repeatPenalty, profile.freqPenalty, 0.0f));
    llama_sampler_chain_add(smpl, llama_sampler_init_temp(profile.temperature));
    llama_sampler_chain_add(smpl, llama_sampler_init_dist(sampleSeed));

    llama_sampler* grmr = nullptr;
    if (prefs.assistLocalUseGrammar && !grammarText.empty()) {
        grmr = llama_sampler_init_grammar(vocab, grammarText.c_str(), "root");
        out.usedGrammar = (grmr != nullptr);
    }

    llama_batch_ext* batch = llama_batch_ext_init(ctx);
    if (batch == nullptr) {
        if (grmr != nullptr) llama_sampler_free(grmr);
        llama_sampler_free(smpl);
        llama_free(ctx);
        out.error = "Failed to allocate llama_batch_ext.";
        return out;
    }
    auto cleanup = [&]() {
        if (batch != nullptr) { llama_batch_ext_free(batch); batch = nullptr; }
        if (grmr != nullptr) { llama_sampler_free(grmr); grmr = nullptr; }
        if (smpl != nullptr) { llama_sampler_free(smpl); smpl = nullptr; }
        if (ctx != nullptr) { llama_free(ctx); ctx = nullptr; }
    };

    const int32_t chunkMax = static_cast<int32_t>(cparams.n_batch);
    llama_pos curPos = 0;

    progress(std::string(progressPrefix) + (hw.willUseGpu ? " Prefill (GPU)..." : " Prefill (CPU)..."));
    for (int32_t off = 0; off < nPrompt; off += chunkMax) {
        if (cancelFlag && cancelFlag->load(std::memory_order_acquire)) {
            out.cancelled = true;
            cleanup();
            return out;
        }
        llama_batch_ext_clear(batch);
        const int32_t count = std::min(chunkMax, nPrompt - off);
        for (int32_t i = 0; i < count; ++i) {
            const int32_t idx = llama_batch_ext_add_token(batch, 0, promptTokens[static_cast<size_t>(off + i)]);
            const llama_pos p = curPos++;
            llama_batch_ext_set_pos(batch, idx, &p);
            llama_batch_ext_set_output_logits(batch, idx, (off + i) == (nPrompt - 1));
        }
        if (llama_process(ctx, LLAMA_PROCESS_TYPE_DECODE, batch) != 0) {
            cleanup();
            out.error = "llama_process failed during prompt prefill.";
            return out;
        }
    }

    const auto genStart = std::chrono::steady_clock::now();
    JsonBraceTracker jsonTracker;
    const int genBudget = std::min(maxGen, ctxSize - nPrompt - 4);
    out.genBudget = genBudget;
    std::vector<llama_token_data> curData;

    while (out.generatedTokens < genBudget) {
        if (cancelFlag && cancelFlag->load(std::memory_order_acquire)) {
            out.cancelled = true;
            cleanup();
            return out;
        }

        llama_token newTok = llama_sampler_sample(smpl, ctx, -1);
        if (grmr != nullptr) {
            llama_token_data td{newTok, 1.0f, 0.0f};
            llama_token_data_array tda{&td, 1, -1, false};
            llama_sampler_apply(grmr, &tda);
            if (td.logit == -INFINITY) {
                const float* logits = llama_get_logits_ith(ctx, -1);
                if (logits != nullptr && nVocab > 0) {
                    if (curData.size() != static_cast<size_t>(nVocab))
                        curData.resize(static_cast<size_t>(nVocab));
                    for (int32_t tid = 0; tid < nVocab; ++tid)
                        curData[static_cast<size_t>(tid)] = {tid, logits[tid], 0.0f};
                    llama_token_data_array curArr{curData.data(), curData.size(), -1, false};
                    llama_sampler_apply(grmr, &curArr);
                    llama_sampler_apply(smpl, &curArr);
                    if (curArr.selected >= 0 && static_cast<size_t>(curArr.selected) < curData.size())
                        newTok = curData[static_cast<size_t>(curArr.selected)].id;
                }
            }
        }

        llama_sampler_accept(smpl, newTok);
        if (grmr != nullptr)
            llama_sampler_accept(grmr, newTok);

        if (llama_vocab_is_eog(vocab, newTok)) {
            out.hitEog = true;
            break;
        }

        char pieceBuf[256]{};
        const int pieceLen = llama_token_to_piece(vocab, newTok, pieceBuf, sizeof(pieceBuf), 0, false);
        if (pieceLen > 0) {
            const std::string_view piece(pieceBuf, static_cast<size_t>(pieceLen));
            out.rawGenerated.append(piece);
            jsonTracker.feed(piece);
        }
        ++out.generatedTokens;

        if (jsonTracker.complete) {
            out.hitEog = true;
            break;
        }

        if ((out.generatedTokens % 8) == 0) {
            std::string repReason;
            if (model::AiGenerationPolicy::detectDegenerateRepetition(out.rawGenerated, &repReason)) {
                cleanup();
                out.completed = false;
                out.error = "Aborted repetitive generation loop at " + std::to_string(out.generatedTokens)
                    + " tok (" + repReason + ").";
                return out;
            }
            const double elapsedSec = std::chrono::duration<double>(std::chrono::steady_clock::now() - genStart).count();
            if (elapsedSec > static_cast<double>(profile.maxPassSeconds)) {
                cleanup();
                out.completed = false;
                out.error = "Local generation exceeded time limit (" + std::to_string(profile.maxPassSeconds) + "s).";
                return out;
            }
        }

        if ((out.generatedTokens % 16) == 0) {
            const double sec = std::max(0.05, std::chrono::duration<double>(std::chrono::steady_clock::now() - genStart).count());
            const double tps = static_cast<double>(out.generatedTokens) / sec;
            std::ostringstream pmsg;
            pmsg << progressPrefix << " " << (hw.willUseGpu ? "GPU" : "CPU") << ": " << out.generatedTokens
                 << " tok (" << std::fixed << std::setprecision(1) << tps << " t/s)";
            progress(pmsg.str());
        }

        llama_batch_ext_clear(batch);
        const int32_t idx = llama_batch_ext_add_token(batch, 0, newTok);
        const llama_pos p = curPos++;
        llama_batch_ext_set_pos(batch, idx, &p);
        llama_batch_ext_set_output_logits(batch, idx, true);
        if (llama_process(ctx, LLAMA_PROCESS_TYPE_DECODE, batch) != 0)
            break;
    }

    cleanup();
    out.completed = true;
    return out;
}

bool parseCandidateOutputJson(
    const SinglePassOutcome& pass,
    const model::AssistExecutionOptions& options,
    const LocalLlmHardwareStatus& hw,
    nlohmann::json& outJson,
    std::string& outDiag)
{
    std::string parseErr;
    const std::string modeTag = (pass.appliedLora != LocalLoraRole::None)
        ? (std::string("LoRA:") + LocalGgufLoraOrchestrator::roleKey(pass.appliedLora))
        : (hw.willUseGpu ? hw.gpuBackend : "CPU");

    if (AssistByokClient::extractCandidatePatchJson(pass.rawGenerated, outJson, parseErr)) {
        outDiag = "Local GGUF (" + std::to_string(pass.generatedTokens) + " tok, " + modeTag
            + (pass.usedGrammar ? ", GBNF)" : ")");
        return true;
    }
    if (options.scope == model::AssistEditScope::UiAndShaderOnly
        && pass.rawGenerated.find("mainImage") != std::string::npos) {
        outJson = {{"partial", true}, {"customFragmentShader", pass.rawGenerated}};
        outDiag = "Local GGUF shader (" + std::to_string(pass.generatedTokens) + " tok)";
        return true;
    }
    try {
        const size_t a = pass.rawGenerated.find('{');
        const size_t b = pass.rawGenerated.rfind('}');
        if (a != std::string::npos && b != std::string::npos && b > a) {
            const auto j = nlohmann::json::parse(pass.rawGenerated.substr(a, b - a + 1));
            if (j.is_object() && (j.contains("scene") || j.contains("paramUpdates") || j.contains("addNodes")
                                  || j.contains("graph") || j.contains("widgetBindings")
                                  || j.contains("customFragmentShader") || j.contains("webUiHtml"))) {
                outJson = j;
                outDiag = "Local GGUF delta (" + std::to_string(pass.generatedTokens) + " tok, " + modeTag + ")";
                return true;
            }
        }
    } catch (...) {}

    outDiag = (!pass.hitEog && pass.generatedTokens >= pass.genBudget)
        ? ("Local model reached token budget (" + std::to_string(pass.generatedTokens) + " tok) before completing JSON.")
        : (parseErr.empty() ? "Local model returned unrecognized output." : parseErr);
    return false;
}
#endif

void LocalGgufClient::requestPatchJsonAsync(
    StudioPreferences prefs,
    std::string prompt,
    nlohmann::json /*docSnapshotJson*/,
    nlohmann::json contextSliceJson,
    model::AssistExecutionOptions options,
    std::shared_ptr<std::atomic<bool>> cancelFlag,
    std::function<void(ByokResponse)> onComplete,
    std::function<void(std::string)> onProgress)
{
    const auto modelPath = resolveModelPath(prefs);
    const auto fileInfo = inspectModelFile(modelPath);
    if (!fileInfo.exists || !fileInfo.validMagic || fileInfo.isPlaceholder) {
        ByokResponse r;
        r.usedRemote = false;
        r.success = false;
        r.diagnostic = fileInfo.diagnostic;
        dispatchCompleteAsync(cancelFlag, std::move(onComplete), std::move(r));
        return;
    }

#if !PLUGIT_HAS_LOCAL_LLM
    ByokResponse r;
    r.usedRemote = false;
    r.success = false;
    r.diagnostic = "Built without PLUGIT_ENABLE_LOCAL_LLM=ON.";
    dispatchCompleteAsync(cancelFlag, std::move(onComplete), std::move(r));
    return;
#else
    auto& sessRoot = cachedSession();
    auto* pool = sessRoot.getOrCreatePool();
    if (pool == nullptr) {
        ByokResponse r;
        r.usedRemote = false;
        r.success = false;
        r.diagnostic = "Local LLM worker shutting down.";
        dispatchCompleteAsync(cancelFlag, std::move(onComplete), std::move(r));
        return;
    }

    sessRoot.activitySeq.fetch_add(1, std::memory_order_acq_rel);
    sessRoot.inFlightRequests.fetch_add(1, std::memory_order_acq_rel);

    pool->addJob([prefs = std::move(prefs),
                                 prompt = std::move(prompt),
                                 contextSliceJson = std::move(contextSliceJson),
                                 options,
                                 modelPath,
                                 cancelFlag = std::move(cancelFlag),
                                 onComplete = std::move(onComplete),
                                 onProgress = std::move(onProgress)]() mutable {
        auto& sess = cachedSession();
        struct RequestLifetimeGuard {
            CachedLlamaSession& s;
            ~RequestLifetimeGuard()
            {
                if (s.mu.try_lock()) {
                    s.clearAdaptersLocked();
                    s.mu.unlock();
                }
                const int rem = s.inFlightRequests.fetch_sub(1, std::memory_order_acq_rel) - 1;
                const uint64_t seq = s.activitySeq.fetch_add(1, std::memory_order_acq_rel) + 1;
                if (rem <= 0 && !s.shuttingDown.load(std::memory_order_acquire))
                    scheduleIdleUnloadIfQuiet(seq);
            }
        } lifetimeGuard{sess};

        auto finish = [&](ByokResponse r) {
            if (!sess.shuttingDown.load(std::memory_order_acquire))
                dispatchCompleteAsync(cancelFlag, std::move(onComplete), std::move(r));
        };
        auto progress = [&](std::string msg) {
            if (sess.shuttingDown.load(std::memory_order_acquire)
                || !onProgress
                || (cancelFlag && cancelFlag->load(std::memory_order_acquire))
                || juce::MessageManager::getInstanceWithoutCreating() == nullptr)
                return;
            juce::MessageManager::callAsync([m = std::move(msg), cancelFlag, cb = onProgress]() mutable {
                if (cancelFlag && cancelFlag->load(std::memory_order_acquire))
                    return;
                cb(std::move(m));
            });
        };

        ByokResponse resp;
        resp.usedRemote = true;

        const auto hw = probeHardwareStatus(prefs);
        const std::string pathStr = fsPathToUtf8(modelPath);

        std::lock_guard<std::mutex> lock(sess.mu);
        if (sess.shuttingDown.load(std::memory_order_acquire)
            || (cancelFlag && cancelFlag->load(std::memory_order_acquire))) {
            return;
        }
        if (!sess.backendInited) {
            llama_backend_init();
            sess.backendInited = true;
        }

        if (sess.model == nullptr || sess.loadedPath != pathStr || sess.loadedGpuLayers != hw.effectiveGpuLayers) {
            progress("Loading " + modelPath.filename().string() + (hw.willUseGpu ? " (GPU)..." : " (CPU)..."));
            sess.clearAdaptersLocked();
            if (sess.model != nullptr) {
                llama_model_free(sess.model);
                sess.model = nullptr;
                sess.modelLoaded.store(false, std::memory_order_release);
            }
            struct ModelLoadAbortCtx {
                const std::atomic<bool>* shuttingDown = nullptr;
                const std::atomic<bool>* cancelFlag = nullptr;
            } abortCtx{&sess.shuttingDown, cancelFlag.get()};
            llama_model_params mparams = llama_model_default_params();
            mparams.n_gpu_layers = hw.effectiveGpuLayers;
            mparams.progress_callback = [](float /*progress*/, void* ud) -> bool {
                const auto* ac = static_cast<const ModelLoadAbortCtx*>(ud);
                if (ac == nullptr) return true;
                if (ac->shuttingDown && ac->shuttingDown->load(std::memory_order_acquire))
                    return false;
                if (ac->cancelFlag && ac->cancelFlag->load(std::memory_order_acquire))
                    return false;
                return true;
            };
            mparams.progress_callback_user_data = &abortCtx;
            sess.model = llama_model_load_from_file(pathStr.c_str(), mparams);
            if (sess.model == nullptr && hw.effectiveGpuLayers > 0
                && !sess.shuttingDown.load(std::memory_order_acquire)
                && !(cancelFlag && cancelFlag->load(std::memory_order_acquire))) {
                progress("GPU model load failed — retrying on CPU...");
                mparams.n_gpu_layers = 0;
                sess.model = llama_model_load_from_file(pathStr.c_str(), mparams);
                if (sess.model != nullptr) {
                    const_cast<LocalLlmHardwareStatus&>(hw).effectiveGpuLayers = 0;
                    const_cast<LocalLlmHardwareStatus&>(hw).willUseGpu = false;
                }
            }
            if (sess.shuttingDown.load(std::memory_order_acquire)
                || (cancelFlag && cancelFlag->load(std::memory_order_acquire))) {
                if (sess.model != nullptr) {
                    llama_model_free(sess.model);
                    sess.model = nullptr;
                    sess.modelLoaded.store(false, std::memory_order_release);
                }
                return;
            }
            if (sess.model == nullptr) {
                resp.diagnostic = "Failed to load GGUF model: " + pathStr;
                finish(std::move(resp));
                return;
            }
            sess.loadedPath = pathStr;
            sess.loadedGpuLayers = hw.effectiveGpuLayers;
            sess.modelLoaded.store(true, std::memory_order_release);
        }

        const std::string grammarText = prefs.assistLocalUseGrammar ? loadGrammarTextOrFallback(prefs) : std::string{};
        bool runTwoStage = false;
        const LocalLoraRole selectedRole = selectLoraForRequest(prefs, options, prompt, contextSliceJson, &runTwoStage);
        const int maxGen = resolveMaxGenerationTokens(prefs, options);

        if (runTwoStage) {
            // Stage 1: DSP LoRA generates validated audio graph
            auto dspOpts = options;
            dspOpts.scope = model::AssistEditScope::BackendDspOnly;
            const std::string dspSys = buildLocalSystemInstructions(dspOpts, prompt);
            const nlohmann::json dspCtx = model::AiGenerationPolicy::compactContextSliceForBudget(
                LocalGgufLoraOrchestrator::buildStage1DspContextSlice(prompt, contextSliceJson));
            const int dspBudget = std::min(maxGen, prefs.assistLocalMaxTokensOverride > 0 ? 2560 : 2048);

            const auto pass1 = runSingleInferenceLocked(
                sess, prefs, hw, LocalLoraRole::Dsp, dspOpts.scope, dspSys,
                prompt + "\nContext:\n" + dspCtx.dump(), dspBudget, grammarText,
                "Stage 1/2 (DSP LoRA):", cancelFlag, progress);
            if (pass1.cancelled)
                return;
            if (!pass1.completed) {
                resp.diagnostic = pass1.error;
                finish(std::move(resp));
                return;
            }
            nlohmann::json dspJson;
            std::string dspDiag;
            if (!parseCandidateOutputJson(pass1, dspOpts, hw, dspJson, dspDiag)) {
                resp.diagnostic = "Stage 1 (DSP LoRA): " + dspDiag;
                finish(std::move(resp));
                return;
            }

            // Stage 2: UI LoRA generates aligned front panel, shaders & widget bindings for Pass 1 nodes
            auto uiOpts = options;
            uiOpts.scope = model::AssistEditScope::UiAndShaderOnly;
            const nlohmann::json uiCtx = model::AiGenerationPolicy::compactContextSliceForBudget(
                LocalGgufLoraOrchestrator::buildStage2UiContextSlice(prompt, dspJson, options));
            const bool uiUsesWeb = uiCtx.contains("scene") && uiCtx["scene"].is_object()
                && uiCtx["scene"].value("useWebViewUi", false);
            const std::string uiSys = buildLocalSystemInstructions(uiOpts, prompt, uiUsesWeb);
            const std::string uiPrompt = LocalGgufLoraOrchestrator::buildStage2UiPrompt(prompt, uiCtx);
            const bool allowLargerUi = (prefs.assistLocalMaxTokensOverride > 0)
                || model::AiGenerationPolicy::promptExplicitlyRequestsWebView(prompt);
            const int uiBudget = std::min(maxGen, allowLargerUi ? std::min(maxGen, 4096) : 2048);

            const auto pass2 = runSingleInferenceLocked(
                sess, prefs, hw, LocalLoraRole::Ui, uiOpts.scope, uiSys,
                uiPrompt + "\nContext:\n" + uiCtx.dump(), uiBudget, grammarText,
                "Stage 2/2 (UI LoRA):", cancelFlag, progress);
            if (pass2.cancelled)
                return;

            nlohmann::json uiJson = nlohmann::json::object();
            std::string uiDiag;
            const bool uiOk = pass2.completed && parseCandidateOutputJson(pass2, uiOpts, hw, uiJson, uiDiag);

            std::string mergeErr;
            if (LocalGgufLoraOrchestrator::mergeTwoStageCreateResults(
                    prompt, dspJson, uiJson, options, resp.candidatePatchJson, mergeErr)) {
                resp.success = true;
                resp.diagnostic = "2-Stage Multi-LoRA (" + std::to_string(pass1.generatedTokens + pass2.generatedTokens)
                    + " tok, dsp+ui" + (uiOk ? "" : " w/ fallback UI") + ")";
            } else {
                resp.diagnostic = mergeErr;
            }
            finish(std::move(resp));
            return;
        }

        // Single-pass execution (base model.gguf, or specialist edit/ui/dsp/game LoRA)
        const nlohmann::json compactCtx = model::AiGenerationPolicy::compactContextSliceForBudget(contextSliceJson);
        const bool existingUsesWeb = compactCtx.contains("scene") && compactCtx["scene"].is_object()
            && compactCtx["scene"].value("useWebViewUi", false);
        const std::string sysInstr = buildLocalSystemInstructions(options, prompt, existingUsesWeb);
        const std::string userMsgText = prompt + "\nContext:\n" + compactCtx.dump();
        const std::string prefix = (selectedRole != LocalLoraRole::None)
            ? (std::string("LoRA:") + LocalGgufLoraOrchestrator::roleKey(selectedRole))
            : std::string("Local");

        const auto pass = runSingleInferenceLocked(
            sess, prefs, hw, selectedRole, options.scope, sysInstr, userMsgText, maxGen, grammarText,
            prefix, cancelFlag, progress);
        if (pass.cancelled)
            return;
        if (!pass.completed) {
            resp.diagnostic = pass.error;
            finish(std::move(resp));
            return;
        }

        resp.success = parseCandidateOutputJson(pass, options, hw, resp.candidatePatchJson, resp.diagnostic);
        finish(std::move(resp));
    });
#endif
}

int LocalGgufClient::computeIdleUnloadDelayMs(uint64_t availPhysMb, uint32_t memoryLoadPct) noexcept
{
    if ((availPhysMb > 0 && availPhysMb < 3072ull) || memoryLoadPct >= 75u)
        return 5000;
    return 45000;
}

bool LocalGgufClient::isModelLoadedInMemory() noexcept
{
#if PLUGIT_HAS_LOCAL_LLM
    return cachedSession().modelLoaded.load(std::memory_order_acquire);
#else
    return false;
#endif
}

void LocalGgufClient::unloadCachedModel()
{
#if PLUGIT_HAS_LOCAL_LLM
    auto& sess = cachedSession();
    std::lock_guard<std::mutex> lock(sess.mu);
    sess.clearAdaptersLocked();
    if (sess.model != nullptr) {
        llama_model_free(sess.model);
        sess.model = nullptr;
        sess.loadedPath.clear();
        sess.loadedGpuLayers = -1;
        sess.modelLoaded.store(false, std::memory_order_release);
    }
#endif
}

void LocalGgufClient::unloadCachedModelAsync()
{
#if PLUGIT_HAS_LOCAL_LLM
    auto& sess = cachedSession();
    if (sess.shuttingDown.load(std::memory_order_acquire)
        || !sess.modelLoaded.load(std::memory_order_acquire))
        return;
    if (auto* pool = sess.getOrCreatePool()) {
        pool->addJob([]() {
            LocalGgufClient::unloadCachedModel();
        });
    }
#endif
}

} // namespace plugit::editor
