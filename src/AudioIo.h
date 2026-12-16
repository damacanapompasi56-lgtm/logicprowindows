#pragma once
#include <juce_audio_formats/juce_audio_formats.h>

// a writer for a stream with the given rate, channels and bits (32 = float for WAV), through JUCE 8's options API.
// like the old createWriterFor: on success the writer owns the stream (the caller releases its pointer); on failure
// the stream stays the caller's
inline juce::AudioFormatWriter* writerFor (juce::AudioFormat& format, juce::OutputStream* stream, double rate, int channels,
                                           int bits, int quality = 0)
{
    std::unique_ptr<juce::OutputStream> owned (stream);
    auto writer = format.createWriterFor (owned, juce::AudioFormatWriterOptions{}.withSampleRate (rate)
                                                                                  .withNumChannels (channels)
                                                                                  .withBitsPerSample (bits)
                                                                                  .withQualityOptionIndex (quality));
    if (writer == nullptr) { owned.release(); return nullptr; }
    return writer.release();
}
