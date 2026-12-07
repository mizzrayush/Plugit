#include "CrashDummyProcessor.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <thread>

namespace plugit::test_dummy {

namespace {

class ReadOnlyPeakParameter final : public juce::AudioParameterFloat {
public:
    ReadOnlyPeakParameter()
        : juce::AudioParameterFloat(
              juce::ParameterID{"peakOut", 1},
              "Peak Out (RO)",
              juce::NormalisableRange<float>(0.0f, 1.0f, 0.0f),
              0.0f,
              juce::AudioParameterFloatAttributes()
                  .withAutomatable(false)
                  .withMeta(true)
                  .withCategory(juce::AudioProcessorParameter::otherMeter))
    {
    }
};

class CrashDummyEditor final : public juce::AudioProcessorEditor {
public:
    explicit CrashDummyEditor(CrashDummyProcessor& p)
        : juce::AudioProcessorEditor(&p), processor_(p)
    {
        setSize(360, 220);
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colour(0xff131922));
        g.setColour(juce::Colour(0xff00c8ff));
        g.drawRect(getLocalBounds().reduced(2), 1);
        g.setFont(15.0f);
        g.drawText("PlugitCrashDummy Native VST3 Editor",
                   12, 12, getWidth() - 24, 24, juce::Justification::centredLeft);
        g.setColour(juce::Colours::lightgrey);
        g.setFont(12.0f);
        g.drawText("Program: " + processor_.getProgramName(processor_.getCurrentProgram()),
                   12, 46, getWidth() - 24, 20, juce::Justification::centredLeft);
        g.drawText("Peak Out: " + juce::String(processor_.lastPeakValue(), 3),
                   12, 72, getWidth() - 24, 20, juce::Justification::centredLeft);
    }

private:
    CrashDummyProcessor& processor_;
};

} // namespace

CrashDummyProcessor::CrashDummyProcessor()
    : AudioProcessor(BusesProperties()
          .withInput("Input", juce::AudioChannelSet::stereo(), true)
          .withOutput("Output", juce::AudioChannelSet::stereo(), true)
          .withInput("Sidechain", juce::AudioChannelSet::stereo(), true)
          .withOutput("Aux Out 3-4", juce::AudioChannelSet::stereo(), true))
{
    gainParam_ = new juce::AudioParameterFloat(
        juce::ParameterID{"gain", 1}, "Gain",
        juce::NormalisableRange<float>(0.0f, 2.0f, 0.001f), 1.0f);

    toneParam_ = new juce::AudioParameterFloat(
        juce::ParameterID{"tone", 1}, "Tone",
        juce::NormalisableRange<float>(200.0f, 12000.0f, 1.0f, 0.5f), 4000.0f);

    modeParam_ = new juce::AudioParameterChoice(
        juce::ParameterID{"mode", 1}, "Mode",
        juce::StringArray{"Pass", "Invert", "SineTest"}, 0);

    faultTriggerParam_ = new juce::AudioParameterChoice(
        juce::ParameterID{"faultTrigger", 1}, "Fault Trigger",
        juce::StringArray{"Normal", "MidiEcho", "Segfault", "Hang2500ms"}, 0);

    peakOutParam_ = new ReadOnlyPeakParameter();

    addParameter(gainParam_);
    addParameter(toneParam_);
    addParameter(modeParam_);
    addParameter(faultTriggerParam_);
    addParameter(peakOutParam_);
}

void CrashDummyProcessor::setCurrentProgram(int index)
{
    currentProgram_ = std::clamp(index, 0, getNumPrograms() - 1);
    switch (currentProgram_) {
    case 0:
        *gainParam_ = 1.0f;
        *modeParam_ = 0;
        setLatencySamples(0);
        break;
    case 1:
        *gainParam_ = 2.0f;
        *modeParam_ = 0;
        setLatencySamples(0);
        break;
    case 2:
        *gainParam_ = 1.0f;
        *modeParam_ = 1;
        setLatencySamples(0);
        break;
    case 3:
        *gainParam_ = 1.0f;
        *modeParam_ = 0;
        setLatencySamples(128);
        break;
    default:
        break;
    }
}

const juce::String CrashDummyProcessor::getProgramName(int index)
{
    switch (index) {
    case 0: return "Default (0 lat)";
    case 1: return "Boost +6dB";
    case 2: return "Invert Phase";
    case 3: return "Latency 128";
    default: return "Default";
    }
}

void CrashDummyProcessor::prepareToPlay(double sampleRate, int)
{
    sampleRate_ = sampleRate > 0.0 ? sampleRate : 48000.0;
    phase_ = 0.0;
    tailEnv_ = 0.0f;
}

bool CrashDummyProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    const auto& mainIn = layouts.getMainInputChannelSet();
    const auto& mainOut = layouts.getMainOutputChannelSet();
    if (mainOut != juce::AudioChannelSet::stereo() && mainOut != juce::AudioChannelSet::mono())
        return false;
    if (!mainIn.isDisabled() && mainIn != juce::AudioChannelSet::stereo() && mainIn != juce::AudioChannelSet::mono())
        return false;
    return true;
}

void CrashDummyProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    juce::ScopedNoDenormals noDenormals;

    const int faultIdx = faultTriggerParam_->getIndex();
    if (faultIdx == 2) {
        if (!crashedOnce_.exchange(true)) {
            volatile int* volatile crashPtr = nullptr;
            *crashPtr = 0xDEAD;
        }
    } else if (faultIdx == 3) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2500));
    }

    const int numSamples = buffer.getNumSamples();
    const int totalChannels = buffer.getNumChannels();
    const float gain = gainParam_->get();
    const int modeIdx = modeParam_->getIndex();

    // Detect optional sidechain input (channels 2..3) to modulate main gain.
    float sidechainLevel = 0.0f;
    if (totalChannels >= 4) {
        for (int s = 0; s < numSamples; ++s) {
            sidechainLevel = std::max(sidechainLevel, std::abs(buffer.getSample(2, s)));
        }
    }

    float maxPeak = 0.0f;
    const double phaseInc = 440.0 / sampleRate_;

    for (int s = 0; s < numSamples; ++s) {
        float oscSample = 0.0f;
        if (modeIdx == 2) {
            oscSample = static_cast<float>(std::sin(phase_ * 6.283185307179586));
            phase_ += phaseInc;
            if (phase_ >= 1.0) phase_ -= 1.0;
        }

        const float sign = (modeIdx == 1) ? -1.0f : 1.0f;
        for (int ch = 0; ch < std::min(2, totalChannels); ++ch) {
            float in = buffer.getSample(ch, s);
            float out = (modeIdx == 2 ? oscSample : in * sign) * gain;
            if (sidechainLevel > 0.25f) {
                out *= 0.5f;
            }
            buffer.setSample(ch, s, out);
            maxPeak = std::max(maxPeak, std::abs(out));
        }

        // Aux Out 3-4 mirrors attenuated signal if bus is present.
        for (int ch = 2; ch < totalChannels; ++ch) {
            const float auxVal = buffer.getSample(ch - 2, s) * 0.5f;
            buffer.setSample(ch, s, auxVal);
        }
    }

    if (maxPeak > 0.0f) {
        tailEnv_ = maxPeak;
    } else {
        tailEnv_ *= 0.99f;
    }
    *peakOutParam_ = std::clamp(maxPeak, 0.0f, 1.0f);

    if (faultIdx == 1 || !midiMessages.isEmpty()) {
        juce::MidiBuffer echoed;
        for (const auto meta : midiMessages) {
            auto m = meta.getMessage();
            if (m.isNoteOn()) {
                const int shiftedNote = std::clamp(m.getNoteNumber() + 12, 0, 127);
                echoed.addEvent(juce::MidiMessage::noteOn(m.getChannel(), shiftedNote, m.getVelocity()),
                                meta.samplePosition);
            } else {
                echoed.addEvent(m, meta.samplePosition);
            }
        }
        if (faultIdx == 1 && echoed.isEmpty()) {
            echoed.addEvent(juce::MidiMessage::controllerEvent(1, 74, 96), 0);
        }
        midiMessages.swapWith(echoed);
    }
}

void CrashDummyProcessor::processBlockBypassed(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    midiMessages.clear();
    const int numSamples = buffer.getNumSamples();
    const int chans = std::min(2, buffer.getNumChannels());
    // Emit exponential ring-out marker so Ring Out vs Cut bypass mode is measurably testable.
    for (int s = 0; s < numSamples; ++s) {
        tailEnv_ *= 0.995f;
        for (int ch = 0; ch < chans; ++ch) {
            const float in = buffer.getSample(ch, s);
            buffer.setSample(ch, s, in + tailEnv_ * 0.05f);
        }
    }
}

juce::AudioProcessorEditor* CrashDummyProcessor::createEditor()
{
    return new CrashDummyEditor(*this);
}

void CrashDummyProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    destData.reset();
    juce::MemoryOutputStream out(destData, false);
    out.writeInt(static_cast<int>(customMarker_[0]));
    out.writeInt(static_cast<int>(customMarker_[1]));
    out.writeInt(static_cast<int>(customMarker_[2]));
    out.writeInt(static_cast<int>(customMarker_[3]));
    out.writeInt(currentProgram_);
    out.writeFloat(gainParam_->get());
    out.writeFloat(toneParam_->get());
    out.writeInt(modeParam_->getIndex());
    out.writeInt(faultTriggerParam_->getIndex());
}

void CrashDummyProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    if (data == nullptr || sizeInBytes < 36) return;
    juce::MemoryInputStream in(data, static_cast<size_t>(sizeInBytes), false);
    const uint32_t m0 = static_cast<uint32_t>(in.readInt());
    if (m0 != customMarker_[0]) return;
    customMarker_[1] = static_cast<uint32_t>(in.readInt());
    customMarker_[2] = static_cast<uint32_t>(in.readInt());
    customMarker_[3] = static_cast<uint32_t>(in.readInt());
    const int prog = std::clamp(in.readInt(), 0, getNumPrograms() - 1);
    const float gain = in.readFloat();
    const float tone = in.readFloat();
    const int modeIdx = in.readInt();
    const int faultIdx = in.readInt();

    setCurrentProgram(prog);
    *gainParam_ = gain;
    *toneParam_ = tone;
    *modeParam_ = modeIdx;
    *faultTriggerParam_ = faultIdx;
}

} // namespace plugit::test_dummy

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new plugit::test_dummy::CrashDummyProcessor();
}
