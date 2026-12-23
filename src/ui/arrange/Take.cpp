#include "ui/arrange/Take.h"

#include "ui/arrange/SongIndex.h"

#include <algorithm>

namespace bitlody::ui::arrange {

bool Take::update(UiContext& ui, const SongIndex& song) {
    const auto transport = ui.engine().transport();
    const bool on = transport.recording && transport.playing && transport.countIn == 0;
    if (!on) {
        running_ = false;
        parts_.clear();
        return false;
    }
    if (!running_) {
        running_ = true;
        start_ = now_ = transport.tick;
        parts_.clear();
        for (const auto& t : song.song().tracks)
            if (t->armed) parts_.push_back({t->id, t->type == TrackType::audio, {}});
        // Without an armed track the one with the keyboard is recorded.
        if (parts_.empty())
            if (const Track* t = song.track(ui.engine().keyboardFocus())) parts_.push_back({t->id, t->type == TrackType::audio, {}});
    }
    if (transport.tick < now_) {                    // another round of the loop
        start_ = transport.tick;
        for (Part& p : parts_) p.levels.clear();
    }
    now_ = transport.tick;
    for (Part& p : parts_) {
        if (!p.isAudio) continue;
        const auto m = ui.engine().meter(p.track);
        p.levels.push_back({now_, std::max(m.peakL, m.peakR)});
    }
    return true;
}

}  // namespace bitlody::ui::arrange
