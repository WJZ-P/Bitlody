#pragma once
// The rows of the arrangement from top to bottom: tracks, the automation lanes below them, the master, and tracks
// that a pending proposal would add. Heights glide when a group is folded or a lane opens, and rows slide to their
// new place when the order changes. Positions count from the top of the first row; scrolling comes on top of that.
#include "core/Model.h"
#include "ui/Anim.h"

#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace bitlody::ui::arrange {

class SongIndex;

struct Row {
    enum class Kind { track, lane, proposed };      // proposed: a track that only the proposal has
    Kind kind = Kind::track;
    TrackId track;
    LaneId lane;
    int index = -1;                                 // of the track in Project::tracks; -1: the master or a proposed track
    int depth = 0;                                  // so many groups around it
    bool odd = false;                               // every second track has another shade
    float top = 0.0f, height = 0.0f;                // as they are now
    float full = 0.0f;                              // the height when it has arrived
    float shift = 0.0f;                             // still on the way from its old place, or carried by the mouse
    bool carried = false;

    float y() const noexcept { return top + shift; }
    float bottom() const noexcept { return top + height; }
    bool isTrack() const noexcept { return kind == Kind::track; }
};

class Rows {
public:
    static constexpr float kTrack = 46.0f, kLeast = 24.0f, kMost = 320.0f;      // heights of tracks: usual, smallest, largest
    static constexpr float kLane = 54.0f;
    static float heightOf(const Track& track) noexcept;

    void update(const SongIndex& index, const Project* proposed);       // after a change of the song or the proposal
    bool step(double dt, bool still);                                   // true while rows move
    bool direct = false;                            // heights change at once: somebody is dragging an edge
    void settle();                                  // everything arrives

    const std::vector<Row>& all() const noexcept { return rows_; }
    float height() const noexcept { return height_; }                   // of all rows
    float fullHeight() const noexcept { return full_; }                 // the same when nothing moves any more
    int firstBelow(float y) const noexcept;                             // index of the first row that ends below y; all().size() when there is none
    const Row* at(float y) const noexcept;                              // null: above or below all rows
    const Row* find(TrackId id) const noexcept;
    const Row* find(LaneId id) const noexcept;
    float restingTop(const Row& row) const noexcept;                    // where the row will be when nothing moves any more

    // ---- While tracks are dragged somewhere else: they stay `by` away from their places, right under the pointer, and
    // the others stand as they will when the tracks have this order. Returns where the carried ones are going to be.
    float carry(const std::unordered_set<TrackId>& tracks, float by, const std::vector<TrackId>& order);
    void putDown();                                 // everything glides to where it belongs
    bool isCarrying() const noexcept { return !carried_.empty(); }
    bool isSliding() const noexcept { return sliding_; }                // some row is not where its top says

    float laneHeight(LaneId id) const;
    void setLaneHeight(LaneId id, float height);    // for this session; the song does not keep it

private:
    struct Body {                                   // what goes on living when the list of rows is made again
        Spring height{0.0f, 0.16f, 0.9f}, shift{0.0f, 0.14f, 0.9f}, aside{0.0f, 0.14f, 0.9f};
        bool used = false;
    };
    static std::uint64_t key(TrackId id) noexcept { return id.value; }
    static std::uint64_t key(LaneId id) noexcept { return (std::uint64_t{1} << 32) | id.value; }
    static std::uint64_t key(const Row& row) noexcept { return row.kind == Row::Kind::lane ? key(row.lane) : key(row.track); }
    void add(Row row, bool grows);
    void layOut();

    std::vector<Row> wanted_;                       // all of them, also those that are folded away
    std::vector<Row> rows_;                         // the ones that can be seen
    std::unordered_map<std::uint64_t, Body> bodies_;
    std::unordered_map<std::uint64_t, int> places_;                     // index in rows_
    std::unordered_map<LaneId, float> laneHeights_;
    std::vector<std::uint64_t> order_;
    std::unordered_set<TrackId> carried_;
    float carriedBy_ = 0.0f;
    bool sliding_ = false;
    float height_ = 0.0f, full_ = 0.0f;
};

}  // namespace bitlody::ui::arrange
