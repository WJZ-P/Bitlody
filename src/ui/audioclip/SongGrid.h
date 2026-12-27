#pragma once
// The lines of the song in the audio editor: where they are drawn, and where things snap to. With "follows the zoom"
// (EditorState::grid = 0) both are the finest step that can be told apart on the screen.
//
// Unlike in the arrangement a line only attracts what comes close to it: recordings are cut between the lines, too.
#include "api/EditorState.h"
#include "core/TempoMap.h"

namespace bitlody::ui::audioclip {

class SongGrid {
public:
    // unitsPerTick: at the zoom the view is at or going to.
    void update(const EditorState& editor, double unitsPerTick) noexcept;
    Tick step() const noexcept { return step_; }                // 0: whole bars
    Tick nearest(const TempoMap& tempo, Tick tick) const noexcept;

    // The nearest line, if it is close enough.
    std::optional<Tick> lineAt(const TempoMap& tempo, double tick) const noexcept;

    enum class Line { bar, beat, step };
    // Calls fn(Tick, Line) for the lines between two song positions.
    template <class Fn>
    void visitLines(const TempoMap& tempo, double from, double to, Fn&& fn) const {
        const auto first = static_cast<Tick>(from < 0.0 ? 0.0 : from), last = static_cast<Tick>(to);
        int bar = tempo.barIndexAt(first);
        for (bar -= bar % bars_; tempo.barStart(bar) <= last; bar += bars_) {
            const Tick start = tempo.barStart(bar);
            fn(start, Line::bar);
            if (bars_ > 1 || drawn_ <= 0) continue;
            const Tick length = tempo.barStart(bar + 1) - start, beat = kTicksPerBeat * 4 / std::max(1, tempo.meterAt(start).den);
            for (Tick t = drawn_; t < length; t += drawn_) fn(start + t, t % beat == 0 ? Line::beat : Line::step);
        }
    }

private:
    Tick step_ = kTicks16th, drawn_ = 0;                        // drawn_ 0: only bars
    int bars_ = 1;                                              // from one bar line to the next that is drawn
    double unitsPerTick_ = 1.0;
};

}  // namespace bitlody::ui::audioclip
