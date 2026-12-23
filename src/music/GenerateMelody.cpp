// Melodies: variations, answers, fitting to chords, second voices.
#include "music/Generate.h"

#include "music/GenerateDetail.h"
#include "music/Rhythm.h"

#include <array>
#include <cstdlib>
#include <numeric>
#include <utility>

namespace bitlody::music {

using namespace detail;

namespace {

// Numbers the notes of a scale from low to high, so that intervals can be counted in scale steps.
class Ladder {
public:
    Ladder(int root, std::vector<int> steps) : root_(root), steps_(std::move(steps)) {}

    static Ladder of(const Key& key) {
        const auto* scale = findScale(key.scale);
        return scale != nullptr ? Ladder(key.root, scale->steps) : ofSeven(key);
    }
    static Ladder ofSeven(const Key& key) {
        const auto degrees = scaleDegrees(key);
        return Ladder(key.root, {degrees.begin(), degrees.end()});
    }

    // The rung of a pitch, or of the next scale note below it.
    int rung(int pitch) const noexcept {
        const int above = pitch - root_, n = static_cast<int>(steps_.size());
        const auto next = std::upper_bound(steps_.begin(), steps_.end(), static_cast<int>(floorMod(above, 12)));
        return static_cast<int>(floorDiv(above, 12)) * n + static_cast<int>(next - steps_.begin()) - 1;
    }
    int pitch(int rung) const noexcept {
        const auto n = static_cast<Tick>(steps_.size());
        return root_ + 12 * static_cast<int>(floorDiv(rung, n)) + steps_[static_cast<std::size_t>(floorMod(rung, n))];
    }
    bool contains(int p) const noexcept { return pitch(rung(p)) == p; }

private:
    int root_;
    std::vector<int> steps_;
};

struct Event {                          // notes that start together
    Tick start = 0;
    std::size_t first = 0, count = 0;
};

std::vector<Event> eventsOf(const std::vector<Note>& sorted) {
    std::vector<Event> out;
    for (std::size_t i = 0; i < sorted.size(); ++i) {
        if (out.empty() || sorted[i].start != out.back().start) out.push_back({sorted[i].start, i, 0});
        ++out.back().count;
    }
    return out;
}

bool isChordTone(const Chord& chord, int pitch) noexcept {
    const auto interval = static_cast<int>(floorMod(pitch - chord.root, 12));
    return pitch % 12 == chord.bass || std::any_of(chord.intervals.begin(), chord.intervals.end(), [&](int i) { return i % 12 == interval; });
}

// The chord a note is heard against: the one that sounds while most of its first beat does, so an anticipated note
// belongs to the chord it anticipates.
const Chord* chordUnder(const Note& n, const Progression& progression) noexcept {
    if (progression.length() <= 0) return nullptr;
    const auto* span = progression.at(floorMod(n.start + std::min(n.length, kTicksPerBeat) / 2, progression.length()));
    return span != nullptr && !span->silent() ? &span->chord : nullptr;
}

bool isProminent(const Note& n, const Meter& meter) { return n.length >= kTicksPerBeat || metricWeight(floorMod(n.start, barTicks(meter)), meter) >= 0.85; }

// The pitches of an event, moved by steps of the scale. Empty when one of them would leave the range.
std::vector<int> shifted(const std::vector<Note>& notes, const Event& e, int steps, const Ladder& ladder, const MotifOptions& options) {
    std::vector<int> pitches;
    for (std::size_t i = e.first; i < e.first + e.count; ++i) {
        const int before = notes[i].pitch;
        // A note between two rungs reaches the upper one with half a step.
        const int after = ladder.pitch(ladder.rung(before) + steps + (steps < 0 && !ladder.contains(before) ? 1 : 0));
        if (after < std::max(0, options.low) || after > std::min(127, options.high)) return {};
        pitches.push_back(after);
    }
    return pitches;
}

void setPitches(std::vector<Note>& notes, const Event& e, const std::vector<int>& pitches) {
    for (std::size_t i = 0; i < pitches.size(); ++i) notes[e.first + i].pitch = static_cast<std::uint8_t>(pitches[i]);
}

void varyPitches(std::vector<Note>& notes, const MotifOptions& options, Dice& dice) {
    const auto ladder = Ladder::of(options.key);
    const auto events = eventsOf(notes);
    const auto original = notes;
    const auto top = [](const std::vector<Note>& list, const Event& e) { return static_cast<int>(list[e.first + e.count - 1].pitch); };
    const std::size_t end = events.size() > 2 ? events.size() - 1 : events.size();
    for (std::size_t i = 1; i < end; ++i) {
        if (!dice.chance(options.amount)) continue;
        std::array<int, 4> steps{-2, -1, 1, 2};
        std::rotate(steps.begin(), steps.begin() + dice.below(4), steps.end());
        const int widest = std::max(7, std::abs(top(original, events[i]) - top(original, events[i - 1])));
        for (const int s : steps) {
            const auto pitches = shifted(notes, events[i], s, ladder, options);
            if (pitches.empty() || std::abs(pitches.back() - top(notes, events[i - 1])) > widest) continue;     // no new leaps
            setPitches(notes, events[i], pitches);
            break;
        }
    }
}

void varyRhythm(std::vector<Note>& notes, Tick length, const MotifOptions& options, Dice& dice) {
    const auto events = eventsOf(notes);
    std::vector<Tick> starts;
    for (const auto& e : events) starts.push_back(e.start);
    starts.push_back(length);
    std::vector<std::size_t> order(events.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    for (std::size_t i = order.size(); i > 1; --i) std::swap(order[i - 1], order[static_cast<std::size_t>(dice.below(static_cast<int>(i)))]);

    auto left = static_cast<int>(std::ceil(std::clamp(options.amount, 0.0, 1.0) * static_cast<double>(events.size()) - 1.0e-9));
    for (const auto i : order) {
        if (i == 0 || left <= 0) continue;                          // the first note stays
        std::array<Tick, 4> shifts{-kTicksPerBeat / 2, -kTicks16th, kTicks16th, kTicksPerBeat / 2};
        std::rotate(shifts.begin(), shifts.begin() + dice.below(4), shifts.end());
        for (const Tick shift : shifts) {
            const Tick at = starts[i] + shift;
            if (at - starts[i - 1] < kTicks16th || starts[i + 1] - at < kTicks16th) continue;
            starts[i] = at;
            --left;
            break;
        }
    }
    for (std::size_t i = 0; i < events.size(); ++i) {
        const Tick before = (i + 1 < events.size() ? events[i + 1].start : length) - events[i].start, after = starts[i + 1] - starts[i];
        for (std::size_t k = events[i].first; k < events[i].first + events[i].count; ++k) {
            notes[k].start = starts[i];
            notes[k].length = std::max<Tick>(1, notes[k].length * after / before);          // as legato or as short as it was
        }
    }
}

}  // namespace

std::vector<Note> varyMotif(const std::vector<Note>& motif, Tick length, const MotifOptions& options) {
    auto notes = motif;
    tidy(notes, length);
    Dice dice(options.seed, static_cast<std::uint32_t>(options.keep));
    if (options.keep == MotifOptions::Keep::rhythm) varyPitches(notes, options, dice);
    else varyRhythm(notes, length, options, dice);
    tidy(notes, length);
    return notes;
}

std::vector<Note> callAndResponse(const std::vector<Note>& call, Tick length, const MotifOptions& options) {
    auto out = call;
    tidy(out, length);
    if (out.empty()) return out;
    auto answer = varyMotif(out, length, options);
    const auto ladder = Ladder::of(options.key);
    const auto events = eventsOf(answer);

    // Away by one or two steps; over the second half the line bends towards the nearest root.
    static constexpr int away[] = {-1, 1, -2, 2};
    const int shift = away[figure(options.seed, std::size(away))];
    const auto& last = events.back();
    const int goal = answer[last.first + last.count - 1].pitch, from = ladder.rung(goal) + shift;
    int home = 0, nearest = 1000;
    for (int p = std::max(0, options.low); p <= std::min(127, options.high); ++p) {
        if (floorMod(p - options.key.root, 12) != 0 || std::abs(p - ladder.pitch(from)) >= nearest) continue;
        nearest = std::abs(p - ladder.pitch(from));
        home = ladder.rung(p) - from;
    }
    const std::size_t middle = events.size() / 2, span = std::max<std::size_t>(1, events.size() - 1 - std::min(middle, events.size() - 1));
    for (std::size_t i = 0; i < events.size(); ++i) {
        const int bend = i + 1 == events.size() ? home : i < middle ? 0 : static_cast<int>(std::lround(static_cast<double>(home) * static_cast<double>(i - middle) / static_cast<double>(span)));
        auto pitches = shifted(answer, events[i], shift + bend, ladder, options);
        if (pitches.empty()) pitches = shifted(answer, events[i], bend, ladder, options);
        setPitches(answer, events[i], pitches);
    }
    for (std::size_t i = last.first; i < last.first + last.count; ++i) answer[i].length = std::max(answer[i].length, std::min(kTicksPerBeat, length - answer[i].start));

    for (auto& n : answer) {
        n.id = {};
        n.start += length;
        out.push_back(n);
    }
    tidy(out, 2 * length);
    return out;
}

std::vector<Note> fitToChords(const std::vector<Note>& melody, const Progression& progression, const Key& key) {
    auto notes = melody;
    std::stable_sort(notes.begin(), notes.end(), noteOrder);
    int before = -1;
    for (auto& n : notes) {
        const auto* chord = chordUnder(n, progression);
        const bool foreign = !inScale(n.pitch, key.root, key.scale);
        if (chord != nullptr && !isChordTone(*chord, n.pitch) && (foreign || isProminent(n, progression.meter))) {
            const bool chordOnly = isProminent(n, progression.meter);
            const auto fits = [&](int p) { return p >= 0 && p <= 127 && (isChordTone(*chord, p) || (!chordOnly && inScale(p, key.root, key.scale))); };
            for (int d = 1; d < 12; ++d) {
                const int down = n.pitch - d, up = n.pitch + d;
                if (!fits(down) && !fits(up)) continue;
                const bool upwards = !fits(down) || (fits(up) && before > n.pitch);     // of two equally near ones the one towards the last note
                n.pitch = static_cast<std::uint8_t>(upwards ? up : down);
                break;
            }
        }
        before = n.pitch;
    }
    // Two notes of a chord may have met on one pitch.
    std::stable_sort(notes.begin(), notes.end(), noteOrder);
    notes.erase(std::unique(notes.begin(), notes.end(), [](const Note& a, const Note& b) { return a.start == b.start && a.pitch == b.pitch; }), notes.end());
    return notes;
}

std::vector<Note> harmonise(const std::vector<Note>& melody, int steps, const Key& key, const Progression* progression) {
    const auto ladder = Ladder::ofSeven(key);
    std::vector<Note> out;
    for (auto n : melody) {
        const int rung = ladder.rung(n.pitch);
        int pitch = ladder.pitch(rung + steps);
        if (!ladder.contains(n.pitch)) {
            // A chromatic note has two neighbours; take the one that keeps the interval closest to its usual size.
            const double usual = std::abs(steps) * 12.0 / 7.0;
            const int other = ladder.pitch(rung + 1 + steps);
            if (std::abs(std::abs(other - n.pitch) - usual) < std::abs(std::abs(pitch - n.pitch) - usual)) pitch = other;
        } else if (const auto* chord = progression != nullptr && steps % 7 != 0 ? chordUnder(n, *progression) : nullptr;
                   chord != nullptr && isProminent(n, progression->meter) && !isChordTone(*chord, pitch)) {
            const int wider = steps + (steps > 0 ? 1 : -1), closer = steps - (steps > 0 ? 1 : -1);
            if (isChordTone(*chord, ladder.pitch(rung + wider))) pitch = ladder.pitch(rung + wider);
            else if (std::abs(closer) > 1 && isChordTone(*chord, ladder.pitch(rung + closer))) pitch = ladder.pitch(rung + closer);
        }
        while (pitch < 0) pitch += 12;
        while (pitch > 127) pitch -= 12;
        n.id = {};
        n.pitch = static_cast<std::uint8_t>(pitch);
        n.velocity = static_cast<std::uint8_t>(std::max(1, n.velocity * 85 / 100));        // the melody stays in front
        out.push_back(n);
    }
    std::stable_sort(out.begin(), out.end(), noteOrder);
    out.erase(std::unique(out.begin(), out.end(), [](const Note& a, const Note& b) { return a.start == b.start && a.pitch == b.pitch; }), out.end());
    return out;
}

}  // namespace bitlody::music
