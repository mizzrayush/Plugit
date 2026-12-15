#include "plugit/runtime/PlugitAraSession.h"
#include "plugit/core/ara/AraHarmonyEngine.h"
#include "plugit/core/ara/AraMidiExtractor.h"
#include <algorithm>
#include <vector>

namespace plugit::runtime {

void PlugitAraSession::setHarmonyConfig(const core::ara::AraHarmonyConfig& cfg, bool reRenderNow)
{
    core::ara::AraAnalysisResult a;
    core::ara::AraRenderSettings s;
    core::ara::AraHarmonyConfig beforeH;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        a = analysis_;
        s = settings_;
        beforeH = harmony_;
        harmony_ = cfg;
    }
    history_.recordMutation("Harmony Config", a, s, beforeH, a, s, cfg, false);
    if (reRenderNow)
        requestReRender();
}

core::ara::AraHarmonyConfig PlugitAraSession::harmonyConfig() const
{
    std::lock_guard<std::mutex> lock(stateMutex_);
    return harmony_;
}

void PlugitAraSession::cycleHarmonyVoicingPreset()
{
    core::ara::AraHarmonyConfig cur = harmonyConfig();
    const int nextMode = (static_cast<int>(cur.mode) + 1) % 7;
    auto next = core::ara::AraHarmonyEngine::makePresetConfig(
        static_cast<core::ara::AraHarmonyVoicingMode>(nextMode), 0.38f, 0.78f);
    setHarmonyConfig(next, true);
}

bool PlugitAraSession::canUndo() const noexcept { return history_.canUndo(); }
bool PlugitAraSession::canRedo() const noexcept { return history_.canRedo(); }
std::string PlugitAraSession::undoLabel() const { return history_.undoLabel(); }
std::string PlugitAraSession::redoLabel() const { return history_.redoLabel(); }

bool PlugitAraSession::undo()
{
    core::ara::AraEditSnapshot snap;
    if (!history_.undo(snap))
        return false;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        analysis_ = std::move(snap.analysis);
        settings_ = snap.settings;
        harmony_ = snap.harmony;
    }
    requestReRender();
    return true;
}

bool PlugitAraSession::redo()
{
    core::ara::AraEditSnapshot snap;
    if (!history_.redo(snap))
        return false;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        analysis_ = std::move(snap.analysis);
        settings_ = snap.settings;
        harmony_ = snap.harmony;
    }
    requestReRender();
    return true;
}

core::ara::AraMidiTrackData PlugitAraSession::extractMidiTrack(bool quantize16) const
{
    std::lock_guard<std::mutex> lock(stateMutex_);
    return core::ara::AraMidiExtractor::extractMidiTrack(analysis_, musicalCtx_, 480, 0, quantize16, true);
}

bool PlugitAraSession::exportNotesToMidiFile(const juce::File& targetFile, bool quantize16) const
{
    const auto track = extractMidiTrack(quantize16);
    const auto bytes = core::ara::AraMidiExtractor::serializeStandardMidiFile(track);
    if (bytes.empty())
        return false;
    targetFile.getParentDirectory().createDirectory();
    return targetFile.replaceWithData(bytes.data(), bytes.size());
}

bool PlugitAraSession::exportRenderedClipToWav(const juce::File& targetFile, bool includeHarmony) const
{
    core::ara::AraRenderedClip clip;
    if (!clipStore_.copySnapshotClip(clip) || clip.numSamples() <= 0)
        return false;

    std::vector<float> outL = clip.left;
    std::vector<float> outR = clip.right;
    if (includeHarmony) {
        core::ara::AraSourceAudio srcCopy;
        core::ara::AraAnalysisResult anCopy;
        core::ara::AraMusicalContext ctxCopy;
        core::ara::AraHarmonyConfig harmCopy;
        {
            std::lock_guard<std::mutex> lock(stateMutex_);
            srcCopy = source_;
            anCopy = analysis_;
            ctxCopy = musicalCtx_;
            harmCopy = harmony_;
        }
        if (!srcCopy.empty() && harmCopy.mode != core::ara::AraHarmonyVoicingMode::Off && harmCopy.wetMix > 0.001f) {
            std::vector<float> hL, hR;
            core::ara::AraHarmonyEngine::renderHarmonyOverlay(srcCopy, anCopy, ctxCopy, harmCopy, hL, hR);
            const size_t n = std::min(outL.size(), hL.size());
            for (size_t i = 0; i < n; ++i) {
                outL[i] = std::clamp(outL[i] + hL[i], -1.0f, 1.0f);
                outR[i] = std::clamp(outR[i] + hR[i], -1.0f, 1.0f);
            }
        }
    }

    targetFile.getParentDirectory().createDirectory();
    if (targetFile.existsAsFile())
        targetFile.deleteFile();

    juce::WavAudioFormat wav;
    std::unique_ptr<juce::FileOutputStream> stream(targetFile.createOutputStream());
    if (!stream || stream->failedToOpen())
        return false;
    std::unique_ptr<juce::AudioFormatWriter> writer(
        wav.createWriterFor(stream.get(), clip.sampleRate > 0.0 ? clip.sampleRate : 48000.0, 2, 24, {}, 0));
    if (!writer)
        return false;
    stream.release();

    const float* chans[2] = {outL.data(), outR.data()};
    return writer->writeFromFloatArrays(chans, 2, static_cast<int>(std::min(outL.size(), outR.size())));
}

bool PlugitAraSession::copySelectedNote(core::ara::AraNoteSegment& outNote) const
{
    const uint64_t nid = selectedNoteId_.load(std::memory_order_relaxed);
    if (nid == 0)
        return false;
    std::lock_guard<std::mutex> lock(stateMutex_);
    for (const auto& n : analysis_.notes) {
        if (n.id == nid) {
            outNote = n;
            return true;
        }
    }
    return false;
}

std::string PlugitAraSession::chordLabelAtSample(int64_t sample) const
{
    std::lock_guard<std::mutex> lock(stateMutex_);
    for (const auto& ch : analysis_.chords) {
        if (sample >= ch.startSample && sample <= ch.endSample)
            return ch.label;
    }
    return "--";
}

} // namespace plugit::runtime
