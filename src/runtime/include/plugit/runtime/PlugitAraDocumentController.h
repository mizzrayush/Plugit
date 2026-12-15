#pragma once
#include "plugit/runtime/PlugitExportedProcessor.h"

#if defined(JucePlugin_Enable_ARA) && JucePlugin_Enable_ARA

#include <ARA_Library/Utilities/ARATimelineConversion.h>
#include <algorithm>
#include <memory>
#include <vector>

namespace plugit::runtime {

class PlugitAraAudioModification final : public juce::ARAAudioModification {
public:
    PlugitAraAudioModification(
        juce::ARAAudioSource* audioSource,
        ARA::ARAAudioModificationHostRef hostRef,
        const juce::ARAAudioModification* optionalModificationToClone)
        : juce::ARAAudioModification(audioSource, hostRef, optionalModificationToClone)
    {
        if (optionalModificationToClone != nullptr)
            serializedEditsJson = static_cast<const PlugitAraAudioModification*>(optionalModificationToClone)->serializedEditsJson;
    }

    std::string serializedEditsJson;
};

class PlugitAraDocumentController;

class PlugitAraPlaybackRenderer final : public juce::ARAPlaybackRenderer {
public:
    PlugitAraPlaybackRenderer(
        ARA::PlugIn::DocumentController* dc,
        PlugitAraSession& session,
        juce::ReadWriteLock& processLock)
        : juce::ARAPlaybackRenderer(dc)
        , session_(session)
        , processLock_(processLock)
    {}

    void prepareToPlay(
        double sampleRate,
        int maximumSamplesPerBlock,
        int numChannels,
        juce::AudioProcessor::ProcessingPrecision precision,
        AlwaysNonRealtime alwaysNonRealtime) override
    {
        juce::ignoreUnused(precision, alwaysNonRealtime);
        sampleRate_ = std::max(8000.0, sampleRate);
        numChannels_ = std::max(1, numChannels);
        maxBlock_ = std::max(64, maximumSamplesPerBlock);
        scratchBuffer_.setSize(numChannels_, maxBlock_);
    }

    void releaseResources() override { scratchBuffer_.setSize(0, 0); }

    bool processBlock(
        juce::AudioBuffer<float>& buffer,
        juce::AudioProcessor::Realtime realtime,
        const juce::AudioPlayHead::PositionInfo& positionInfo) noexcept override
    {
        juce::ignoreUnused(realtime);
        const juce::ScopedTryReadLock tryLock(processLock_);
        if (!tryLock.isLocked()) {
            buffer.clear();
            return true;
        }

        const int numSamples = buffer.getNumSamples();
        const bool playing = positionInfo.getIsPlaying();
        if (!playing && !session_.clipStore().isAuditionPlaying()) {
            buffer.clear();
            return true;
        }

        const int64_t startPos = positionInfo.getTimeInSamples().orFallback(session_.clipStore().playheadSample());
        float* left = buffer.getWritePointer(0);
        float* right = (buffer.getNumChannels() > 1) ? buffer.getWritePointer(1) : left;
        float dummyPitch = 60.0f;
        bool dummyGate = false;
        bool dummyTrig = false;

        session_.clipStore().readStereoBlock(
            static_cast<double>(startPos), 1.0, static_cast<size_t>(numSamples),
            true, 0, 0, left, right, dummyPitch, dummyGate, dummyTrig);
        return true;
    }

private:
    PlugitAraSession& session_;
    juce::ReadWriteLock& processLock_;
    double sampleRate_ = 48000.0;
    int numChannels_ = 2;
    int maxBlock_ = 512;
    juce::AudioBuffer<float> scratchBuffer_;
};

class PlugitAraEditorRenderer final : public juce::ARAEditorRenderer {
public:
    PlugitAraEditorRenderer(
        ARA::PlugIn::DocumentController* dc,
        PlugitAraSession& session,
        juce::ReadWriteLock& processLock)
        : juce::ARAEditorRenderer(dc)
        , session_(session)
        , processLock_(processLock)
    {}

    void prepareToPlay(
        double,
        int,
        int,
        juce::AudioProcessor::ProcessingPrecision,
        AlwaysNonRealtime) override {}

    bool processBlock(
        juce::AudioBuffer<float>& buffer,
        juce::AudioProcessor::Realtime,
        const juce::AudioPlayHead::PositionInfo&) noexcept override
    {
        const juce::ScopedTryReadLock tryLock(processLock_);
        if (!tryLock.isLocked() || !session_.clipStore().isAuditionPlaying()) {
            buffer.clear();
            return true;
        }
        float* left = buffer.getWritePointer(0);
        float* right = (buffer.getNumChannels() > 1) ? buffer.getWritePointer(1) : left;
        float dummyPitch = 60.0f;
        bool dummyGate = false;
        bool dummyTrig = false;
        const int64_t pos = session_.clipStore().playheadSample();
        session_.clipStore().readStereoBlock(
            static_cast<double>(pos), 1.0, static_cast<size_t>(buffer.getNumSamples()),
            true, 0, 0, left, right, dummyPitch, dummyGate, dummyTrig);
        session_.clipStore().setPlayheadSample(pos + buffer.getNumSamples());
        return true;
    }

private:
    PlugitAraSession& session_;
    juce::ReadWriteLock& processLock_;
};

class PlugitAraDocumentController final : public juce::ARADocumentControllerSpecialisation {
public:
    using juce::ARADocumentControllerSpecialisation::ARADocumentControllerSpecialisation;

    PlugitAraSession& session() noexcept { return session_; }

protected:
    void willBeginEditing(juce::ARADocument*) override { processBlockLock_.enterWrite(); }
    void didEndEditing(juce::ARADocument*) override { processBlockLock_.exitWrite(); }

    juce::ARAAudioModification* doCreateAudioModification(
        juce::ARAAudioSource* audioSource,
        ARA::ARAAudioModificationHostRef hostRef,
        const juce::ARAAudioModification* optionalModificationToClone) noexcept override
    {
        ingestSourceAsync(audioSource);
        return new PlugitAraAudioModification(audioSource, hostRef, optionalModificationToClone);
    }

    juce::ARAPlaybackRenderer* doCreatePlaybackRenderer() noexcept override
    {
        return new PlugitAraPlaybackRenderer(getDocumentController(), session_, processBlockLock_);
    }

    juce::ARAEditorRenderer* doCreateEditorRenderer() noexcept override
    {
        return new PlugitAraEditorRenderer(getDocumentController(), session_, processBlockLock_);
    }

    bool doRestoreObjectsFromStream(
        juce::ARAInputStream& input,
        const juce::ARARestoreObjectsFilter* filter) noexcept override
    {
        const auto count = input.readInt64();
        for (int64_t i = 0; i < count; ++i) {
            const juce::String pid = input.readString();
            const juce::String jsonStr = input.readString();
            if (auto* mod = filter->getAudioModificationToRestoreStateWithID<PlugitAraAudioModification>(pid.getCharPointer()))
                mod->serializedEditsJson = jsonStr.toStdString();
        }
        getDocumentController()->getHostArchivingController()->notifyDocumentUnarchivingProgress(1.0f);
        return !input.failed();
    }

    bool doStoreObjectsToStream(
        juce::ARAOutputStream& output,
        const juce::ARAStoreObjectsFilter* filter) noexcept override
    {
        const auto& mods = filter->getAudioModificationsToStore<PlugitAraAudioModification>();
        if (!output.writeInt64(static_cast<juce::int64>(mods.size())))
            return false;
        for (const auto* m : mods) {
            if (!output.writeString(m->getPersistentID())) return false;
            if (!output.writeString(juce::String(m->serializedEditsJson))) return false;
        }
        getDocumentController()->getHostArchivingController()->notifyDocumentArchivingProgress(1.0f);
        return true;
    }

private:
    void ingestSourceAsync(juce::ARAAudioSource* src)
    {
        if (src == nullptr || src->getSampleCount() <= 0 || !src->isSampleAccessEnabled())
            return;
        const int64_t len = std::min<int64_t>(src->getSampleCount(), 48000LL * 90LL);
        const int nCh = std::max(1, src->getChannelCount());
        juce::ARAAudioSourceReader reader(src);
        juce::AudioBuffer<float> buf(nCh, static_cast<int>(len));
        if (!reader.read(&buf, 0, static_cast<int>(len), 0, true, nCh > 1))
            return;

        const float* pL = buf.getReadPointer(0);
        const float* pR = (nCh > 1) ? buf.getReadPointer(1) : pL;
        session_.loadPcmBuffer(
            src->getPersistentID(),
            src->getName(),
            src->getSampleRate() > 0.0 ? src->getSampleRate() : 48000.0,
            std::vector<float>(pL, pL + len),
            std::vector<float>(pR, pR + len));
    }

    PlugitAraSession session_;
    juce::ReadWriteLock processBlockLock_;
};

class PlugitAraExportedProcessor final : public PlugitExportedProcessor,
                                         public juce::AudioProcessorARAExtension {
public:
    explicit PlugitAraExportedProcessor(ExportedPluginSpec spec)
        : PlugitExportedProcessor(std::move(spec))
    {}

    ~PlugitAraExportedProcessor() override = default;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override
    {
        PlugitExportedProcessor::prepareToPlay(sampleRate, samplesPerBlock);
        prepareToPlayForARA(sampleRate, samplesPerBlock, getMainBusNumOutputChannels(), getProcessingPrecision());
    }

    void releaseResources() override
    {
        PlugitExportedProcessor::releaseResources();
        releaseResourcesForARA();
    }

    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) override
    {
        juce::ScopedNoDenormals noDenormals;
        if (isBoundToARA()) {
            juce::AudioBuffer<float> araBuf(buffer.getNumChannels(), buffer.getNumSamples());
            araBuf.clear();
            if (processBlockForARA(araBuf, isRealtime(), getPlayHead())) {
                // Copy ARA pre-rendered clip into host input buffer when clip store has no separate clip_reader feed
                for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                    buffer.addFrom(ch, 0, araBuf, ch, 0, buffer.getNumSamples());
            }
        }
        PlugitExportedProcessor::processBlock(buffer, midiMessages);
    }

    double getTailLengthSeconds() const override
    {
        double tail = 0.0;
        if (getTailLengthSecondsForARA(tail))
            return std::max(tail, PlugitExportedProcessor::getTailLengthSeconds());
        return PlugitExportedProcessor::getTailLengthSeconds();
    }

    bool hasEditor() const override { return true; }

    juce::AudioProcessorEditor* createEditor() override
    {
        return PlugitExportedProcessor::createEditor();
    }
};

} // namespace plugit::runtime

#endif
