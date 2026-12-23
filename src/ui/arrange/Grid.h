#pragma once
// Where things snap to, and which lines are drawn. With an adaptive grid (EditorState::grid = 0) both are the
// same: what one sees is what one gets. Steps are counted from the start of each bar, so that 7/8 works.
#include "api/EditorState.h"
#include "core/TempoMap.h"

#include <algorithm>
#include <string>

namespace bitlody::ui::arrange {

class Grid {
public:
    enum class Round { nearest, down, up };
    enum class Line { bar, beat, step };

    void update(const EditorState& editor, double unitsPerTick) noexcept;     // chooses the step for this zoom

    bool isAdaptive() const noexcept { return adaptive_; }
    // Ticks from one snapping point to the next around a position.
    Tick stepAt(const TempoMap& tempo, Tick at) const noexcept;
    Tick snap(const TempoMap& tempo, Tick t, Round round = Round::nearest) const noexcept;
    std::string name(bool chinese) const;                                     // "1/16", "1/8T", "2 bars"
    static std::string nameOf(Tick step, bool triplets);                      // of a fixed grid

    // Calls fn(Tick position, Line kind) for the lines between two positions, bar lines first.
    template <class Fn>
    void visitLines(const TempoMap& tempo, Tick from, Tick to, Fn&& fn) const {
        const int first = std::max(0, tempo.barIndexAt(std::max<Tick>(0, from))), every = std::max(1, barsBetweenLines_);
        for (int bar = first - first % every; tempo.barStart(bar) <= to; bar += every) fn(tempo.barStart(bar), Line::bar);
        if (every > 1) return;
        for (int bar = first; tempo.barStart(bar) <= to; ++bar) {
            const Tick start = tempo.barStart(bar), length = tempo.barStart(bar + 1) - start, beat = kTicksPerBeat * 4 / tempo.meterAt(start).den;
            if (showsBeats_)
                for (Tick t = beat; t < length; t += beat) fn(start + t, Line::beat);
            if (const Tick step = lineStep_; step > 0)
                for (Tick t = step; t < length; t += step)
                    if (!showsBeats_ || t % beat != 0) fn(start + t, Line::step);
        }
    }

private:
    bool adaptive_ = true, triplets_ = false;
    int level_ = -1;                        // of an adaptive grid: which of the steps. Remembered, so that zooming a little does not flip it to and fro
    Tick step_ = kTicks16th;                // 0: whole bars
    int bars_ = 1;                          // with step_ 0: so many of them
    int barsBetweenLines_ = 1;
    bool showsBeats_ = true;
    Tick lineStep_ = 0;                     // lines between the beats, 0: none
};

}  // namespace bitlody::ui::arrange
