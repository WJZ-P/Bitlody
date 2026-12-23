#include "api/commands/support/SongChords.h"

#include "api/commands/support/Sounds.h"

#include <algorithm>
#include <cstddef>
#include <vector>

namespace bitlody::cmd {

namespace {

bool isMuted(const Project& song, const Track& track) {
    for (const Track* t = &track; t; t = song.findTrack(t->parent))
        if (t->mute) return true;
    return false;
}

// Everything with a pitch that sounds in a range, counted from its start.
std::vector<Note> pitchedNotes(Session& session, const Project& song, const Span& range, TrackId without) {
    std::vector<Note> notes;
    for (const auto& t : song.tracks) {
        if (t->id == without || t->type != TrackType::instrument || isMuted(song, *t) || isDrumKit(session, *t)) continue;
        for (const auto& c : t->clips) {
            if (c->muted || !range.overlaps(c->start, c->end())) continue;
            visitClipNotes(*c, [&](const Note& n, Tick start, Tick length) {
                if (n.muted || start >= range.end || start + length <= range.start) return;
                Note heard = n;
                heard.start = start - range.start;
                heard.length = length;
                notes.push_back(heard);
            });
        }
    }
    std::sort(notes.begin(), notes.end(), noteOrder);
    return notes;
}

}  // namespace

music::Progression chordsOfSong(Session& session, const Project& song, const Span& range, const Meter& meter, TrackId without) {
    return music::recogniseProgression(pitchedNotes(session, song, range, without), range.length(), song.key, meter);
}

bool hasChords(const music::Progression& p) noexcept {
    return std::any_of(p.chords.begin(), p.chords.end(), [](const auto& c) { return !c.silent(); });
}

std::string chordsText(Session& session, const Project& song, const Span& bars) {
    const TempoMap tempo(song);
    const int first = tempo.barIndexAt(bars.start), last = tempo.barIndexAt(std::max(bars.start, bars.end - 1));
    const Tick origin = tempo.barStart(first);
    const auto notes = pitchedNotes(session, song, {origin, tempo.barStart(last + 1)}, {});
    std::vector<std::string> cells;
    int withNotes = 0, clear = 0;
    for (int b = first; b <= last; ++b) {
        const Tick from = tempo.barStart(b) - origin, length = tempo.barStart(b + 1) - tempo.barStart(b);
        std::vector<Note> inBar;
        for (const auto& n : notes) {
            if (n.start >= from + length) break;
            if (n.end() <= from) continue;
            inBar.push_back(n);
            inBar.back().start -= from;
        }
        std::string names;
        bool isClear = false;
        for (const auto& c : music::recogniseProgression(inBar, length, song.key, tempo.meterAt(tempo.barStart(b))).chords) {
            names += (names.empty() ? "" : " ") + (c.silent() ? std::string(inBar.empty() ? "-" : "?") : c.chord.name);
            isClear = isClear || c.chord.intervals.size() >= 3;
        }
        withNotes += inBar.empty() ? 0 : 1;
        clear += isClear ? 1 : 0;
        cells.push_back(names.empty() ? "-" : names);
    }
    if (clear == 0 || 2 * clear < withNotes) return {};

    std::size_t period = 1;
    const auto repeats = [&] {
        if (cells.size() % period != 0) return false;
        for (std::size_t i = period; i < cells.size(); ++i)
            if (cells[i] != cells[i - period]) return false;
        return true;
    };
    while (!repeats()) ++period;
    const std::size_t times = cells.size() / period;
    cells.resize(period);
    return joined(cells, " | ") + (times > 1 ? " (" + std::to_string(times) + " times)" : "");
}

}  // namespace bitlody::cmd
