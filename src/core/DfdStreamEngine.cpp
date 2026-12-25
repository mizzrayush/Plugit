#include "plugit/core/dsp/DfdStreamEngine.h"
#include "plugit/core/dsp/AudioFileDecoder.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <unordered_map>

namespace plugit::core::dsp {

namespace {

uint16_t readU16Le(const uint8_t* p) noexcept
{
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t readU32Le(const uint8_t* p) noexcept
{
    return static_cast<uint32_t>(p[0])
         | (static_cast<uint32_t>(p[1]) << 8)
         | (static_cast<uint32_t>(p[2]) << 16)
         | (static_cast<uint32_t>(p[3]) << 24);
}

uint64_t readU64Le(const uint8_t* p) noexcept
{
    return static_cast<uint64_t>(readU32Le(p))
         | (static_cast<uint64_t>(readU32Le(p + 4)) << 32);
}

struct WavStreamProbe {
    bool isWav = false;
    uint32_t sampleRate = 48000;
    uint16_t channels = 2;
    uint16_t bitsPerSample = 16;
    uint16_t formatTag = 1;
    uint64_t dataOffset = 0;
    uint64_t totalFrames = 0;
    WavStreamEncoding encoding = WavStreamEncoding::NoneFullRam;
};

WavStreamProbe probeWavSlice(std::istream& is, uint64_t sliceStart, uint64_t sliceSize)
{
    WavStreamProbe p;
    if (sliceSize < 44)
        return p;

    uint8_t riff[12]{};
    is.seekg(static_cast<std::streamoff>(sliceStart), std::ios::beg);
    if (!is.read(reinterpret_cast<char*>(riff), 12))
        return p;
    const bool isRiff = std::memcmp(riff, "RIFF", 4) == 0;
    const bool isRf64 = std::memcmp(riff, "RF64", 4) == 0;
    if ((!isRiff && !isRf64) || std::memcmp(riff + 8, "WAVE", 4) != 0)
        return p;

    uint64_t rf64DataSize = 0;
    uint64_t pos = 12;
    bool gotFmt = false;
    bool gotData = false;

    while (pos + 8 <= sliceSize) {
        uint8_t ch[8]{};
        is.seekg(static_cast<std::streamoff>(sliceStart + pos), std::ios::beg);
        if (!is.read(reinterpret_cast<char*>(ch), 8))
            break;
        const uint32_t csize = readU32Le(ch + 4);
        const uint64_t bodyPos = pos + 8;

        if (std::memcmp(ch, "ds64", 4) == 0 && csize >= 24 && bodyPos + 24 <= sliceSize) {
            uint8_t ds[24]{};
            is.read(reinterpret_cast<char*>(ds), 24);
            rf64DataSize = readU64Le(ds + 8);
        } else if (std::memcmp(ch, "fmt ", 4) == 0 && csize >= 16 && bodyPos + 16 <= sliceSize) {
            uint8_t fmt[40]{};
            const size_t toRead = std::min<size_t>(csize, sizeof(fmt));
            is.read(reinterpret_cast<char*>(fmt), static_cast<std::streamsize>(toRead));
            p.formatTag = readU16Le(fmt);
            p.channels = readU16Le(fmt + 2);
            p.sampleRate = readU32Le(fmt + 4);
            p.bitsPerSample = readU16Le(fmt + 14);
            if (p.formatTag == 0xFFFEu && toRead >= 26)
                p.formatTag = readU16Le(fmt + 24);
            gotFmt = (p.channels == 1 || p.channels == 2) && p.sampleRate >= 8000;
        } else if (std::memcmp(ch, "data", 4) == 0) {
            uint64_t dataBytes = (isRf64 && csize == 0xFFFFFFFFu && rf64DataSize > 0) ? rf64DataSize : csize;
            dataBytes = std::min(dataBytes, sliceSize - bodyPos);
            p.dataOffset = sliceStart + bodyPos;
            if (gotFmt && p.bitsPerSample > 0 && p.channels > 0) {
                const uint64_t frameBytes = static_cast<uint64_t>(p.channels) * (p.bitsPerSample / 8u);
                if (frameBytes > 0)
                    p.totalFrames = dataBytes / frameBytes;
            }
            gotData = true;
            break;
        }

        const uint64_t adv = static_cast<uint64_t>(csize) + (csize & 1u);
        if (bodyPos + adv > sliceSize)
            break;
        pos = bodyPos + adv;
    }

    if (gotFmt && gotData && p.totalFrames > 0) {
        p.isWav = true;
        if (p.formatTag == 1 && p.bitsPerSample == 16) p.encoding = WavStreamEncoding::Pcm16;
        else if (p.formatTag == 1 && p.bitsPerSample == 24) p.encoding = WavStreamEncoding::Pcm24;
        else if (p.formatTag == 3 && p.bitsPerSample == 32) p.encoding = WavStreamEncoding::Float32;
        else p.encoding = WavStreamEncoding::NoneFullRam;
    }
    return p;
}

void decodeWavChunkFrames(
    std::istream& is,
    uint64_t audioDataByteOffset,
    uint16_t numChannels,
    WavStreamEncoding enc,
    uint64_t startFrame,
    size_t countFrames,
    float* outL,
    float* outR,
    std::vector<uint8_t>& scratchBytes)
{
    const size_t bytesPerSample = (enc == WavStreamEncoding::Pcm16) ? 2u
                                : (enc == WavStreamEncoding::Pcm24) ? 3u : 4u;
    const size_t frameStride = static_cast<size_t>(numChannels) * bytesPerSample;
    const size_t totalBytes = countFrames * frameStride;
    scratchBytes.resize(totalBytes);
    const uint64_t seekByte = audioDataByteOffset + startFrame * frameStride;
    is.clear();
    is.seekg(static_cast<std::streamoff>(seekByte), std::ios::beg);
    if (!is.read(reinterpret_cast<char*>(scratchBytes.data()), static_cast<std::streamsize>(totalBytes))) {
        std::fill_n(outL, countFrames, 0.0f);
        std::fill_n(outR, countFrames, 0.0f);
        return;
    }

    const uint8_t* ptr = scratchBytes.data();
    for (size_t i = 0; i < countFrames; ++i) {
        auto readSamp = [&](const uint8_t* sp) noexcept -> float {
            if (enc == WavStreamEncoding::Pcm16) {
                const int16_t s = static_cast<int16_t>(readU16Le(sp));
                return static_cast<float>(s) * (1.0f / 32768.0f);
            }
            if (enc == WavStreamEncoding::Pcm24) {
                int32_t v = static_cast<int32_t>(sp[0])
                          | (static_cast<int32_t>(sp[1]) << 8)
                          | (static_cast<int32_t>(sp[2]) << 16);
                if (v & 0x800000) v |= 0xFF000000;
                return static_cast<float>(v) * (1.0f / 8388608.0f);
            }
            float fv = 0.0f;
            std::memcpy(&fv, sp, 4);
            return std::isfinite(fv) ? fv : 0.0f;
        };

        const float l = readSamp(ptr);
        const float r = (numChannels >= 2) ? readSamp(ptr + bytesPerSample) : l;
        outL[i] = l;
        outR[i] = r;
        ptr += frameStride;
    }
}

float cubicHermite(float y0, float y1, float y2, float y3, float t) noexcept
{
    const float c0 = y1;
    const float c1 = 0.5f * (y2 - y0);
    const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * t + c2) * t + c1) * t + c0;
}

} // namespace

MultisamplePool& MultisamplePool::shared()
{
    static MultisamplePool pool;
    return pool;
}

std::shared_ptr<const PreloadHeadClip> MultisamplePool::acquirePreload(
    const std::string& keyUri,
    const std::string& diskFilePath,
    uint64_t fileSliceOffset,
    uint64_t fileSliceSize,
    size_t preloadFrames,
    bool allowDfd)
{
    const std::string cacheKey = keyUri + "#" + std::to_string(preloadFrames) + "#" + (allowDfd ? "D" : "R");
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (const auto it = cache_.find(cacheKey); it != cache_.end())
            return it->second;
    }

    auto clip = std::make_shared<PreloadHeadClip>();

    // 1. Embedded asset URI (always full RAM decode)
    if (keyUri.rfind("embedded://", 0) == 0) {
        const auto bytes = EmbeddedAudioRegistry::findAsset(keyUri);
        if (!bytes.empty()) {
            DecodedAudioClip dec;
            std::string decErr;
            if (AudioClipCodecRegistry::decodeFromMemory(bytes, keyUri, dec, decErr)
                && dec.valid && dec.numFrames() > 0)
            {
                clip->sampleRate = dec.sampleRate;
                clip->numChannels = dec.numChannels;
                clip->totalFrames = dec.numFrames();
                clip->wavEncoding = WavStreamEncoding::NoneFullRam;
                const size_t pN = std::min<size_t>(preloadFrames, dec.numFrames());
                clip->preloadFrames = pN;
                clip->preloadLeft.assign(dec.left.begin(), dec.left.begin() + static_cast<ptrdiff_t>(pN));
                clip->preloadRight.assign(dec.right.begin(), dec.right.begin() + static_cast<ptrdiff_t>(pN));
                clip->fullRamLeft = std::move(dec.left);
                clip->fullRamRight = std::move(dec.right);
                clip->valid = true;
            }
        }
    } else if (!diskFilePath.empty()) {
        std::ifstream ifs(utf8ToPath(diskFilePath), std::ios::binary | std::ios::ate);
        if (ifs) {
            const uint64_t actualSize = (fileSliceSize > 0) ? fileSliceSize : static_cast<uint64_t>(ifs.tellg());
            const WavStreamProbe wp = probeWavSlice(ifs, fileSliceOffset, actualSize);
            if (wp.isWav && wp.encoding != WavStreamEncoding::NoneFullRam && allowDfd) {
                clip->sampleRate = wp.sampleRate;
                clip->numChannels = wp.channels;
                clip->totalFrames = wp.totalFrames;
                clip->sourceFilePath = diskFilePath;
                clip->audioDataByteOffset = wp.dataOffset;

                const size_t budget = ramBudgetBytes_.load(std::memory_order_relaxed);
                size_t curUsed = totalPreloadBytes();
                size_t pN = static_cast<size_t>(std::min<uint64_t>(preloadFrames, wp.totalFrames));
                if (curUsed + pN * sizeof(float) * 2 > budget)
                    pN = std::min<size_t>(pN, 1024u);

                clip->preloadFrames = pN;
                clip->preloadLeft.resize(pN);
                clip->preloadRight.resize(pN);
                std::vector<uint8_t> scratch;
                decodeWavChunkFrames(ifs, wp.dataOffset, wp.channels, wp.encoding, 0, pN,
                                     clip->preloadLeft.data(), clip->preloadRight.data(), scratch);

                if (wp.totalFrames <= pN) {
                    clip->wavEncoding = WavStreamEncoding::NoneFullRam;
                    clip->fullRamLeft = clip->preloadLeft;
                    clip->fullRamRight = clip->preloadRight;
                } else {
                    clip->wavEncoding = wp.encoding;
                }
                clip->valid = true;
            } else {
                // Full RAM fallback (either DFD disabled or compressed/non-standard audio codec)
                std::vector<uint8_t> bytes(static_cast<size_t>(actualSize));
                ifs.seekg(static_cast<std::streamoff>(fileSliceOffset), std::ios::beg);
                if (ifs.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(actualSize))) {
                    DecodedAudioClip dec;
                    std::string decErr;
                    if (AudioClipCodecRegistry::decodeFromMemory(
                            std::span<const uint8_t>(bytes.data(), bytes.size()), keyUri, dec, decErr)
                        && dec.valid && dec.numFrames() > 0)
                    {
                        clip->sampleRate = dec.sampleRate;
                        clip->numChannels = dec.numChannels;
                        clip->totalFrames = dec.numFrames();
                        clip->wavEncoding = WavStreamEncoding::NoneFullRam;
                        const size_t pN = std::min<size_t>(preloadFrames, dec.numFrames());
                        clip->preloadFrames = pN;
                        clip->preloadLeft.assign(dec.left.begin(), dec.left.begin() + static_cast<ptrdiff_t>(pN));
                        clip->preloadRight.assign(dec.right.begin(), dec.right.begin() + static_cast<ptrdiff_t>(pN));
                        clip->fullRamLeft = std::move(dec.left);
                        clip->fullRamRight = std::move(dec.right);
                        clip->valid = true;
                    }
                }
            }
        }
    }

    if (clip->valid) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto [it, _] = cache_.emplace(cacheKey, clip);
        return it->second;
    }
    return clip;
}

void MultisamplePool::releaseUnused()
{
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto it = cache_.begin(); it != cache_.end();) {
        if (it->second.use_count() <= 1)
            it = cache_.erase(it);
        else
            ++it;
    }
}

size_t MultisamplePool::totalPreloadBytes() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    size_t bytes = 0;
    for (const auto& [_, clip] : cache_) {
        if (clip) bytes += clip->ramBytes();
    }
    return bytes;
}

size_t MultisamplePool::cachedEntryCount() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return cache_.size();
}

// ============================================================================
// DfdStreamEngine
// ============================================================================
DfdStreamEngine::DfdStreamEngine()
    : voicesStorage_(std::make_unique<std::array<VoiceSlot, kMaxVoices>>())
    , voices_(*voicesStorage_)
{
    worker_ = std::thread([this]() { try { workerLoop(); } catch (...) {} });
}

DfdStreamEngine::~DfdStreamEngine()
{
    shutdown();
}

void DfdStreamEngine::shutdown()
{
    quitWorker_.store(true, std::memory_order_release);
    wakeCounter_.fetch_add(1u, std::memory_order_release);
    wakeCounter_.notify_all();
    if (worker_.joinable())
        worker_.join();
}

void DfdStreamEngine::prepare(double sampleRate) noexcept
{
    sampleRate_ = std::clamp(sampleRate, 8000.0, 384000.0);
}

void DfdStreamEngine::reset() noexcept
{
    allNotesOff();
    heldNotes_.fill(0);
    sustainPedal_ = false;
    pitchBendSemis_ = 0.0f;
}

void DfdStreamEngine::allNotesOff() noexcept
{
    for (auto& v : voices_) {
        v.active.store(false, std::memory_order_release);
        v.gate = false;
        v.sustained = false;
        v.envStage = EnvStage::Idle;
        v.envLevel = 0.0f;
    }
    activeVoicesAtom_.store(0, std::memory_order_relaxed);
}

size_t DfdStreamEngine::allocateVoiceSlot() noexcept
{
    for (size_t i = 0; i < kMaxVoices; ++i) {
        if (!voices_[i].active.load(std::memory_order_relaxed))
            return i;
    }
    // Prefer releasing/quietest voice before stealing gated voices
    size_t bestIdx = 0;
    float bestScore = 1.0e9f;
    for (size_t i = 0; i < kMaxVoices; ++i) {
        const float score = (voices_[i].gate ? 10.0f : 0.0f) + voices_[i].envLevel + static_cast<float>(voices_[i].age) * 1.0e-7f;
        if (score < bestScore) {
            bestScore = score;
            bestIdx = i;
        }
    }
    return bestIdx;
}

void DfdStreamEngine::startVoice(
    size_t slotIdx,
    const CompiledMultisampleBank* bank,
    size_t regionIdx,
    uint8_t note,
    uint8_t vel127,
    float crossfadeGain,
    float velCurve) noexcept
{
    auto& v = voices_[slotIdx];
    const auto& z = bank->entries[regionIdx].zone;
    const auto& clip = bank->entries[regionIdx].clip;
    if (!clip || !clip->valid)
        return;

    // Choke any active voices belonging to z.offBy group
    if (z.offBy > 0) {
        for (size_t i = 0; i < kMaxVoices; ++i) {
            if (i != slotIdx && voices_[i].active.load(std::memory_order_relaxed) && voices_[i].group == z.offBy) {
                voices_[i].gate = false;
                voices_[i].sustained = false;
                voices_[i].envStage = EnvStage::ChokeFade;
            }
        }
    }

    v.active.store(true, std::memory_order_release);
    v.gate = true;
    v.sustained = false;
    v.inSustainLoop = (z.loopMode == MultisampleLoopMode::LoopSustain || z.loopMode == MultisampleLoopMode::LoopContinuous);
    v.note = note;
    v.velocity127 = vel127;
    v.group = z.group;
    v.offBy = z.offBy;
    v.outputBus = std::clamp(z.outputBus, 0, 15);
    v.age = ageSeq_++;
    v.regionIdx = regionIdx;
    const uint64_t startF = std::min<uint64_t>(z.offset, clip->totalFrames > 0 ? clip->totalFrames - 1 : 0);
    v.samplePos = static_cast<double>(startF);

    const float vNorm = std::clamp(static_cast<float>(vel127) / 127.0f, 0.0f, 1.0f);
    const float curvedVel = std::pow(vNorm, std::clamp(velCurve, 0.25f, 4.0f));
    const float trackFrac = std::clamp(z.ampVeltrack * 0.01f, 0.0f, 1.0f);
    const float velScale = (1.0f - trackFrac) + trackFrac * curvedVel;
    const float dbGain = std::pow(10.0f, std::clamp(z.volumeDb, -96.0f, 24.0f) * 0.05f);
    v.zoneGain = dbGain * velScale * crossfadeGain;

    const float panAngle = std::clamp((z.pan * 0.01f) * 0.5f + 0.5f, 0.0f, 1.0f) * 1.5707963268f;
    v.panLeft = std::cos(panAngle);
    v.panRight = std::sin(panAngle);

    v.stageElapsedSec = 0.0;
    if (z.ahdsr.attackSec <= 0.0005f) {
        v.envStage = (z.ahdsr.holdSec > 0.0f) ? EnvStage::Hold : EnvStage::Decay;
        v.envLevel = 1.0f;
    } else {
        v.envStage = EnvStage::Attack;
        v.envLevel = 0.0f;
    }

    // Issue lock-free DFD stream prefetch starting at max(preloadFrames, startF) with 0 audio-thread syscalls
    const uint64_t reqStart = std::max<uint64_t>(clip->preloadFrames, startF);
    v.audioReadFrame.store(reqStart, std::memory_order_release);
    v.reqRegionIdx.store(regionIdx, std::memory_order_release);
    v.streamStartFrame.store(reqStart, std::memory_order_release);
    v.requestSeq.fetch_add(1u, std::memory_order_release);
    wakeCounter_.fetch_add(1u, std::memory_order_release);
}

void DfdStreamEngine::noteOn(uint8_t note, float velocity01, const CompiledMultisampleBank* bank, float velCurve) noexcept
{
    if (!bank || bank->entries.empty())
        return;

    const int vel127 = std::clamp(static_cast<int>(std::lround(velocity01 * 127.0f)), 1, 127);
    const bool anyHeld = [&]() {
        for (uint8_t c : heldNotes_) if (c > 0) return true;
        return false;
    }();
    heldNotes_[note] = 1;

    std::array<ZoneMatchResult, 16> matches{};
    const uint64_t rr = rrSeq_++;
    size_t count = bank->matchRegions(note, vel127, rr, MultisampleTrigger::Attack, matches);
    if (!anyHeld) {
        std::array<ZoneMatchResult, 16> firstM{};
        const size_t fc = bank->matchRegions(note, vel127, rr, MultisampleTrigger::First, firstM);
        for (size_t i = 0; i < fc && count < matches.size(); ++i)
            matches[count++] = firstM[i];
    } else {
        std::array<ZoneMatchResult, 16> legM{};
        const size_t lc = bank->matchRegions(note, vel127, rr, MultisampleTrigger::Legato, legM);
        for (size_t i = 0; i < lc && count < matches.size(); ++i)
            matches[count++] = legM[i];
    }

    for (size_t i = 0; i < count; ++i) {
        const size_t slot = allocateVoiceSlot();
        startVoice(slot, bank, matches[i].regionIndex, note, static_cast<uint8_t>(vel127), matches[i].crossfadeGain, velCurve);
    }
}

void DfdStreamEngine::noteOff(uint8_t note, const CompiledMultisampleBank* bank) noexcept
{
    heldNotes_[note] = 0;
    uint8_t releaseVel = 100;
    for (auto& v : voices_) {
        if (!v.active.load(std::memory_order_relaxed) || v.note != note)
            continue;
        releaseVel = v.velocity127;
        const bool isOneShot = (bank && v.regionIdx < bank->entries.size()
                                && bank->entries[v.regionIdx].zone.loopMode == MultisampleLoopMode::OneShot);
        if (isOneShot)
            continue;
        if (sustainPedal_) {
            v.sustained = true;
        } else {
            v.gate = false;
            if (bank && v.regionIdx < bank->entries.size()
                && bank->entries[v.regionIdx].zone.loopMode == MultisampleLoopMode::LoopSustain)
            {
                v.inSustainLoop = false;
            }
            v.envStage = EnvStage::Release;
            v.stageElapsedSec = 0.0;
        }
    }

    if (bank && !bank->entries.empty()) {
        std::array<ZoneMatchResult, 16> relMatches{};
        const size_t rc = bank->matchRegions(note, releaseVel, rrSeq_, MultisampleTrigger::Release, relMatches);
        for (size_t i = 0; i < rc; ++i) {
            const size_t slot = allocateVoiceSlot();
            startVoice(slot, bank, relMatches[i].regionIndex, note, releaseVel, relMatches[i].crossfadeGain, 1.0f);
            voices_[slot].gate = false;
        }
    }
}

void DfdStreamEngine::setSustainPedal(bool down, const CompiledMultisampleBank* bank) noexcept
{
    if (sustainPedal_ && !down) {
        for (auto& v : voices_) {
            if (v.active.load(std::memory_order_relaxed) && v.sustained) {
                v.sustained = false;
                v.gate = false;
                if (bank && v.regionIdx < bank->entries.size()
                    && bank->entries[v.regionIdx].zone.loopMode == MultisampleLoopMode::LoopSustain)
                {
                    v.inSustainLoop = false;
                }
                v.envStage = EnvStage::Release;
                v.stageElapsedSec = 0.0;
            }
        }
    }
    sustainPedal_ = down;
}

void DfdStreamEngine::readStereoFrame(
    const VoiceSlot& slot,
    const PreloadHeadClip& clip,
    uint64_t frameIdx,
    float& outL,
    float& outR) const noexcept
{
    if (frameIdx >= clip.totalFrames) {
        outL = 0.0f;
        outR = 0.0f;
        return;
    }
    if (frameIdx < clip.preloadLeft.size()) {
        outL = clip.preloadLeft[static_cast<size_t>(frameIdx)];
        outR = clip.preloadRight[static_cast<size_t>(frameIdx)];
        return;
    }
    if (clip.wavEncoding == WavStreamEncoding::NoneFullRam) {
        if (frameIdx < clip.fullRamLeft.size()) {
            outL = clip.fullRamLeft[static_cast<size_t>(frameIdx)];
            outR = clip.fullRamRight[static_cast<size_t>(frameIdx)];
        } else {
            outL = 0.0f;
            outR = 0.0f;
        }
        return;
    }

    if (slot.servedSeq.load(std::memory_order_acquire) != slot.requestSeq.load(std::memory_order_acquire)) {
        outL = 0.0f;
        outR = 0.0f;
        return;
    }

    const uint64_t availEnd = slot.streamEndFrame.load(std::memory_order_acquire);
    const uint64_t availStart = (availEnd > kStreamRingCapacity) ? (availEnd - kStreamRingCapacity) : clip.preloadFrames;
    if (frameIdx >= availStart && frameIdx < availEnd) {
        const size_t idx = static_cast<size_t>(frameIdx & kRingMask);
        outL = slot.ringL[idx];
        outR = slot.ringR[idx];
        return;
    }
    outL = 0.0f;
    outR = 0.0f;
}

float DfdStreamEngine::sampleRegionChannel(
    const VoiceSlot& slot,
    const PreloadHeadClip& clip,
    const MultisampleRegion& zone,
    double framePos,
    float& outL,
    float& outR) noexcept
{
    const uint64_t totalEnd = (zone.end > 0 && zone.end < clip.totalFrames) ? zone.end : clip.totalFrames;
    if (totalEnd < 2 || framePos < 0.0 || framePos >= static_cast<double>(totalEnd)) {
        outL = 0.0f;
        outR = 0.0f;
        return 0.0f;
    }

    const uint64_t i1 = static_cast<uint64_t>(framePos);
    const float frac = static_cast<float>(framePos - static_cast<double>(i1));
    if (clip.wavEncoding != WavStreamEncoding::NoneFullRam && i1 >= clip.preloadFrames) {
        const bool seqReady = (slot.servedSeq.load(std::memory_order_acquire) == slot.requestSeq.load(std::memory_order_acquire));
        const uint64_t availEnd = seqReady ? slot.streamEndFrame.load(std::memory_order_acquire) : 0ull;
        if (!seqReady || i1 >= availEnd)
            underrunCount_.fetch_add(1u, std::memory_order_relaxed);
    }

    const uint64_t i0 = (i1 > 0) ? (i1 - 1) : 0;
    const uint64_t i2 = std::min(i1 + 1, totalEnd - 1);
    const uint64_t i3 = std::min(i1 + 2, totalEnd - 1);

    float l0, r0, l1, r1, l2, r2, l3, r3;
    readStereoFrame(slot, clip, i0, l0, r0);
    readStereoFrame(slot, clip, i1, l1, r1);
    readStereoFrame(slot, clip, i2, l2, r2);
    readStereoFrame(slot, clip, i3, l3, r3);

    outL = cubicHermite(l0, l1, l2, l3, frac);
    outR = cubicHermite(r0, r1, r2, r3, frac);

    // Equal-power loop crossfade near loopEnd
    if (slot.inSustainLoop && zone.loopEnd > zone.loopStart + 8 && zone.loopCrossfadeSamples > 0) {
        const uint64_t xf = std::min<uint64_t>(zone.loopCrossfadeSamples, (zone.loopEnd - zone.loopStart) / 2u);
        if (xf > 0 && i1 >= zone.loopEnd - xf && i1 < zone.loopEnd) {
            const float progress = static_cast<float>(framePos - static_cast<double>(zone.loopEnd - xf)) / static_cast<float>(xf);
            const double fadeSrcPos = static_cast<double>(zone.loopStart) + (framePos - static_cast<double>(zone.loopEnd - xf));
            const uint64_t fi1 = static_cast<uint64_t>(fadeSrcPos);
            const float ffrac = static_cast<float>(fadeSrcPos - static_cast<double>(fi1));
            float fl0, fr0, fl1, fr1, fl2, fr2, fl3, fr3;
            readStereoFrame(slot, clip, (fi1 > 0) ? fi1 - 1 : 0, fl0, fr0);
            readStereoFrame(slot, clip, fi1, fl1, fr1);
            readStereoFrame(slot, clip, std::min(fi1 + 1, totalEnd - 1), fl2, fr2);
            readStereoFrame(slot, clip, std::min(fi1 + 2, totalEnd - 1), fl3, fr3);
            const float xl = cubicHermite(fl0, fl1, fl2, fl3, ffrac);
            const float xr = cubicHermite(fr0, fr1, fr2, fr3, ffrac);
            const float th = std::clamp(progress, 0.0f, 1.0f) * 1.5707963268f;
            const float gOut = std::cos(th);
            const float gIn = std::sin(th);
            outL = outL * gOut + xl * gIn;
            outR = outR * gOut + xr * gIn;
        }
    }
    return 1.0f;
}

void DfdStreamEngine::processSubBlock(
    size_t numSamples,
    const CompiledMultisampleBank* bank,
    float* mainL,
    float* mainR,
    float* const* auxOutL,
    float* const* auxOutR,
    uint32_t auxBusCount,
    bool multiOutEnabled,
    uint32_t maxPolyphony,
    float pitchOffsetSemis,
    float attackScale,
    float releaseScale,
    float velCurve,
    float masterGain) noexcept
{
    (void)velCurve;
    if (!bank || bank->entries.empty()) {
        activeVoicesAtom_.store(0, std::memory_order_relaxed);
        return;
    }

    const size_t count = std::min(numSamples, kSubBlockSize);
    const double dt = 1.0 / sampleRate_;
    uint32_t activeCount = 0;
    const uint32_t voiceCap = std::clamp<uint32_t>(maxPolyphony, 1u, static_cast<uint32_t>(kMaxVoices));

    // Trim excess voices if polyphony cap shrunk
    for (size_t vi = 0; vi < kMaxVoices; ++vi) {
        auto& v = voices_[vi];
        if (!v.active.load(std::memory_order_relaxed))
            continue;
        if (v.regionIdx >= bank->entries.size()) {
            v.active.store(false, std::memory_order_release);
            continue;
        }
        if (activeCount >= voiceCap && v.envStage != EnvStage::ChokeFade) {
            v.gate = false;
            v.envStage = EnvStage::ChokeFade;
        }
        ++activeCount;

        const auto& entry = bank->entries[v.regionIdx];
        const auto& zone = entry.zone;
        const auto& clip = entry.clip;
        if (!clip || !clip->valid) {
            v.active.store(false, std::memory_order_release);
            continue;
        }

        const double semiDiff = (static_cast<double>(v.note) - static_cast<double>(zone.pitchKeycenter))
                                * (static_cast<double>(zone.pitchKeytrack) * 0.01)
                              + static_cast<double>(zone.transpose)
                              + static_cast<double>(zone.tuneCents) * 0.01
                              + static_cast<double>(pitchBendSemis_ + pitchOffsetSemis);
        const double rateRatio = (static_cast<double>(clip->sampleRate) / sampleRate_) * std::pow(2.0, semiDiff / 12.0);
        const uint64_t endFrame = (zone.end > 0 && zone.end < clip->totalFrames) ? zone.end : clip->totalFrames;

        const float atkT = std::max(0.0005f, zone.ahdsr.attackSec * attackScale);
        const float hldT = zone.ahdsr.holdSec;
        const float decT = std::max(0.001f, zone.ahdsr.decaySec);
        const float susLvl = zone.ahdsr.sustain;
        const float relT = std::max(0.002f, zone.ahdsr.releaseSec * releaseScale);

        float* dstL = mainL;
        float* dstR = mainR;
        if (multiOutEnabled && v.outputBus >= 1 && static_cast<uint32_t>(v.outputBus - 1) < auxBusCount) {
            const uint32_t bIdx = static_cast<uint32_t>(v.outputBus - 1);
            if (auxOutL && auxOutR && auxOutL[bIdx] && auxOutR[bIdx]) {
                dstL = auxOutL[bIdx];
                dstR = auxOutR[bIdx];
            }
        }

        for (size_t s = 0; s < count; ++s) {
            if (v.envStage == EnvStage::Attack) {
                v.envLevel += static_cast<float>(dt / atkT);
                if (v.envLevel >= 1.0f) {
                    v.envLevel = 1.0f;
                    v.stageElapsedSec = 0.0;
                    v.envStage = (hldT > 0.0f) ? EnvStage::Hold : EnvStage::Decay;
                }
            } else if (v.envStage == EnvStage::Hold) {
                v.stageElapsedSec += dt;
                if (v.stageElapsedSec >= hldT) {
                    v.stageElapsedSec = 0.0;
                    v.envStage = EnvStage::Decay;
                }
            } else if (v.envStage == EnvStage::Decay) {
                const float step = static_cast<float>(dt / decT) * (1.0f - susLvl);
                v.envLevel = std::max(susLvl, v.envLevel - std::max(1.0e-5f, step));
                if (v.envLevel <= susLvl + 1.0e-4f) {
                    v.envLevel = susLvl;
                    v.envStage = EnvStage::Sustain;
                }
            } else if (v.envStage == EnvStage::Release) {
                v.envLevel -= static_cast<float>(dt / relT) * std::max(0.15f, v.envLevel + 0.05f);
                if (v.envLevel <= 0.0001f) {
                    v.envLevel = 0.0f;
                    v.active.store(false, std::memory_order_release);
                    v.envStage = EnvStage::Idle;
                    break;
                }
            } else if (v.envStage == EnvStage::ChokeFade) {
                v.envLevel -= static_cast<float>(dt / 0.005); // 5ms choke fadeout
                if (v.envLevel <= 0.0001f) {
                    v.envLevel = 0.0f;
                    v.active.store(false, std::memory_order_release);
                    v.envStage = EnvStage::Idle;
                    break;
                }
            }

            if (v.samplePos >= static_cast<double>(endFrame)) {
                v.active.store(false, std::memory_order_release);
                v.envStage = EnvStage::Idle;
                break;
            }

            float sl = 0.0f, srSample = 0.0f;
            (void)sampleRegionChannel(v, *clip, zone, v.samplePos, sl, srSample);

            const float g = v.zoneGain * v.envLevel * masterGain;
            dstL[s] = sanitizeSample(dstL[s] + sl * v.panLeft * g * 1.4142135f);
            dstR[s] = sanitizeSample(dstR[s] + srSample * v.panRight * g * 1.4142135f);

            v.samplePos += rateRatio;
            if (v.inSustainLoop && zone.loopEnd > zone.loopStart + 8 && v.samplePos >= static_cast<double>(zone.loopEnd)) {
                const double span = static_cast<double>(zone.loopEnd - zone.loopStart);
                v.samplePos -= span;
                if (v.samplePos < static_cast<double>(zone.loopStart))
                    v.samplePos = static_cast<double>(zone.loopStart);
                // If loop wrapped back behind ring buffer start, ask worker to stream from loopStart (worker writes streamEndFrame)
                if (clip->wavEncoding != WavStreamEncoding::NoneFullRam && static_cast<uint64_t>(v.samplePos) >= clip->preloadFrames) {
                    const uint64_t availEnd = v.streamEndFrame.load(std::memory_order_acquire);
                    const uint64_t availStart = (availEnd > kStreamRingCapacity) ? (availEnd - kStreamRingCapacity) : clip->preloadFrames;
                    const uint64_t fPos = static_cast<uint64_t>(v.samplePos);
                    if (v.servedSeq.load(std::memory_order_acquire) == v.requestSeq.load(std::memory_order_acquire)
                        && (fPos < availStart || fPos >= availEnd))
                    {
                        v.streamStartFrame.store(fPos, std::memory_order_release);
                        v.requestSeq.fetch_add(1u, std::memory_order_release);
                    }
                }
            }
        }

        if (v.active.load(std::memory_order_relaxed)) {
            v.audioReadFrame.store(static_cast<uint64_t>(v.samplePos), std::memory_order_release);
        }
    }

    if (activeCount > 0)
        wakeCounter_.fetch_add(1u, std::memory_order_release);
    activeVoicesAtom_.store(activeCount, std::memory_order_relaxed);
}

bool DfdStreamEngine::waitForStreamsReady(int timeoutMs)
{
    wakeCounter_.fetch_add(1u, std::memory_order_release);

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(std::max(1, timeoutMs));
    while (std::chrono::steady_clock::now() < deadline) {
        std::shared_ptr<const CompiledMultisampleBank> bankHold;
        {
            std::lock_guard<std::mutex> lock(workerBankMutex_);
            bankHold = workerBank_;
        }
        const auto* bank = bankHold.get();
        bool allReady = true;
        if (bank != nullptr) {
            for (const auto& v : voices_) {
                if (!v.active.load(std::memory_order_acquire)) continue;
                const size_t ri = v.reqRegionIdx.load(std::memory_order_acquire);
                if (ri >= bank->entries.size()) continue;
                const auto& clip = bank->entries[ri].clip;
                if (!clip || clip->wavEncoding == WavStreamEncoding::NoneFullRam) continue;
                const uint64_t targetAhead = std::min<uint64_t>(
                    clip->totalFrames,
                    v.audioReadFrame.load(std::memory_order_acquire) + 2048ull);
                if (v.servedSeq.load(std::memory_order_acquire) != v.requestSeq.load(std::memory_order_acquire)
                    || v.streamEndFrame.load(std::memory_order_acquire) < targetAhead)
                {
                    allReady = false;
                    break;
                }
            }
        }
        if (allReady)
            return true;
        std::this_thread::sleep_for(std::chrono::microseconds(250));
    }
    return false;
}

void DfdStreamEngine::workerLoop()
{
    std::unordered_map<std::string, std::ifstream> openFiles;
    std::array<float, 512> tmpL{};
    std::array<float, 512> tmpR{};
    std::vector<uint8_t> scratchBytes;
    uint32_t lastWake = 0;

    while (!quitWorker_.load(std::memory_order_acquire)) {
        std::shared_ptr<const CompiledMultisampleBank> bankHold;
        {
            std::lock_guard<std::mutex> lock(workerBankMutex_);
            bankHold = workerBank_;
        }
        const auto* bank = bankHold.get();
        bool didWork = false;

        if (bank != nullptr && !bank->entries.empty()) {
            for (size_t i = 0; i < kMaxVoices; ++i) {
                auto& v = voices_[i];
                const uint64_t reqSeq = v.requestSeq.load(std::memory_order_acquire);
                const uint64_t srvSeq = v.servedSeq.load(std::memory_order_relaxed);
                const size_t ri = v.reqRegionIdx.load(std::memory_order_acquire);
                if (ri >= bank->entries.size())
                    continue;
                const auto& clip = bank->entries[ri].clip;
                if (!clip || !clip->valid || clip->wavEncoding == WavStreamEncoding::NoneFullRam) {
                    if (srvSeq != reqSeq)
                        v.servedSeq.store(reqSeq, std::memory_order_release);
                    continue;
                }

                uint64_t writeCursor = v.streamEndFrame.load(std::memory_order_relaxed);
                if (srvSeq != reqSeq) {
                    writeCursor = v.streamStartFrame.load(std::memory_order_acquire);
                    v.streamEndFrame.store(writeCursor, std::memory_order_release);
                    v.servedSeq.store(reqSeq, std::memory_order_release);
                }

                const uint64_t readAt = v.audioReadFrame.load(std::memory_order_acquire);
                const uint64_t desiredEnd = std::min<uint64_t>(clip->totalFrames, readAt + 6144ull);
                if (writeCursor >= desiredEnd || (!v.active.load(std::memory_order_acquire) && srvSeq == reqSeq))
                    continue;

                auto it = openFiles.find(clip->sourceFilePath);
                if (it == openFiles.end()) {
                    if (openFiles.size() > 64u)
                        openFiles.clear();
                    std::ifstream fs(utf8ToPath(clip->sourceFilePath), std::ios::binary);
                    if (!fs)
                        continue;
                    it = openFiles.emplace(clip->sourceFilePath, std::move(fs)).first;
                }

                const size_t chunk = static_cast<size_t>(std::min<uint64_t>(512ull, desiredEnd - writeCursor));
                decodeWavChunkFrames(it->second,
                                     clip->audioDataByteOffset,
                                     clip->numChannels,
                                     clip->wavEncoding,
                                     writeCursor,
                                     chunk,
                                     tmpL.data(),
                                     tmpR.data(),
                                     scratchBytes);

                // If voice was stolen or retriggered while disk read was in flight, discard stale audio
                if (v.requestSeq.load(std::memory_order_acquire) != reqSeq)
                    continue;

                for (size_t k = 0; k < chunk; ++k) {
                    const size_t idx = static_cast<size_t>((writeCursor + k) & kRingMask);
                    v.ringL[idx] = tmpL[k];
                    v.ringR[idx] = tmpR[k];
                }
                v.streamEndFrame.store(writeCursor + chunk, std::memory_order_release);
                didWork = true;
            }
        } else if (!openFiles.empty()) {
            openFiles.clear();
        }

        if (!didWork) {
            const uint32_t curWake = wakeCounter_.load(std::memory_order_acquire);
            if (curWake == lastWake && !quitWorker_.load(std::memory_order_acquire)) {
                if (activeVoicesAtom_.load(std::memory_order_relaxed) > 0u)
                    std::this_thread::yield();
                else
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            lastWake = wakeCounter_.load(std::memory_order_acquire);
        }
    }
}

} // namespace plugit::core::dsp
