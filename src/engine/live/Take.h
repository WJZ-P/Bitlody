#pragma once
// One recording while it is being made. The audio thread hands in what arrives from keyboards and audio
// inputs, together with the place in the song that the player was hearing at that moment. A thread of its
// own writes the audio to disk. The Recorder owns the take and turns it into notes and clips.
#include "devices/Device.h"
#include "dsp/Realtime.h"
#include "engine/MediaPool.h"
#include "engine/graph/Graph.h"

#include <juce_core/juce_core.h>

#include <cstdint>
#include <memory>
#include <vector>

namespace bitlody::engine {

class Take {
public:
    struct Track {
        TrackId id;
        int input = -1;                 // audio: the first input channel; -1: notes and controllers are recorded
        bool stereo = false;
        juce::File file;                // audio only, see MediaPool::beginFile()
    };
    // A moment of the song as the player heard it.
    struct Moment {
        double tick = 0.0;              // before the start of the recording when somebody plays early
        std::uint32_t pass = 0;         // of the loop
        double loopStart = 0.0, loopEnd = 0.0;      // the last jump of the loop; both 0 when there was none
    };
    struct Message {
        std::uint32_t track = 0;
        Event event;
        Moment at;
    };
    // A stretch of the audio files in which the song ran on without a jump.
    struct Pass {
        std::int64_t offset = 0;        // frames from the start of the file
        double tick = 0.0;              // song position of the sound at `offset`
    };

    Take(std::vector<Track> tracks, double sampleRate);
    ~Take();

    // ---- Audio thread
    // By how many frames the song position that is computed at the moment is ahead of the one that the player
    // heard when the notes and the audio of this block were made.
    struct Delays { int notes = 0, audio = 0; };
    // Once for every block. untilStart: frames from the start of the block until the song begins to play,
    // while it is being counted in.
    void capture(const Plan& plan, const Block& block, const Graph::Io& io, const Delays& delays, int untilStart) noexcept;

    // ---- Message thread
    const std::vector<Track>& tracks() const noexcept { return tracks_; }
    double sampleRate() const noexcept { return sampleRate_; }
    bool next(Message& out) noexcept { return messages_.pop(out); }

    // The rest only when the audio thread does not use the take any more.
    Moment end() const noexcept { return end_; }
    struct Recording {
        std::int64_t frames = 0;
        WaveformPeaksPtr peaks;
        bool complete = true;           // false: the disk was full or too slow, the rest is missing
    };
    std::vector<Recording> close();     // completes the files. One entry per track, empty for those with notes
    const std::vector<Pass>& passes() const noexcept { return passes_; }        // after close()

private:
    struct Lane;                        // the audio of one track on its way to the disk
    class Disk;
    Moment heard(const Block& block, int frame, int delay, int untilStart) const noexcept;
    void collectNotes(const Plan& plan, const Block& block, const Graph::Io& io, int delay, int untilStart) noexcept;

    const std::vector<Track> tracks_;
    const double sampleRate_;
    std::vector<std::unique_ptr<Lane>> lanes_;      // one per track, null for those with notes
    SpscQueue<Message, 8192> messages_;
    SpscQueue<Pass, 1024> marks_;
    std::vector<Pass> passes_;                      // filled by the disk thread
    // Audio thread
    std::int64_t captured_ = 0;
    bool running_ = false;                          // the song has begun
    double loopStart_ = 0.0, loopEnd_ = 0.0;
    Moment end_;
    std::unique_ptr<Disk> disk_;                    // null when only notes are recorded. The last member: it uses the others
};

}  // namespace bitlody::engine
