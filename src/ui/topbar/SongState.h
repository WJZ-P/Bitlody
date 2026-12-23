#pragma once
// What the parts of the top bar show of the song and the transport, worked out once for all of them: the
// playhead once per frame, everything else once per change of the song.
#include "core/TempoMap.h"
#include "engine/Engine.h"
#include "ui/UiContext.h"

#include <cstddef>
#include <cstdint>

namespace bitlody::ui::topbar {

class SongState {
public:
    explicit SongState(UiContext& context) : ui_(context) { update(); }

    // At the beginning of every frame, and before an edit that depends on the playhead.
    void update();

    const TransportInfo& transport() const noexcept { return transport_; }
    bool isRunning() const noexcept { return transport_.playing || transport_.countIn > 0; }
    Tick playhead() const noexcept { return playhead_; }
    const TempoMap& map() const noexcept { return map_; }

    // The changes in effect at the playhead.
    const TempoPoint& tempo() const noexcept { return tempoAt(ui_.project(), playhead_); }
    const Meter& meter() const noexcept { return meterAt(ui_.project(), playhead_); }
    static const TempoPoint& tempoAt(const Project& project, Tick at) noexcept;
    static const Meter& meterAt(const Project& project, Tick at) noexcept;

    // How strongly a beat has just begun: 1 the first of a bar, 0.5 the others, 0 none since the last frame.
    float beat() const noexcept { return beat_; }

    std::size_t solos() const noexcept { return solos_; }        // tracks that are soloed or muted
    std::size_t mutes() const noexcept { return mutes_; }

private:
    UiContext& ui_;
    std::uint64_t revision_ = 0;
    TempoMap map_;
    TransportInfo transport_;
    Tick playhead_ = 0, lastBeat_ = -1;
    float beat_ = 0.0f;
    std::size_t solos_ = 0, mutes_ = 0;
};

}  // namespace bitlody::ui::topbar
