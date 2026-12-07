#pragma once
#include <atomic>
#include <juce_audio_processors/juce_audio_processors.h>

namespace plugit::test_dummy {

// Purpose-built real VST3 plugin used to verify out-of-process sandboxing,
// crash isolation (real null dereference), hang watchdog (2500ms sleep),
// sidechain + aux output routing, read-only peak parameter, dynamic PDC
// program switching, MIDI Echo output, Base64 state persistence, and GUI embedding.
class CrashDummyProcessor final : public juce::AudioProcessor {
public:
    CrashDummyProcessor();
    ~CrashDummyProcessor() override = default;

    const juce::String getName() const override { return "PlugitCrashDummy"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.25; }

    int getNumPrograms() override { return 4; }
    int getCurrentProgram() override { return currentProgram_; }
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int, const juce::String&) override {}

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;

    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) override;
    void processBlockBypassed(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) override;

    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override;

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    float lastPeakValue() const noexcept { return peakOutParam_ ? peakOutParam_->get() : 0.0f; }

private:
    juce::AudioParameterFloat* gainParam_ = nullptr;
    juce::AudioParameterFloat* toneParam_ = nullptr;
    juce::AudioParameterChoice* modeParam_ = nullptr;
    juce::AudioParameterChoice* faultTriggerParam_ = nullptr;
    juce::AudioParameterFloat* peakOutParam_ = nullptr;

    int currentProgram_ = 0;
    double sampleRate_ = 48000.0;
    double phase_ = 0.0;
    float tailEnv_ = 0.0f;
    uint32_t customMarker_[4]{ 0x5043444Du, 0x20261202u, 0xCAFEBABEu, 0x13572468u };
    std::atomic<bool> crashedOnce_{false};
};

} // namespace plugit::test_dummy
