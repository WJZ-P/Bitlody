#pragma once
// Knows how each kind of row is played: a file as it is or in the tempo of the song, a sound with a phrase that suits
// it, a clip with the sound of its track. The Audition does the playing.
#include "ui/browser/Audition.h"
#include "ui/browser/Shelves.h"

namespace bitlody::ui::browser {

class Listener {
public:
    Listener(UiContext& context, Shelves& shelves, Audition& audition) : ui_(context), shelves_(shelves), audition_(audition) {}

    void toggle(const Entry& entry);        // plays it, or stops when it is what plays now
    bool inTempo = false;                   // loops follow the song

private:
    void playFile(const std::string& key, const Entry& entry);
    void playClip(const std::string& key, const Entry& entry);
    void playSound(const std::string& key, const Entry& entry);
    Tick here() const;

    UiContext& ui_;
    Shelves& shelves_;
    Audition& audition_;
};

}  // namespace bitlody::ui::browser
