#include "plugit/nodes/MultisamplerNode.h"
#include "plugit/nodes/SelectiveNodes.h"
#include "plugit/core/dsp/AudioFileDecoder.h"
#include "plugit/core/dsp/PathSandbox.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <filesystem>

namespace plugit::nodes {

using namespace plugit::core;
using namespace plugit::core::dsp;

MultisamplerNode::MultisamplerNode()
{
    engine_.prepare(48000.0);
    worker_ = std::thread([this]() { try { workerLoop(); } catch (...) {} });
}

MultisamplerNode::~MultisamplerNode()
{
    {
        std::lock_guard<std::mutex> lock(workerMutex_);
        quitWorker_ = true;
        workerCv_.notify_all();
    }
    if (worker_.joinable())
        worker_.join();

    engine_.setBank(nullptr, {});
    engine_.shutdown();
    ownedBank_.reset();
    retiredQueue_.clear();
}

std::span<const PortDescriptor> MultisamplerNode::getPorts() const noexcept
{
    static constexpr PortDescriptor kPorts[] = {
        {"MIDI In",       SignalType::Midi,  false},
        {"Pitch CV",      SignalType::CV,    false},
        {"Gain CV",       SignalType::CV,    false},
        {"Path Data",     SignalType::Data,  false},
        {"Out L",         SignalType::Audio, true},
        {"Out R",         SignalType::Audio, true},
        {"Active Voices", SignalType::CV,    true},
        {"DFD Underruns", SignalType::CV,    true},
    };
    return kPorts;
}

std::span<const ParameterDescriptor> MultisamplerNode::getParameters() const noexcept
{
    static constexpr ParameterDescriptor kParams[] = {
        {"gain",        "Gain",         0.0f,   2.0f,    0.85f, 1.0f, ""},
        {"transpose",   "Transpose",    -24.0f, 24.0f,   0.0f,  1.0f, "st", "", 1.0f},
        {"tune",        "Tune",         -100.0f,100.0f,  0.0f,  1.0f, "ct"},
        {"polyphony",   "Polyphony",    1.0f,   64.0f,   64.0f, 1.0f, "", "", 1.0f},
        {"attackScale", "Attack Scale", 0.05f,  4.0f,    1.0f,  0.5f, "x"},
        {"releaseScale","Release Scale",0.05f,  4.0f,    1.0f,  0.5f, "x"},
        {"velCurve",    "Vel Curve",    0.25f,  4.0f,    1.0f,  0.5f, ""},
        {"bendRange",   "Bend Range",   1.0f,   24.0f,   2.0f,  1.0f, "st", "", 1.0f},
        {"preloadKb",   "Preload KB",   8.0f,   512.0f,  64.0f, 0.5f, "KB"},
        {"ramBudgetMb", "RAM Budget",   16.0f,  2048.0f, 512.0f,0.5f, "MB"},
        {"multiOut",    "Multi-Out",    0.0f,   1.0f,    0.0f,  1.0f, "", "Main Stereo|Per-Group Aux", 1.0f},
        {"dfdMode",     "Stream Mode",  0.0f,   1.0f,    1.0f,  1.0f, "", "Full RAM|DFD Stream", 1.0f},
    };
    return kParams;
}

void MultisamplerNode::prepare(double sampleRate, size_t)
{
    engine_.prepare(sampleRate);
}

void MultisamplerNode::reset() noexcept
{
    engine_.reset();
    outPeakAtom_.store(0.0f, std::memory_order_relaxed);
}

void MultisamplerNode::setParameter(uint32_t idx, float value) noexcept
{
    switch (idx) {
    case 0: gain_.store(std::clamp(value, 0.0f, 2.0f), std::memory_order_relaxed); break;
    case 1: transpose_.store(std::clamp(std::round(value), -24.0f, 24.0f), std::memory_order_relaxed); break;
    case 2: tuneCents_.store(std::clamp(value, -100.0f, 100.0f), std::memory_order_relaxed); break;
    case 3: polyphony_.store(static_cast<int>(std::clamp(std::round(value), 1.0f, 64.0f)), std::memory_order_relaxed); break;
    case 4: attackScale_.store(std::clamp(value, 0.05f, 4.0f), std::memory_order_relaxed); break;
    case 5: releaseScale_.store(std::clamp(value, 0.05f, 4.0f), std::memory_order_relaxed); break;
    case 6: velCurve_.store(std::clamp(value, 0.25f, 4.0f), std::memory_order_relaxed); break;
    case 7: bendRange_.store(std::clamp(std::round(value), 1.0f, 24.0f), std::memory_order_relaxed); break;
    case 8: preloadKb_.store(static_cast<int>(std::clamp(std::round(value), 8.0f, 512.0f)), std::memory_order_relaxed); break;
    case 9:
        ramBudgetMb_.store(static_cast<int>(std::clamp(std::round(value), 16.0f, 2048.0f)), std::memory_order_relaxed);
        MultisamplePool::shared().setRamBudgetMb(static_cast<size_t>(ramBudgetMb_.load(std::memory_order_relaxed)));
        break;
    case 10: multiOut_.store(value >= 0.5f, std::memory_order_relaxed); break;
    case 11: dfdMode_.store(value >= 0.5f, std::memory_order_relaxed); break;
    default: break;
    }
}

void MultisamplerNode::processSubBlock(
    const ProcessContext& ctx,
    std::span<const PortView> inputs,
    std::span<PortView> outputs) noexcept
{
    const uint64_t enterEpoch = audioEpoch_.fetch_add(1u, std::memory_order_seq_cst);
    const size_t n = std::min(ctx.numSamples, kSubBlockSize);
    float* outL = outputs[0].audioOrCv.data();
    float* outR = outputs[1].audioOrCv.data();
    std::fill_n(outL, n, 0.0f);
    std::fill_n(outR, n, 0.0f);

    const auto* bank = activeBankPtr_.load(std::memory_order_acquire);
    const float velCurve = velCurve_.load(std::memory_order_relaxed);
    const float bendRange = bendRange_.load(std::memory_order_relaxed);

    // Handle MIDI input events cleanly with zero heap allocation
    if (!inputs.empty() && inputs[0].midiCount != nullptr) {
        const size_t mCount = *inputs[0].midiCount;
        for (size_t i = 0; i < mCount; ++i) {
            const auto& ev = inputs[0].midiEvents[i];
            const uint8_t kind = ev.status & 0xF0u;
            if (kind == 0x90u && ev.data2 > 0) {
                engine_.noteOn(ev.data1, static_cast<float>(ev.data2) / 127.0f, bank, velCurve);
            } else if (kind == 0x80u || (kind == 0x90u && ev.data2 == 0)) {
                engine_.noteOff(ev.data1, bank);
            } else if (kind == 0xB0u) {
                if (ev.data1 == 64)
                    engine_.setSustainPedal(ev.data2 >= 64, bank);
                else if (ev.data1 == 120 || ev.data1 == 123)
                    engine_.allNotesOff();
            } else if (kind == 0xE0u) {
                const int raw14 = (static_cast<int>(ev.data2) << 7) | static_cast<int>(ev.data1);
                const float norm = static_cast<float>(raw14 - 8192) / 8192.0f;
                engine_.setPitchBendSemis(norm * bendRange);
            }
        }
    }

    // Track incoming Path Data trigger index cleanly
    if (inputs.size() > 3 && inputs[3].dataCount != nullptr && *inputs[3].dataCount > 0) {
        const auto& atom = inputs[3].dataEvents[0];
        if (atom.kind == DataAtom::Kind::Int || atom.kind == DataAtom::Kind::Float) {
            const int iv = static_cast<int>(std::lround(atom.numericValue));
            lastDataIndex_.store(iv, std::memory_order_relaxed);
        }
    }

    const float pitchCvSemis = (inputs.size() > 1 && !inputs[1].audioOrCv.empty()) ? (inputs[1].audioOrCv[0] * 12.0f) : 0.0f;
    const float gainCv = (inputs.size() > 2 && !inputs[2].audioOrCv.empty()) ? std::clamp(inputs[2].audioOrCv[0] + 1.0f, 0.0f, 2.0f) : 1.0f;
    const float totalPitchSemis = transpose_.load(std::memory_order_relaxed)
                                + tuneCents_.load(std::memory_order_relaxed) * 0.01f
                                + pitchCvSemis;

    engine_.processSubBlock(
        n,
        bank,
        outL,
        outR,
        ctx.hostAuxOutLeft,
        ctx.hostAuxOutRight,
        ctx.hostAuxOutBusCount,
        multiOut_.load(std::memory_order_relaxed),
        static_cast<uint32_t>(polyphony_.load(std::memory_order_relaxed)),
        totalPitchSemis,
        attackScale_.load(std::memory_order_relaxed),
        releaseScale_.load(std::memory_order_relaxed),
        velCurve,
        gain_.load(std::memory_order_relaxed) * gainCv);

    float pk = 0.0f;
    for (size_t s = 0; s < n; ++s) {
        outL[s] = sanitizeSample(outL[s]);
        outR[s] = sanitizeSample(outR[s]);
        pk = std::max(pk, std::max(std::abs(outL[s]), std::abs(outR[s])));
    }
    const float prevPk = outPeakAtom_.load(std::memory_order_relaxed);
    outPeakAtom_.store(std::max(pk, prevPk * 0.92f), std::memory_order_relaxed);

    const float voicesF = static_cast<float>(engine_.activeVoiceCount());
    const float urF = static_cast<float>(engine_.underrunCount());
    if (outputs.size() > 2 && outputs[2].audioOrCv.size() >= n)
        std::fill_n(outputs[2].audioOrCv.data(), n, voicesF);
    if (outputs.size() > 3 && outputs[3].audioOrCv.size() >= n)
        std::fill_n(outputs[3].audioOrCv.data(), n, urF);
    audioEpoch_.store(enterEpoch + 2u, std::memory_order_seq_cst);
}

bool MultisamplerNode::readVisualTelemetry(NodeVisualTelemetry& out) const noexcept
{
    out.primaryValue = outPeakAtom_.load(std::memory_order_relaxed);
    out.secondaryValue = static_cast<float>(engine_.activeVoiceCount());
    out.phase = static_cast<float>(ramBytesAtom_.load(std::memory_order_relaxed)) / (1024.0f * 1024.0f);
    out.stage = static_cast<int32_t>(loadState_.load(std::memory_order_relaxed));
    out.packedColor = regionCountAtom_.load(std::memory_order_relaxed);
    return true;
}

std::unique_ptr<RetiredResource> MultisamplerNode::takeRetiredResource()
{
    std::lock_guard<std::mutex> lock(stateMutex_);
    if (retiredQueue_.empty())
        return nullptr;
    auto r = std::move(retiredQueue_.front());
    retiredQueue_.pop_front();
    return r;
}

bool MultisamplerNode::setProgramSource(std::string_view pathOrSfz, std::string* errOut)
{
    if (pathOrSfz.empty()) {
        std::lock_guard<std::mutex> lock(stateMutex_);
        sourcePath_.clear();
        inlineSfzFallback_.clear();
        engine_.setBank(nullptr, {});
        activeBankPtr_.store(nullptr, std::memory_order_seq_cst);
        const uint64_t epoch = audioEpoch_.load(std::memory_order_seq_cst);
        waitAudioEpochIdle(epoch);
        if (ownedBank_) {
            auto holder = std::make_unique<RetiredBankHolder>();
            holder->ref = ownedBank_;
            holder->retiredAtEpoch = epoch;
            retiredQueue_.push_back(std::move(holder));
        }
        ownedBank_.reset();
        const uint64_t curEpoch = audioEpoch_.load(std::memory_order_seq_cst);
        const bool idle = (curEpoch & 1u) == 0u;
        while (!retiredQueue_.empty() && idle && curEpoch > retiredQueue_.front()->retiredAtEpoch)
            retiredQueue_.pop_front();
        loadState_.store(static_cast<uint8_t>(LoadState::Empty), std::memory_order_release);
        regionCountAtom_.store(0, std::memory_order_relaxed);
        ramBytesAtom_.store(0, std::memory_order_relaxed);
        return true;
    }

    std::string srcStr(pathOrSfz);
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        if (srcStr.rfind("authored:", 0) == 0 && !inlineSfzFallback_.empty())
            srcStr = "sfz:" + inlineSfzFallback_;
        else
            sourcePath_ = srcStr;
    }
    loadState_.store(static_cast<uint8_t>(LoadState::Loading), std::memory_order_release);
    enqueueLoad(srcStr);
    if (errOut) errOut->clear();
    return true;
}

std::string_view MultisamplerNode::getProgramSource() const noexcept
{
    std::lock_guard<std::mutex> lock(stateMutex_);
    cachedSourceView_ = sourcePath_;
    return cachedSourceView_;
}

std::string MultisamplerNode::saveNodeCustomDataJson() const
{
    std::lock_guard<std::mutex> lock(stateMutex_);
    nlohmann::json j;
    j["assetPath"] = sourcePath_;
    if (!inlineSfzFallback_.empty())
        j["sfzText"] = inlineSfzFallback_;
    return j.dump();
}

bool MultisamplerNode::applyNodeCustomDataJson(const std::string& jsonStr)
{
    try {
        const auto j = nlohmann::json::parse(jsonStr);
        const std::string ap = j.value("assetPath", std::string{});
        const std::string sfz = j.value("sfzText", std::string{});
        {
            std::lock_guard<std::mutex> lock(stateMutex_);
            inlineSfzFallback_ = sfz;
        }
        if (!ap.empty() && ap.rfind("authored:", 0) != 0)
            return setProgramSource(ap, nullptr);
        if (!sfz.empty())
            return setProgramSource("sfz:" + sfz, nullptr);
        if (!ap.empty())
            return setProgramSource(ap, nullptr);
        return true;
    } catch (...) {
        return false;
    }
}

void MultisamplerNode::enqueueLoad(std::string source)
{
    {
        std::lock_guard<std::mutex> lock(workerMutex_);
        queuedSource_ = std::move(source);
        hasJob_ = true;
        pendingLoad_.store(true, std::memory_order_release);
    }
    workerCv_.notify_one();
}

bool MultisamplerNode::waitForPendingWork(int timeoutMs)
{
    std::unique_lock<std::mutex> lock(workerMutex_);
    return workerCv_.wait_for(lock, std::chrono::milliseconds(std::max(1, timeoutMs)), [&]() {
        return !pendingLoad_.load(std::memory_order_acquire) && !hasJob_;
    });
}

void MultisamplerNode::workerLoop()
{
    while (true) {
        std::string job;
        {
            std::unique_lock<std::mutex> lock(workerMutex_);
            workerCv_.wait(lock, [&]() { return quitWorker_ || hasJob_; });
            if (quitWorker_)
                break;
            job = std::move(queuedSource_);
            hasJob_ = false;
        }

        std::string err;
        (void)buildAndPublishBank(job, nullptr, &err);

        {
            std::lock_guard<std::mutex> lock(workerMutex_);
            if (!hasJob_)
                pendingLoad_.store(false, std::memory_order_release);
        }
        workerCv_.notify_all();
    }
}

bool MultisamplerNode::loadBankSynchronous(const std::string& pathOrSfz, std::string* errOut)
{
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        sourcePath_ = pathOrSfz;
    }
    return buildAndPublishBank(pathOrSfz, nullptr, errOut);
}

bool MultisamplerNode::applyAuthoredBank(const MultisampleBank& bank, std::string* errOut)
{
    const std::string sfz = bank.exportToSfz();
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        sourcePath_ = bank.sourcePath.empty() ? ("authored:" + bank.bankName) : bank.sourcePath;
        inlineSfzFallback_ = sfz;
    }
    return buildAndPublishBank("", &bank, errOut);
}

bool MultisamplerNode::buildAndPublishBank(
    const std::string& source,
    const MultisampleBank* explicitBank,
    std::string* errOut)
{
    auto compiled = std::make_shared<CompiledMultisampleBank>();
    const size_t kb = static_cast<size_t>(std::max(8, preloadKb_.load(std::memory_order_relaxed)));
    const size_t preloadFrames = (kb * 1024u) / (sizeof(float) * 2u);
    const bool allowDfd = dfdMode_.load(std::memory_order_relaxed);
    MultisamplePool::shared().setRamBudgetMb(static_cast<size_t>(std::max(16, ramBudgetMb_.load(std::memory_order_relaxed))));

    if (explicitBank != nullptr) {
        compiled->bankName = explicitBank->bankName.empty() ? "Multisampler" : explicitBank->bankName;
        compiled->sourcePath = explicitBank->sourcePath;
        compiled->rawModel = *explicitBank;
        for (const auto& reg : explicitBank->regions) {
            const std::string key = !reg.resolvedPath.empty() ? reg.resolvedPath : reg.samplePath;
            auto clip = MultisamplePool::shared().acquirePreload(key, key, 0, 0, preloadFrames, allowDfd);
            if (clip && clip->valid)
                compiled->totalRamBytes += clip->ramBytes();
            compiled->entries.push_back(CompiledRegionEntry{reg, std::move(clip)});
        }
    } else if (source.rfind("embedded://multisampler/", 0) == 0) {
        const auto bytes = EmbeddedAudioRegistry::findAsset(source);
        if (bytes.empty()) {
            loadState_.store(static_cast<uint8_t>(LoadState::MissingLibrary), std::memory_order_release);
            if (errOut) *errOut = "Missing embedded multisample pack: " + source;
            std::lock_guard<std::mutex> lock(stateMutex_);
            lastError_ = "Missing embedded asset";
            return false;
        }
        const std::string text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        const auto parsed = SfzParser::parseMemory(text, {}, source);
        compiled->bankName = parsed.bank.bankName;
        compiled->sourcePath = source;
        compiled->rawModel = parsed.bank;
        for (const auto& reg : parsed.bank.regions) {
            const std::string key = !reg.resolvedPath.empty() ? reg.resolvedPath : reg.samplePath;
            auto clip = MultisamplePool::shared().acquirePreload(key, "", 0, 0, preloadFrames, false);
            if (clip && clip->valid)
                compiled->totalRamBytes += clip->ramBytes();
            compiled->entries.push_back(CompiledRegionEntry{reg, std::move(clip)});
        }
    } else if (source.rfind("sfz:", 0) == 0) {
        const auto parsed = SfzParser::parseMemory(source.substr(4), {}, "Inline SFZ");
        compiled->bankName = parsed.bank.bankName;
        compiled->sourcePath = source;
        compiled->rawModel = parsed.bank;
        for (auto& reg : compiled->rawModel.regions) {
            const std::string rawKey = !reg.resolvedPath.empty() ? reg.resolvedPath : reg.samplePath;
            const std::string key = (rawKey.rfind("embedded://", 0) == 0) ? rawKey : PathSandbox::resolveRelativeAssetPath(rawKey);
            reg.resolvedPath = key;
            auto clip = MultisamplePool::shared().acquirePreload(
                key, (key.rfind("embedded://", 0) == 0) ? "" : key, 0, 0, preloadFrames, allowDfd);
            if (clip && clip->valid)
                compiled->totalRamBytes += clip->ramBytes();
            compiled->entries.push_back(CompiledRegionEntry{reg, std::move(clip)});
        }
    } else {
        std::string resolvedStr = PathSandbox::resolveRelativeAssetPath(source);
        std::filesystem::path p = utf8ToPath(resolvedStr);
        std::error_code ec;
        if (!std::filesystem::exists(p, ec)) {
            const auto fileOnly = utf8ToPath(source).filename();
            if (!fileOnly.empty()) {
                std::vector<std::filesystem::path> probeDirs;
#if defined(_WIN32)
                char* envSamples = nullptr;
                size_t envLen = 0;
                if (_dupenv_s(&envSamples, &envLen, "PLUGIT_SAMPLES_DIR") == 0 && envSamples != nullptr) {
                    probeDirs.push_back(utf8ToPath(envSamples));
                    std::free(envSamples);
                }
#endif
                probeDirs.push_back(std::filesystem::current_path() / "Samples");
                probeDirs.push_back(std::filesystem::current_path() / "Resources");
                probeDirs.push_back(utf8ToPath(PathSandbox::plugitUserDataDir()) / "Samples");
                probeDirs.push_back(std::filesystem::path("C:/Program Files/Common Files/Plugit/Samples"));
                for (const auto& dir : probeDirs) {
                    if (dir.empty() || !std::filesystem::exists(dir, ec))
                        continue;
                    const auto direct = dir / fileOnly;
                    if (std::filesystem::exists(direct, ec)) {
                        p = direct;
                        resolvedStr = pathToUtf8(p);
                        break;
                    }
                    // Also check one subdirectory level (e.g., Common Files/Plugit/Samples/<Slug>/<pack>)
                    for (const auto& sub : std::filesystem::directory_iterator(dir, ec)) {
                        if (sub.is_directory(ec)) {
                            const auto subCand = sub.path() / fileOnly;
                            if (std::filesystem::exists(subCand, ec)) {
                                p = subCand;
                                resolvedStr = pathToUtf8(p);
                                break;
                            }
                        }
                    }
                    if (std::filesystem::exists(p, ec))
                        break;
                }
            }
        }
        if (!std::filesystem::exists(p, ec)) {
            loadState_.store(static_cast<uint8_t>(LoadState::MissingLibrary), std::memory_order_release);
            if (errOut) *errOut = "Missing library: " + source;
            std::lock_guard<std::mutex> lock(stateMutex_);
            lastError_ = "Missing library: " + source;
            return false;
        }

        std::string ext = p.extension().string();
        for (char& ch : ext)
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (ext == ".plugsamplepack") {
            SamplePackManifest mf;
            std::string packErr;
            if (!SamplePackArchive::verifyAndOpen(p, mf, &packErr)) {
                loadState_.store(static_cast<uint8_t>(LoadState::CorruptOrInvalid), std::memory_order_release);
                if (errOut) *errOut = packErr;
                std::lock_guard<std::mutex> lock(stateMutex_);
                lastError_ = packErr;
                return false;
            }
            const auto parsed = SfzParser::parseMemory(mf.sfzText, p.parent_path(), mf.bankName);
            compiled->bankName = mf.bankName;
            compiled->sourcePath = resolvedStr;
            compiled->rawModel = parsed.bank;
            for (const auto& reg : parsed.bank.regions) {
                std::string relKey = reg.samplePath;
                std::replace(relKey.begin(), relKey.end(), '\\', '/');
                uint64_t off = 0, sz = 0;
                for (const auto& e : mf.entries) {
                    if (e.relPath == relKey) {
                        off = e.dataOffset;
                        sz = e.dataSize;
                        break;
                    }
                }
                const std::string cacheKey = resolvedStr + "::" + relKey;
                auto clip = MultisamplePool::shared().acquirePreload(cacheKey, resolvedStr, off, sz, preloadFrames, allowDfd);
                if (clip && clip->valid)
                    compiled->totalRamBytes += clip->ramBytes();
                compiled->entries.push_back(CompiledRegionEntry{reg, std::move(clip)});
            }
        } else {
            const auto parsed = SfzParser::parseFile(p);
            if (!parsed.success || parsed.hadUnsafePath) {
                loadState_.store(static_cast<uint8_t>(LoadState::CorruptOrInvalid), std::memory_order_release);
                const std::string diagMsg = parsed.diagnostics.empty() ? "Invalid SFZ file" : parsed.diagnostics.front().message;
                if (errOut) *errOut = diagMsg;
                std::lock_guard<std::mutex> lock(stateMutex_);
                lastError_ = diagMsg;
                return false;
            }
            compiled->bankName = parsed.bank.bankName;
            compiled->sourcePath = resolvedStr;
            compiled->rawModel = parsed.bank;
            for (const auto& reg : parsed.bank.regions) {
                const std::string key = !reg.resolvedPath.empty() ? reg.resolvedPath : reg.samplePath;
                auto clip = MultisamplePool::shared().acquirePreload(key, key, 0, 0, preloadFrames, allowDfd);
                if (clip && clip->valid)
                    compiled->totalRamBytes += clip->ramBytes();
                compiled->entries.push_back(CompiledRegionEntry{reg, std::move(clip)});
            }
        }
    }

    const size_t regCount = compiled->entries.size();
    const size_t ramBytes = compiled->totalRamBytes;
    const auto* rawPtr = compiled.get();

    engine_.setBank(rawPtr, compiled);
    activeBankPtr_.store(rawPtr, std::memory_order_seq_cst);
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        const uint64_t retireEpoch = audioEpoch_.load(std::memory_order_seq_cst);
        waitAudioEpochIdle(retireEpoch);
        if (ownedBank_) {
            auto holder = std::make_unique<RetiredBankHolder>();
            holder->ref = ownedBank_;
            holder->retiredAtEpoch = retireEpoch;
            retiredQueue_.push_back(std::move(holder));
        }
        ownedBank_ = compiled;
        cachedModel_ = compiled->rawModel;
        lastError_.clear();
        const uint64_t curEpoch = audioEpoch_.load(std::memory_order_seq_cst);
        const bool idle = (curEpoch & 1u) == 0u;
        while (!retiredQueue_.empty() && idle && curEpoch > retiredQueue_.front()->retiredAtEpoch)
            retiredQueue_.pop_front();
    }
    regionCountAtom_.store(static_cast<uint32_t>(regCount), std::memory_order_relaxed);
    ramBytesAtom_.store(static_cast<uint64_t>(ramBytes), std::memory_order_relaxed);
    loadState_.store(static_cast<uint8_t>(regCount > 0 ? LoadState::Loaded : LoadState::Empty), std::memory_order_release);
    if (errOut) errOut->clear();
    return true;
}

MultisamplerNode::BankSnapshot MultisamplerNode::snapshot() const
{
    BankSnapshot snap;
    std::lock_guard<std::mutex> lock(stateMutex_);
    snap.sourcePath = sourcePath_;
    snap.model = cachedModel_;
    snap.bankName = cachedModel_.bankName;
    snap.regionCount = regionCountAtom_.load(std::memory_order_relaxed);
    snap.ramBytes = static_cast<size_t>(ramBytesAtom_.load(std::memory_order_relaxed));
    snap.activeVoices = engine_.activeVoiceCount();
    snap.underruns = engine_.underrunCount();
    snap.state = static_cast<LoadState>(loadState_.load(std::memory_order_acquire));
    snap.lastError = lastError_;
    return snap;
}

void register_gen_multisampler(NodeRegistry& registry)
{
    registry.registerType<MultisamplerNode>("Multisampler (SFZ/DFD)", "Samplers & Clips");
}

} // namespace plugit::nodes
