#pragma once

namespace plugit::runtime {

// Registers JUCE AudioFormatManager decoders (WAV, AIFF, FLAC, Ogg, etc.) into
// pure-C++20 core::dsp::AudioClipCodecRegistry. Safe to call repeatedly.
void registerJuceAudioCodecs() noexcept;

} // namespace plugit::runtime
