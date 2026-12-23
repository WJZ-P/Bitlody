#pragma once
// Where the content of a clip sits in the song.
//
// A looped clip plays its content several times. Each time is a "pass"; the beginning of the first one, pass 0,
// may be cut off by the start of the clip. The piano roll shows all of them, and a note can be taken hold of in
// any: a pass only tells where in the song the hand is.
#include "core/Model.h"

#include <algorithm>

namespace bitlody::ui::roll {

struct ClipFrame {
    Tick start = 0, end = 0;            // of the clip in the song
    Tick origin = 0;                    // song position of content 0 in pass 0
    Tick span = kTicksPerBeat;          // length of a pass; without a loop up to the end of the clip
    bool loops = false;

    ClipFrame() = default;
    explicit ClipFrame(const Clip& c) noexcept : start(c.start), end(c.end()), loops(c.loop && c.loopLength > 0) {
        span = std::max<Tick>(1, loops ? c.loopLength : c.offset + c.length);
        origin = c.start - (loops ? floorMod(c.offset, span) : c.offset);
    }

    int passes() const noexcept { return loops ? static_cast<int>(std::max<Tick>(1, (end - origin + span - 1) / span)) : 1; }
    Tick base(int pass) const noexcept { return origin + span * pass; }
    int passAt(Tick song) const noexcept { return loops ? static_cast<int>(std::clamp<Tick>(floorDiv(song - origin, span), 0, passes() - 1)) : 0; }
    // Content position of a place in the song. In a loop every place belongs to some pass.
    Tick toContent(Tick song) const noexcept { return loops ? floorMod(song - origin, span) : song - origin; }
    Tick toSong(Tick content, int pass) const noexcept { return base(pass) + content; }
    bool heardAt(Tick song) const noexcept { return song >= start && song < end; }
    // The part of the content that sounds.
    Tick firstContent() const noexcept { return loops ? 0 : start - origin; }
    Tick lastContent() const noexcept { return loops ? span : end - origin; }
};

}  // namespace bitlody::ui::roll
