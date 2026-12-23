#pragma once
// Lets notes be heard while they are drawn, clicked and moved, and makes sure that every one of them ends.
#include "core/Types.h"

#include <bitset>
#include <utility>
#include <vector>

namespace bitlody::ui { struct UiContext; }

namespace bitlody::ui::roll {

class Audition {
public:
    using Notes = std::vector<std::pair<int, int>>;                     // pitch, velocity

    explicit Audition(UiContext& context) : ui_(context) {}
    ~Audition() { stop(); }

    // Plays these instead of what is sounding now. seconds 0: until stop(). Notes that sound already go on when only
    // the others changed, so call it freely while something is dragged.
    void play(TrackId track, const Notes& notes, double seconds = 0.0);
    void stop();
    void tick(double dt);
    bool isOn() const noexcept { return pitches_.any(); }
    const std::bitset<128>& pitches() const noexcept { return pitches_; }

private:
    UiContext& ui_;
    TrackId track_;
    std::bitset<128> pitches_;
    double left_ = 0.0;                                                 // seconds until it ends by itself
};

}  // namespace bitlody::ui::roll
