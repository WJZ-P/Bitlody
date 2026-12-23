#include "ui/topbar/SongState.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace bitlody::ui::topbar {

namespace {

template <class Point>
const Point& inEffect(const std::vector<Point>& points, Tick at) noexcept {
    // The first one is always at 0, see Project.
    const auto next = std::upper_bound(points.begin(), points.end(), at, [](Tick t, const Point& p) { return t < p.pos; });
    return next == points.begin() ? points.front() : *(next - 1);
}

}  // namespace

const TempoPoint& SongState::tempoAt(const Project& project, Tick at) noexcept { return inEffect(project.tempo, at); }
const Meter& SongState::meterAt(const Project& project, Tick at) noexcept { return inEffect(project.meters, at); }

void SongState::update() {
    if (const auto revision = ui_.doc().revision(); revision != revision_) {
        revision_ = revision;
        const Project& p = ui_.project();
        map_ = TempoMap(p);
        solos_ = static_cast<std::size_t>(std::count_if(p.tracks.begin(), p.tracks.end(), [](const auto& t) { return t->solo; }));
        mutes_ = static_cast<std::size_t>(std::count_if(p.tracks.begin(), p.tracks.end(), [](const auto& t) { return t->mute; }));
    }
    transport_ = ui_.engine().transport();
    playhead_ = std::max<Tick>(0, static_cast<Tick>(std::floor(std::isfinite(transport_.tick) ? transport_.tick : 0.0)));

    beat_ = 0.0f;
    if (!transport_.playing) {
        lastBeat_ = -1;
        return;
    }
    const Meter meter = map_.meterAt(playhead_);
    const Tick bar = map_.barStart(map_.barIndexAt(playhead_)), length = kTicksPerBeat * 4 / meter.den, start = bar + (playhead_ - bar) / length * length;
    if (start == std::exchange(lastBeat_, start)) return;
    // Beats that began a while ago are no news: playback started or jumped into the middle of one.
    if (playhead_ - start < kTicksPerBeat / 5) beat_ = start == bar ? 1.0f : 0.5f;
}

}  // namespace bitlody::ui::topbar
