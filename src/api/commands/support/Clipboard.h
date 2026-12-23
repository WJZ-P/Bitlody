#pragma once
// What was copied last: clips or notes. It belongs to the session and not to the song, so that things can go
// from one song into the next. Not the clipboard of the system, which holds text.
#include "core/Model.h"

#include <juce_core/juce_core.h>

#include <vector>

namespace bitlody::cmd {

struct Clipboard {
    struct CopiedClip {
        Clip clip;                      // at its place in the song it comes from
        TrackId track;                  // where it was; empty once another song is open, as is the media id
        int row = 0;                    // tracks below the topmost copied one
        juce::File file;                // of audio clips
        double seconds = 0.0;           // of audio that runs at its own speed
    };
    std::vector<CopiedClip> clips;
    std::vector<Note> notes;            // their starts are positions in the song
    Tick start = 0;                     // the part of the song it comes from begins here
    Tick clipStart = 0;                 // notes: the clip they come from begins here

    bool empty() const noexcept { return clips.empty() && notes.empty(); }
    // Ids mean something else in another song.
    void leaveSong() {
        for (auto& c : clips) {
            c.track = {};
            c.clip.audio.media = {};
        }
    }
};

}  // namespace bitlody::cmd
