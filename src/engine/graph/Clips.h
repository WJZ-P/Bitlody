#pragma once
// Audio clips: the compiled timeline of a track and the player that reads it. Playing has no state apart
// from a few frames of crossfade around jumps, so it sounds the same however playback got there.
#include "dsp/AudioData.h"
#include "engine/graph/Sinc.h"
#include "engine/graph/Transport.h"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace bitlody::engine {

// How the sound of an audio clip is read. ClipAudio (one level up) decides this and prepares stretched
// and pitch-shifted versions in the background.
struct ClipSource {
    AudioDataPtr audio;                     // null while it is being prepared, or missing
    double position = 0.0;                  // frame of `audio` heard at the clip start
    double step = 1.0;                      // frames of `audio` per song frame, negative = backwards
    bool followsTempo = false;              // tape style: advance `perTick` frames per tick instead. `step` is then
    double perTick = 0.0;                   // the highest speed reached
    bool provisional = false;               // a stand-in until the stretched version is ready
};

struct PlayClip {
    ClipSource source;
    const SincKernel* kernel = nullptr;     // null: frames are taken as they are
    std::int64_t start = 0, end = 0;        // song frames
    double startTick = 0.0, endTick = 0.0;
    float gain = 1.0f;
    std::int64_t fadeIn = 0, fadeOut = 0;   // frames
    bool softIn = false, softOut = false;   // straight and very short, only against clicks
    // Optional non-linear read head. One immutable map covers even a very long run of repeats.
    std::shared_ptr<const SongTime> timing;
    std::vector<AudioAnchor> warp;
    std::vector<const SincKernel*> warpKernels;
    Tick period = 0;
    double origin = 0.0, originSeconds = 0.0;
};

struct ClipTimeline {
    std::vector<PlayClip> clips;            // by start
    std::vector<std::int64_t> reach;        // reach[i]: latest end among clips[0..i]
    void finish(double sampleRate);         // sorts, chooses kernels and automatic fades
};

class ClipPlayer {
public:
    // Adds the clips' sound for one segment to l/r (both point at the start of the segment).
    void play(const ClipTimeline* timeline, const Block& block, const Segment& segment, float* l, float* r) noexcept;

    // The timeline changed while playing: crossfades from the old one. `position` is where playback goes on
    // in the new song time.
    void adopt(const ClipTimeline* before, const SongTime& timeBefore, std::int64_t position) noexcept;

    void forget() noexcept { running_ = false; tailAt_ = kJoin; }
    bool idle() const noexcept { return tailAt_ >= kJoin; }

    static constexpr int kJoin = 64;        // length of the crossfade at jumps

private:
    void keepTail(const ClipTimeline* timeline, const SongTime& time) noexcept;

    std::array<float, kJoin> tailL_{}, tailR_{};
    int tailAt_ = kJoin;
    std::int64_t next_ = 0;                 // song frame that would follow what was played last
    std::int64_t join_ = 0;                 // clips that began before this position fade in from there
    bool running_ = false;
};

// Is any clip heard in [song, song + frames)?
bool anyClipAt(const ClipTimeline* timeline, std::int64_t song, std::int64_t frames) noexcept;

}  // namespace bitlody::engine
