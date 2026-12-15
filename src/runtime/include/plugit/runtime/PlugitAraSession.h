#pragma once
#include "plugit/core/ara/AraEditHistory.h"
#include "plugit/core/ara/AraMidiExtractor.h"
#include "plugit/core/ara/AraSharedClipStore.h"
#include "plugit/core/ara/AraTypes.h"
#include "plugit/model/PatchDocument.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>
#include <atomic>
#include <mutex>
#include <span>
#include <string>

namespace plugit::runtime {

class PlugitAraSession {
public:
    PlugitAraSession();
    ~PlugitAraSession() = default;

    PlugitAraSession(const PlugitAraSession&) = delete;
    PlugitAraSession& operator=(const PlugitAraSession&) = delete;

    [[nodiscard]] core::ara::AraSharedClipStore& clipStore() noexcept { return clipStore_; }
    [[nodiscard]] const core::ara::AraSharedClipStore& clipStore() const noexcept { return clipStore_; }
    [[nodiscard]] core::ara::AraAnalysisWorker& worker() noexcept { return worker_; }

    void tickMessageThread();
    void ensureDemoLoadedIfEmpty(double sampleRate = 48000.0);
    bool loadDemoVocalClip(double sampleRate = 48000.0);
    bool loadAudioFile(const juce::File& file, std::string* errOut = nullptr);
    void loadPcmBuffer(
        std::string clipId,
        std::string clipName,
        double sampleRate,
        std::vector<float> left,
        std::vector<float> right);

    void setRenderSettings(const core::ara::AraRenderSettings& settings, bool reRenderNow = true);
    void setMusicalContext(const core::ara::AraMusicalContext& ctx);
    void syncFromPatchDocument(const model::PatchDocument& doc);
    void syncToPatchDocument(model::PatchDocument& doc) const;

    // Interactive timeline mutations (Message Thread)
    void selectNote(uint64_t noteId) noexcept { selectedNoteId_.store(noteId, std::memory_order_relaxed); }
    [[nodiscard]] uint64_t selectedNoteId() const noexcept { return selectedNoteId_.load(std::memory_order_relaxed); }
    void selectWarpMarker(uint64_t markerId) noexcept { selectedMarkerId_.store(markerId, std::memory_order_relaxed); }
    [[nodiscard]] uint64_t selectedWarpMarkerId() const noexcept { return selectedMarkerId_.load(std::memory_order_relaxed); }

    bool editNotePitch(uint64_t noteId, float pitchOffsetSemitones, float fineTuneCents, bool triggerRender = true);
    bool editNoteTime(uint64_t noteId, int64_t timeOffsetSamples, float stretchRatio, bool triggerRender = true);
    bool editNoteFormant(uint64_t noteId, float formantShiftSemitones, bool triggerRender = true);
    bool toggleNoteMute(uint64_t noteId, bool triggerRender = true);
    bool snapNoteToScale(uint64_t noteId);
    void snapAllNotesToScale();
    void flattenPitchDrift();
    void quantizeTransientsToGrid(int gridDiv = 4, float strength = 0.85f);
    bool moveWarpMarker(uint64_t markerId, int64_t newTargetSample, bool triggerRender = true);
    void resetAllEdits();
    void requestReRender();

    // Extended commercial Melodyne/VocAlign operations (PlugitAraSessionEdits.cpp)
    bool editNotePitchDrift(uint64_t noteId, float driftScale, bool triggerRender = true, bool coalesceUndo = true);
    bool editNoteVibrato(uint64_t noteId, float vibratoScale, bool triggerRender = true, bool coalesceUndo = true);
    bool editNoteGain(uint64_t noteId, float gainDb, bool triggerRender = true, bool coalesceUndo = true);
    bool editNoteSibilance(uint64_t noteId, float sibilanceGainDb, bool triggerRender = true, bool coalesceUndo = true);
    bool resetSingleNote(uint64_t noteId);
    uint64_t splitNoteAtSample(uint64_t noteId, int64_t splitSample);
    bool joinSelectedWithNextNote(uint64_t noteId);
    void normalizeAllNoteGains(float targetRmsDb = -16.0f);
    uint64_t addWarpMarkerAtSample(int64_t sample);
    bool deleteWarpMarker(uint64_t markerId);
    bool alignDubToGuidePcm(std::span<const float> guideMono, float tightness = 0.85f);

    void setHarmonyConfig(const core::ara::AraHarmonyConfig& cfg, bool reRenderNow = true);
    [[nodiscard]] core::ara::AraHarmonyConfig harmonyConfig() const;
    void cycleHarmonyVoicingPreset();

    [[nodiscard]] bool canUndo() const noexcept;
    [[nodiscard]] bool canRedo() const noexcept;
    [[nodiscard]] std::string undoLabel() const;
    [[nodiscard]] std::string redoLabel() const;
    bool undo();
    bool redo();

    [[nodiscard]] core::ara::AraMidiTrackData extractMidiTrack(bool quantize16 = false) const;
    bool exportNotesToMidiFile(const juce::File& targetFile, bool quantize16 = false) const;
    bool exportRenderedClipToWav(const juce::File& targetFile, bool includeHarmony = true) const;

    [[nodiscard]] bool copySelectedNote(core::ara::AraNoteSegment& outNote) const;
    [[nodiscard]] std::string chordLabelAtSample(int64_t sample) const;

    void setActiveTool(core::ara::AraTimelineTool tool) noexcept
    {
        activeTool_.store(static_cast<uint8_t>(tool), std::memory_order_relaxed);
    }
    [[nodiscard]] core::ara::AraTimelineTool activeTool() const noexcept
    {
        return static_cast<core::ara::AraTimelineTool>(activeTool_.load(std::memory_order_relaxed));
    }

    [[nodiscard]] bool hasLoadedAudio() const;
    [[nodiscard]] core::ara::AraClipTelemetry getTelemetrySnapshot() const;
    [[nodiscard]] bool copySourceAndAnalysis(
        core::ara::AraSourceAudio& outSource,
        core::ara::AraAnalysisResult& outAnalysis,
        core::ara::AraRenderSettings& outSettings,
        core::ara::AraMusicalContext& outCtx) const;

    void setPitchViewMode(bool pitchMode) noexcept { pitchViewMode_.store(pitchMode, std::memory_order_relaxed); }
    [[nodiscard]] bool pitchViewMode() const noexcept { return pitchViewMode_.load(std::memory_order_relaxed); }
    void setZoom(float hZoom, float vZoom) noexcept
    {
        hZoom_.store(std::clamp(hZoom, 0.5f, 12.0f), std::memory_order_relaxed);
        vZoom_.store(std::clamp(vZoom, 0.5f, 4.0f), std::memory_order_relaxed);
    }
    [[nodiscard]] float horizontalZoom() const noexcept { return hZoom_.load(std::memory_order_relaxed); }
    [[nodiscard]] float verticalZoom() const noexcept { return vZoom_.load(std::memory_order_relaxed); }
    void setScrollX(float normX) noexcept { scrollX_.store(std::clamp(normX, 0.0f, 1.0f), std::memory_order_relaxed); }
    [[nodiscard]] float scrollX() const noexcept { return scrollX_.load(std::memory_order_relaxed); }
    void setScrollY(float normY) noexcept { scrollY_.store(std::clamp(normY, 0.0f, 1.0f), std::memory_order_relaxed); }
    [[nodiscard]] float verticalScroll() const noexcept { return scrollY_.load(std::memory_order_relaxed); }

private:
    core::ara::AraSharedClipStore clipStore_;
    core::ara::AraAnalysisWorker worker_;

    mutable std::mutex stateMutex_;
    core::ara::AraSourceAudio source_;
    core::ara::AraAnalysisResult analysis_;
    core::ara::AraRenderSettings settings_;
    core::ara::AraHarmonyConfig harmony_;
    core::ara::AraMusicalContext musicalCtx_;
    std::string sourcePath_;
    core::ara::AraEditHistory history_;

    std::atomic<uint64_t> selectedNoteId_{0};
    std::atomic<uint64_t> selectedMarkerId_{0};
    std::atomic<bool> pitchViewMode_{true};
    std::atomic<uint8_t> activeTool_{0};
    std::atomic<float> hZoom_{1.0f};
    std::atomic<float> vZoom_{1.0f};
    std::atomic<float> scrollX_{0.0f};
    std::atomic<float> scrollY_{0.46f};
};

} // namespace plugit::runtime
