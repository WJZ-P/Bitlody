#pragma once
// Reading audio files. Writing is declared in MediaPool.h (writeAudioFile). For any thread except the audio
// thread; every call opens the file anew.
#include "dsp/AudioData.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>

#include <functional>
#include <memory>

namespace bitlody::engine {

// Opens a file by its extension or, failing that, by its content. Null when it holds no audio.
std::unique_ptr<juce::AudioFormatReader> openAudioFile(const juce::File& file);

// Reads a file from the start in pieces: fn(left, right, frames), where right is the same as left for mono
// files. Of files with more channels the first two are used. Stops when fn returns false.
using AudioSink = std::function<bool(const float* left, const float* right, int frames)>;
void readAudio(juce::AudioFormatReader& reader, const AudioSink& fn);

// Everything at once, with one or two channels. Null when it does not fit into memory.
std::shared_ptr<AudioData> decodeAudio(juce::AudioFormatReader& reader);

// Longer recordings are not kept in memory: three hours of stereo at 48 kHz.
inline constexpr std::int64_t kMostSamples = std::int64_t{3} * 3600 * 48000 * 2;    // frames * channels
inline std::int64_t samplesIn(const juce::AudioFormatReader& reader) noexcept { return reader.lengthInSamples * (reader.numChannels > 1 ? 2 : 1); }

// Tempo of a loop, 0 = unknown: from the data that loop libraries write into their files, or from a name
// such as "Break 174 bpm.wav". `measured`: also listen to it. Only for loops, which last a whole number of
// bars: a wrong tempo does more harm than none, because clips with a tempo follow the song.
double loopTempo(juce::AudioFormatReader& reader, const juce::String& name, const AudioData* measured);

}  // namespace bitlody::engine
