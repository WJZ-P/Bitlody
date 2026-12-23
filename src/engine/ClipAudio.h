#pragma once
// The sound of audio clips: loads recordings and makes stretched and pitch-shifted copies of them in the
// background, so that the audio thread only ever has to read. Until a copy is ready the clip plays the
// original at the right speed with the wrong pitch.
//
// Whoever builds plans calls begin(), source() for the clips it compiles, and end(). When something
// has arrived, `arrived` is called and the plan should be built again.
#include "core/Model.h"
#include "dsp/AudioData.h"
#include "engine/Background.h"
#include "engine/graph/Clips.h"
#include "engine/graph/SongTime.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace bitlody::engine {

class ClipAudio {
public:
    using Loader = std::function<AudioDataPtr(const Media&)>;       // blocking, any thread. Null when unreadable

    ClipAudio(Loader load, int threads, juce::Thread::Priority priority = juce::Thread::Priority::low);
    ~ClipAudio();

    // Called on a background thread. Set before the first use.
    std::function<void()> arrived;

    // ---- One thread
    void begin();
    ClipSource source(const Clip& clip, const Project& project, const SongTime& time);
    // Stops work on what was not asked for since begin(), and forgets old copies that nobody uses.
    void end();
    void clear();                               // another song

    // Waits until everything that was asked for is there or has failed; or until `cancelled` is set.
    void wait(const std::atomic<bool>* cancelled = nullptr);
    std::vector<MediaId> unreadable() const;    // recordings that could not be loaded

private:
    // Identifies a recording or something made of it. The file name is the one in the song, not the full
    // path: saving a song under another name moves its files, and must not interrupt the sound.
    struct Key {
        MediaId media;
        std::string file;
        double semitones = 0.0;
        double speed = 1.0;                     // seconds of the recording per second of the copy
        std::vector<double> part;               // see Job::Part; empty: the whole recording
        bool isOriginal() const noexcept { return semitones == 0.0 && speed == 1.0 && part.empty(); }
        bool operator<(const Key& other) const noexcept;
    };
    // One part of a recording, following a tempo that changes on the way.
    struct Part {
        double offsetSeconds = 0.0, bpm = 120.0;
        bool reversed = false;
        Tick length = 0;
        std::vector<TempoPoint> tempo;          // from the start of the clip
        std::vector<double> key() const;
    };
    struct Entry {
        std::atomic<bool> cancelled{false};
        // The rest is guarded by mutex_.
        AudioDataPtr audio;
        bool done = false;                      // audio is there, or loading has failed
        double finishedAt = 0.0;                // seconds
        std::uint64_t pass = 0;                 // last asked for in this pass
    };
    using EntryPtr = std::shared_ptr<Entry>;

    AudioDataPtr request(Key key, const Media& media, const Part* part);
    void make(const EntryPtr& entry, const Key& key, const Media& media, const Part& part);
    AudioDataPtr shifted(const Key& key, const Media& media, const Part& part, const std::atomic<bool>& cancelled) const;

    const Loader load_;
    mutable std::mutex mutex_;
    std::map<Key, EntryPtr> entries_;
    std::uint64_t pass_ = 0;
    Background background_;                     // the last member: its threads use the others
};

}  // namespace bitlody::engine
