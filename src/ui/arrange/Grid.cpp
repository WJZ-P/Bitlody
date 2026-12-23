#include "ui/arrange/Grid.h"

#include <array>
#include <iterator>

namespace bitlody::ui::arrange {

namespace {

// Notes from 1/64 to 1/2, then bars.
constexpr Tick kSteps[] = {kTicksPerBeat / 16, kTicksPerBeat / 8, kTicksPerBeat / 4, kTicksPerBeat / 2, kTicksPerBeat, kTicksPerBeat * 2};
constexpr int kStepCount = static_cast<int>(std::size(kSteps)), kBarLevels = 8;     // up to 128 bars
constexpr double kBar = 4.0 * static_cast<double>(kTicksPerBeat);
constexpr double kFine = 16.0, kCoarse = 12.0;              // units: a step may become finer from here on, and coarser below
constexpr double kLeastDistance = 6.0;                      // of drawn lines

double ticksOf(int level, bool triplets) noexcept {
    if (level >= kStepCount) return kBar * static_cast<double>(1 << (level - kStepCount));
    return static_cast<double>(kSteps[level]) * (triplets ? 2.0 / 3.0 : 1.0);
}

}  // namespace

void Grid::update(const EditorState& editor, double unitsPerTick) noexcept {
    adaptive_ = editor.grid <= 0;
    triplets_ = editor.triplets;
    if (adaptive_) {
        const int last = kStepCount + kBarLevels - 1;
        if (level_ < 0) level_ = last;
        while (level_ > 0 && ticksOf(level_ - 1, triplets_) * unitsPerTick >= kFine) --level_;
        while (level_ < last && ticksOf(level_, triplets_) * unitsPerTick < kCoarse) ++level_;
        step_ = level_ < kStepCount ? static_cast<Tick>(ticksOf(level_, triplets_)) : 0;
        bars_ = level_ < kStepCount ? 1 : 1 << (level_ - kStepCount);
        barsBetweenLines_ = bars_;
    } else {
        level_ = -1;
        step_ = triplets_ ? editor.grid * 2 / 3 : editor.grid;
        bars_ = 1;
        barsBetweenLines_ = 1;
        while (barsBetweenLines_ < 1 << (kBarLevels - 1) && kBar * barsBetweenLines_ * unitsPerTick < kLeastDistance) barsBetweenLines_ *= 2;
    }
    const double beat = static_cast<double>(kTicksPerBeat) * unitsPerTick;
    showsBeats_ = beat >= kLeastDistance && (!adaptive_ || (step_ > 0 && step_ <= kTicksPerBeat));
    lineStep_ = step_ > 0 && static_cast<double>(step_) * unitsPerTick >= kLeastDistance ? step_ : 0;
}

Tick Grid::stepAt(const TempoMap& tempo, Tick at) const noexcept {
    const Tick bar = tempo.barLengthAt(std::max<Tick>(0, at));
    return step_ > 0 ? std::min(step_, bar) : bar * bars_;
}

Tick Grid::snap(const TempoMap& tempo, Tick t, Round round) const noexcept {
    t = std::max<Tick>(0, t);
    int bar = tempo.barIndexAt(t);
    Tick low, high;
    if (step_ > 0) {
        const Tick start = tempo.barStart(bar), end = tempo.barStart(bar + 1), step = std::min(step_, end - start);
        low = start + (t - start) / step * step;
        high = std::min(low + step, end);
    } else {
        bar -= bar % bars_;
        low = tempo.barStart(bar);
        high = tempo.barStart(bar + bars_);
    }
    if (round == Round::down || t == low) return low;
    if (round == Round::up) return high;
    return t - low < high - t ? low : high;
}

std::string Grid::nameOf(Tick step, bool triplets) {
    if (step <= 0) return {};
    return "1/" + std::to_string(kTicksPerBeat * 4 / step) + (triplets ? "T" : "");
}

std::string Grid::name(bool chinese) const {
    if (step_ > 0) return nameOf(triplets_ ? step_ * 3 / 2 : step_, triplets_);
    if (chinese) return std::to_string(bars_) + " 小节";
    return std::to_string(bars_) + (bars_ == 1 ? " bar" : " bars");
}

}  // namespace bitlody::ui::arrange
