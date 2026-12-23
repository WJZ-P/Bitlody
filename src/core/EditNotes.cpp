// Editing operations on the notes of a MIDI clip. All of them expect and leave the notes in noteOrder.
#include "core/Edit.h"
#include "core/Music.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <limits>
#include <numeric>
#include <unordered_set>
#include <utility>

namespace bitlody::edit {

namespace {

using Indices = std::vector<std::size_t>;

void sortNotes(MidiContent& m) {
    if (!std::is_sorted(m.notes.begin(), m.notes.end(), noteOrder)) std::stable_sort(m.notes.begin(), m.notes.end(), noteOrder);
}

std::uint8_t toVelocity(double v) noexcept { return static_cast<std::uint8_t>(std::lround(std::clamp(v, 1.0, 127.0))); }

Error notANumber(const char* what) { return makeError("invalid_params", std::string(what) + " must be a number."); }

// Indices of the chosen notes, ascending and therefore in the order of their starts.
Result<Indices> pick(MidiContent& m, const NoteIds& which) {
    sortNotes(m);
    Indices out;
    if (which.empty()) {
        out.resize(m.notes.size());
        std::iota(out.begin(), out.end(), std::size_t{0});
        return out;
    }
    std::unordered_set<NoteId> wanted(which.begin(), which.end());
    for (std::size_t i = 0; i < m.notes.size(); ++i)
        if (wanted.erase(m.notes[i].id) != 0) out.push_back(i);
    if (!wanted.empty()) {
        const NoteId id = *std::min_element(wanted.begin(), wanted.end());
        return makeError("not_found", id ? "There is no note " + id.str() + " in this clip." : std::string("An empty note id was given."), "Read the notes of the clip again; replaced and new notes have new ids.");
    }
    return out;
}

// Applies fn(Note&) to the chosen notes.
template <class Fn>
Result<void> change(MidiContent& m, const NoteIds& which, Fn&& fn) {
    const auto picked = pick(m, which);
    if (!picked) return picked.error();
    for (const std::size_t i : *picked) fn(m.notes[i]);
    sortNotes(m);
    return {};
}

void eraseMarked(MidiContent& m, const std::vector<bool>& marked) {
    std::size_t kept = 0;
    for (std::size_t i = 0; i < m.notes.size(); ++i)
        if (!marked[i]) m.notes[kept++] = m.notes[i];
    m.notes.resize(kept);
}

// Groups notes that start together, give or take a little: a strummed or hand-played chord.
std::vector<Indices> chordsOf(const MidiContent& m, const Indices& picked) {
    constexpr Tick spread = kTicksPerBeat / 16;     // a 1/64
    std::vector<Indices> chords;
    for (const std::size_t i : picked) {
        if (chords.empty() || m.notes[i].start - m.notes[chords.back().back()].start >= spread) chords.emplace_back();
        chords.back().push_back(i);
    }
    return chords;
}

// Small generator with the same sequence on every platform (splitmix64).
class Random {
public:
    explicit Random(std::uint32_t seed) noexcept : state_(seed) {}
    // Between -1 and 1, small values more often than large ones.
    double spread() noexcept { return unit() + unit() - 1.0; }

private:
    double unit() noexcept {
        std::uint64_t z = (state_ += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return static_cast<double>((z ^ (z >> 31)) >> 11) / 9007199254740992.0;     // 53 bits
    }
    std::uint64_t state_;
};

Result<const ScaleDef*> requireScale(const Key& key) {
    if (const ScaleDef* s = findScale(key.scale)) return s;
    std::string known;
    for (const auto& s : allScales()) known += (known.empty() ? "" : ", ") + std::string(s.id);
    return makeError("not_found", "There is no scale \"" + key.scale + "\".", "Scales: " + known + ".");
}

}  // namespace

// ---------------------------------------------------------------------------------- clip contents
Result<MidiContent> midiContent(const Project& p, ClipId id) {
    const auto clip = requireClip(p, id);
    if (!clip) return clip.error();
    if ((*clip)->type != ClipType::midi) return makeError("wrong_type", "Clip " + id.str() + " is an audio clip and has no notes.", "Use a clip of an instrument track.");
    return *(*clip)->midi;
}

Result<void> setMidiContent(Project& p, ClipId id, MidiContent content) {
    if (p.editMidi(id, [&](MidiContent& m) { m = std::move(content); })) return {};
    const auto clip = requireClip(p, id);
    return clip ? makeError("wrong_type", "Clip " + id.str() + " is an audio clip and has no notes.", "Use a clip of an instrument track.") : clip.error();
}

// ------------------------------------------------------------------------------ adding and removing
Result<void> addNotes(MidiContent& m, const std::vector<Note>& notes) {
    std::unordered_set<NoteId> ids;
    for (const auto& n : m.notes) ids.insert(n.id);
    for (const auto& n : notes) {
        if (n.start < 0 || n.start > kMaxPosition) return makeError("out_of_range", "A note cannot start at beat " + beatsText(n.start) + " of the clip.");
        if (n.length < 1 || n.length > kMaxPosition) return makeError("out_of_range", "A note cannot be " + beatsText(n.length) + " beats long.");
        if (n.pitch > 127) return makeError("out_of_range", "Pitch " + std::to_string(n.pitch) + " is outside of 0..127.");
        if (n.id && !ids.insert(n.id).second) return makeError("invalid_params", "Note " + n.id.str() + " exists already.", "Leave the id empty for new notes.");
    }
    m.notes.reserve(m.notes.size() + notes.size());
    for (Note n : notes) {
        n.velocity = toVelocity(n.velocity);
        n.chance = std::min<std::uint8_t>(n.chance, 100);
        m.notes.push_back(n);
    }
    sortNotes(m);
    return {};
}

Result<void> removeNotes(MidiContent& m, const NoteIds& which) {
    const auto picked = pick(m, which);
    if (!picked) return picked.error();
    std::vector<bool> gone(m.notes.size(), false);
    for (const std::size_t i : *picked) gone[i] = true;
    eraseMarked(m, gone);
    return {};
}

// ------------------------------------------------------------------------------ moving and resizing
Result<NoteShift> moveNotes(MidiContent& m, const NoteIds& which, NoteShift by) {
    const auto picked = pick(m, which);
    if (!picked) return picked.error();
    if (picked->empty()) return by;
    int low = 127, high = 0;
    Tick first = kMaxPosition, last = 0;
    for (const std::size_t i : *picked) {
        const Note& n = m.notes[i];
        low = std::min<int>(low, n.pitch);
        high = std::max<int>(high, n.pitch);
        first = std::min(first, n.start);
        last = std::max(last, n.start);
    }
    by.semitones = std::clamp(by.semitones, -low, 127 - high);
    by.ticks = std::clamp(by.ticks, -first, std::max<Tick>(0, kMaxPosition - last));
    for (const std::size_t i : *picked) {
        m.notes[i].start += by.ticks;
        m.notes[i].pitch = static_cast<std::uint8_t>(m.notes[i].pitch + by.semitones);
    }
    sortNotes(m);
    return by;
}

Result<void> resizeNotes(MidiContent& m, const NoteIds& which, Edge edge, Tick ticks) {
    ticks = std::clamp(ticks, -kMaxPosition, kMaxPosition);
    return change(m, which, [&](Note& n) {
        const Tick shortest = std::min(n.length, kShortest), end = n.end();
        if (edge == Edge::end) {
            n.length = std::clamp(n.length + ticks, shortest, std::max(kMaxPosition, n.length));
        } else {
            n.start = std::clamp<Tick>(n.start + ticks, 0, end - shortest);
            n.length = end - n.start;
        }
    });
}

Result<void> setNoteLength(MidiContent& m, const NoteIds& which, Tick length) {
    if (length < 1 || length > kMaxPosition) return makeError("out_of_range", "A note cannot be " + beatsText(length) + " beats long.");
    return change(m, which, [&](Note& n) { n.length = length; });
}

// ---------------------------------------------------------------------------- velocity and playback
Result<void> setVelocity(MidiContent& m, const NoteIds& which, int velocity) {
    return change(m, which, [&](Note& n) { n.velocity = toVelocity(velocity); });
}

Result<void> scaleVelocity(MidiContent& m, const NoteIds& which, double factor, int offset) {
    if (!std::isfinite(factor)) return notANumber("The velocity factor");
    return change(m, which, [&](Note& n) { n.velocity = toVelocity(n.velocity * factor + offset); });
}

Result<void> rampVelocity(MidiContent& m, const NoteIds& which, int from, int to) {
    const auto picked = pick(m, which);
    if (!picked) return picked.error();
    if (picked->empty()) return {};
    const Tick first = m.notes[picked->front()].start, span = m.notes[picked->back()].start - first;
    for (const std::size_t i : *picked) {
        const double t = span > 0 ? static_cast<double>(m.notes[i].start - first) / static_cast<double>(span) : 0.0;
        m.notes[i].velocity = toVelocity(from + (static_cast<double>(to) - from) * t);
    }
    return {};
}

Result<void> setChance(MidiContent& m, const NoteIds& which, int percent) {
    return change(m, which, [&](Note& n) { n.chance = static_cast<std::uint8_t>(std::clamp(percent, 0, 100)); });
}

Result<void> setMuted(MidiContent& m, const NoteIds& which, bool muted) {
    return change(m, which, [&](Note& n) { n.muted = muted; });
}

// ------------------------------------------------------------------------------------------ timing
Result<void> quantizeNotes(MidiContent& m, const NoteIds& which, const Quantize& o) {
    const Tick straight = std::clamp<Tick>(o.grid, 0, kMaxPosition), grid = o.triplets ? straight * 2 / 3 : straight;
    if (grid < 1) return makeError("invalid_params", "The grid must be at least one tick wide.", "Use 0.25 beats for sixteenth notes.");
    if (!std::isfinite(o.strength) || !std::isfinite(o.swing)) return notANumber("Strength and swing");
    if (!o.start && !o.end) return makeError("invalid_params", "Nothing to quantize.", "Quantize the start, the end, or both.");

    const double strength = std::clamp(o.strength, 0.0, 1.0);
    const Tick delay = std::llround(std::clamp(o.swing, 0.0, 1.0) * static_cast<double>(grid) / 2.0);
    const Tick origin = floorMod(std::clamp(o.origin, -kMaxPosition, kMaxPosition), grid * 2);
    const auto line = [&](Tick step) { return origin + step * grid + (floorMod(step, 2) == 1 ? delay : 0); };
    // On a tie the later line wins, as in snapTick().
    const auto nearest = [&](Tick t) {
        const Tick step = floorDiv(t - origin, grid);
        Tick best = line(step - 1);
        for (const Tick s : {step, step + 1})
            if (std::abs(line(s) - t) <= std::abs(best - t)) best = line(s);
        return best;
    };
    const auto towards = [&](Tick from, Tick to) { return from + static_cast<Tick>(std::llround(strength * static_cast<double>(to - from))); };

    return change(m, which, [&](Note& n) {
        const Tick start = o.start ? nearest(n.start) : n.start;
        const Tick newStart = std::max<Tick>(0, towards(n.start, start));
        if (o.end) {
            Tick end = nearest(n.end());
            for (Tick step = floorDiv(start - origin, grid); end <= start; ++step) end = line(step);     // never shorter than one step
            n.length = std::max<Tick>(1, towards(n.end(), end) - newStart);
        }
        n.start = newStart;
    });
}

Result<void> humanizeNotes(MidiContent& m, const NoteIds& which, const Humanize& o) {
    if (!std::isfinite(o.length)) return notANumber("The change of length");
    const double timing = static_cast<double>(std::clamp<Tick>(o.timing, 0, kTicksPerBeat));
    const double velocity = std::clamp(o.velocity, 0, 127), length = std::clamp(o.length, 0.0, 1.0);
    Random random(o.seed);
    return change(m, which, [&](Note& n) {
        // Always three numbers per note, so that changing one amount leaves the others as they were.
        const double shift = random.spread(), louder = random.spread(), longer = random.spread();
        n.start = std::max<Tick>(0, n.start + std::llround(shift * timing));
        n.velocity = toVelocity(n.velocity + louder * velocity);
        n.length = std::max<Tick>(1, std::llround(static_cast<double>(n.length) * (1.0 + longer * length)));
    });
}

Result<void> legatoNotes(MidiContent& m, const NoteIds& which, Tick gap) {
    const auto picked = pick(m, which);
    if (!picked) return picked.error();
    gap = std::clamp(gap, -kMaxPosition, kMaxPosition);
    const auto chords = chordsOf(m, *picked);
    for (std::size_t k = 0; k + 1 < chords.size(); ++k) {
        const Tick next = m.notes[chords[k + 1].front()].start;
        for (const std::size_t i : chords[k]) m.notes[i].length = std::max(kShortest, next - gap - m.notes[i].start);
    }
    return {};
}

Result<void> strumNotes(MidiContent& m, const NoteIds& which, Tick step) {
    const auto picked = pick(m, which);
    if (!picked) return picked.error();
    const Tick delay = std::abs(std::clamp(step, -kTicksPerBeat, kTicksPerBeat));
    for (auto chord : chordsOf(m, *picked)) {
        const Tick start = m.notes[chord.front()].start;
        std::stable_sort(chord.begin(), chord.end(), [&](std::size_t a, std::size_t b) { return step < 0 ? m.notes[a].pitch > m.notes[b].pitch : m.notes[a].pitch < m.notes[b].pitch; });
        for (std::size_t k = 0; k < chord.size(); ++k) {
            Note& n = m.notes[chord[k]];
            const Tick end = n.end();
            n.start = start + static_cast<Tick>(k) * delay;
            n.length = std::max(std::min(n.length, kShortest), end - n.start);
        }
    }
    sortNotes(m);
    return {};
}

Result<void> stretchNotes(MidiContent& m, const NoteIds& which, double factor, std::optional<Tick> anchor) {
    if (!std::isfinite(factor) || factor <= 0.0 || factor > 1000.0) return makeError("out_of_range", "The stretch factor must be above 0 and at most 1000.", "2 makes the notes twice as slow, 0.5 twice as fast.");
    const auto picked = pick(m, which);
    if (!picked) return picked.error();
    const double fixed = static_cast<double>(anchor ? *anchor : which.empty() || picked->empty() ? 0 : m.notes[picked->front()].start);
    const auto moved = [&](Tick t) {
        const double to = fixed + (static_cast<double>(t) - fixed) * factor;
        return static_cast<Tick>(std::llround(std::clamp(to, 0.0, static_cast<double>(kMaxPosition))));
    };
    // Starts and ends are moved alike, so that notes which touch go on touching.
    for (const std::size_t i : *picked) {
        Note& n = m.notes[i];
        const Tick start = moved(n.start);
        n.length = std::max<Tick>(1, moved(n.end()) - start);
        n.start = start;
    }
    if (which.empty())
        for (auto& c : m.controls) c.pos = moved(c.pos);
    sortNotes(m);
    return {};
}

Result<void> reverseNotes(MidiContent& m, const NoteIds& which) {
    const auto picked = pick(m, which);
    if (!picked) return picked.error();
    if (picked->empty()) return {};
    const Tick start = m.notes[picked->front()].start;
    Tick end = start;
    for (const std::size_t i : *picked) end = std::max(end, m.notes[i].end());
    for (const std::size_t i : *picked) m.notes[i].start = start + end - m.notes[i].end();
    sortNotes(m);
    return {};
}

// ------------------------------------------------------------------------------------------- pitch
Result<int> transposeNotes(MidiContent& m, const NoteIds& which, int semitones) {
    const auto moved = moveNotes(m, which, {0, semitones});
    if (!moved) return moved.error();
    return moved->semitones;
}

Result<int> transposeInScale(MidiContent& m, const NoteIds& which, int steps, const Key& key) {
    const auto scale = requireScale(key);
    if (!scale) return scale.error();
    const auto picked = pick(m, which);
    if (!picked) return picked.error();
    if (picked->empty()) return steps;

    // Counting the notes of the scale turns "by n steps" into plain addition.
    const auto& notes = (*scale)->steps;
    const int size = static_cast<int>(notes.size());
    const auto degreeOf = [&](int pitch) {
        const int fromRoot = bitlody::snapToScale(pitch, key.root, key.scale) - key.root;
        const auto it = std::find(notes.begin(), notes.end(), static_cast<int>(floorMod(fromRoot, 12)));
        return static_cast<int>(floorDiv(fromRoot, 12)) * size + static_cast<int>(it - notes.begin());
    };
    const auto pitchOf = [&](int degree) { return key.root + static_cast<int>(floorDiv(degree, size)) * 12 + notes[static_cast<std::size_t>(floorMod(degree, size))]; };

    int low = std::numeric_limits<int>::max(), high = std::numeric_limits<int>::min();
    for (const std::size_t i : *picked) {
        const int degree = degreeOf(m.notes[i].pitch);
        low = std::min(low, degree);
        high = std::max(high, degree);
    }
    steps = std::clamp(steps, -128, 128);
    while (steps > 0 && pitchOf(high + steps) > 127) --steps;
    while (steps < 0 && pitchOf(low + steps) < 0) ++steps;
    for (const std::size_t i : *picked) m.notes[i].pitch = static_cast<std::uint8_t>(pitchOf(degreeOf(m.notes[i].pitch) + steps));
    sortNotes(m);
    return steps;
}

Result<void> snapNotesToScale(MidiContent& m, const NoteIds& which, const Key& key) {
    if (const auto scale = requireScale(key); !scale) return scale.error();
    return change(m, which, [&](Note& n) { n.pitch = static_cast<std::uint8_t>(bitlody::snapToScale(n.pitch, key.root, key.scale)); });
}

Result<void> invertNotes(MidiContent& m, const NoteIds& which) {
    const auto picked = pick(m, which);
    if (!picked) return picked.error();
    int low = 127, high = 0;
    for (const std::size_t i : *picked) {
        low = std::min<int>(low, m.notes[i].pitch);
        high = std::max<int>(high, m.notes[i].pitch);
    }
    for (const std::size_t i : *picked) m.notes[i].pitch = static_cast<std::uint8_t>(low + high - m.notes[i].pitch);
    sortNotes(m);
    return {};
}

// -------------------------------------------------------------------------------- cutting and joining
Result<void> chopNotes(MidiContent& m, const NoteIds& which, int parts) {
    if (parts < 1 || parts > 128) return makeError("out_of_range", "A note can be cut into 1 to 128 parts, not " + std::to_string(parts) + ".");
    const auto picked = pick(m, which);
    if (!picked) return picked.error();
    for (const std::size_t i : *picked) {
        const Note whole = m.notes[i];
        const Tick count = std::min<Tick>(parts, whole.length);
        for (Tick k = 0; k < count; ++k) {
            Note part = whole;
            part.start = whole.start + whole.length * k / count;
            part.length = whole.start + whole.length * (k + 1) / count - part.start;
            if (k == 0) {
                m.notes[i] = part;
            } else {
                part.id = {};
                m.notes.push_back(part);
            }
        }
    }
    sortNotes(m);
    return {};
}

Result<void> glueNotes(MidiContent& m, const NoteIds& which, Tick maxGap) {
    const auto picked = pick(m, which);
    if (!picked) return picked.error();
    maxGap = std::clamp<Tick>(maxGap, 0, kMaxPosition);
    std::array<Note*, 256> open{};          // the note of each pitch that following ones are added to
    std::vector<bool> gone(m.notes.size(), false);
    for (const std::size_t i : *picked) {
        Note& n = m.notes[i];
        Note*& into = open[n.pitch];
        if (into && n.start <= into->end() + maxGap) {
            into->length = std::max(into->end(), n.end()) - into->start;
            gone[i] = true;
        } else {
            into = &n;
        }
    }
    eraseMarked(m, gone);
    return {};
}

Result<void> removeOverlaps(MidiContent& m, const NoteIds& which) {
    const auto picked = pick(m, which);
    if (!picked) return picked.error();
    std::array<Note*, 256> open{};          // the latest note of each pitch
    std::vector<bool> gone(m.notes.size(), false);
    for (const std::size_t i : *picked) {
        Note& n = m.notes[i];
        Note*& before = open[n.pitch];
        if (before && before->start == n.start) {
            before->length = std::max(before->length, n.length);
            gone[i] = true;
            continue;
        }
        if (before) before->length = std::min(before->length, n.start - before->start);
        before = &n;
    }
    eraseMarked(m, gone);
    return {};
}

Result<void> cropNotes(MidiContent& m, const NoteIds& which, Tick start, Tick end) {
    if (end <= start) return makeError("invalid_params", "The end of the range must lie behind its start.");
    const auto picked = pick(m, which);
    if (!picked) return picked.error();
    std::vector<bool> gone(m.notes.size(), false);
    for (const std::size_t i : *picked) {
        Note& n = m.notes[i];
        const Tick from = std::max(n.start, start), to = std::min(n.end(), end);
        gone[i] = to <= from;
        if (gone[i]) continue;
        n.start = from;
        n.length = to - from;
    }
    eraseMarked(m, gone);
    sortNotes(m);
    if (which.empty()) {
        auto controls = controlsInForce(m.controls, start);
        for (auto& c : controls) c.pos = start;
        std::copy_if(m.controls.begin(), m.controls.end(), std::back_inserter(controls), [&](const ControlPoint& c) { return c.pos > start && c.pos < end; });
        m.controls = std::move(controls);
    }
    return {};
}

// -------------------------------------------------------------------------------------- controllers
int neutralValue(int kind) noexcept {
    if (kind == ControlPoint::pitchBend) return 8192;
    if (kind == 7) return 100;                                                  // volume
    if (kind == 8 || kind == 10 || (kind >= 70 && kind <= 79)) return 64;       // balance, pan, sound controllers
    if (kind == 11) return 127;                                                 // expression
    return 0;
}

bool isPedal(int kind) noexcept { return kind >= 64 && kind <= 69; }
bool isParameterMessage(int kind) noexcept { return kind == 6 || kind == 38 || (kind >= 96 && kind <= 101); }

std::vector<ControlPoint> controlsInForce(const std::vector<ControlPoint>& controls, Tick pos) {
    std::vector<ControlPoint> out;
    for (const auto& c : controls) {
        if (c.pos > pos) break;
        if (!isParameterMessage(c.kind)) out.erase(std::remove_if(out.begin(), out.end(), [&](const ControlPoint& o) { return o.kind == c.kind; }), out.end());
        out.push_back(c);
    }
    return out;
}

Result<void> replaceControls(MidiContent& m, int kind, Tick start, Tick end, const std::vector<ControlPoint>& points) {
    if (kind < 0 || kind > ControlPoint::pressure) return makeError("out_of_range", "There is no controller " + std::to_string(kind) + ".", "0..127 are CC numbers, 128 is pitch bend, 129 channel pressure.");
    if (start < 0 || end <= start) return makeError("invalid_params", "The end of the range must lie behind its start, and the start not before 0.");
    for (const auto& p : points)
        if (p.pos < start || p.pos >= end) return makeError("out_of_range", "The value at beat " + beatsText(p.pos) + " lies outside of the range to replace.", "The range goes from beat " + beatsText(start) + " to " + beatsText(end) + ".");

    auto& all = m.controls;
    all.erase(std::remove_if(all.begin(), all.end(), [&](const ControlPoint& c) { return c.kind == kind && c.pos >= start && c.pos < end; }), all.end());
    const int highest = kind == ControlPoint::pitchBend ? 16383 : 127;
    for (const auto& p : points) all.push_back({p.pos, kind, std::clamp(p.value, 0, highest)});
    std::stable_sort(all.begin(), all.end(), [](const ControlPoint& a, const ControlPoint& b) { return a.pos < b.pos; });
    return {};
}

}  // namespace bitlody::edit
