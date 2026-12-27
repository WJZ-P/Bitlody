#include "ui/audioclip/SongGrid.h"

#include <algorithm>
#include <cmath>

namespace bitlody::ui::audioclip {

namespace {
constexpr Tick kSteps[] = {kTicksPerBeat / 16, kTicksPerBeat / 8, kTicksPerBeat / 4, kTicksPerBeat / 2, kTicksPerBeat};     // 1/64 to 1/4
constexpr double kRoomy = 14.0, kReach = 8.0;                   // units between lines, and from a line to what it attracts
}  // namespace

void SongGrid::update(const EditorState& editor, double unitsPerTick) noexcept {
    unitsPerTick_ = std::max(1.0e-9, unitsPerTick);
    const auto part = [&](Tick t) { return editor.triplets ? t * 2 / 3 : t; };
    drawn_ = 0;
    for (const Tick t : kSteps)
        if (static_cast<double>(part(t)) * unitsPerTick_ >= kRoomy) {
            drawn_ = part(t);
            break;
        }
    step_ = editor.grid > 0 ? part(editor.grid) : drawn_;
    if (editor.grid > 0) drawn_ = std::max(drawn_, static_cast<double>(step_) * unitsPerTick_ >= kRoomy ? step_ : drawn_);
    bars_ = 1;
    while (bars_ < 4096 && 4.0 * static_cast<double>(kTicksPerBeat) * bars_ * unitsPerTick_ < kRoomy) bars_ *= 2;
}

Tick SongGrid::nearest(const TempoMap& tempo, Tick at) const noexcept {
    const int bar = tempo.barIndexAt(at);
    const Tick start = tempo.barStart(bar), end = tempo.barStart(bar + 1), step = step_ > 0 ? std::min(step_, end - start) : end - start;
    const Tick low = start + (at - start) / step * step, high = std::min(low + step, end);
    return at - low < high - at ? low : high;
}

std::optional<Tick> SongGrid::lineAt(const TempoMap& tempo, double tick) const noexcept {
    const auto at = static_cast<Tick>(std::llround(std::max(0.0, tick)));
    const Tick line = nearest(tempo, at);
    const Tick step = step_ > 0 ? std::min(step_, tempo.barLengthAt(at)) : tempo.barLengthAt(at);
    // Lines close to each other share the space between them, wide ones leave some of it free.
    const double reach = std::max(kReach, std::min(12.0, static_cast<double>(step) * unitsPerTick_ / 2.0));
    return std::abs(static_cast<double>(line) - tick) * unitsPerTick_ <= reach ? std::optional<Tick>(line) : std::nullopt;
}

}  // namespace bitlody::ui::audioclip
