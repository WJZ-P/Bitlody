// Editing operations on automation lanes.
#include "core/Automation.h"
#include "core/Edit.h"

#include <algorithm>
#include <cmath>

namespace bitlody::edit {

namespace {

using Points = std::vector<AutomationPoint>;

double toNormal(const ValueScale& s, double plain) { return s.toNormal ? s.toNormal(plain) : plain; }
double fromNormal(const ValueScale& s, double normal) { return s.fromNormal ? s.fromNormal(normal) : normal; }

bool posLess(const AutomationPoint& a, const AutomationPoint& b) noexcept { return a.pos < b.pos; }
bool sameValue(double a, double b) noexcept { return std::abs(a - b) <= 1.0e-9 * std::max({1.0, std::abs(a), std::abs(b)}); }

// Index of the first point behind a position.
std::size_t firstAfter(const Points& points, Tick pos) {
    return static_cast<std::size_t>(std::upper_bound(points.begin(), points.end(), pos, [](Tick t, const AutomationPoint& p) { return t < p.pos; }) - points.begin());
}
// Index of the first point at or behind a position.
std::size_t firstFrom(const Points& points, Tick pos) {
    return static_cast<std::size_t>(std::lower_bound(points.begin(), points.end(), pos, [](const AutomationPoint& p, Tick t) { return p.pos < t; }) - points.begin());
}

// Cuts the segment from `a` to `b` at a position between them and returns the point there. `a` is changed so
// that both parts together look like the whole. This is exact: with k = exp(5 curve), bendCurve() is a
// function of the kind t / (t + k (1 - t)), and its parts are of the same kind with k / d and d.
AutomationPoint cutSegment(AutomationPoint& a, const AutomationPoint& b, Tick pos, const ValueScale& scale) {
    AutomationPoint cut{pos, a.value, 0.0, a.hold};
    if (a.hold) return cut;
    const double t = static_cast<double>(pos - a.pos) / static_cast<double>(b.pos - a.pos);
    const double from = toNormal(scale, a.value), to = toNormal(scale, b.value);
    cut.value = fromNormal(scale, from + (to - from) * bendCurve(t, a.curve));
    const double curve = std::clamp(a.curve, -1.0, 1.0);
    if (curve != 0.0) {
        cut.curve = std::log(t + std::exp(5.0 * curve) * (1.0 - t)) / 5.0;
        a.curve = curve - cut.curve;
    }
    return cut;
}

// Of more than two points at one position only the first and the last can be heard.
void dropHidden(Points& points) {
    Points out;
    out.reserve(points.size());
    for (const auto& p : points) {
        if (out.size() >= 2 && out[out.size() - 1].pos == p.pos && out[out.size() - 2].pos == p.pos) out.back() = p;
        else out.push_back(p);
    }
    points = std::move(out);
}

// Mixer parameters have ranges that core knows; those of devices are up to the caller.
double limited(const ParamRef& target, double v) noexcept {
    if (target.device) return v;
    if (target.param == "pan") return std::clamp(v, -1.0, 1.0);
    if (target.param == "mute") return v >= 0.5 ? 1.0 : 0.0;
    return std::clamp(v, kSilenceDb, 12.0);
}

Result<void> checkPoint(const AutomationPoint& p) {
    if (!std::isfinite(p.value) || !std::isfinite(p.curve)) return makeError("invalid_params", "The value and curve of an automation point must be numbers.");
    if (p.pos < 0 || p.pos > kMaxPosition) return makeError("out_of_range", "An automation point cannot be at beat " + beatsText(p.pos) + ".");
    return {};
}

AutomationPoint cleaned(AutomationPoint p, const ParamRef& target) noexcept {
    p.value = limited(target, p.value);
    p.curve = std::clamp(p.curve, -1.0, 1.0);
    return p;
}

// Checks a list of indices. Returns one flag per point.
Result<std::vector<bool>> flagged(const Points& points, const std::vector<int>& indices) {
    if (indices.empty()) return makeError("invalid_params", "No automation points were given.");
    std::vector<bool> flags(points.size(), false);
    for (const int i : indices) {
        if (i < 0 || static_cast<std::size_t>(i) >= points.size())
            return makeError("out_of_range", "The lane has no point " + std::to_string(i) + ".", points.empty() ? "It is empty." : "Its points are numbered 0 to " + std::to_string(points.size() - 1) + ".");
        flags[static_cast<std::size_t>(i)] = true;
    }
    return flags;
}

}  // namespace

// ------------------------------------------------------------------------------------------- lanes
Result<LaneId> ensureLane(Project& p, TrackId id, const ParamRef& target) {
    const auto track = requireTrack(p, id);
    if (!track) return track.error();
    const Track& t = **track;
    const std::string where = t.id.str() + " \"" + t.name + "\"";
    if (target.device) {
        const Track* owner = nullptr;
        if (const auto device = requireDevice(p, target.device, &owner); !device) return device.error();
        if (owner != &t) return makeError("not_possible", "Device " + target.device.str() + " is not on track " + where + ".", "It is on " + owner->id.str() + " \"" + owner->name + "\".");
        if (target.param.empty()) return makeError("invalid_params", "Which parameter of the device should be automated?");
    } else if (target.param != "volume" && target.param != "pan" && target.param != "mute") {
        const bool isSend = std::any_of(t.sends.begin(), t.sends.end(), [&](const Send& s) { return target.param == "send:" + s.target.str(); });
        if (!isSend) return makeError("not_found", "Track " + where + " has no mixer parameter \"" + target.param + "\".", "Use volume, pan, mute, or send:<return track id> for an existing send. For a device parameter give the device too.");
    }
    for (const auto& l : t.automation)
        if (l->target == target) return l->id;

    AutomationLane lane;
    lane.id = p.makeId<LaneId>();
    lane.target = target;
    const LaneId result = lane.id;
    p.editTrack(id)->automation.emplace_back(std::move(lane));
    return result;
}

Result<void> removeLane(Project& p, LaneId id) {
    const Track* owner = nullptr;
    if (const auto lane = requireLane(p, id, &owner); !lane) return lane.error();
    auto& lanes = p.editTrack(owner->id)->automation;
    lanes.erase(std::remove_if(lanes.begin(), lanes.end(), [&](const auto& l) { return l->id == id; }), lanes.end());
    return {};
}

// ------------------------------------------------------------------------------------------ points
Result<int> addPoint(Project& p, LaneId id, const AutomationPoint& point) {
    const auto lane = requireLane(p, id);
    if (!lane) return lane.error();
    if (const auto r = checkPoint(point); !r) return r.error();
    const AutomationPoint added = cleaned(point, (*lane)->target);
    Points& points = p.editLane(id)->points;
    const auto same = std::equal_range(points.begin(), points.end(), added, posLess);
    const auto at = points.insert(points.erase(same.first, same.second), added);
    return static_cast<int>(at - points.begin());
}

Result<int> addPointOnCurve(Project& p, LaneId id, Tick pos, const ValueScale& scale) {
    const auto lane = requireLane(p, id);
    if (!lane) return lane.error();
    if (const auto r = checkPoint(AutomationPoint{pos}); !r) return r.error();
    if ((*lane)->points.empty()) return makeError("not_possible", "The lane has no points yet, so there is no curve to put one on.", "Add a point with a value.");
    const std::size_t after = firstAfter((*lane)->points, pos);
    if (after > 0 && (*lane)->points[after - 1].pos == pos) return static_cast<int>(after) - 1;

    Points& points = p.editLane(id)->points;
    AutomationPoint added{pos};
    if (after == 0) added.value = points.front().value;
    else if (after == points.size()) added.value = points.back().value;
    else added = cutSegment(points[after - 1], points[after], pos, scale);
    points.insert(points.begin() + static_cast<std::ptrdiff_t>(after), added);
    return static_cast<int>(after);
}

Result<std::vector<int>> movePoints(Project& p, LaneId id, const std::vector<int>& indices, Tick ticks, double normal, const ValueScale& scale) {
    const auto lane = requireLane(p, id);
    if (!lane) return lane.error();
    const auto selected = flagged((*lane)->points, indices);
    if (!selected) return selected.error();
    if (!std::isfinite(normal)) return makeError("invalid_params", "The change of value must be a number.");

    AutomationLane& edited = *p.editLane(id);
    Points& points = edited.points;
    Tick first = kMaxPosition, last = 0;
    double low = 1.0, high = 0.0;
    const auto normalOf = [&](const AutomationPoint& q) { return std::clamp(toNormal(scale, q.value), 0.0, 1.0); };
    for (std::size_t i = 0; i < points.size(); ++i) {
        if (!(*selected)[i]) continue;
        first = std::min(first, points[i].pos);
        last = std::max(last, points[i].pos);
        low = std::min(low, normalOf(points[i]));
        high = std::max(high, normalOf(points[i]));
    }
    ticks = std::clamp(ticks, -first, std::max<Tick>(0, kMaxPosition - last));
    normal = std::clamp(normal, -low, 1.0 - high);

    struct Entry { AutomationPoint point; bool moved; };
    std::vector<Entry> entries;
    for (std::size_t i = 0; i < points.size(); ++i) {
        AutomationPoint q = points[i];
        if ((*selected)[i]) {
            q.pos += ticks;
            if (normal != 0.0) q.value = limited(edited.target, fromNormal(scale, std::clamp(normalOf(q) + normal, 0.0, 1.0)));
        } else if (q.pos >= first + ticks && q.pos <= last + ticks && (q.pos < first || q.pos > last)) {
            continue;       // covered now
        }
        entries.push_back({q, static_cast<bool>((*selected)[i])});
    }
    std::stable_sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.point.pos < b.point.pos; });

    std::vector<int> result;
    points.clear();
    for (const auto& e : entries) {
        if (e.moved) result.push_back(static_cast<int>(points.size()));
        points.push_back(e.point);
    }
    return result;
}

Result<void> removePoints(Project& p, LaneId id, const std::vector<int>& indices) {
    const auto lane = requireLane(p, id);
    if (!lane) return lane.error();
    const auto selected = flagged((*lane)->points, indices);
    if (!selected) return selected.error();
    Points& points = p.editLane(id)->points;
    Points rest;
    for (std::size_t i = 0; i < points.size(); ++i)
        if (!(*selected)[i]) rest.push_back(points[i]);
    points = std::move(rest);
    return {};
}

Result<void> replacePoints(Project& p, LaneId id, Tick start, Tick end, Points added, const ValueScale& scale) {
    const auto lane = requireLane(p, id);
    if (!lane) return lane.error();
    if (start < 0 || end < start) return makeError("invalid_params", "The end of the range must not lie before its start, and the start not before 0.");
    for (auto& q : added) {
        if (const auto r = checkPoint(q); !r) return r;
        if (q.pos < start || q.pos > end) return makeError("out_of_range", "The point at beat " + beatsText(q.pos) + " lies outside of the range to replace.", "The range goes from beat " + beatsText(start) + " to " + beatsText(end) + ".");
        q = cleaned(q, (*lane)->target);
    }
    std::stable_sort(added.begin(), added.end(), posLess);

    const Points old = (*lane)->points;
    const std::size_t from = firstFrom(old, start), to = firstAfter(old, end);     // [from, to) is replaced
    Points result(old.begin(), old.begin() + static_cast<std::ptrdiff_t>(from));
    if (!added.empty()) {
        if (from > 0) {
            // The old curve arrives at the range with the value it had there, then the new one starts.
            AutomationPoint& before = result.back();
            AutomationPoint arrival{start, before.value};
            if (from < old.size()) arrival.value = old[from].pos == start ? old[from].value : cutSegment(before, old[from], start, scale).value;
            if (added.front().pos > start) added.insert(added.begin(), AutomationPoint{start, added.front().value});
            if (!before.hold && !sameValue(arrival.value, added.front().value)) result.push_back(arrival);
        }
        if (to < old.size()) {
            // The old curve goes on behind the range with the value it had there.
            AutomationPoint departure{end, old[to].value};
            if (to > 0) {
                AutomationPoint before = old[to - 1];
                departure = before.pos == end ? before : cutSegment(before, old[to], end, scale);
            }
            if (added.back().pos < end) added.push_back(AutomationPoint{end, added.back().value});
            if (sameValue(added.back().value, departure.value)) added.back() = departure;
            else added.push_back(departure);
        }
        result.insert(result.end(), added.begin(), added.end());
    }
    result.insert(result.end(), old.begin() + static_cast<std::ptrdiff_t>(to), old.end());
    dropHidden(result);
    p.editLane(id)->points = std::move(result);
    return {};
}

// ------------------------------------------------------------------------------------------ curves
Points curvePart(const Points& points, Tick start, Tick end, const ValueScale& scale) {
    if (points.empty() || end < start) return {};
    const std::size_t from = firstAfter(points, start), to = firstFrom(points, end);

    AutomationPoint first{start, points.front().value};
    if (from > 0) {
        AutomationPoint before = points[from - 1];
        if (before.pos == start) first = before;
        else if (from == points.size()) first.value = before.value;
        else first = cutSegment(before, points[from], start, scale);
    }
    Points out{first};
    if (end == start) return out;

    for (std::size_t i = from; i < to; ++i) out.push_back(points[i]);
    AutomationPoint last{end, out.back().value};
    if (to < points.size() && !out.back().hold) last.value = points[to].pos == end ? points[to].value : cutSegment(out.back(), points[to], end, scale).value;
    out.push_back(last);
    return out;
}

Points simplified(const Points& points, double tolerance, const ValueScale& scale) {
    const std::size_t count = points.size();
    if (count < 3 || !(tolerance >= 0.0)) return points;
    std::vector<double> value(count);
    for (std::size_t i = 0; i < count; ++i) value[i] = toNormal(scale, points[i].value);

    // Bent segments, steps and jumps stay as they are. Between them only points on straight lines are left out.
    std::vector<bool> keep(count, false);
    keep.front() = keep.back() = true;
    for (std::size_t i = 0; i + 1 < count; ++i)
        if (points[i].hold || points[i].curve != 0.0 || points[i].pos == points[i + 1].pos) keep[i] = keep[i + 1] = true;

    std::vector<std::pair<std::size_t, std::size_t>> spans;
    for (std::size_t i = 0, last = 0; i < count; ++i)
        if (keep[i]) {
            if (i > last + 1) spans.emplace_back(last, i);
            last = i;
        }
    while (!spans.empty()) {        // Ramer-Douglas-Peucker with the vertical distance
        const auto [a, b] = spans.back();
        spans.pop_back();
        const double slope = (value[b] - value[a]) / static_cast<double>(points[b].pos - points[a].pos);
        double worst = tolerance + 1.0e-12;
        std::size_t split = 0;
        for (std::size_t i = a + 1; i < b; ++i) {
            const double distance = std::abs(value[a] + slope * static_cast<double>(points[i].pos - points[a].pos) - value[i]);
            if (distance > worst) {
                worst = distance;
                split = i;
            }
        }
        if (split == 0) continue;
        keep[split] = true;
        if (split > a + 1) spans.emplace_back(a, split);
        if (b > split + 1) spans.emplace_back(split, b);
    }

    Points out;
    double held = 0.0;              // normalised value of the last point that was kept
    for (std::size_t i = 0; i < count; ++i) {
        if (!keep[i]) continue;
        // A step to (nearly) the same value changes nothing.
        if (!out.empty() && out.back().hold && points[i].hold && std::abs(value[i] - held) <= tolerance) continue;
        out.push_back(points[i]);
        held = value[i];
    }
    return out;
}

Result<int> simplifyPoints(Project& p, LaneId id, double tolerance, const ValueScale& scale) {
    const auto lane = requireLane(p, id);
    if (!lane) return lane.error();
    if (!std::isfinite(tolerance) || tolerance < 0.0) return makeError("invalid_params", "The tolerance must be a number from 0 to 1.", "0.01 keeps the curve within 1 % of the range of the parameter.");
    Points fewer = simplified((*lane)->points, tolerance, scale);
    const int removed = static_cast<int>((*lane)->points.size() - fewer.size());
    if (removed > 0) p.editLane(id)->points = std::move(fewer);
    return removed;
}

}  // namespace bitlody::edit
