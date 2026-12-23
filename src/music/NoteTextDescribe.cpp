#include "music/NoteTextDetail.h"

#include "core/Music.h"
#include "music/Harmony.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

namespace bitlody::music {

namespace {

// The chords of all bars, "Am | F G | C | ?", or with a repeat "Am | F (4 times)". Empty when fewer than half of the bars
// that have notes have a clear chord, and for more bars than anybody would read.
std::string chordsText(const std::vector<Note>& notes, int firstBar, int lastBar, const NotePlace& place) {
    if (lastBar - firstBar >= 1000) return {};
    std::vector<std::string> bars;
    int withNotes = 0, clear = 0;
    for (int b = firstBar; b <= lastBar; ++b) {
        const Tick from = place.tempo.barStart(b) - place.origin, length = place.tempo.barStart(b + 1) - place.tempo.barStart(b);
        std::vector<Note> inBar;
        for (const auto& n : notes) {
            if (n.muted || n.end() <= from || n.start >= from + length) continue;
            inBar.push_back(n);
            inBar.back().start -= from;
        }
        std::string names;
        bool isClear = false;
        for (const auto& c : recogniseProgression(inBar, length, place.key, place.tempo.meterAt(place.tempo.barStart(b))).chords) {
            names += (names.empty() ? "" : " ") + (c.silent() && !inBar.empty() ? "?" : c.chord.name);
            isClear = isClear || c.chord.intervals.size() >= 3;
        }
        withNotes += inBar.empty() ? 0 : 1;
        clear += isClear ? 1 : 0;
        bars.push_back(names);
    }
    if (clear == 0 || 2 * clear < withNotes) return {};

    std::size_t period = 1;
    const auto repeats = [&] {
        if (bars.size() % period != 0) return false;
        for (std::size_t i = period; i < bars.size(); ++i)
            if (bars[i] != bars[i - period]) return false;
        return true;
    };
    while (!repeats()) ++period;
    std::string out;
    for (std::size_t i = 0; i < period; ++i) out += (i > 0 ? " | " : "") + bars[i];
    return period < bars.size() ? out + " (" + std::to_string(bars.size() / period) + " times)" : out;
}

}  // namespace

std::string describeClip(const Clip& clip, const NotePlace& place, int firstBar, int lastBar) {
    const auto& notes = clip.midi->notes;
    const auto& tempo = place.tempo;
    const bool loops = clip.loop && clip.loopLength > 0;
    Tick start = loops ? 0 : clip.offset, end = loops ? clip.loopLength : clip.offset + clip.length;
    const auto barStart = [&](int bar) { return tempo.barStart(bar) - place.origin; };
    if (firstBar > 0) start = std::max(start, barStart(firstBar - 1));
    if (lastBar > 0) end = std::min(end, barStart(lastBar));
    if (end <= start) return "// the clip has no bars there\n";

    const int first = tempo.barIndexAt(start + place.origin), last = tempo.barIndexAt(end - 1 + place.origin);
    std::string out = first == last ? "// bar " + std::to_string(first + 1) : "// bars " + std::to_string(first + 1) + "-" + std::to_string(last + 1);
    if (loops && clip.length > clip.loopLength) out += ", repeated up to bar " + std::to_string(tempo.barIndexAt(clip.end() - 1) + 1);
    std::string meter;
    for (int b = first; b <= last; ++b) {
        const Meter m = tempo.meterAt(tempo.barStart(b));
        const auto text = std::to_string(m.num) + "/" + std::to_string(m.den);
        if (text != meter) out += ", " + text + (b > first ? " from bar " + std::to_string(b + 1) : "");
        meter = text;
    }
    const auto* scale = findScale(place.key.scale);
    if (!place.drums) out += ", " + spellPitchClass(place.key.root, place.key) + " " + (scale != nullptr ? scale->id : place.key.scale);

    // What is counted is what will be shown: the notes that belong to these bars.
    const auto written = detail::rounded(notes, place);
    int count = 0, low = 127, high = 0, softest = 127, loudest = 0, outside = 0;
    double late = 0.0;
    for (std::size_t i = 0; i < notes.size(); ++i) {
        const auto& n = notes[i];
        if (written[i].start < barStart(first) || written[i].start >= barStart(last + 1)) continue;
        const auto seconds = [&](Tick t) { return tempo.ticksToSeconds(static_cast<double>(t + place.origin)); };
        ++count;
        low = std::min<int>(low, n.pitch);
        high = std::max<int>(high, n.pitch);
        softest = std::min<int>(softest, n.velocity);
        loudest = std::max<int>(loudest, n.velocity);
        outside += inScale(n.pitch, place.key.root, place.key.scale) ? 0 : 1;
        late = std::max(late, std::abs(seconds(n.start) - seconds(written[i].start)));
    }
    if (count == 0) return out + ", no notes\n";
    out += ", " + std::to_string(count) + (count == 1 ? " note" : " notes");
    if (!place.drums) {
        out += " " + spellPitch(low, place.key) + (high > low ? "-" + spellPitch(high, place.key) : "");
        if (outside > 0) out += " (" + std::to_string(outside) + " outside the scale)";
    }
    out += ", velocity " + std::to_string(softest) + (loudest > softest ? "-" + std::to_string(loudest) : "");
    if (const auto ms = std::lround(1000.0 * late); ms >= 2) out += ", up to " + std::to_string(ms) + " ms off the grid";
    out += "\n";
    if (const auto chords = place.drums ? std::string() : chordsText(notes, first, last, place); !chords.empty()) out += "// chords: " + chords + "\n";
    return out + printNotes(notes, start, end, place, NoteDetail::readable);
}

const char* noteTextGuide() noexcept {
    return "NOTES FORMAT. One line per voice: `voice/grid@bar: bar | bar | bar`\n"
           "- grid = length of a step: /4 /8 /16 /32, or /8t /16t for triplets. Every token is 1 step, `:n` makes it n steps. Each bar must add up to exactly one "
           "full bar (4/4 at /16 = 16 steps). @bar = song bar to start at, default the first of the clip.\n"
           "- Pitched: C4 = middle C = 60. Always write the octave and the accidental (F#4, Bb3); the key changes nothing. `-` rest, `_` hold the note before "
           "(also over a bar line), `C4+E4+G4` chord, `[a b c]:2` 3 notes in the time of 2 steps, `!` accent, `?` soft, `v87` exact velocity.\n"
           "- Drums: one character per step, spaces between beats: `x` hit, `X` accent, `g` ghost, `1`-`9` other levels, `-` nothing, `[xx]` two hits in one step. "
           "Lanes: kick snare clap rim hat ohat tom1 tom2 tom3 crash ride shaker, or a pitch (`F#2/16:`).\n"
           "- Lines named `chords` take symbols or degrees, and the app voices them: `chords/2: Am7 F/C | C G`.\n"
           "- Single notes anywhere, lengths in beats: `@9:2.5 C4:0.5` (bar 9, beat 2.5).\n"
           "- `%` = the bar before again, `%x3` = three more times. `//` starts a comment.\n"
           "Example:\n"
           "kick/16: X--- x--- X--- x-x- | %x3\n"
           "bass/8: A1! A1 A2 A1:2 G1 A1 C2 | % | F1! F1 F2 F1:2 E1 F1 A1 | G1:6 B1:2\n"
           "lead/8@3: C5:3 B4 A4:4 | [G4 A4 B4]:2 D5:6\n";
}

}  // namespace bitlody::music
