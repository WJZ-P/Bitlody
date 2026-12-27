#pragma once
// Where the recording of an audio clip sits in the song, for the audio editor.
//
// The editor shows the whole recording in the order in which the clip plays it. A "place" counts seconds of the
// recording from the side that comes first, so that time always runs from left to right, also when the clip plays
// backwards. Only the file counts the other way round then, see filePlace().
//
//     const ClipTime time(tempo, clip, media.seconds());
//     const double place = time.placeAt(transport.tick);          // what is heard now
#include "core/Model.h"
#include "core/TempoMap.h"

#include <memory>
#include <vector>

namespace bitlody::ui::audioclip {

class ClipTime {
public:
    ClipTime() = default;
    ClipTime(std::shared_ptr<const TempoMap> tempo, const Clip& clip, double seconds);      // seconds: of the whole recording

    double seconds() const noexcept { return total_; }
    double begin() const noexcept { return begin_; }                // the part that the clip plays
    double end() const noexcept { return end_; }                    // may lie behind the end of the recording: silence
    double origin() const noexcept { return origin_; }
    double passSeconds() const noexcept { return passSeconds_; }
    bool followsTempo() const noexcept { return perTick_ > 0.0; }   // the speed of the recording depends on the song

    double placeAt(double tick) const noexcept;                     // song position -> place
    double tickAt(double place) const noexcept;                     // and back
    // From the start of the file, and back again: it is its own inverse.
    double filePlace(double place) const noexcept { return reversed_ ? total_ - place : place; }

    // AudioContent::offsetSeconds for a clip that begins at another place of its recording. Limited to it.
    double offsetFor(double begin) const noexcept;

private:
    std::shared_ptr<const TempoMap> tempo_;
    double total_ = 0.0, begin_ = 0.0, end_ = 0.0;
    double origin_ = 0.0, passSeconds_ = 0.0;
    Tick period_ = 0;
    std::vector<AudioAnchor> warp_;
    double start_ = 0.0, startSeconds_ = 0.0;                       // of the clip in the song: ticks, seconds
    double perTick_ = 0.0;                                          // seconds of the recording, when it follows the tempo
    bool reversed_ = false;
};

// Amplitude after a part 0..1 of a fade, as the engine does it: equal power.
float fadeGain(double way) noexcept;

}  // namespace bitlody::ui::audioclip
