#pragma once
// The song position while audio runs. advance() cuts a block of audio at loop ends and grid lines and
// says what is heard in each piece; everything that plays reads its position from there.
#include "engine/graph/Mixing.h"
#include "engine/graph/SongTime.h"

#include <algorithm>
#include <array>
#include <cstdint>

namespace bitlody::engine {

// At most kGrid frames without a jump: the unit in which devices and automation run.
struct Slice {
    int offset = 0, frames = 0;             // in the block
    std::int64_t song = 0;                  // song position of the first frame
    double tick = 0.0, endTick = 0.0;       // the same in ticks, and the position behind the last frame
    double bpm = 120.0;
    bool grid = true;                       // automation is evaluated at the start of this slice...
    int toGrid = kGrid;                     // ...and reaches its next value this many frames later
};

// A part of the block in which the song runs on without a jump, or stands still.
struct Segment {
    int offset = 0, frames = 0;             // in the block
    bool playing = false;
    bool jump = false;                      // does not continue what was heard before: start, seek or loop
    std::int64_t song = 0;                  // position of the first frame
    std::int64_t origin = 0;                // where this pass began
    std::int64_t loop = 0;                  // loop length when this pass came from the loop end, otherwise 0
    std::uint32_t pass = 0;                 // loop jumps since playback started
    int firstSlice = 0, sliceCount = 0;

    // Song position of the sound that arrives with `latency` frames of delay while `position` is played.
    std::int64_t arriving(std::int64_t position, int latency) const noexcept {
        if (!playing) return position;
        const std::int64_t p = position - latency;
        if (p >= origin) return p;
        return loop > 0 ? origin + loop - 1 - (origin - 1 - p) % loop : origin;
    }
};

struct Block {
    static constexpr int kMaxSegments = 12, kMaxSlices = 40;
    int frames = 0;
    double sampleRate = 48000.0;
    bool offline = false;
    const SongTime* time = nullptr;
    int segmentCount = 0, sliceCount = 0;
    std::array<Segment, kMaxSegments> segments;
    std::array<Slice, kMaxSlices> slices;
};

struct LoopFrames {
    bool enabled = false;
    std::int64_t start = 0, end = 0;        // at least kGrid frames when enabled
};

class Transport {
public:
    // Follows a changed tempo, sample rate or loop. Keeps the musical position. The old SongTime must
    // still exist during the call.
    void adopt(const SongTime& time, const LoopFrames& loop) noexcept;

    void locate(double tick) noexcept;
    void play() noexcept;
    void stop() noexcept;                   // stays where it is
    bool playing() const noexcept { return playing_; }
    double tick() const noexcept { return playing_ ? time_->tickAt(song_) : tick_; }
    std::int64_t song() const noexcept { return song_; }

    // Describes the next piece of audio, at most min(frames, kMaxBlock), and moves on. Returns its length,
    // which may be shorter than asked for.
    int advance(int frames, Block& block) noexcept;

    // Song position of the sound that leaves the graph after `latency` frames of delay right now, in ticks.
    double tickArriving(int latency) const noexcept;
    // Frames until the first sound since the start arrives.
    int untilArrival(int latency) const noexcept { return playing_ && cameFromLoop_ == 0 ? static_cast<int>(std::max<std::int64_t>(0, origin_ + latency - song_)) : 0; }

private:
    const SongTime* time_ = nullptr;
    LoopFrames loop_;
    double tick_ = 0.0;                     // exact position while stopped
    std::int64_t song_ = 0, origin_ = 0, cameFromLoop_ = 0;
    std::uint32_t pass_ = 0;
    bool playing_ = false, jump_ = false, resync_ = false;
};

}  // namespace bitlody::engine
