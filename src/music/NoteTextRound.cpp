#include "music/NoteTextDetail.h"

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <map>
#include <numeric>
#include <set>
#include <utility>

namespace bitlody::music::detail {

namespace {

constexpr Tick kLoose = kTicksPerBeat / 20;                         // for what is on no grid

// The grid a position in a bar belongs to. What is on a grid exactly stays there. Of the others, sixteenths come first;
// triplets and finer steps have to be clearly closer.
Tick gridNear(Tick inBar) noexcept {
    for (const Tick grid : {240, 320, 160, 120, 80, 60})
        if (inBar % grid == 0) return grid;
    const auto off = [&](Tick grid) { return std::abs(snapTick(inBar, grid) - inBar); };
    if (off(240) <= 45 && off(240) <= off(320) + 15) return 240;
    if (off(320) <= 30) return 320;
    if (off(160) <= 20) return 160;
    if (off(120) <= 25) return 120;
    return off(80) <= 12 ? 80 : kLoose;
}

// Notes struck together, as closely as hands and strumming do it: at most 30 ticks from one to the next (15 ms at 120
// bpm), 100 in all, and sounding together.
std::vector<std::vector<std::size_t>> chordsOf(const std::vector<Note>& notes) {
    std::vector<std::size_t> order(notes.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return notes[a].start < notes[b].start; });
    std::vector<std::vector<std::size_t>> out;
    for (const auto i : order) {
        const auto& n = notes[i];
        const auto joins = [&](const std::vector<std::size_t>& chord) {
            const auto &first = notes[chord.front()], &last = notes[chord.back()];
            return n.start - last.start <= 30 && n.start - first.start <= 100 && 2 * (last.end() - n.start) >= std::min(last.length, n.length) &&
                   std::none_of(chord.begin(), chord.end(), [&](std::size_t k) { return notes[k].pitch == n.pitch; });
        };
        if (!out.empty() && joins(out.back())) out.back().push_back(i);
        else out.push_back({i});
    }
    return out;
}

}  // namespace

std::vector<Note> rounded(const std::vector<Note>& notes, const NotePlace& place) {
    const auto barAt = [&](Tick tick) { return place.tempo.barStart(place.tempo.barIndexAt(tick + place.origin)) - place.origin; };
    auto out = notes;
    std::vector<Tick> grids(notes.size(), kLoose);
    const auto chords = chordsOf(notes);

    std::set<Tick> tripletBeats;
    std::map<std::pair<Tick, int>, std::size_t> taken;
    for (const auto& chord : chords) {
        const Tick first = notes[chord.front()].start, bar = barAt(first), grid = gridNear(first - bar);
        const Tick start = std::max<Tick>(0, bar + snapTick(first - bar, grid));
        if (grid == 320 || grid == 160 || grid == 80) tripletBeats.insert(bar + snapTickDown(start - bar, kTicksPerBeat));
        for (const auto i : chord) {
            out[i].start = start;
            grids[i] = grid;
            const auto [owner, fresh] = taken.insert({{start, notes[i].pitch}, i});
            if (fresh) continue;
            // Two hits on the same key would fall together: the one that is further away stays about where it is.
            const auto distance = [&](std::size_t k) { return std::abs(notes[k].start - start); };
            const std::size_t other = distance(i) < distance(owner->second) ? std::exchange(owner->second, i) : i;
            const Tick own = notes[other].start, ownBar = barAt(own), about = std::max<Tick>(0, ownBar + snapTick(own - ownBar, kLoose));
            out[other].start = taken.insert({{about, notes[other].pitch}, other}).second ? about : own;
            grids[other] = kLoose;
        }
    }

    std::vector<Tick> starts;
    for (const auto& n : out) starts.push_back(n.start);
    std::sort(starts.begin(), starts.end());
    const auto roundedEnd = [&](Tick start, Tick grid, Tick end, Tick length) {
        const auto next = std::upper_bound(starts.begin(), starts.end(), start);
        if (next != starts.end() && std::abs(*next - end) <= 60) return *next;
        if (grid == kLoose) return start + snapTick(length, kLoose);
        const Tick bar = barAt(end), inBar = end - bar, beat = snapTick(inBar, kTicksPerBeat);
        if (std::abs(beat - inBar) <= std::min<Tick>(160, length / 6)) return bar + beat;       // long notes usually mean the next beat
        return bar + snapTick(inBar, grid == 240 && tripletBeats.count(start) > 0 ? 320 : grid);
    };
    for (const auto& chord : chords) {
        // The notes of a chord that end a little earlier than its longest one are meant to be as long.
        const auto& longest = notes[*std::max_element(chord.begin(), chord.end(), [&](std::size_t a, std::size_t b) { return notes[a].end() < notes[b].end(); })];
        for (const auto i : chord) {
            const bool asLong = longest.end() - notes[i].end() <= std::max<Tick>(90, longest.length / 5);
            const Tick end = roundedEnd(out[i].start, grids[i], asLong ? longest.end() : notes[i].end(), asLong ? longest.length : notes[i].length);
            out[i].length = std::max(grids[i], end - out[i].start);
        }
    }
    return out;
}

}  // namespace bitlody::music::detail
