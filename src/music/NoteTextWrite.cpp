#include "music/NoteTextDetail.h"

#include "core/Edit.h"
#include "music/Drums.h"
#include "music/Harmony.h"
#include "music/Rhythm.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace bitlody::music {

using namespace detail;

namespace {

constexpr std::size_t kGridCount = std::size(kGrids);
constexpr int kBarsPerLine = 8;         // then a new line repeats the bar number, which keeps long parts easy to follow
constexpr int kTripletCost = 6;         // characters that a triplet grid has to save, as it is harder to count
constexpr std::size_t kPlaceCost = 6;   // the same for single notes in place of a line

// Notes that start and end together and are equally likely to play: a single note or a chord. Song positions.
struct Event {
    Tick start = 0, end = 0;
    std::vector<const Note*> notes;     // from low to high
    bool before = false;                // it started before the printed bars and only its rest is shown

    double height() const noexcept {
        double sum = 0.0;
        for (const auto* n : notes) sum += n->pitch;
        return sum / static_cast<double>(notes.size());
    }
};
using Events = std::vector<const Event*>;

struct Line {
    std::string name;
    int pitch = -1;                     // of a drum line
    std::vector<Event> events;          // in order, without overlaps
};

// What fills a bar of a voice: chords, the rest of those that began before it, and silence. Ticks from its start.
struct Part {
    std::string text;
    Tick start = 0, end = 0;
};

// A number with as few decimals as possible, or nothing when more than `decimals` would be needed to get back to the
// same tick.
std::optional<std::string> shortest(Tick ticks, Tick unit, int decimals) {
    std::int64_t scale = 1;
    for (int d = 0; d <= decimals; ++d, scale *= 10) {
        const std::int64_t value = (ticks * scale + unit / 2) / unit;
        if ((value * unit * (kMillion / scale) + kMillion / 2) / kMillion != ticks) continue;
        std::string s = std::to_string(value / scale);
        if (d > 0) {
            const std::string part = std::to_string(value % scale);
            s += "." + std::string(static_cast<std::size_t>(d) - part.size(), '0') + part;
        }
        return s;
    }
    return std::nullopt;
}

// ":3" for a length of three steps, nothing to write for a single one. Only tenths and quarters of a step are allowed,
// so that places on no grid end up as single notes.
std::optional<std::string> lengthText(Tick length, Tick step) {
    const auto steps = shortest(length, step, 2);
    if (!steps) return std::nullopt;
    if (const auto dot = steps->find('.'); dot != std::string::npos && steps->size() - dot == 3 && steps->substr(dot) != ".25" && steps->substr(dot) != ".75") return std::nullopt;
    return *steps == "1" ? std::string() : ":" + *steps;
}

// How hard a text is to read: its length, and more for fractions and groups, for uneven groups, and for lengths on drum
// lines, where signs are usual.
int costOf(const std::string& text, bool drums) {
    int cost = static_cast<int>(text.size());
    bool inGroup = false;
    for (const char c : text) {
        if (c == '[' || c == ']') inGroup = c == '[';
        cost += c == '.' || c == '[' ? 4 : c != ':' ? 0 : drums ? 10 : inGroup ? 3 : 0;
    }
    return cost;
}

std::string marksOf(const Note& n) { return (n.chance != 100 ? "p" + std::to_string(n.chance) : "") + (n.muted ? "m" : ""); }

class Writer {
public:
    Writer(const std::vector<Note>& notes, Tick start, Tick end, const NotePlace& place, NoteDetail detail)
        : place_(place), readable_(detail == NoteDetail::readable), notes_(readable_ ? rounded(notes, place) : notes) {
        // Bars after the last note stay empty, so there may be any number of them. A short note at the end of a bar may
        // still be rounded to the next one.
        Tick lastEnd = start + 1;
        for (const auto& n : notes)
            if (n.start < end) lastEnd = std::max(lastEnd, std::min(n.start + std::max(n.length, kTicks16th), edit::kMaxPosition));
        firstBar_ = place.tempo.barIndexAt(start + place.origin);
        lastBar_ = std::max(firstBar_, place.tempo.barIndexAt(std::min(end, lastEnd) - 1 + place.origin));
        for (int b = firstBar_; b <= lastBar_ + 1; ++b) barStarts_.push_back(place.tempo.barStart(b));
        // The upbeat to a bar that is not printed would go missing if it were rounded.
        const Tick last = barStarts_.back() - place.origin;
        for (std::size_t i = 0; i < notes.size(); ++i)
            if (notes[i].start < last && notes_[i].start >= last) notes_[i].start = notes[i].start;
        // In an order that depends on nothing but the notes themselves, so that equal ones always give the same text.
        std::sort(notes_.begin(), notes_.end(), [](const Note& a, const Note& b) {
            return std::tuple(a.start, a.pitch, a.length, a.velocity, a.chance, a.muted) < std::tuple(b.start, b.pitch, b.length, b.velocity, b.chance, b.muted);
        });
    }

    std::string write() {
        auto lines = place_.drums ? drumLines() : voices();
        int last = firstBar_;                                       // all voices go on to the same bar
        for (auto& l : lines) {
            takeOffGrid(l);
            if (!l.events.empty() && l.pitch < 0) last = std::max(last, barOf(l.events.back().end - 1));
        }
        std::string out;
        for (const auto& l : lines) {
            if (l.events.empty()) continue;
            const auto text = lineText(l, std::min(lastBar_, l.pitch < 0 ? last : barOf(l.events.back().end - 1)));
            // A few notes in many bars are said more shortly one by one. What rings on from before needs its line.
            const bool single = !l.events.front().before && placesText(l.events).size() + kPlaceCost * (l.events.size() - 1) < text.size();
            if (single) singles_.insert(singles_.end(), l.events.begin(), l.events.end());
            else out += text;
        }
        std::stable_sort(singles_.begin(), singles_.end(), [](const Event& a, const Event& b) { return a.start < b.start; });
        return out + placesText(singles_);
    }

private:
    Tick barStart(int bar) const noexcept { return barStarts_[static_cast<std::size_t>(bar - firstBar_)]; }
    Tick barLength(int bar) const noexcept { return barStart(bar + 1) - barStart(bar); }
    int barOf(Tick tick) const noexcept {
        const auto next = std::upper_bound(barStarts_.begin(), barStarts_.end(), tick);
        return firstBar_ + std::max(0, static_cast<int>(next - barStarts_.begin()) - 1);
    }
    std::string pitchName(int pitch) const {
        const auto* sound = place_.drums ? findDrum(pitch) : nullptr;
        return sound != nullptr ? std::string(sound->id) : spellPitch(pitch, place_.key);
    }

    // ------------------------------------------------------------------------------- sorting into lines
    std::vector<Event> events() {
        const Tick from = barStarts_.front(), to = barStarts_.back();
        std::map<std::tuple<Tick, Tick, int, bool>, std::vector<Event>> found;
        for (const auto& n : notes_) {
            Tick start = n.start + place_.origin, end = n.end() + place_.origin;
            const bool before = start < from;
            if (start >= to || end <= from || (before && place_.drums)) continue;
            if (before) {
                // It is only shown to be sounding, so about how long is enough.
                start = from;
                end = std::min(end, to);
                const int bar = barOf(end);
                end = barStart(bar) + snapTickDown(end - barStart(bar), kTicks16th);
                if (end <= from) continue;
            }
            // Doubled notes cannot share a chord. Every drum has a line of its own.
            auto& list = found[{start, end, n.chance, n.muted}];
            const auto fits = std::find_if(list.begin(), list.end(), [&](const Event& e) {
                return !place_.drums && e.before == before && std::none_of(e.notes.begin(), e.notes.end(), [&](const Note* o) { return o->pitch == n.pitch; });
            });
            if (fits != list.end()) fits->notes.push_back(&n);
            else list.push_back({start, end, {&n}, before});
        }
        std::vector<Event> out;
        for (auto& [when, list] : found)
            for (auto& e : list) {
                std::sort(e.notes.begin(), e.notes.end(), [](const Note* a, const Note* b) { return a->pitch < b->pitch; });
                // A line could not say that a note goes on after its last bar.
                (e.end > to && !readable_ ? singles_ : out).push_back(std::move(e));
            }
        std::stable_sort(out.begin(), out.end(), [](const Event& a, const Event& b) { return a.start != b.start ? a.start < b.start : a.height() > b.height(); });
        return out;
    }

    // Puts an event into the free line that was last closest in pitch, or into a new one. Lines before `from` are taken.
    static void place(std::vector<Line>& lines, std::size_t from, Event e, const std::string& name, int pitch) {
        Line* best = nullptr;
        const auto distance = [&](const Line& l) { return std::abs(l.events.back().height() - e.height()); };
        for (std::size_t i = from; i < lines.size(); ++i)
            if (lines[i].events.back().end <= e.start && (best == nullptr || distance(lines[i]) < distance(*best))) best = &lines[i];
        if (best == nullptr) best = &lines.emplace_back(Line{name, pitch, {}});
        best->events.push_back(std::move(e));
    }

    std::vector<Line> voices() {
        std::vector<Line> lines;
        for (auto& e : events()) place(lines, 0, std::move(e), "notes", -1);
        const auto average = [](const Line& l) {
            double sum = 0.0;
            for (const auto& e : l.events) sum += e.height();
            return sum / static_cast<double>(l.events.size());
        };
        std::stable_sort(lines.begin(), lines.end(), [&](const Line& a, const Line& b) { return average(a) > average(b); });
        for (std::size_t i = 0; i < lines.size() && lines.size() > 1; ++i) lines[i].name = "voice" + std::to_string(i + 1);
        return lines;
    }

    // One line per drum, in the order of a drum sheet; more when hits on one drum overlap.
    std::vector<Line> drumLines() {
        std::map<int, std::vector<Event>> byPitch;
        for (auto& e : events()) byPitch[e.notes.front()->pitch].push_back(std::move(e));
        std::vector<Line> lines;
        const auto add = [&](int pitch) {
            const auto found = byPitch.find(pitch);
            if (found == byPitch.end()) return;
            const std::size_t from = lines.size();
            for (auto& e : found->second) {
                if (readable_) e.end = e.start + 1;                 // how long a hit rings is not shown
                place(lines, from, std::move(e), pitchName(pitch), pitch);
            }
            byPitch.erase(found);
        };
        for (const auto& s : drumSounds()) add(s.pitch);
        while (!byPitch.empty()) add(byPitch.begin()->first);
        return lines;
    }

    // ------------------------------------------------------------------------------- one thing in a bar
    bool is(const Level& level, int velocity) const noexcept { return readable_ ? covers(level, velocity) : level.velocity == velocity; }

    // What the reader takes a note of this line for that has no level.
    static Level levelOf(const Line& line, int usual) noexcept { return line.pitch >= 0 && usual == kUsualVelocity ? kHitLevel : usualLevel(usual); }

    std::string numberText(int velocity) const { return "v" + std::to_string(readable_ ? inFives(velocity) : velocity); }
    std::string levelText(int velocity, const Level& usual) const { return is(usual, velocity) ? "" : is(kAccentLevel, velocity) ? "!" : is(kSoftLevel, velocity) ? "?" : numberText(velocity); }

    // A hit on a drum line: one character if its velocity is a level of the notation, otherwise "xv93".
    std::string hitText(const Note& n, const Level& usual) const {
        if (n.chance == 100 && !n.muted) {
            const int digit = std::clamp((n.velocity + 7) / 14, 1, 9);
            if (is(usual, n.velocity)) return "x";
            if (is(kAccentLevel, n.velocity)) return "X";
            if (is(kGhostLevel, n.velocity)) return "g";
            if (is(digitLevel(digit), n.velocity)) return std::to_string(digit);
        }
        return "x" + levelText(n.velocity, usual) + marksOf(n);
    }

    // The level of a whole chord, if its notes are equally loud, or about as loud as each other when rounding.
    std::optional<std::string> levelText(const Event& e, const Level& usual) const {
        const auto all = [&](const Level& level) { return std::all_of(e.notes.begin(), e.notes.end(), [&](const Note* n) { return is(level, n->velocity); }); };
        if (all(usual)) return "";
        const bool one = e.notes.size() == 1;
        int sum = 0;
        for (const auto* n : e.notes) sum += n->velocity;
        const int middle = sum / static_cast<int>(e.notes.size());
        for (const auto& [level, text] : {std::pair(kAccentLevel, std::string("!")), std::pair(kSoftLevel, std::string("?")), std::pair(Level{readable_ ? inFives(middle) : middle, middle, middle}, numberText(middle))})
            if (all(one ? level : sharedLevel(level))) return text;
        return std::nullopt;
    }

    std::string chordText(const Event& e, const Level& usual) const {
        const auto shared = levelText(e, usual);
        std::string out;
        for (std::size_t i = 0; i < e.notes.size(); ++i) {
            const auto& n = *e.notes[i];
            const bool last = i + 1 == e.notes.size();
            out += (i > 0 ? "+" : "") + pitchName(n.pitch);
            // Marks behind the last note count for all that have none, so without a shared level each has its own.
            if (!shared) out += numberText(n.velocity);
            else if (last) out += *shared;
            if (last) out += marksOf(n);
        }
        return out;
    }

    // --------------------------------------------------------------------------------- one bar at a grid
    // The bar written with steps of one length; nothing when a position or length does not fit.
    std::optional<std::string> barText(const Line& line, const Events& events, int bar, Tick step, int usual) const {
        const Tick from = barStart(bar);
        if (events.empty()) return "-";
        if (events.size() == 1 && events[0]->end >= barStart(bar + 1) && (events[0]->start < from || (events[0]->before && events[0]->start == from))) return "_";
        if (line.pitch < 0) return voiceText(partsOf(events, bar, usualLevel(usual)), step);
        auto text = stepsText(events, bar, step, levelOf(line, usual));
        return text ? text : hitsText(events, bar, step, levelOf(line, usual));
    }

    std::vector<Part> partsOf(const Events& events, int bar, const Level& usual) const {
        std::vector<Part> parts;
        const Tick from = barStart(bar), length = barLength(bar);
        Tick at = 0;
        const auto restUntil = [&](Tick end) {
            if (end > at) parts.push_back({"-", at, end});
        };
        for (const auto* e : events) {
            const Tick start = std::max<Tick>(0, e->start - from), end = std::min(length, e->end - from);
            restUntil(start);
            parts.push_back({e->before || e->start < from ? "_" : chordText(*e, usual), start, end});
            at = end;
        }
        restUntil(length);
        return parts;
    }

    static std::optional<std::string> voiceText(const std::vector<Part>& parts, Tick step) {
        std::string out;
        for (std::size_t i = 0; i < parts.size();) {
            // What lies between two steps belongs together: "C4:1.5 D4:0.5" or "[C4 D4 E4]:2".
            std::size_t end = i + 1;
            while (end < parts.size() && parts[end - 1].end % step != 0) ++end;
            std::optional<std::string> text = std::string();
            for (std::size_t k = i; k < end && text; ++k) {
                const auto length = lengthText(parts[k].end - parts[k].start, step);
                text = length ? std::optional<std::string>(*text + (k > i ? " " : "") + parts[k].text + *length) : std::nullopt;
            }
            if (end - i > 1)
                if (const auto group = groupText(parts, i, end, step); group && (!text || costOf(*group, false) < costOf(*text, false))) text = group;
            if (!text) return std::nullopt;
            out += (i > 0 ? " " : "") + *text;
            i = end;
        }
        return out;
    }

    // A group is for triplets and what is finer than sixteenths. The rest is clearer on a finer grid: "A1:3 A1:3", not
    // "[A1 A1]:3".
    static constexpr bool needsGroup(Tick step) noexcept { return step % kTicks16th != 0; }

    // Some parts as "[...]:n", with the fewest equal steps inside.
    static std::optional<std::string> groupText(const std::vector<Part>& parts, std::size_t first, std::size_t last, Tick step) {
        const Tick start = parts[first].start, length = parts[last - 1].end - start;
        const auto steps = lengthText(length, step);
        if (!steps) return std::nullopt;
        for (Tick count = 2; count <= 16; ++count) {
            const Tick inner = length / count;
            if (length % count != 0 || std::any_of(parts.begin() + static_cast<std::ptrdiff_t>(first), parts.begin() + static_cast<std::ptrdiff_t>(last), [&](const Part& p) { return (p.end - start) % inner != 0; })) continue;
            if (!needsGroup(inner)) return std::nullopt;
            std::string out = "[";
            for (std::size_t k = first; k < last; ++k) {
                const Tick n = (parts[k].end - parts[k].start) / inner;
                out += (k > first ? " " : "") + parts[k].text + (n > 1 ? ":" + std::to_string(n) : "");
            }
            return out + "]" + *steps;
        }
        return std::nullopt;
    }

    // Joins the steps of a drum line: "x-x- xv93 -[xx]-". Spaces go to the pulses of the meter and around everything longer.
    static std::string joined(const std::vector<std::string>& steps, const std::vector<Tick>& pulses, Tick step) {
        const auto isLong = [](const std::string& s) { return s.size() > 1 && s.front() != '['; };
        std::string out;
        for (std::size_t i = 0; i < steps.size(); ++i) {
            const bool pulse = step < kTicksPerBeat && std::find(pulses.begin(), pulses.end(), static_cast<Tick>(i) * step) != pulses.end();
            if (i > 0 && (pulse || isLong(steps[i]) || isLong(steps[i - 1]))) out += ' ';
            out += steps[i];
        }
        return out;
    }

    // A drum line with one sign per step, and "[xxx]" for a few hits that are closer together.
    std::optional<std::string> stepsText(const Events& events, int bar, Tick step, const Level& usual) const {
        const Tick from = barStart(bar), length = barLength(bar);
        if (length % step != 0) return std::nullopt;
        std::vector<std::string> steps(static_cast<std::size_t>(length / step), "-");
        // Lets a hit ring on to its end. False when that is between two steps, or no step is left to say so.
        const auto ring = [&](Tick next, Tick end) {
            end = std::min(end, length);
            if (end < next || end % step != 0) return false;
            for (; next < end; next += step) steps[static_cast<std::size_t>(next / step)] = "_";
            return true;
        };
        for (std::size_t i = 0; i < events.size();) {
            const auto& e = *events[i];
            const Tick start = e.start - from, at = snapTickDown(start, step);
            if (start < 0) {
                if (!ring(0, e.end - from)) return std::nullopt;
                ++i;
                continue;
            }
            std::size_t next = i + 1;
            while (next < events.size() && events[next]->start - from < at + step) ++next;
            auto& sign = steps[static_cast<std::size_t>(at / step)];
            if (sign != "-") return std::nullopt;
            if (next == i + 1 && start == at) {
                sign = hitText(*e.notes.front(), usual);
                if (!isPlain(e, step) && (e.end - e.start <= step || !ring(at + step, e.end - from))) return std::nullopt;
            } else {
                const auto group = closeHits(Events(events.begin() + static_cast<std::ptrdiff_t>(i), events.begin() + static_cast<std::ptrdiff_t>(next)), from + at, step, usual);
                if (!group) return std::nullopt;
                sign = *group;
            }
            i = next;
        }
        return joined(steps, barPulses(place_.tempo.meterAt(from)), step);
    }

    // Does a hit last as long as one without a length?
    bool isPlain(const Event& e, Tick step) const noexcept { return readable_ || e.end - e.start == std::min(step, kDrumLength); }

    std::optional<std::string> closeHits(const Events& hits, Tick start, Tick step, const Level& usual) const {
        for (const Tick count : {2, 3, 4}) {
            const Tick inner = step / count;
            std::vector<std::string> steps(static_cast<std::size_t>(count), "-");
            bool good = step % count == 0;
            for (std::size_t i = 0; i < hits.size() && good; ++i) {
                const Tick at = hits[i]->start - start;
                good = at % inner == 0 && isPlain(*hits[i], inner) && steps[static_cast<std::size_t>(at / inner)] == "-";
                if (good) steps[static_cast<std::size_t>(at / inner)] = hitText(*hits[i]->notes.front(), usual);
            }
            if (good) return needsGroup(inner) ? std::optional<std::string>("[" + joined(steps, {}, inner) + "]") : std::nullopt;
        }
        return std::nullopt;
    }

    // A drum line with hits between the steps: "x -:0.4 x -:1.6 x:0.5 -:3.5"
    std::optional<std::string> hitsText(const Events& events, int bar, Tick step, const Level& usual) const {
        const Tick from = barStart(bar), length = barLength(bar);
        std::string out;
        Tick at = 0;
        const auto add = [&](const std::string& head, Tick end) {
            const auto steps = lengthText(end - at, step);
            if (!steps) return false;
            out += (out.empty() ? "" : " ") + head + *steps;
            at = end;
            return true;
        };
        for (const auto* e : events) {
            const Tick start = std::max<Tick>(0, e->start - from), end = e->end - from;
            if (start < at || (start > at && !add("-", start))) return std::nullopt;
            if (e->start < from) {
                if (!add("_", std::min(end, length))) return std::nullopt;
            } else if (isPlain(*e, step)) {
                if (at + step > length || !add(hitText(*e->notes.front(), usual), at + step)) return std::nullopt;
            } else {
                // Without a length it would be taken for a short hit.
                const bool oneStep = end - at == step;
                if (end > length || !add(hitText(*e->notes.front(), usual), end)) return std::nullopt;
                if (oneStep) out += ":1";
            }
        }
        if (at < length && !add("-", length)) return std::nullopt;
        return out;
    }

    // ------------------------------------------------------------------------------------- off the grid
    std::vector<Events> byBar(const Line& line) const {
        std::vector<Events> bars(static_cast<std::size_t>(lastBar_ - firstBar_ + 1));
        for (const auto& e : line.events)
            for (int b = barOf(e.start); b <= lastBar_ && barStart(b) < e.end; ++b) bars[static_cast<std::size_t>(b - firstBar_)].push_back(&e);
        return bars;
    }

    // Moves the events that no grid can show together with the others in their bar to the single notes.
    void takeOffGrid(Line& line) {
        for (;;) {
            Events chosen;
            const auto bars = byBar(line);
            for (std::size_t b = 0; b < bars.size(); ++b) {
                const int bar = firstBar_ + static_cast<int>(b);
                const auto fits = [&](const Events& events, Tick step) { return barText(line, events, bar, step, kUsualVelocity).has_value(); };
                if (std::any_of(std::begin(kGrids), std::end(kGrids), [&](const Grid& g) { return fits(bars[b], g.step); })) continue;
                // As many as possible stay.
                Events most;
                for (const auto& g : kGrids) {
                    Events stay;
                    for (const auto* e : bars[b]) {
                        if (!fits({e}, g.step)) continue;
                        stay.push_back(e);
                        if (stay.size() > 1 && !fits(stay, g.step)) stay.pop_back();
                    }
                    if (stay.size() > most.size()) most = std::move(stay);
                }
                for (const auto* e : bars[b])
                    if (std::find(most.begin(), most.end(), e) == most.end()) chosen.push_back(e);
            }
            if (chosen.empty()) return;
            std::sort(chosen.begin(), chosen.end(), std::less<>());
            std::vector<Event> stay;
            for (auto& e : line.events) {
                if (!std::binary_search(chosen.begin(), chosen.end(), &e, std::less<>())) stay.push_back(std::move(e));
                else if (!e.before) singles_.push_back(std::move(e));
            }
            line.events = std::move(stay);
        }
    }

    // "@9:2.25 C4:0.5" for each event.
    std::string placesText(const std::vector<Event>& events) const {
        std::string out;
        for (const auto& e : events) {
            const int bar = barOf(e.start);
            const Tick inBar = e.start - barStart(bar), unit = 4 * kTicksPerBeat / place_.tempo.meterAt(e.start).den, length = e.notes.front()->length;
            const bool drum = place_.drums && findDrum(e.notes.front()->pitch) != nullptr;
            out += "@" + std::to_string(bar + 1);
            if (inBar > 0) out += ":" + shortest(inBar + unit, unit, 6).value_or("1");
            out += " " + chordText(e, usualLevel(kUsualVelocity));
            if (!drum || (!readable_ && length != kDrumLength)) out += ":" + edit::beatsText(length);
            out += "\n";
        }
        return out;
    }

    // ---------------------------------------------------------------------------------- the whole line
    std::string lineText(const Line& line, int lastBar) const {
        std::string best = lineText(line, lastBar, kUsualVelocity);
        const int other = commonVelocity(line);
        if (other == kUsualVelocity) return best;
        std::string text = lineText(line, lastBar, other);
        return text.size() < best.size() ? text : best;
    }

    // The velocity that would save most marks as the usual one of a line.
    int commonVelocity(const Line& line) const {
        std::map<int, int> count;
        for (const auto& e : line.events)
            for (const auto* n : e.notes)
                if (!e.before) ++count[readable_ ? inFives(n->velocity) : n->velocity];
        int best = kUsualVelocity, most = 0;
        for (const auto& candidate : count) {
            int covered = 0;
            for (const auto& [velocity, times] : count) covered += velocity == candidate.first || (readable_ && std::abs(velocity - candidate.first) <= 10) ? times : 0;
            if (covered > most) {
                most = covered;
                best = candidate.first;
            }
        }
        return best;
    }

    std::string lineText(const Line& line, int lastBar, int usual) const {
        const auto bars = byBar(line);
        const int firstBar = barOf(line.events.front().start);
        const auto count = static_cast<std::size_t>(lastBar - firstBar + 1);
        const auto bar = [&](std::size_t i) { return firstBar + static_cast<int>(i); };
        std::vector<std::array<std::optional<std::string>, kGridCount>> texts(count);
        for (std::size_t i = 0; i < count; ++i)
            for (std::size_t g = 0; g < kGridCount; ++g) texts[i][g] = barText(line, bars[static_cast<std::size_t>(bar(i) - firstBar_)], bar(i), kGrids[g].step, usual);
        const auto repeats = [&](std::size_t i, std::size_t g) { return i > 0 && texts[i][g] == texts[i - 1][g] && *texts[i][g] != "_" && barLength(bar(i)) == barLength(bar(i - 1)); };

        // The cheapest way through all bars, where changing the grid costs a new line.
        constexpr int kNever = std::numeric_limits<int>::max() / 4;
        const int newLine = static_cast<int>(line.name.size()) + 10;
        std::vector<std::array<std::size_t, kGridCount>> from(count);
        std::array<int, kGridCount> cost{};
        for (std::size_t i = 0; i < count; ++i) {
            std::array<int, kGridCount> next{};
            const auto cheapest = static_cast<std::size_t>(std::min_element(cost.begin(), cost.end()) - cost.begin());
            for (std::size_t g = 0; g < kGridCount; ++g) {
                from[i][g] = g;
                next[g] = kNever;
                if (!texts[i][g]) continue;
                const int whole = costOf(*texts[i][g], line.pitch >= 0) + (kGrids[g].step % 60 != 0 ? kTripletCost : 0) + 3;
                const int same = cost[g] >= kNever ? kNever : cost[g] + (repeats(i, g) ? 2 : whole), fresh = cost[cheapest] + (i > 0 ? newLine : 0) + whole;
                next[g] = std::min(same, fresh);
                if (fresh < same) from[i][g] = cheapest;
            }
            cost = next;
        }
        std::vector<std::size_t> grid(count);
        grid[count - 1] = static_cast<std::size_t>(std::min_element(cost.begin(), cost.end()) - cost.begin());
        for (std::size_t i = count - 1; i > 0; --i) grid[i - 1] = from[i][grid[i]];

        std::string out;
        int written = 0;                                            // bars in this line, repeats count as one
        for (std::size_t i = 0; i < count;) {
            const std::size_t g = grid[i];
            if (i == 0 || g != grid[i - 1] || written >= kBarsPerLine) {
                out += (i > 0 ? "\n" : "") + line.name + "/" + kGrids[g].name;
                if (bar(i) != place_.tempo.barIndexAt(place_.first)) out += "@" + std::to_string(bar(i) + 1);
                if (usual != kUsualVelocity) out += " v" + std::to_string(usual);
                out += ": ";
                written = 0;
            } else {
                out += " | ";
            }
            out += *texts[i][g];
            std::size_t same = 0;
            while (i + same + 1 < count && grid[i + same + 1] == g && repeats(i + same + 1, g)) ++same;
            if (same > 0) out += same == 1 ? " | %" : " | %x" + std::to_string(same);
            i += same + 1;
            written += same > 0 ? 2 : 1;
        }
        return out + "\n";
    }

    const NotePlace& place_;
    const bool readable_;
    std::vector<Note> notes_;                   // events point into it
    int firstBar_ = 0, lastBar_ = 0;            // counted from 0
    std::vector<Tick> barStarts_;               // of the printed bars and the one after
    std::vector<Event> singles_;
};

}  // namespace

std::string printNotes(const std::vector<Note>& notes, Tick start, Tick end, const NotePlace& place, NoteDetail detail) {
    return end > start ? Writer(notes, start, end, place, detail).write() : std::string();
}

}  // namespace bitlody::music
