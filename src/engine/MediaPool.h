#pragma once
// Audio files of the song: import, decoding, caching and waveform overviews.
#include "core/Document.h"
#include "dsp/AudioData.h"

#include <juce_core/juce_core.h>

#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace bitlody {

// Min/max pairs of a file at several resolutions, for drawing. Level 0 has one pair per 64 frames,
// each further level halves the resolution. Channels are merged into `channels` lanes (1 or 2).
struct WaveformPeaks {
    static constexpr int kBaseFrames = 64;
    struct Peak { std::int8_t low, high; };        // -127..127
    int channels = 1;
    std::int64_t frames = 0;
    double sampleRate = 48000.0;
    std::vector<std::vector<Peak>> levels;         // interleaved by channel
    // Peak of one lane between two source frames, choosing the best level.
    Peak read(int channel, double startFrame, double endFrame) const noexcept;
};
using WaveformPeaksPtr = std::shared_ptr<const WaveformPeaks>;

class MediaPool {
public:
    MediaPool();
    ~MediaPool();

    // Folder that holds the media of the current song. New songs use a temporary folder until they are
    // saved for the first time; setFolder(newFolder, true) moves the files.
    juce::File folder() const;
    void setFolder(const juce::File& folder, bool moveFiles);
    // A new, empty folder of the kind unsaved songs use. Once it is given to setFolder() it is deleted when the
    // song is closed. For songs whose file holds the audio itself: they work with a copy.
    Result<juce::File> newWorkingFolder();
    bool isWorkingFolder() const;           // what folder() is
    // Such folders are removed when nobody has touched them for two weeks. To be called now and then while the
    // song is open, so that another window does not take it for one that was left behind.
    void keepWorkingFolder();
    // Why the last setFolder() could not bring all files along (disk full...), empty when it did. The files
    // left behind are still found until the program ends.
    std::string folderError() const;
    // Where the folders of unsaved songs are created. The default is the temporary folder of the system,
    // which some systems empty after a few days; the engine sets a place next to the settings.
    void setUnsavedRoot(const juce::File& root);
    // When set, setFolder(newFolder, true) copies only these files out of the folder of a saved song: other
    // songs may keep theirs in the same place. The engine sets it to what the song and its history use.
    std::function<std::vector<std::string>()> filesInUse;
    // Test before sweeping an old working folder. Recovery snapshots may still share its audio.
    std::function<bool(const juce::File&)> neededForRecovery;

    // Copies a file (wav, aiff, flac, ogg, mp3, and what the OS can decode) into the media folder and
    // returns its description without an id; the caller adds it to Project::media. Any thread.
    Result<Media> import(const juce::File& file, const Media* missing = nullptr);
    // Writes audio as 32-bit float WAV into the media folder (recordings, renders, generated samples).
    Result<Media> store(const AudioData& audio, const std::string& name);
    juce::File fileOf(const Media& media) const;
    // For files that are written over some time, such as recordings: a new file in the media folder, and its
    // description when it is complete. The folder may change in between.
    juce::File beginFile(const std::string& name);
    Result<Media> endFile(const juce::File& file, WaveformPeaksPtr peaks);

    // Decoded audio, cached while somebody holds it plus a small most-recently-used list. Blocking; not
    // for the audio thread. Null when the file is missing or unreadable.
    AudioDataPtr load(const Media& media);
    AudioDataPtr loadFile(const juce::File& file);
    // Decodes in the background; `done` runs on the message thread.
    void loadAsync(const Media& media, std::function<void(AudioDataPtr)> done);

    // Null until ready; the first call starts the computation in the background and `peaksReady` fires
    // on the message thread when it is there.
    WaveformPeaksPtr peaks(const Media& media);
    WaveformPeaksPtr peaksForFile(const juce::File& file);
    Signal<> peaksReady;

    // File name filter for open dialogs and the browser, e.g. "*.wav;*.aiff;*.flac;*.ogg;*.mp3".
    static juce::String supportedPatterns();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Encodes audio. format: "wav16" "wav24" "wav32" "flac" "ogg".
Result<void> writeAudioFile(const AudioData& audio, const juce::File& file, const std::string& format);

}  // namespace bitlody
