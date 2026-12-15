#include "plugit/runtime/PlugitAraSession.h"
#include "plugit/core/ara/AraHarmonyEngine.h"
#include "plugit/core/ara/AraNoteOperations.h"
#include "plugit/core/ara/AraPitchAnalyzer.h"
#include "plugit/core/ara/AraTransientDetector.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace plugit::runtime {

bool PlugitAraSession::editNotePitchDrift(uint64_t noteId, float driftScale, bool triggerRender, bool coalesceUndo)
{
    bool changed = false;
    core::ara::AraAnalysisResult beforeA, afterA;
    core::ara::AraRenderSettings beforeS;
    core::ara::AraHarmonyConfig beforeH;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        beforeA = analysis_;
        beforeS = settings_;
        beforeH = harmony_;
        for (auto& n : analysis_.notes) {
            if (n.id == noteId) {
                n.pitchDriftScale = std::clamp(driftScale, 0.0f, 1.5f);
                changed = true;
                break;
            }
        }
        afterA = analysis_;
    }
    if (changed) {
        history_.recordMutation("Pitch Drift", beforeA, beforeS, beforeH, afterA, beforeS, beforeH, coalesceUndo);
        if (triggerRender)
            requestReRender();
    }
    return changed;
}

bool PlugitAraSession::editNoteVibrato(uint64_t noteId, float vibratoScale, bool triggerRender, bool coalesceUndo)
{
    bool changed = false;
    core::ara::AraAnalysisResult beforeA, afterA;
    core::ara::AraRenderSettings beforeS;
    core::ara::AraHarmonyConfig beforeH;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        beforeA = analysis_;
        beforeS = settings_;
        beforeH = harmony_;
        for (auto& n : analysis_.notes) {
            if (n.id == noteId) {
                n.vibratoScale = std::clamp(vibratoScale, 0.0f, 2.0f);
                changed = true;
                break;
            }
        }
        afterA = analysis_;
    }
    if (changed) {
        history_.recordMutation("Vibrato", beforeA, beforeS, beforeH, afterA, beforeS, beforeH, coalesceUndo);
        if (triggerRender)
            requestReRender();
    }
    return changed;
}

bool PlugitAraSession::editNoteGain(uint64_t noteId, float gainDb, bool triggerRender, bool coalesceUndo)
{
    bool changed = false;
    core::ara::AraAnalysisResult beforeA, afterA;
    core::ara::AraRenderSettings beforeS;
    core::ara::AraHarmonyConfig beforeH;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        beforeA = analysis_;
        beforeS = settings_;
        beforeH = harmony_;
        for (auto& n : analysis_.notes) {
            if (n.id == noteId) {
                n.gainDb = std::clamp(gainDb, -36.0f, 12.0f);
                changed = true;
                break;
            }
        }
        afterA = analysis_;
    }
    if (changed) {
        history_.recordMutation("Note Gain", beforeA, beforeS, beforeH, afterA, beforeS, beforeH, coalesceUndo);
        if (triggerRender)
            requestReRender();
    }
    return changed;
}

bool PlugitAraSession::editNoteSibilance(uint64_t noteId, float sibilanceGainDb, bool triggerRender, bool coalesceUndo)
{
    bool changed = false;
    core::ara::AraAnalysisResult beforeA, afterA;
    core::ara::AraRenderSettings beforeS;
    core::ara::AraHarmonyConfig beforeH;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        beforeA = analysis_;
        beforeS = settings_;
        beforeH = harmony_;
        for (auto& n : analysis_.notes) {
            if (n.id == noteId) {
                n.sibilanceGainDb = std::clamp(sibilanceGainDb, -24.0f, 12.0f);
                changed = true;
                break;
            }
        }
        afterA = analysis_;
    }
    if (changed) {
        history_.recordMutation("Sibilance", beforeA, beforeS, beforeH, afterA, beforeS, beforeH, coalesceUndo);
        if (triggerRender)
            requestReRender();
    }
    return changed;
}

bool PlugitAraSession::resetSingleNote(uint64_t noteId)
{
    bool changed = false;
    core::ara::AraAnalysisResult beforeA, afterA;
    core::ara::AraRenderSettings beforeS;
    core::ara::AraHarmonyConfig beforeH;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        beforeA = analysis_;
        beforeS = settings_;
        beforeH = harmony_;
        for (auto& n : analysis_.notes) {
            if (n.id == noteId) {
                n.pitchOffsetSemitones = 0.0f;
                n.fineTuneCents = 0.0f;
                n.pitchDriftScale = 1.0f;
                n.vibratoScale = 1.0f;
                n.formantShiftSemitones = 0.0f;
                n.gainDb = 0.0f;
                n.sibilanceGainDb = 0.0f;
                n.timeOffsetSamples = 0;
                n.stretchRatio = 1.0f;
                n.muted = false;
                changed = true;
                break;
            }
        }
        afterA = analysis_;
    }
    if (changed) {
        history_.recordMutation("Reset Note", beforeA, beforeS, beforeH, afterA, beforeS, beforeH, false);
        requestReRender();
    }
    return changed;
}

uint64_t PlugitAraSession::splitNoteAtSample(uint64_t noteId, int64_t splitSample)
{
    uint64_t createdId = 0;
    core::ara::AraAnalysisResult beforeA, afterA;
    core::ara::AraRenderSettings beforeS;
    core::ara::AraHarmonyConfig beforeH;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        beforeA = analysis_;
        beforeS = settings_;
        beforeH = harmony_;
        std::vector<float> mono(source_.left.size(), 0.0f);
        for (size_t i = 0; i < mono.size(); ++i)
            mono[i] = 0.5f * (source_.left[i] + source_.right[i]);
        createdId = core::ara::AraNoteOperations::splitNoteAtSample(
            analysis_.notes, noteId, splitSample, mono, source_.sampleRate);
        afterA = analysis_;
    }
    if (createdId != 0) {
        history_.recordMutation("Split Note", beforeA, beforeS, beforeH, afterA, beforeS, beforeH, false);
        selectedNoteId_.store(createdId, std::memory_order_relaxed);
        requestReRender();
    }
    return createdId;
}

bool PlugitAraSession::joinSelectedWithNextNote(uint64_t noteId)
{
    bool ok = false;
    core::ara::AraAnalysisResult beforeA, afterA;
    core::ara::AraRenderSettings beforeS;
    core::ara::AraHarmonyConfig beforeH;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        beforeA = analysis_;
        beforeS = settings_;
        beforeH = harmony_;
        const uint64_t nextId = core::ara::AraNoteOperations::findAdjacentRightNoteId(analysis_.notes, noteId);
        if (nextId != 0) {
            std::vector<float> mono(source_.left.size(), 0.0f);
            for (size_t i = 0; i < mono.size(); ++i)
                mono[i] = 0.5f * (source_.left[i] + source_.right[i]);
            ok = core::ara::AraNoteOperations::joinAdjacentNotes(
                analysis_.notes, noteId, nextId, mono, source_.sampleRate);
        }
        afterA = analysis_;
    }
    if (ok) {
        history_.recordMutation("Join Notes", beforeA, beforeS, beforeH, afterA, beforeS, beforeH, false);
        requestReRender();
    }
    return ok;
}

void PlugitAraSession::normalizeAllNoteGains(float targetRmsDb)
{
    core::ara::AraAnalysisResult beforeA, afterA;
    core::ara::AraRenderSettings beforeS;
    core::ara::AraHarmonyConfig beforeH;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        beforeA = analysis_;
        beforeS = settings_;
        beforeH = harmony_;
        std::vector<float> mono(source_.left.size(), 0.0f);
        for (size_t i = 0; i < mono.size(); ++i)
            mono[i] = 0.5f * (source_.left[i] + source_.right[i]);
        core::ara::AraNoteOperations::normalizeNoteGainToTargetRms(mono, analysis_.notes, targetRmsDb);
        afterA = analysis_;
    }
    history_.recordMutation("Level Notes", beforeA, beforeS, beforeH, afterA, beforeS, beforeH, false);
    requestReRender();
}

uint64_t PlugitAraSession::addWarpMarkerAtSample(int64_t sample)
{
    uint64_t newId = 0;
    core::ara::AraAnalysisResult beforeA, afterA;
    core::ara::AraRenderSettings beforeS;
    core::ara::AraHarmonyConfig beforeH;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        beforeA = analysis_;
        beforeS = settings_;
        beforeH = harmony_;
        newId = core::ara::AraNoteOperations::allocateNextWarpId(analysis_.warpMarkers);
        const int64_t clamped = std::clamp<int64_t>(sample, 0, std::max<int64_t>(0, source_.numSamples()));
        analysis_.warpMarkers.push_back(core::ara::AraWarpMarker{newId, clamped, clamped, 1.0f, false});
        std::sort(analysis_.warpMarkers.begin(), analysis_.warpMarkers.end(),
            [](const core::ara::AraWarpMarker& a, const core::ara::AraWarpMarker& b) {
                return a.sourceSample < b.sourceSample;
            });
        afterA = analysis_;
    }
    history_.recordMutation("Add Warp Marker", beforeA, beforeS, beforeH, afterA, beforeS, beforeH, false);
    selectedMarkerId_.store(newId, std::memory_order_relaxed);
    requestReRender();
    return newId;
}

bool PlugitAraSession::deleteWarpMarker(uint64_t markerId)
{
    bool removed = false;
    core::ara::AraAnalysisResult beforeA, afterA;
    core::ara::AraRenderSettings beforeS;
    core::ara::AraHarmonyConfig beforeH;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        beforeA = analysis_;
        beforeS = settings_;
        beforeH = harmony_;
        for (auto it = analysis_.warpMarkers.begin(); it != analysis_.warpMarkers.end(); ++it) {
            if (it->id == markerId && !it->locked) {
                analysis_.warpMarkers.erase(it);
                removed = true;
                break;
            }
        }
        afterA = analysis_;
    }
    if (removed) {
        if (selectedMarkerId_.load(std::memory_order_relaxed) == markerId)
            selectedMarkerId_.store(0, std::memory_order_relaxed);
        history_.recordMutation("Delete Warp Marker", beforeA, beforeS, beforeH, afterA, beforeS, beforeH, false);
        requestReRender();
    }
    return removed;
}

bool PlugitAraSession::alignDubToGuidePcm(std::span<const float> guideMono, float tightness)
{
    if (guideMono.empty())
        return false;
    bool ok = false;
    core::ara::AraAnalysisResult beforeA, afterA;
    core::ara::AraRenderSettings beforeS;
    core::ara::AraHarmonyConfig beforeH;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        if (source_.empty())
            return false;
        beforeA = analysis_;
        beforeS = settings_;
        beforeH = harmony_;
        std::vector<float> dubMono(source_.left.size(), 0.0f);
        for (size_t i = 0; i < dubMono.size(); ++i)
            dubMono[i] = 0.5f * (source_.left[i] + source_.right[i]);
        auto aligned = core::ara::AraTransientDetector::alignDubToGuide(guideMono, dubMono, source_.sampleRate, tightness);
        if (!aligned.empty()) {
            analysis_.warpMarkers = std::move(aligned);
            ok = true;
        }
        afterA = analysis_;
    }
    if (ok) {
        history_.recordMutation("Align Dub to Guide", beforeA, beforeS, beforeH, afterA, beforeS, beforeH, false);
        requestReRender();
    }
    return ok;
}

} // namespace plugit::runtime
