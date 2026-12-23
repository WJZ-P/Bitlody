#include "ui/arrange/Rows.h"

#include "ui/arrange/SongIndex.h"

#include <algorithm>
#include <initializer_list>
#include <iterator>
#include <utility>

namespace bitlody::ui::arrange {

float Rows::heightOf(const Track& track) noexcept { return track.height > 0 ? std::clamp(static_cast<float>(track.height), kLeast, kMost) : kTrack; }

float Rows::laneHeight(LaneId id) const {
    const auto it = laneHeights_.find(id);
    return it != laneHeights_.end() ? it->second : kLane;
}

void Rows::setLaneHeight(LaneId id, float height) {
    height = std::clamp(height, kLeast, kMost);
    laneHeights_[id] = height;
    for (Row& r : wanted_)
        if (r.kind == Row::Kind::lane && r.lane == id && r.full > 0.0f) {
            r.full = height;
            if (const auto it = bodies_.find(key(r)); it != bodies_.end()) it->second.height.snap(height);
        }
    layOut();
}

void Rows::add(Row row, bool grows) {
    const auto [it, isNew] = bodies_.try_emplace(key(row));
    Body& body = it->second;
    body.used = true;
    if (isNew) body.height.snap(grows ? 0.0f : row.full);
    if (direct) body.height.snap(row.full);
    else body.height.set(row.full);
    wanted_.push_back(std::move(row));
}

void Rows::update(const SongIndex& index, const Project* proposed) {
    const Project& p = index.song();
    const bool first = wanted_.empty();

    // Tracks of the proposal come behind the track that they follow there.
    std::unordered_map<TrackId, std::vector<const Track*>> extra;
    if (proposed != nullptr) {
        TrackId last;
        for (const auto& t : proposed->tracks) {
            if (index.track(t->id) != nullptr) last = t->id;
            else extra[last].push_back(&*t);
        }
    }

    std::vector<std::uint64_t> order;
    for (const auto& t : p.tracks) order.push_back(key(t->id));
    std::unordered_map<std::uint64_t, float> before;                    // where things are now, when the order changes
    if (!first && order != order_)
        for (const Row& r : rows_) before[key(r)] = r.y();
    order_ = std::move(order);

    for (auto& [k, body] : bodies_) body.used = false;
    wanted_.clear();
    struct Above { int depth; bool hidden; };       // what a group means for its members
    std::unordered_map<TrackId, Above> groups;
    int shown = 0;
    const auto addProposed = [&](TrackId after, int depth) {
        const auto it = extra.find(after);
        if (it == extra.end()) return;
        for (const Track* t : it->second) {
            Row r;
            r.kind = Row::Kind::proposed;
            r.track = t->id;
            r.depth = depth;
            r.odd = shown++ % 2 != 0;
            r.full = kTrack;
            add(r, true);
        }
    };
    const auto addTrack = [&](const Track& t, int at, int depth, bool hidden) {
        Row r;
        r.track = t.id;
        r.index = at;
        r.depth = depth;
        r.odd = !hidden && shown++ % 2 != 0;
        r.full = hidden ? 0.0f : heightOf(t);
        add(r, hidden);
        for (const auto& lane : t.automation) {
            Row l = r;
            l.kind = Row::Kind::lane;
            l.lane = lane->id;
            l.full = hidden || !lane->visible ? 0.0f : laneHeight(lane->id);
            add(l, !first);
        }
    };
    addProposed({}, 0);
    for (std::size_t i = 0; i < p.tracks.size(); ++i) {
        const Track& t = *p.tracks[i];
        const auto up = groups.find(t.parent);
        const Above above = up != groups.end() ? up->second : Above{0, false};
        if (t.type == TrackType::group) groups[t.id] = {above.depth + 1, above.hidden || t.folded};
        addTrack(t, static_cast<int>(i), above.depth, above.hidden);
        addProposed(t.id, above.depth);
    }
    addTrack(*p.master, -1, 0, false);

    for (auto it = bodies_.begin(); it != bodies_.end();) it = it->second.used ? std::next(it) : bodies_.erase(it);
    layOut();
    if (!before.empty()) {
        for (Row& r : rows_) {
            const auto old = before.find(key(r));
            if (old == before.end() || r.carried) continue;
            Body& body = bodies_[key(r)];
            body.aside.snap(0.0f);
            body.shift.snap(old->second - r.top);
            body.shift.set(0.0f);
            r.shift = body.shift;
            sliding_ |= r.shift != 0.0f;
        }
    }
}

void Rows::layOut() {
    rows_.clear();
    places_.clear();
    sliding_ = false;
    float y = 0.0f, full = 0.0f;
    for (const Row& w : wanted_) {
        full += w.full;
        const Body& body = bodies_[key(w)];
        const float h = std::max(0.0f, body.height.value());
        if (h < 0.5f && w.full == 0.0f) continue;
        Row r = w;
        r.top = y;
        r.height = h;
        r.carried = carried_.count(r.track) > 0;
        r.shift = r.carried ? carriedBy_ : body.shift + body.aside;
        sliding_ |= r.shift != 0.0f;
        y += h;
        places_[key(r)] = static_cast<int>(rows_.size());
        rows_.push_back(r);
    }
    height_ = y;
    full_ = full;
}

bool Rows::step(double dt, bool still) {
    bool moved = false;
    for (auto& [k, body] : bodies_) {
        for (Spring* s : {&body.height, &body.shift, &body.aside}) {
            if (!s->moving()) continue;
            moved = true;
            if (still) s->snap(s->target());
            else s->step(dt);
        }
    }
    if (moved) layOut();
    return moved;
}

void Rows::settle() { step(0.0, true); }

float Rows::carry(const std::unordered_set<TrackId>& tracks, float by, const std::vector<TrackId>& order) {
    carried_ = tracks;
    carriedBy_ = by;
    // Where every track would be, with its lanes; the master stays the last one.
    std::unordered_map<TrackId, float> heights, tops;
    for (const Row& r : wanted_) heights[r.track] += r.full;
    float y = 0.0f, gap = -1.0f;
    for (const TrackId id : order) {
        if (gap < 0.0f && tracks.count(id) > 0) gap = y;
        tops[id] = y;
        y += heights[id];
    }
    float now = 0.0f;
    TrackId last;
    float aside = 0.0f;
    for (const Row& r : wanted_) {
        if (r.track != last) {
            const auto it = tops.find(r.track);
            aside = it != tops.end() ? it->second - now : 0.0f;
            last = r.track;
        }
        bodies_[key(r)].aside.set(tracks.count(r.track) > 0 ? 0.0f : aside);
        now += r.full;
    }
    layOut();
    return std::max(0.0f, gap);
}

void Rows::putDown() {
    for (const Row& r : rows_)
        if (r.carried) {
            Spring& shift = bodies_[key(r)].shift;
            shift.snap(carriedBy_);
            shift.set(0.0f);
        }
    carried_.clear();
    carriedBy_ = 0.0f;
    for (auto& [k, body] : bodies_) body.aside.set(0.0f);
    layOut();
}

int Rows::firstBelow(float y) const noexcept {
    return static_cast<int>(std::upper_bound(rows_.begin(), rows_.end(), y, [](float at, const Row& r) { return at < r.bottom(); }) - rows_.begin());
}

const Row* Rows::at(float y) const noexcept {
    if (y < 0.0f) return nullptr;
    const int i = firstBelow(y);
    return i < static_cast<int>(rows_.size()) ? &rows_[static_cast<std::size_t>(i)] : nullptr;
}

const Row* Rows::find(TrackId id) const noexcept {
    const auto it = places_.find(key(id));
    return it != places_.end() ? &rows_[static_cast<std::size_t>(it->second)] : nullptr;
}

const Row* Rows::find(LaneId id) const noexcept {
    const auto it = places_.find(key(id));
    return it != places_.end() ? &rows_[static_cast<std::size_t>(it->second)] : nullptr;
}

float Rows::restingTop(const Row& row) const noexcept {
    float y = 0.0f;
    for (const Row& w : wanted_) {
        if (key(w) == key(row)) break;
        y += w.full;
    }
    return y;
}

}  // namespace bitlody::ui::arrange
