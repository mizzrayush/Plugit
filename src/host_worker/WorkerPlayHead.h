#pragma once
#include "plugit/core/host/Vst3IpcProtocol.h"
#include <juce_audio_basics/juce_audio_basics.h>

namespace plugit::host_worker {

// Translates lock-free IPC transport snapshot into JUCE AudioPlayHead::PositionInfo.
class WorkerPlayHead final : public juce::AudioPlayHead {
public:
    void updateFromIpc(const plugit::core::host::IpcTransportState& state) noexcept
    {
        bpm_ = state.bpm > 1.0 ? state.bpm : 120.0;
        ppq_ = state.ppqPosition;
        barStartPpq_ = state.barStartPpq;
        timeInSamples_ = state.timeInSamples;
        sampleRate_ = state.sampleRate > 0.0 ? state.sampleRate : 48000.0;
        num_ = static_cast<int>(state.timeSigNumerator > 0 ? state.timeSigNumerator : 4);
        den_ = static_cast<int>(state.timeSigDenominator > 0 ? state.timeSigDenominator : 4);
        isPlaying_ = state.isPlaying != 0;
        isRecording_ = state.isRecording != 0;
        isLooping_ = state.isLooping != 0;
        loopStart_ = state.loopStartPpq;
        loopEnd_ = state.loopEndPpq;
    }

    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo info;
        info.setBpm(bpm_);
        info.setTimeSignature(TimeSignature{num_, den_});
        info.setPpqPosition(ppq_);
        info.setPpqPositionOfLastBarStart(barStartPpq_);
        info.setTimeInSamples(timeInSamples_);
        info.setTimeInSeconds(static_cast<double>(timeInSamples_) / sampleRate_);
        info.setIsPlaying(isPlaying_);
        info.setIsRecording(isRecording_);
        info.setIsLooping(isLooping_);
        if (isLooping_ && loopEnd_ > loopStart_) {
            info.setLoopPoints(LoopPoints{loopStart_, loopEnd_});
        }
        return info;
    }

private:
    double bpm_ = 120.0;
    double ppq_ = 0.0;
    double barStartPpq_ = 0.0;
    int64_t timeInSamples_ = 0;
    double sampleRate_ = 48000.0;
    int num_ = 4;
    int den_ = 4;
    bool isPlaying_ = false;
    bool isRecording_ = false;
    bool isLooping_ = false;
    double loopStart_ = 0.0;
    double loopEnd_ = 0.0;
};

} // namespace plugit::host_worker
