#pragma once
// The picture of a recording while it is made. Audio becomes a clip only when the recording ends, so until then
// the level of the input draws a waveform that grows with the playhead.
#include "core/Model.h"
#include "ui/UiContext.h"

#include <vector>

namespace bitlody::ui::arrange {

class SongIndex;

class Take {
public:
    struct Level { double tick; float level; };
    struct Part {
        TrackId track;
        bool isAudio = false;
        std::vector<Level> levels;
    };

    // Once per frame. Returns whether something is being recorded.
    bool update(UiContext& ui, const SongIndex& song);
    bool isRunning() const noexcept { return running_; }
    double start() const noexcept { return start_; }
    double now() const noexcept { return now_; }
    const std::vector<Part>& parts() const noexcept { return parts_; }

private:
    bool running_ = false;
    double start_ = 0.0, now_ = 0.0;
    std::vector<Part> parts_;
};

}  // namespace bitlody::ui::arrange
