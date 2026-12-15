#include "plugit/runtime/PlugitAraSession.h"
#include "plugit/core/ara/AraPitchAnalyzer.h"
#include "plugit/core/ara/AraTransientDetector.h"
#include <algorithm>
#include <cmath>

namespace plugit::runtime {

PlugitAraSession::PlugitAraSession()
    : worker_(clipStore_)
{
}

void PlugitAraSession::tickMessageThread()
{
    clipStore_.reclaimRetired();
}

void PlugitAraSession::ensureDemoLoadedIfEmpty(double sampleRate)
{
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        if (!source_.empty())
            return;
    }
    (void)loadDemoVocalClip(sampleRate);
}

bool PlugitAraSession::loadDemoVocalClip(double sampleRate)
{
    auto src = core::ara::AraPitchAnalyzer::generateSyntheticVocalClip(sampleRate, 4.0);
    loadPcmBuffer(src.clipId, src.clipName, src.sampleRate, std::move(src.left), std::move(src.right));
    return true;
}

bool PlugitAraSession::loadAudioFile(const juce::File& file, std::string* errOut)
{
    if (!file.existsAsFile()) {
        if (errOut) *errOut = "Audio file does not exist.";
        return false;
    }

    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader(fm.createReaderFor(file));
    if (!reader || reader->lengthInSamples <= 0) {
        if (errOut) *errOut = "Unsupported or empty audio file.";
        return false;
    }

    const int64_t cap = std::min<int64_t>(reader->lengthInSamples, 48000LL * 90LL);
    const int nCh = std::max(1, static_cast<int>(reader->numChannels));
    juce::AudioBuffer<float> buf(nCh, static_cast<int>(cap));
    if (!reader->read(&buf, 0, static_cast<int>(cap), 0, true, nCh > 1)) {
        if (errOut) *errOut = "Failed reading samples from audio file.";
        return false;
    }

    const float* pL = buf.getReadPointer(0);
    const float* pR = (nCh > 1) ? buf.getReadPointer(1) : pL;
    std::vector<float> lVec(pL, pL + cap);
    std::vector<float> rVec(pR, pR + cap);
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        sourcePath_ = file.getFullPathName().toStdString();
    }
    loadPcmBuffer(
        file.getFileNameWithoutExtension().toStdString(),
        file.getFileName().toStdString(),
        reader->sampleRate > 0.0 ? reader->sampleRate : 48000.0,
        std::move(lVec),
        std::move(rVec));
    return true;
}

void PlugitAraSession::loadPcmBuffer(
    std::string clipId,
    std::string clipName,
    double sampleRate,
    std::vector<float> left,
    std::vector<float> right)
{
    core::ara::AraSourceAudio srcCopy;
    core::ara::AraMusicalContext ctxCopy;
    core::ara::AraRenderSettings setCopy;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        source_.clipId = clipId.empty() ? "default" : std::move(clipId);
        source_.clipName = clipName.empty() ? "Vocal Clip" : std::move(clipName);
        source_.sampleRate = std::max(8000.0, sampleRate);
        source_.left = std::move(left);
        source_.right = right.empty() ? source_.left : std::move(right);
        analysis_ = core::ara::AraAnalysisResult{};
        selectedNoteId_.store(0, std::memory_order_relaxed);
        selectedMarkerId_.store(0, std::memory_order_relaxed);
        srcCopy = source_;
        ctxCopy = musicalCtx_;
        setCopy = settings_;
    }

    worker_.submitAnalyzeAndRender(
        std::move(srcCopy), ctxCopy, setCopy,
        [this](std::unique_ptr<core::ara::AraRenderedClip>, core::ara::AraAnalysisResult res) {
            std::lock_guard<std::mutex> lock(stateMutex_);
            analysis_ = std::move(res);
            history_.resetBaseline(analysis_, settings_, harmony_);
        });
}

void PlugitAraSession::setRenderSettings(const core::ara::AraRenderSettings& settings, bool reRenderNow)
{
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        settings_ = settings;
    }
    if (reRenderNow)
        requestReRender();
}

void PlugitAraSession::setMusicalContext(const core::ara::AraMusicalContext& ctx)
{
    std::lock_guard<std::mutex> lock(stateMutex_);
    musicalCtx_ = ctx;
}

void PlugitAraSession::syncFromPatchDocument(const model::PatchDocument& doc)
{
    const auto& st = doc.araState();
    pitchViewMode_.store(st.pitchViewMode, std::memory_order_relaxed);
    const auto* rec = st.findClip("default");
    if (rec == nullptr && !st.clips.empty())
        rec = &st.clips.front();
    if (rec == nullptr)
        return;

    bool needFileLoad = false;
    juce::File fileToLoad;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        settings_ = rec->renderSettings;
        if (!rec->editedNotes.empty() && analysis_.notes.empty())
            analysis_.notes = rec->editedNotes;
        if (!rec->editedWarpMarkers.empty() && analysis_.warpMarkers.empty())
            analysis_.warpMarkers = rec->editedWarpMarkers;
        if (!rec->sourcePath.empty() && rec->sourcePath != sourcePath_) {
            fileToLoad = juce::File(rec->sourcePath);
            needFileLoad = fileToLoad.existsAsFile();
        }
    }
    if (needFileLoad)
        (void)loadAudioFile(fileToLoad, nullptr);
}

void PlugitAraSession::syncToPatchDocument(model::PatchDocument& doc) const
{
    auto& st = doc.araState();
    st.pitchViewMode = pitchViewMode_.load(std::memory_order_relaxed);
    std::lock_guard<std::mutex> lock(stateMutex_);
    const std::string id = source_.clipId.empty() ? "default" : source_.clipId;
    auto& rec = st.findOrCreateClip(id);
    rec.clipName = source_.clipName;
    rec.sourcePath = sourcePath_;
    rec.renderSettings = settings_;
    rec.editedNotes = analysis_.notes;
    rec.editedWarpMarkers = analysis_.warpMarkers;
}

void PlugitAraSession::requestReRender()
{
    core::ara::AraSourceAudio srcCopy;
    core::ara::AraAnalysisResult anCopy;
    core::ara::AraMusicalContext ctxCopy;
    core::ara::AraRenderSettings setCopy;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        if (source_.empty())
            return;
        srcCopy = source_;
        anCopy = analysis_;
        ctxCopy = musicalCtx_;
        setCopy = settings_;
    }
    worker_.submitReRender(std::move(srcCopy), std::move(anCopy), ctxCopy, setCopy, {});
}

bool PlugitAraSession::editNotePitch(uint64_t noteId, float pitchOffsetSemitones, float fineTuneCents, bool triggerRender)
{
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        for (auto& n : analysis_.notes) {
            if (n.id == noteId) {
                n.pitchOffsetSemitones = std::clamp(pitchOffsetSemitones, -24.0f, 24.0f);
                n.fineTuneCents = std::clamp(fineTuneCents, -100.0f, 100.0f);
                changed = true;
                break;
            }
        }
    }
    if (changed && triggerRender)
        requestReRender();
    return changed;
}

bool PlugitAraSession::editNoteTime(uint64_t noteId, int64_t timeOffsetSamples, float stretchRatio, bool triggerRender)
{
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        for (auto& n : analysis_.notes) {
            if (n.id == noteId) {
                n.timeOffsetSamples = std::clamp<int64_t>(timeOffsetSamples, -96000, 96000);
                n.stretchRatio = std::clamp(stretchRatio, 0.25f, 4.0f);
                changed = true;
                break;
            }
        }
    }
    if (changed && triggerRender)
        requestReRender();
    return changed;
}

bool PlugitAraSession::editNoteFormant(uint64_t noteId, float formantShiftSemitones, bool triggerRender)
{
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        for (auto& n : analysis_.notes) {
            if (n.id == noteId) {
                n.formantShiftSemitones = std::clamp(formantShiftSemitones, -12.0f, 12.0f);
                changed = true;
                break;
            }
        }
    }
    if (changed && triggerRender)
        requestReRender();
    return changed;
}

bool PlugitAraSession::toggleNoteMute(uint64_t noteId, bool triggerRender)
{
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        for (auto& n : analysis_.notes) {
            if (n.id == noteId) {
                n.muted = !n.muted;
                changed = true;
                break;
            }
        }
    }
    if (changed && triggerRender)
        requestReRender();
    return changed;
}

bool PlugitAraSession::snapNoteToScale(uint64_t noteId)
{
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        for (auto& n : analysis_.notes) {
            if (n.id == noteId) {
                const float target = core::ara::AraPitchAnalyzer::quantizeMidiToScale(
                    n.detectedMidiPitch, settings_.rootPitchClass, settings_.scale);
                n.pitchOffsetSemitones = target - n.detectedMidiPitch;
                n.fineTuneCents = 0.0f;
                changed = true;
                break;
            }
        }
    }
    if (changed)
        requestReRender();
    return changed;
}

void PlugitAraSession::snapAllNotesToScale()
{
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        for (auto& n : analysis_.notes) {
            const float target = core::ara::AraPitchAnalyzer::quantizeMidiToScale(
                n.detectedMidiPitch, settings_.rootPitchClass, settings_.scale);
            n.pitchOffsetSemitones = target - n.detectedMidiPitch;
            n.fineTuneCents = 0.0f;
        }
    }
    requestReRender();
}

void PlugitAraSession::flattenPitchDrift()
{
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        for (auto& n : analysis_.notes)
            n.pitchDriftScale = 0.0f;
        settings_.globalDriftFlatten = 1.0f;
    }
    requestReRender();
}

void PlugitAraSession::quantizeTransientsToGrid(int gridDiv, float strength)
{
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        core::ara::AraTransientDetector::quantizeWarpMarkersToGrid(
            analysis_.warpMarkers,
            source_.sampleRate > 0.0 ? source_.sampleRate : 48000.0,
            musicalCtx_.tempoBpm,
            gridDiv,
            strength);
    }
    requestReRender();
}

bool PlugitAraSession::moveWarpMarker(uint64_t markerId, int64_t newTargetSample, bool triggerRender)
{
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        for (auto& m : analysis_.warpMarkers) {
            if (m.id == markerId && !m.locked) {
                m.targetSample = std::max<int64_t>(0, newTargetSample);
                changed = true;
                break;
            }
        }
    }
    if (changed && triggerRender)
        requestReRender();
    return changed;
}

void PlugitAraSession::resetAllEdits()
{
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        for (auto& n : analysis_.notes) {
            n.pitchOffsetSemitones = 0.0f;
            n.fineTuneCents = 0.0f;
            n.pitchDriftScale = 1.0f;
            n.vibratoScale = 1.0f;
            n.formantShiftSemitones = 0.0f;
            n.gainDb = 0.0f;
            n.timeOffsetSamples = 0;
            n.stretchRatio = 1.0f;
            n.muted = false;
        }
        for (auto& w : analysis_.warpMarkers) {
            w.targetSample = w.sourceSample;
            w.strength = 0.0f;
        }
        settings_ = core::ara::AraRenderSettings{};
    }
    requestReRender();
}

bool PlugitAraSession::hasLoadedAudio() const
{
    std::lock_guard<std::mutex> lock(stateMutex_);
    return !source_.empty();
}

core::ara::AraClipTelemetry PlugitAraSession::getTelemetrySnapshot() const
{
    core::ara::AraClipTelemetry t;
    t.clipVersion = clipStore_.publishedVersion();
    t.playheadSample = clipStore_.playheadSample();
    t.analysisProgress = worker_.progress();
    t.isAnalyzing = worker_.isBusy();

    std::lock_guard<std::mutex> lock(stateMutex_);
    t.clipLengthSamples = source_.numSamples();
    for (const auto& n : analysis_.notes) {
        if (t.playheadSample >= n.startSample && t.playheadSample <= n.endSample) {
            t.currentDetectedMidi = n.detectedMidiPitch;
            t.currentEditedMidi = n.detectedMidiPitch + n.pitchOffsetSemitones + n.fineTuneCents * 0.01f;
            t.gateActive = !n.muted;
            break;
        }
    }
    return t;
}

bool PlugitAraSession::copySourceAndAnalysis(
    core::ara::AraSourceAudio& outSource,
    core::ara::AraAnalysisResult& outAnalysis,
    core::ara::AraRenderSettings& outSettings,
    core::ara::AraMusicalContext& outCtx) const
{
    std::lock_guard<std::mutex> lock(stateMutex_);
    if (source_.empty())
        return false;
    outSource = source_;
    outAnalysis = analysis_;
    outSettings = settings_;
    outCtx = musicalCtx_;
    return true;
}

} // namespace plugit::runtime
