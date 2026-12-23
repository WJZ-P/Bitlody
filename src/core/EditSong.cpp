// Editing operations on the song as a whole: tempo, meters, markers, and time inserted, deleted or repeated
// on all tracks at once.
#include "core/Edit.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_set>

namespace bitlody::edit {

namespace {

constexpr int kMarkerColors = 15;

template <class List>
auto findAt(List& list, Tick pos) {
    return std::find_if(list.begin(), list.end(), [&](const auto& e) { return e.pos == pos; });
}

template <class List>
std::string positionsOf(const List& list) {
    std::string s;
    for (const auto& e : list) s += (s.empty() ? "" : ", ") + beatsText(e.pos);
    return s;
}

template <class List>
void sortByPos(List& list) {
    std::stable_sort(list.begin(), list.end(), [](const auto& a, const auto& b) { return a.pos < b.pos; });
}

Result<void> checkPosition(Tick pos, const char* what) {
    if (pos < 0 || pos > kMaxPosition) return makeError("out_of_range", std::string(what) + " cannot be at beat " + beatsText(pos) + ".", "Positions go from 0 to " + beatsText(kMaxPosition) + " beats.");
    return {};
}

bool sameNumber(double a, double b) noexcept { return std::abs(a - b) <= 1.0e-9 * std::max({1.0, std::abs(a), std::abs(b)}); }

// ------------------------------------------------------------------------------------ rebuilt time
// Inserting, deleting and repeating time all mean the same thing: the new timeline is a sequence of slices
// of the old one. Everything that has a position is put together from its parts inside the slices.
struct Slice {
    Tick from = 0;                  // old time
    Tick length = 0;
    Tick dest = 0;                  // new time
    bool inserted = false;          // new, empty time that continues what was just before `from`

    Tick to() const noexcept { return from + length; }
};
constexpr Tick kEndless = std::numeric_limits<Tick>::max() / 4;     // length of the last slice

// Values that are valid until the next entry, such as tempo points and meters: the last one before `pos`, or
// the first of all.
template <class List>
const auto& lastBefore(const List& list, Tick pos) {
    auto it = std::lower_bound(list.begin(), list.end(), pos, [](const auto& e, Tick t) { return e.pos < t; });
    return it == list.begin() ? *it : *(it - 1);
}

// The tempo with which the song arrives at a position (a change exactly there does not count yet).
double arrivingBpm(const std::vector<TempoPoint>& tempo, Tick pos) {
    const TempoPoint& before = lastBefore(tempo, pos);
    const TempoPoint* next = &before + 1;
    if (!before.ramp || before.pos >= pos || next == tempo.data() + tempo.size()) return before.bpm;
    return before.bpm + (next->bpm - before.bpm) * static_cast<double>(pos - before.pos) / static_cast<double>(next->pos - before.pos);
}

// In the two functions below an entry is left out when it only repeats what is valid anyway, unless it was
// there before. The entry at 0 does not count as such: every song needs it.
std::vector<TempoPoint> sliced(const std::vector<TempoPoint>& old, const std::vector<Slice>& slices) {
    const TempoMap map(old, {});
    std::vector<TempoPoint> out;
    Tick arrival = 0;               // old position where the previous slice ended
    for (const Slice& s : slices) {
        if (s.length == 0) continue;
        TempoPoint first{s.dest, s.inserted ? arrivingBpm(old, s.from) : map.bpmAt(static_cast<double>(s.from)), false};
        bool original = false;
        if (!s.inserted) {
            const TempoPoint& at = lastBefore(old, s.from + 1);
            original = at.pos == s.from && s.from > 0;
            first.ramp = at.ramp && (original || &at != &old.back());
        }
        if (!out.empty() && out.back().ramp && !sameNumber(arrivingBpm(old, arrival), first.bpm)) {
            // The glide was cut off: it ends right before the tempo jumps.
            if (out.back().pos < s.dest - 1) out.push_back({s.dest - 1, arrivingBpm(old, arrival - 1), false});
            else out.back().ramp = false;
        }
        if (original || out.empty() || out.back().ramp || first.ramp || !sameNumber(out.back().bpm, first.bpm)) out.push_back(first);
        arrival = s.inserted ? s.from : s.to();
        if (s.inserted) continue;
        for (const auto& t : old)
            if (t.pos > s.from && t.pos < s.to()) out.push_back({t.pos - s.from + s.dest, t.bpm, t.ramp});
    }
    return out;
}

std::vector<Meter> sliced(const std::vector<Meter>& old, const std::vector<Slice>& slices) {
    std::vector<Meter> out;
    for (const Slice& s : slices) {
        if (s.length == 0) continue;
        const Meter& at = lastBefore(old, s.inserted ? s.from : s.from + 1);
        const bool original = !s.inserted && at.pos == s.from && s.from > 0;
        if (original || out.empty() || out.back().num != at.num || out.back().den != at.den) out.push_back({s.dest, at.num, at.den});
        if (s.inserted) continue;
        for (const auto& m : old)
            if (m.pos > s.from && m.pos < s.to()) out.push_back({m.pos - s.from + s.dest, m.num, m.den});
    }
    return out;
}

std::vector<AutomationPoint> sliced(const std::vector<AutomationPoint>& old, const std::vector<Slice>& slices, const ValueScale& scale) {
    struct Entry { AutomationPoint point; bool added; };        // added: only marks where a slice begins or ends
    std::vector<Entry> all;
    const auto existsAt = [&](Tick pos) { return std::binary_search(old.begin(), old.end(), AutomationPoint{pos}, [](const auto& a, const auto& b) { return a.pos < b.pos; }); };
    for (const Slice& s : slices) {
        if (s.length == 0) continue;
        if (s.inserted) {
            const double value = s.from > 0 ? curvePart(old, s.from - 1, s.from, scale).back().value : old.front().value;
            all.push_back({{s.dest, value}, true});
            all.push_back({{s.dest + s.length, value}, true});
            continue;
        }
        const auto part = curvePart(old, s.from, s.to(), scale);
        for (std::size_t i = 0; i < part.size(); ++i) {
            const bool edge = i == 0 || i + 1 == part.size();
            AutomationPoint p = part[i];
            const bool added = edge && !existsAt(p.pos);
            p.pos += s.dest - s.from;
            // The end of a slice is a mark even when a point is there: that point begins the next slice.
            all.push_back({p, added || i + 1 == part.size()});
        }
    }

    // Leave out the marks that make no difference to the curve.
    for (std::size_t i = 0; i < all.size();) {
        const AutomationPoint& p = all[i].point;
        const AutomationPoint* before = i > 0 ? &all[i - 1].point : nullptr;
        const AutomationPoint* next = i + 1 < all.size() ? &all[i + 1].point : nullptr;
        const bool jump = next && next->pos == p.pos;
        const bool flat = (before || next) && (!before || sameNumber(before->value, p.value)) && (!next || sameNumber(next->value, p.value));
        const bool useless = flat || (jump && ((before && before->hold) || sameNumber(next->value, p.value)));
        if (all[i].added && useless) all.erase(all.begin() + static_cast<std::ptrdiff_t>(i));
        else ++i;
    }
    std::vector<AutomationPoint> out;
    for (const auto& e : all) out.push_back(e.point);
    return out;
}

std::vector<Cow<Clip>> sliced(Project& p, const TempoMap& tempo, const std::vector<Cow<Clip>>& old, const std::vector<Slice>& slices) {
    std::vector<Cow<Clip>> out;
    std::unordered_set<ClipId> used;
    for (const Slice& s : slices) {
        if (s.inserted) continue;
        for (const auto& c : old) {
            const Tick start = std::max(c->start, s.from), end = std::min(c->end(), s.to());
            if (start >= end) continue;
            const bool whole = start == c->start && end == c->end(), first = used.insert(c->id).second;
            if (whole && first && s.dest == s.from) {
                out.push_back(c);
                continue;
            }
            Clip part = whole ? *c : clipWindow(tempo, *c, start, end);
            part.start += s.dest - s.from;
            if (!first) renewIds(p, part);
            out.emplace_back(std::move(part));
        }
    }
    return out;
}

bool unchanged(const std::vector<Cow<Clip>>& a, const std::vector<Cow<Clip>>& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const auto& x, const auto& y) { return x.same(y); });
}
bool unchanged(const std::vector<AutomationPoint>& a, const std::vector<AutomationPoint>& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const auto& x, const auto& y) { return x.pos == y.pos && x.value == y.value && x.curve == y.curve && x.hold == y.hold; });
}

void rebuild(Project& p, const std::vector<Slice>& slices, const ScaleOf& scaleOf) {
    const TempoMap tempo(p);
    const auto rebuildTrack = [&](Cow<Track>& track) {
        if (auto clips = sliced(p, tempo, track->clips, slices); !unchanged(clips, track->clips)) track.edit().clips = std::move(clips);
        for (std::size_t i = 0; i < track->automation.size(); ++i) {
            const AutomationLane& lane = *track->automation[i];
            if (lane.points.empty()) continue;
            const Device* device = lane.target.device ? p.findDevice(lane.target.device) : nullptr;
            auto points = sliced(lane.points, slices, scaleOf ? scaleOf(device, lane.target.param) : ValueScale{});
            if (!unchanged(points, lane.points)) track.edit().automation[i].edit().points = std::move(points);
        }
    };
    for (auto& t : p.tracks) rebuildTrack(t);
    rebuildTrack(p.master);
    p.tempo = sliced(p.tempo, slices);
    p.meters = sliced(p.meters, slices);
}

// Markers behind the place move; sections that contain it grow.
void openMarkers(Project& p, Tick at, Tick length) {
    for (auto& m : p.markers) {
        if (m.length > 0 && m.pos < at && m.pos + m.length > at) m.length += length;
        if (m.pos >= at) m.pos += length;
    }
}

Result<void> checkGrowth(const Project& p, Tick length) {
    if (length > kMaxPosition - std::min(kMaxPosition, p.contentEnd())) return makeError("out_of_range", "The song would become longer than " + beatsText(kMaxPosition) + " beats.");
    return {};
}

}  // namespace

// ------------------------------------------------------------------------------------------- tempo
Result<void> setTempo(Project& p, Tick pos, double bpm, bool ramp) {
    if (const auto r = checkPosition(pos, "A tempo change"); !r) return r;
    if (!std::isfinite(bpm) || bpm <= 0.0) return makeError("invalid_params", "The tempo must be above 0.", "Tempos go from 10 to 999 BPM.");
    const TempoMap before(p);
    const TempoPoint point{pos, std::clamp(bpm, 10.0, 999.0), ramp};
    if (const auto it = findAt(p.tempo, pos); it != p.tempo.end()) *it = point;
    else p.tempo.push_back(point);
    sortByPos(p.tempo);
    keepAudioDurations(p, before);
    return {};
}

Result<void> moveTempo(Project& p, Tick from, Tick to) {
    const auto it = findAt(p.tempo, from);
    if (it == p.tempo.end()) return makeError("not_found", "There is no tempo change at beat " + beatsText(from) + ".", "Tempo changes are at beats " + positionsOf(p.tempo) + ".");
    if (from == 0) return makeError("not_possible", "The first tempo always starts at beat 0.", "Change its value, or add another tempo change.");
    if (to > kMaxPosition) return checkPosition(to, "A tempo change");
    to = std::max<Tick>(1, to);
    if (to == from) return {};
    const TempoMap before(p);
    TempoPoint moved = *it;
    moved.pos = to;
    p.tempo.erase(std::remove_if(p.tempo.begin(), p.tempo.end(), [&](const TempoPoint& t) { return t.pos == from || t.pos == to; }), p.tempo.end());
    p.tempo.push_back(moved);
    sortByPos(p.tempo);
    keepAudioDurations(p, before);
    return {};
}

Result<void> removeTempo(Project& p, Tick pos) {
    const auto it = findAt(p.tempo, pos);
    if (it == p.tempo.end()) return makeError("not_found", "There is no tempo change at beat " + beatsText(pos) + ".", "Tempo changes are at beats " + positionsOf(p.tempo) + ".");
    if (pos == 0) return makeError("not_possible", "The first tempo cannot be removed.", "Change its value instead.");
    const TempoMap before(p);
    p.tempo.erase(it);
    keepAudioDurations(p, before);
    return {};
}

// ------------------------------------------------------------------------------------------- meter
Result<Tick> setMeter(Project& p, Tick pos, int num, int den) {
    if (const auto r = checkPosition(pos, "A meter change"); !r) return r.error();
    if (num < 1 || num > 32 || (den != 1 && den != 2 && den != 4 && den != 8 && den != 16 && den != 32))
        return makeError("invalid_params", std::to_string(num) + "/" + std::to_string(den) + " is not a possible meter.", "Use 1 to 32 beats of 1, 2, 4, 8, 16 or 32.");
    const TempoMap map(p);
    const Meter meter{map.barStart(map.barIndexAt(pos)), num, den};
    if (const auto it = findAt(p.meters, meter.pos); it != p.meters.end()) *it = meter;
    else p.meters.push_back(meter);
    p.normalise();      // later changes go to the nearest bar line of the new meter
    return meter.pos;
}

Result<void> removeMeter(Project& p, Tick pos) {
    const auto it = findAt(p.meters, pos);
    if (it == p.meters.end()) return makeError("not_found", "There is no meter change at beat " + beatsText(pos) + ".", "Meter changes are at beats " + positionsOf(p.meters) + ".");
    if (pos == 0) return makeError("not_possible", "The first meter cannot be removed.", "Change it instead.");
    p.meters.erase(it);
    p.normalise();
    return {};
}

// ----------------------------------------------------------------------------------------- markers
Result<MarkerId> addMarker(Project& p, Tick pos, std::string name, Tick length, int color) {
    if (const auto r = checkPosition(pos, "A marker"); !r) return r.error();
    if (length < 0 || length > kMaxPosition) return makeError("out_of_range", "A section cannot be " + beatsText(length) + " beats long.", "Use 0 for a marker without length.");
    Marker m;
    m.id = p.makeId<MarkerId>();
    m.pos = pos;
    m.length = length;
    m.name = std::move(name);
    if (color < 0) {
        int uses[kMarkerColors] = {};
        for (const auto& other : p.markers)
            if (other.color >= 0 && other.color < kMarkerColors) ++uses[other.color];
        color = static_cast<int>(std::min_element(uses, uses + kMarkerColors) - uses);
    }
    m.color = std::min(color, 15);
    p.markers.push_back(m);
    sortByPos(p.markers);
    return m.id;
}

namespace {

Result<std::vector<Marker>::iterator> requireMarker(Project& p, MarkerId id) {
    const auto it = std::find_if(p.markers.begin(), p.markers.end(), [&](const Marker& m) { return m.id == id; });
    if (id && it != p.markers.end()) return it;
    std::string known;
    for (const auto& m : p.markers) known += (known.empty() ? "" : ", ") + m.id.str() + " \"" + m.name + "\"";
    return makeError("not_found", id ? "There is no marker " + id.str() + " in this song." : "No marker was given.", known.empty() ? "The song has no markers." : "Markers: " + known + ".");
}

}  // namespace

Result<void> setMarker(Project& p, MarkerId id, const MarkerChanges& changes) {
    const auto marker = requireMarker(p, id);
    if (!marker) return marker.error();
    Marker& m = **marker;
    if (changes.pos) m.pos = std::clamp<Tick>(*changes.pos, 0, kMaxPosition);
    if (changes.length) m.length = std::clamp<Tick>(*changes.length, 0, kMaxPosition);
    if (changes.name) m.name = *changes.name;
    if (changes.color) m.color = std::clamp(*changes.color, 0, 15);
    sortByPos(p.markers);
    return {};
}

Result<void> removeMarkers(Project& p, const std::vector<MarkerId>& ids) {
    if (ids.empty()) return makeError("invalid_params", "No markers were given.");
    for (const MarkerId id : ids)
        if (const auto marker = requireMarker(p, id); !marker) return marker.error();
    p.markers.erase(std::remove_if(p.markers.begin(), p.markers.end(), [&](const Marker& m) { return std::find(ids.begin(), ids.end(), m.id) != ids.end(); }), p.markers.end());
    return {};
}

// -------------------------------------------------------------------------------------------- time
Result<void> insertTime(Project& p, Tick at, Tick length, const ScaleOf& scaleOf) {
    if (const auto r = checkPosition(at, "Inserted time"); !r) return r;
    if (length < 1) return makeError("invalid_params", "The inserted time needs a length above 0.");
    if (const auto r = checkGrowth(p, length); !r) return r;
    rebuild(p, {{0, at, 0}, {at, length, at, true}, {at, kEndless, at + length}}, scaleOf);
    openMarkers(p, at, length);
    p.normalise();
    return {};
}

Result<void> deleteTime(Project& p, Tick start, Tick end, const ScaleOf& scaleOf) {
    if (const auto r = checkPosition(start, "Deleted time"); !r) return r;
    if (end <= start) return makeError("invalid_params", "The end of the range must lie behind its start.");
    end = std::min(end, kMaxPosition + 1);              // there is nothing behind that
    rebuild(p, {{0, start, 0}, {end, kEndless, start}}, scaleOf);

    const auto moved = [&](Tick t) { return t <= start ? t : std::max(start, t - (end - start)); };
    p.markers.erase(std::remove_if(p.markers.begin(), p.markers.end(), [&](const Marker& m) { return m.pos >= start && m.pos < end && m.pos + m.length <= end; }), p.markers.end());
    for (auto& m : p.markers) {
        const Tick last = moved(m.pos + m.length);
        m.pos = moved(m.pos);
        m.length = last - m.pos;
    }
    p.normalise();
    return {};
}

Result<void> duplicateTime(Project& p, Tick start, Tick end, int times, const ScaleOf& scaleOf) {
    if (const auto r = checkPosition(start, "Duplicated time"); !r) return r;
    if (end <= start || end > kMaxPosition) return makeError("invalid_params", "The end of the range must lie behind its start, and within the song.");
    if (times < 1 || times > 1000) return makeError("out_of_range", "Time can be repeated 1 to 1000 times, not " + std::to_string(times) + ".");
    const Tick length = end - start;
    if (length > kMaxPosition / times) return checkGrowth(p, kMaxPosition + 1);
    if (const auto r = checkGrowth(p, length * times); !r) return r;

    std::vector<Slice> slices;
    slices.push_back({0, end, 0});
    for (int i = 0; i < times; ++i) slices.push_back({start, length, end + i * length});
    slices.push_back({end, kEndless, end + times * length});
    rebuild(p, slices, scaleOf);

    std::vector<Marker> copies;
    for (const auto& m : p.markers)
        if (m.pos >= start && m.pos < end && m.pos + m.length <= end) copies.push_back(m);
    openMarkers(p, end, times * length);
    for (int i = 0; i < times; ++i)
        for (Marker m : copies) {
            m.id = p.makeId<MarkerId>();
            m.pos += (i + 1) * length;
            p.markers.push_back(std::move(m));
        }
    p.normalise();
    return {};
}

}  // namespace bitlody::edit
