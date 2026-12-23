#include "ui/pianoroll/Grid.h"

#include "core/Edit.h"

#include <algorithm>

namespace bitlody::ui::roll {

void Grid::update(const EditorState& editor, double unitsPerTick) noexcept {
    triplets_ = editor.triplets;
    if (editor.grid > 0) {
        straight_ = editor.grid;
        return;
    }
    const auto width = [&](Tick straight) { return static_cast<double>(triplets_ ? straight * 2 / 3 : straight) * unitsPerTick; };
    const auto finest = [&] {
        Tick best = kValues.front().ticks;
        for (const auto& v : kValues)
            if (width(v.ticks) >= kRoomy) best = v.ticks;
        return best;
    };
    const bool known = std::any_of(kValues.begin(), kValues.end(), [&](const Value& v) { return v.ticks == straight_; });
    const Tick wanted = finest();
    // Between the two limits it stays as it is: otherwise the lines would come and go with every little zoom.
    if (!known || wanted < straight_ || width(straight_) < kTight) straight_ = wanted;
}

Tick Grid::down(const TempoMap& tempo, Tick song) const noexcept {
    const Tick bar = tempo.barStart(tempo.barIndexAt(song));
    return bar + snapTickDown(song - bar, step());
}

Tick Grid::next(const TempoMap& tempo, Tick song) const noexcept {
    const int bar = tempo.barIndexAt(song);
    return std::min(down(tempo, song) + step(), tempo.barStart(bar + 1));
}

Tick Grid::nearest(const TempoMap& tempo, Tick song) const noexcept {
    const Tick before = down(tempo, song), after = next(tempo, song);
    return song - before < after - song ? before : after;
}

std::string Grid::name(bool chinese) const {
    std::string text;
    for (const auto& v : kValues)
        if (v.ticks == straight_) text = v.name;
    if (text.empty()) text = edit::beatsText(straight_) + (chinese ? " 拍" : " beats");
    if (triplets_) text += chinese ? " 三连" : " T";
    return text;
}

std::string lengthText(Tick ticks, Tick bar, bool chinese) {
    for (const auto& v : Grid::kValues) {
        if (ticks == v.ticks) return v.name;
        if (ticks * 2 == v.ticks * 3) return std::string(v.name) + ".";
        if (ticks * 3 == v.ticks * 2) return std::string(v.name) + "T";
    }
    if (bar > 0 && ticks >= bar && ticks % bar == 0) return std::to_string(ticks / bar) + (chinese ? " 小节" : ticks == bar ? " bar" : " bars");
    const double beats = ticksToBeats(ticks);
    return edit::numberText(beats, beats < 10.0 ? 2 : 1) + (chinese ? " 拍" : " beats");
}

}  // namespace bitlody::ui::roll
