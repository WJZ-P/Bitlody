#include "api/commands/support/NoteShapes.h"

#include "music/Drums.h"
#include "music/Rhythm.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <random>
#include <unordered_map>
#include <utility>

namespace bitlody::cmd {

namespace {

constexpr Tick kTogether = kTicksPerBeat / 32;      // notes this close to each other are played as one chord
constexpr int kGhost = 64;                          // softer than this is a ghost note

struct Spot {
    int bar = 0;
    double weight = 0.5;                            // see music::metricWeight()
    bool onBeat = false;
};

// Where a note is meant to be, although it may have been played a little early or late.
Spot spotOf(Tick start, const music::NotePlace& place) {
    const Tick at = place.origin + start;
    const Tick nearby = at + kTicks16th / 6;
    Spot spot;
    spot.bar = place.tempo.barIndexAt(nearby);
    const Tick bar = place.tempo.barStart(spot.bar);
    const Tick inBar = std::max<Tick>(0, at - bar), snapped = snapTick(inBar, kTicks16th);
    spot.weight = music::metricWeight(std::abs(snapped - inBar) <= kTicks16th / 6 ? snapped : inBar, place.tempo.meterAt(bar));
    spot.onBeat = spot.weight > 0.8;
    return spot;
}

bool isBackbeatDrum(int pitch) { return pitch == music::drum::snare || pitch == music::drum::clap || pitch == music::drum::rim || pitch == 40; }
bool isAnchorDrum(int pitch) { return pitch == music::drum::kick || pitch == 35 || pitch == music::drum::crash || pitch == 57; }

struct Group {                                      // notes that are treated alike
    double late = 0.0, loose = 0.0;                 // ms
    int velocity = 0;                               // largest change
    int accent = 0;                                 // added to all
    edit::NoteIds notes;
};

std::vector<const Note*> picked(const MidiContent& m, const edit::NoteIds& which) {
    std::vector<const Note*> out;
    if (which.empty()) {
        for (const auto& n : m.notes) out.push_back(&n);
        return out;
    }
    std::unordered_map<NoteId, const Note*> byId;
    for (const auto& n : m.notes) byId.emplace(n.id, &n);
    for (const NoteId id : which)
        if (const auto it = byId.find(id); it != byId.end()) out.push_back(it->second);
    std::sort(out.begin(), out.end(), [](const Note* a, const Note* b) { return noteOrder(*a, *b); });
    return out;
}

}  // namespace

const char* toString(PartRole r) noexcept {
    switch (r) {
        case PartRole::drums: return "drums";
        case PartRole::bass: return "bass";
        case PartRole::chords: return "chords";
        case PartRole::lead: break;
    }
    return "lead";
}

std::optional<PartRole> parsePartRole(std::string_view s) noexcept {
    for (const auto r : {PartRole::drums, PartRole::bass, PartRole::chords, PartRole::lead})
        if (s == toString(r)) return r;
    return std::nullopt;
}

PartRole guessRole(const std::vector<Note>& notes, bool drums) {
    if (drums) return PartRole::drums;
    if (notes.empty()) return PartRole::lead;
    std::vector<int> pitches;
    std::size_t starts = 0;
    Tick last = -edit::kMaxPosition;
    auto sorted = notes;
    std::sort(sorted.begin(), sorted.end(), noteOrder);
    for (const auto& n : sorted) {
        pitches.push_back(n.pitch);
        if (n.start - last > kTogether) {
            ++starts;
            last = n.start;
        }
    }
    if (static_cast<double>(notes.size()) >= 2.2 * static_cast<double>(starts)) return PartRole::chords;
    std::nth_element(pitches.begin(), pitches.begin() + static_cast<std::ptrdiff_t>(pitches.size() / 2), pitches.end());
    return pitches[pitches.size() / 2] < 48 ? PartRole::bass : PartRole::lead;
}

std::uint32_t seedOf(const MidiContent& m, const edit::NoteIds& which) noexcept {
    std::uint32_t h = 2166136261u;                  // FNV-1a
    const auto mix = [&](std::uint32_t v) { h = (h ^ v) * 16777619u; };
    for (const Note* n : picked(m, which)) {
        mix(static_cast<std::uint32_t>(n->start));
        mix(static_cast<std::uint32_t>(n->pitch) << 8 | n->velocity);
    }
    return h % 9999 + 1;                            // short enough to be repeated by hand
}

Result<void> humanizePart(MidiContent& m, const edit::NoteIds& which, PartRole role, const music::NotePlace& place, double amount, std::uint32_t seed) {
    const auto notes = picked(m, which);
    if (notes.empty() || amount <= 0.0) return {};

    // Accents only for voices that have none yet. Drums: one voice per sound.
    std::map<int, std::pair<int, int>> loudness;    // softest and loudest
    const auto voice = [&](const Note& n) { return role == PartRole::drums ? n.pitch : 0; };
    for (const Note* n : notes) {
        auto& [low, high] = loudness.try_emplace(voice(*n), n->velocity, n->velocity).first->second;
        low = std::min<int>(low, n->velocity);
        high = std::max<int>(high, n->velocity);
    }
    const auto accent = [&](const Note& n, const Spot& spot) {
        const auto& [low, high] = loudness.at(voice(n));
        return high - low > 4 || spot.onBeat ? 0 : spot.weight >= 0.7 ? -10 : -20;
    };

    std::vector<Group> groups;
    const auto put = [&](const Note& n, double late, double loose, int velocity, int extra) {
        for (auto& g : groups)
            if (g.late == late && g.loose == loose && g.velocity == velocity && g.accent == extra) {
                g.notes.push_back(n.id);
                return;
            }
        groups.push_back({late, loose, velocity, extra, {n.id}});
    };
    for (std::size_t i = 0; i < notes.size(); ++i) {
        const Note& n = *notes[i];
        const Spot spot = spotOf(n.start, place);
        switch (role) {
            case PartRole::drums:
                if (n.velocity < kGhost && !isAnchorDrum(n.pitch)) put(n, 0.0, 14.0, 12, 0);
                else if (isBackbeatDrum(n.pitch)) put(n, spot.onBeat ? 6.0 : 0.0, 3.0, 8, 0);
                else if (isAnchorDrum(n.pitch)) put(n, 0.0, 3.0, 8, accent(n, spot) / 2);
                else put(n, 0.0, 12.0, 14, accent(n, spot));
                break;
            case PartRole::bass:
                put(n, spot.onBeat ? 0.0 : 2.0, spot.onBeat ? 3.0 : 8.0, 10, accent(n, spot));
                break;
            case PartRole::chords: {
                // The outer voices lead, what lies between them stays in the background.
                const bool above = i + 1 < notes.size() && notes[i + 1]->start - n.start <= kTogether, below = i > 0 && n.start - notes[i - 1]->start <= kTogether;
                put(n, 0.0, 8.0, 10, accent(n, spot) + (above && below ? -12 : 0));
                break;
            }
            case PartRole::lead:
                put(n, 0.0, spot.onBeat ? 6.0 : 11.0, 14, accent(n, spot));
                break;
        }
    }

    const double at = static_cast<double>(place.origin + notes.front()->start);
    const auto ticks = [&](double ms) { return static_cast<Tick>(std::llround(place.tempo.secondsToTicks(place.tempo.ticksToSeconds(at) + ms * amount / 1000.0) - at)); };
    const auto levels = [&](int most) { return static_cast<int>(std::lround(most * amount)); };
    for (std::size_t g = 0; g < groups.size(); ++g) {
        const auto& group = groups[g];
        if (group.late > 0.0)
            if (auto r = edit::moveNotes(m, group.notes, {ticks(group.late), 0}); !r) return r.error();
        if (group.accent != 0)
            if (auto r = edit::scaleVelocity(m, group.notes, 1.0, levels(group.accent)); !r) return r;
        if (auto r = edit::humanizeNotes(m, group.notes, {ticks(group.loose), levels(group.velocity), 0.0, seed + static_cast<std::uint32_t>(g) * 7919u}); !r) return r;
    }
    return {};
}

edit::NoteIds lightest(const MidiContent& m, const edit::NoteIds& which, double share, const music::NotePlace& place, const std::function<bool(Tick)>& keep) {
    struct Entry {
        NoteId id;
        double weight = 0.0;
        bool stays = false;
    };
    std::map<int, std::vector<Entry>> bars;
    for (const Note* n : picked(m, which)) {
        const Spot spot = spotOf(n->start, place);
        // The place in the bar counts most, then how loud and how long a note is.
        const double weight = spot.weight + 0.002 * n->velocity + 0.05 * std::min(1.0, ticksToBeats(n->length));
        bars[spot.bar].push_back({n->id, weight, keep && keep(place.origin + n->start)});
    }
    edit::NoteIds out;
    double wanted = 0.0;                            // running total, so that rounding evens out over the bars
    int kept = 0;
    for (auto& [bar, entries] : bars) {
        std::stable_sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.stays != b.stays ? a.stays : a.weight > b.weight; });
        wanted += share * static_cast<double>(entries.size());
        const int room = std::max(0, static_cast<int>(std::lround(wanted)) - kept);
        for (std::size_t i = 0; i < entries.size(); ++i) {
            if (entries[i].stays || static_cast<int>(i) < room) ++kept;
            else out.push_back(entries[i].id);
        }
    }
    return out;
}

std::vector<Note> arpeggiated(std::vector<Note> notes, const Arpeggio& o) {
    std::vector<Note> out;
    std::sort(notes.begin(), notes.end(), noteOrder);
    std::mt19937 random(o.seed);
    const Tick step = std::max(edit::kShortest, o.step);
    for (std::size_t first = 0; first < notes.size();) {
        std::size_t end = first;
        std::vector<int> pitches;
        Tick stop = 0;
        int velocity = 0;
        for (; end < notes.size() && notes[end].start - notes[first].start <= kTogether; ++end) {
            if (std::find(pitches.begin(), pitches.end(), notes[end].pitch) == pitches.end()) pitches.push_back(notes[end].pitch);
            stop = std::max(stop, notes[end].end());
            velocity += notes[end].velocity;
        }
        velocity /= static_cast<int>(end - first);
        const Tick start = notes[first].start;
        if (end < notes.size()) stop = std::min(stop, notes[end].start);

        if (o.order != ArpOrder::played) std::sort(pitches.begin(), pitches.end());
        std::vector<int> run;
        for (int octave = 0; octave < std::clamp(o.octaves, 1, 4); ++octave)
            for (const int p : pitches)
                if (p + 12 * octave <= 127) run.push_back(p + 12 * octave);
        if (o.order == ArpOrder::down) std::reverse(run.begin(), run.end());
        if (o.order == ArpOrder::upDown)
            for (std::size_t i = run.size(); i-- > 2;) run.push_back(run[i - 1]);       // neither end twice

        std::size_t before = run.size();
        for (std::size_t i = 0; start + static_cast<Tick>(i) * step < stop; ++i) {
            std::size_t k = i % run.size();
            if (o.order == ArpOrder::random) {
                k = random() % run.size();
                if (k == before && run.size() > 1) k = (k + 1) % run.size();            // no note twice in a row
                before = k;
            }
            Note n;
            n.pitch = static_cast<std::uint8_t>(run[k]);
            n.velocity = static_cast<std::uint8_t>(std::clamp(velocity + (i % run.size() == 0 ? 8 : 0), 1, 127));
            n.start = start + static_cast<Tick>(i) * step;
            n.length = std::max<Tick>(1, std::min(stop, n.start + static_cast<Tick>(std::llround(static_cast<double>(step) * std::clamp(o.gate, 0.05, 2.0)))) - n.start);
            out.push_back(n);
        }
        first = end;
    }
    return out;
}

}  // namespace bitlody::cmd
