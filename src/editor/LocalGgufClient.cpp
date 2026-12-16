#include "plugit/editor/LocalGgufClient.h"
#include "plugit/model/McpDocsIndex.h"
#include "plugit/nodes/CoreNodes.h"
#include <juce_events/juce_events.h>
#include <algorithm>
#include <chrono>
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

juce::ThreadPool& sharedLocalLlmPool()
{
    static juce::ThreadPool kPool(1);
    return kPool;
}

#if PLUGIT_HAS_LOCAL_LLM
struct CachedLlamaSession {
    std::mutex mu;
    bool backendInited = false;
    llama_model* model = nullptr;
    std::string loadedPath;
    int loadedGpuLayers = -1;

    ~CachedLlamaSession()
    {
        if (model != nullptr) {
            llama_model_free(model);
            model = nullptr;
        }
        if (backendInited) {
            llama_backend_free();
            backendInited = false;
        }
    }
};

CachedLlamaSession& cachedSession()
{
    static CachedLlamaSession kSess;
    return kSess;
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
    st.willUseGpu = !forceCpu && st.compiledWithGpuOffload;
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
    std::string_view prompt)
{
    std::ostringstream sys;
    if (options.scope == model::AssistEditScope::UiAndShaderOnly) {
        sys << "You are Plugit UI & Shader Designer. Modify ONLY visuals of the provided scene slice.\n"
            << "Output strictly valid JSON matching {\"partial\":true,\"scene\":{\"panelTitle\":\"...\",\"backgroundColor\":4279046684,"
            << "\"accentColor\":4280472558,\"lookMode\":\"...\",\"knobStyle\":\"...\",\"customFragmentShader\":\"...\","
            << "\"webUiHtml\":\"...\",\"webUiCss\":\"...\",\"webUiJs\":\"...\"}}\n"
            << "Preserve existing node wiring and widget param bindings.\n";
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
    sharedLocalLlmPool().addJob([prefs = std::move(prefs),
                                 prompt = std::move(prompt),
                                 contextSliceJson = std::move(contextSliceJson),
                                 options,
                                 modelPath,
                                 cancelFlag = std::move(cancelFlag),
                                 onComplete = std::move(onComplete),
                                 onProgress = std::move(onProgress)]() mutable {
        auto finish = [&](ByokResponse r) {
            dispatchCompleteAsync(cancelFlag, std::move(onComplete), std::move(r));
        };
        auto progress = [&](std::string msg) {
            if (!onProgress || (cancelFlag && cancelFlag->load(std::memory_order_acquire)))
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

        auto& sess = cachedSession();
        std::lock_guard<std::mutex> lock(sess.mu);
        if (!sess.backendInited) {
            llama_backend_init();
            sess.backendInited = true;
        }

        if (sess.model == nullptr || sess.loadedPath != pathStr || sess.loadedGpuLayers != hw.effectiveGpuLayers) {
            progress("Loading " + modelPath.filename().string() + (hw.willUseGpu ? " (GPU)..." : " (CPU)..."));
            if (sess.model != nullptr) {
                llama_model_free(sess.model);
                sess.model = nullptr;
            }
            llama_model_params mparams = llama_model_default_params();
            mparams.n_gpu_layers = hw.effectiveGpuLayers;
            sess.model = llama_model_load_from_file(pathStr.c_str(), mparams);
            if (sess.model == nullptr) {
                resp.diagnostic = "Failed to load GGUF model: " + pathStr;
                finish(std::move(resp));
                return;
            }
            sess.loadedPath = pathStr;
            sess.loadedGpuLayers = hw.effectiveGpuLayers;
        }

        const llama_vocab* vocab = llama_model_get_vocab(sess.model);
        const std::string sysInstr = buildLocalSystemInstructions(options, prompt);
        std::ostringstream userMsg;
        userMsg << prompt << "\nContext:\n" << contextSliceJson.dump();

        const std::string fullPrompt =
            "<|im_start|>system\n" + sysInstr + "<|im_end|>\n"
            "<|im_start|>user\n" + userMsg.str() + "<|im_end|>\n"
            "<|im_start|>assistant\n";

        std::vector<llama_token> promptTokens(fullPrompt.size() + 32);
        const int32_t nPrompt = llama_tokenize(
            vocab, fullPrompt.c_str(), static_cast<int32_t>(fullPrompt.size()),
            promptTokens.data(), static_cast<int32_t>(promptTokens.size()), true, true);
        if (nPrompt <= 0) {
            resp.diagnostic = "Failed to tokenize prompt for local GGUF model.";
            finish(std::move(resp));
            return;
        }
        promptTokens.resize(static_cast<size_t>(nPrompt));

        const int maxGen = resolveMaxGenerationTokens(prefs, options);
        const int desiredCtx = std::max(prefs.assistLocalContextSize, nPrompt + maxGen + 64);
        const int ctxSize = std::clamp(desiredCtx, 1024, 16384);
        if (nPrompt + 32 >= ctxSize) {
            resp.diagnostic = "Prompt exceeds local context window (" + std::to_string(nPrompt) + " tokens).";
            finish(std::move(resp));
            return;
        }

        llama_context_params cparams = llama_context_default_params();
        cparams.n_ctx = static_cast<uint32_t>(ctxSize);
        cparams.n_batch = 512;
        cparams.n_threads = hw.cpuThreads;
        cparams.n_threads_batch = hw.cpuThreads;

        llama_context* ctx = llama_init_from_model(sess.model, cparams);
        if (ctx == nullptr) {
            resp.diagnostic = "Failed to create llama_context for " + modelPath.filename().string();
            finish(std::move(resp));
            return;
        }

        auto sparams = llama_sampler_chain_default_params();
        llama_sampler* smpl = llama_sampler_chain_init(sparams);
        llama_sampler_chain_add(smpl, llama_sampler_init_top_k(20));
        llama_sampler_chain_add(smpl, llama_sampler_init_top_p(0.80f, 1));
        llama_sampler_chain_add(smpl, llama_sampler_init_temp(0.20f));
        llama_sampler_chain_add(smpl, llama_sampler_init_dist(42u));

        llama_batch_ext* batch = llama_batch_ext_init(ctx);
        const int32_t chunkMax = static_cast<int32_t>(cparams.n_batch);
        llama_pos curPos = 0;

        progress(hw.willUseGpu ? "Prefill (GPU)..." : "Prefill (CPU)...");
        for (int32_t off = 0; off < nPrompt; off += chunkMax) {
            if (cancelFlag && cancelFlag->load(std::memory_order_acquire))
                break;
            llama_batch_ext_clear(batch);
            const int32_t count = std::min(chunkMax, nPrompt - off);
            for (int32_t i = 0; i < count; ++i) {
                const int32_t idx = llama_batch_ext_add_token(batch, 0, promptTokens[static_cast<size_t>(off + i)]);
                const llama_pos p = curPos++;
                llama_batch_ext_set_pos(batch, idx, &p);
                llama_batch_ext_set_output_logits(batch, idx, (off + i) == (nPrompt - 1));
            }
            if (llama_process(ctx, LLAMA_PROCESS_TYPE_DECODE, batch) != 0) {
                llama_batch_ext_free(batch);
                llama_sampler_free(smpl);
                llama_free(ctx);
                resp.diagnostic = "llama_process failed during prompt prefill.";
                finish(std::move(resp));
                return;
            }
        }

        const auto genStart = std::chrono::steady_clock::now();
        std::string rawGenerated;
        JsonBraceTracker jsonTracker;
        int generatedCount = 0;
        const int genBudget = std::min(maxGen, ctxSize - nPrompt - 4);
        bool hitEog = false;

        while (generatedCount < genBudget) {
            if (cancelFlag && cancelFlag->load(std::memory_order_acquire))
                break;

            const llama_token newTok = llama_sampler_sample(smpl, ctx, -1);
            llama_sampler_accept(smpl, newTok);
            if (llama_vocab_is_eog(vocab, newTok)) {
                hitEog = true;
                break;
            }

            char pieceBuf[256]{};
            const int pieceLen = llama_token_to_piece(vocab, newTok, pieceBuf, sizeof(pieceBuf), 0, false);
            if (pieceLen > 0) {
                const std::string_view piece(pieceBuf, static_cast<size_t>(pieceLen));
                rawGenerated.append(piece);
                jsonTracker.feed(piece);
            }
            ++generatedCount;

            if (jsonTracker.complete) {
                hitEog = true;
                break;
            }

            if ((generatedCount % 16) == 0) {
                const double sec = std::max(0.05, std::chrono::duration<double>(std::chrono::steady_clock::now() - genStart).count());
                const double tps = static_cast<double>(generatedCount) / sec;
                std::ostringstream pmsg;
                pmsg << "Local " << (hw.willUseGpu ? "GPU" : "CPU") << ": " << generatedCount
                     << " tok (" << std::fixed << std::setprecision(1) << tps << " t/s)";
                progress(pmsg.str());
            }

            llama_batch_ext_clear(batch);
            const int32_t idx = llama_batch_ext_add_token(batch, 0, newTok);
            const llama_pos p = curPos++;
            llama_batch_ext_set_pos(batch, idx, &p);
            llama_batch_ext_set_output_logits(batch, idx, true);
            const int dret = llama_process(ctx, LLAMA_PROCESS_TYPE_DECODE, batch);
            if (dret != 0)
                break;
        }

        llama_batch_ext_free(batch);
        llama_sampler_free(smpl);
        llama_free(ctx);

        if (cancelFlag && cancelFlag->load(std::memory_order_acquire))
            return;

        std::string parseErr;
        if (AssistByokClient::extractCandidatePatchJson(rawGenerated, resp.candidatePatchJson, parseErr)) {
            resp.success = true;
            resp.diagnostic = "Local GGUF (" + std::to_string(generatedCount) + " tok, " + (hw.willUseGpu ? hw.gpuBackend : "CPU") + ")";
        } else if (options.scope == model::AssistEditScope::UiAndShaderOnly
                   && rawGenerated.find("mainImage") != std::string::npos) {
            resp.candidatePatchJson = {
                {"partial", true},
                {"customFragmentShader", rawGenerated}
            };
            resp.success = true;
            resp.diagnostic = "Local GGUF shader (" + std::to_string(generatedCount) + " tok)";
        } else {
            // Also accept partial delta JSON objects returned in ModifyCurrent/UiAndShaderOnly!
            try {
                const size_t a = rawGenerated.find('{');
                const size_t b = rawGenerated.rfind('}');
                if (a != std::string::npos && b != std::string::npos && b > a) {
                    const auto j = nlohmann::json::parse(rawGenerated.substr(a, b - a + 1));
                    if (j.is_object() && (j.contains("scene") || j.contains("paramUpdates") || j.contains("addNodes")
                                          || j.contains("graph") || j.contains("widgetBindings")
                                          || j.contains("customFragmentShader") || j.contains("webUiHtml"))) {
                        resp.candidatePatchJson = j;
                        resp.success = true;
                        resp.diagnostic = "Local GGUF delta (" + std::to_string(generatedCount) + " tok)";
                    }
                }
            } catch (...) {}
            if (!resp.success) {
                resp.diagnostic = (!hitEog && generatedCount >= genBudget)
                    ? ("Local model reached token budget (" + std::to_string(generatedCount) + " tok) before completing JSON.")
                    : (parseErr.empty() ? "Local model returned unrecognized output." : parseErr);
            }
        }
        finish(std::move(resp));
    });
#endif
}

void LocalGgufClient::unloadCachedModel()
{
#if PLUGIT_HAS_LOCAL_LLM
    auto& sess = cachedSession();
    std::lock_guard<std::mutex> lock(sess.mu);
    if (sess.model != nullptr) {
        llama_model_free(sess.model);
        sess.model = nullptr;
        sess.loadedPath.clear();
        sess.loadedGpuLayers = -1;
    }
#endif
}

} // namespace plugit::editor
