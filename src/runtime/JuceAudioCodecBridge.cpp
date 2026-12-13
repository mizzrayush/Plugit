#include "plugit/runtime/JuceAudioCodecBridge.h"
#include "plugit/core/dsp/AudioFileDecoder.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <algorithm>
#include <memory>
#include <mutex>

namespace plugit::runtime {
namespace {

bool readClipFromReader(std::unique_ptr<juce::AudioFormatReader> reader,
                        const std::string& sourcePath,
                        core::dsp::DecodedAudioClip& out,
                        std::string& errOut)
{
    if (!reader) {
        errOut = "Unsupported or unreadable audio format: " + sourcePath;
        return false;
    }
    if (reader->lengthInSamples <= 0 || reader->numChannels == 0 || reader->sampleRate <= 0.0) {
        errOut = "Audio file contains no valid samples: " + sourcePath;
        return false;
    }

    // Cap single in-memory player clip to 30M frames (~240 MB stereo float) for safety.
    constexpr juce::int64 kMaxPlayerFrames = 30'000'000;
    const int numFrames = static_cast<int>(std::min<juce::int64>(reader->lengthInSamples, kMaxPlayerFrames));
    const int numCh = static_cast<int>(std::clamp<unsigned int>(reader->numChannels, 1u, 2u));

    juce::AudioBuffer<float> tmp(numCh, numFrames);
    if (!reader->read(&tmp, 0, numFrames, 0, true, numCh > 1)) {
        errOut = "Failed decoding audio frames from: " + sourcePath;
        return false;
    }

    out.sampleRate = static_cast<uint32_t>(std::clamp(reader->sampleRate, 4000.0, 384000.0));
    out.numChannels = static_cast<uint16_t>(numCh);
    out.left.resize(static_cast<size_t>(numFrames));
    out.right.resize(static_cast<size_t>(numFrames));

    const float* lPtr = tmp.getReadPointer(0);
    const float* rPtr = (numCh >= 2) ? tmp.getReadPointer(1) : lPtr;
    std::copy_n(lPtr, numFrames, out.left.data());
    std::copy_n(rPtr, numFrames, out.right.data());
    out.sourcePath = sourcePath;
    out.valid = true;
    out.buildWaveformThumb();
    return true;
}

bool decodeFileWithJuce(const std::string& path,
                        core::dsp::DecodedAudioClip& out,
                        std::string& errOut)
{
    const juce::File file(juce::String::fromUTF8(path.c_str()));
    if (!file.existsAsFile()) {
        errOut = "Missing File";
        return false;
    }
    juce::AudioFormatManager mgr;
    mgr.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader(mgr.createReaderFor(file));
    return readClipFromReader(std::move(reader), path, out, errOut);
}

bool decodeMemoryWithJuce(std::span<const uint8_t> bytes,
                          const std::string& hintName,
                          core::dsp::DecodedAudioClip& out,
                          std::string& errOut)
{
    if (bytes.empty()) {
        errOut = "Empty audio buffer: " + hintName;
        return false;
    }
    juce::AudioFormatManager mgr;
    mgr.registerBasicFormats();
    auto memStream = std::make_unique<juce::MemoryInputStream>(bytes.data(), bytes.size(), false);
    std::unique_ptr<juce::AudioFormatReader> reader(mgr.createReaderFor(std::move(memStream)));
    return readClipFromReader(std::move(reader), hintName, out, errOut);
}

} // namespace

void registerJuceAudioCodecs() noexcept
{
    static std::once_flag once;
    std::call_once(once, []() {
        core::dsp::AudioClipCodecRegistry::setExternalDecoder(&decodeFileWithJuce, &decodeMemoryWithJuce);
    });
}

} // namespace plugit::runtime
