#include "engine/graph/Notes.h"

#include <algorithm>
#include <limits>
#include <map>

namespace bitlody::engine {

namespace {

Event noteEvent(Event::Type type, std::uint8_t pitch, std::uint32_t id, int frame, float value = 0.0f) noexcept {
    Event e;
    e.type = type;
    e.pitch = pitch;
    e.frame = frame;
    e.value = value;
    e.noteId = id;
    return e;
}

float eventValue(int kind, int value) noexcept {
    if (kind != ControlPoint::pitchBend) return static_cast<float>(std::clamp(value, 0, 127)) / 127.0f;
    const int v = std::clamp(value, 0, 16383) - 8192;
    return static_cast<float>(v) / (v > 0 ? 8191.0f : 8192.0f);
}

int kindOf(const Event& e) noexcept {
    if (e.type == Event::Type::pitchBend) return ControlPoint::pitchBend;
    if (e.type == Event::Type::pressure) return ControlPoint::pressure;
    return e.pitch & 127;
}

bool isPedal(int kind) noexcept { return kind >= 64 && kind <= 69; }

// Pedals and wheels: when one of these is held while the keyboard moves on to another track, the first
// track still has to hear the release.
bool springsBack(int kind) noexcept { return kind == 1 || isPedal(kind) || kind == ControlPoint::pitchBend || kind == ControlPoint::pressure; }

// Collects the controller events of all clips of a track, which must be added in the order of their start.
struct ControlCompiler {
    const SongTime& time;
    double swing;
    std::map<int, std::vector<PlayControl>> lanes;      // by kind
    struct Ends { Tick first, last; };
    std::map<int, Ends> used;                           // by kind: first and last end of the clips that use it

    void emit(int kind, float value, Tick at) { lanes[kind].push_back({time.frameAt(swungTick(at, swing)), value}); }

    void add(const Clip& clip) {
        const auto& controls = clip.midi->controls;
        std::vector<int> kinds;
        for (const auto& c : controls)
            if (c.kind >= 0 && c.kind < kControlKinds && std::find(kinds.begin(), kinds.end(), c.kind) == kinds.end()) kinds.push_back(c.kind);
        for (const int kind : kinds) {
            const auto [ends, isNew] = used.try_emplace(kind, Ends{clip.end(), clip.end()});
            if (!isNew) ends->second.last = std::max(ends->second.last, clip.end());
        }
        // Bends and levels stay where a clip left them while its last notes fade away. The next clip starts
        // from neutral, unless it overlaps the clip that moved the controller.
        for (const auto& [kind, ends] : used)
            if (ends.first <= clip.start && ends.last <= clip.start) emit(kind, neutralControl(kind), clip.start);
        if (kinds.empty()) return;

        // The same windows as in visitClipNotes() in Model.h.
        const bool looping = clip.loop && clip.loopLength > 0;
        const Tick span = looping ? clip.loopLength : clip.offset + clip.length;
        const Tick firstOffset = looping ? floorMod(clip.offset, span) : clip.offset;
        for (Tick base = clip.start - firstOffset; base < clip.end(); base += span) {
            const Tick from = std::max(clip.start, base), to = std::min(clip.end(), base + span);
            for (const int kind : kinds) {
                float value = neutralControl(kind);
                for (const auto& c : controls) {
                    if (base + c.pos > from) break;
                    if (c.kind == kind) value = eventValue(kind, c.value);
                }
                emit(kind, value, from);
            }
            for (const auto& c : controls) {
                const Tick at = base + c.pos;
                if (at >= to) break;
                if (at > from && c.kind >= 0 && c.kind < kControlKinds) emit(c.kind, eventValue(c.kind, c.value), at);
            }
            if (!looping) break;
        }
        for (const int kind : kinds)
            if (isPedal(kind)) emit(kind, neutralControl(kind), clip.end());
    }
};

// Sorts, keeps the last value on each frame and drops repeated values.
void tidy(std::vector<PlayControl>& points, float resting) {
    std::stable_sort(points.begin(), points.end(), [](const auto& a, const auto& b) { return a.frame < b.frame; });
    std::vector<PlayControl> out;
    for (std::size_t i = 0; i < points.size(); ++i) {
        if (i + 1 < points.size() && points[i + 1].frame == points[i].frame) continue;
        if (points[i].value != (out.empty() ? resting : out.back().value)) out.push_back(points[i]);
    }
    points = std::move(out);
}

}  // namespace

float neutralControl(int kind) noexcept {
    if (kind == 7) return 100.0f / 127.0f;                                      // volume
    if (kind == 8 || kind == 10 || (kind >= 70 && kind <= 79)) return 64.0f / 127.0f;    // balance, pan, sound controllers
    if (kind == 11) return 1.0f;                                                // expression
    return 0.0f;
}

bool chanceAllows(const PlayNote& note, std::uint32_t pass) noexcept {
    if (note.chance >= 100) return true;
    std::uint64_t h = (static_cast<std::uint64_t>(note.id) << 32) ^ (static_cast<std::uint64_t>(note.tick) * 0x9E3779B97F4A7C15ull) ^ (static_cast<std::uint64_t>(pass) * 0xC2B2AE3D27D4EB4Full);
    h = (h ^ (h >> 30)) * 0xBF58476D1CE4E5B9ull;
    h = (h ^ (h >> 27)) * 0x94D049BB133111EBull;
    h ^= h >> 31;
    return h % 100 < note.chance;
}

std::shared_ptr<const NoteTimeline> compileNotes(const Track& track, const SongTime& time, double swing) {
    auto out = std::make_shared<NoteTimeline>();
    ControlCompiler controls{time, swing, {}, {}};
    for (const auto& ref : track.clips) {
        const Clip& clip = *ref;
        if (clip.muted || clip.type != ClipType::midi) continue;
        visitClipNotes(clip, [&](const Note& n, Tick at, Tick length) {
            if (n.muted || n.chance == 0) return;
            PlayNote p;
            p.start = time.frameAt(swungTick(at, swing));
            p.end = std::max(p.start + 1, time.frameAt(swungTick(at + length, swing)));
            p.tick = at;
            p.id = n.id.value;
            p.clip = clip.id.value;
            p.pitch = n.pitch;
            p.velocity = n.velocity;
            p.chance = n.chance;
            out->notes.push_back(p);
        });
        controls.add(clip);
    }
    std::sort(out->notes.begin(), out->notes.end(), [](const PlayNote& a, const PlayNote& b) {
        if (a.start != b.start) return a.start < b.start;
        if (a.pitch != b.pitch) return a.pitch < b.pitch;
        return a.id != b.id ? a.id < b.id : a.clip < b.clip;
    });
    out->reach.reserve(out->notes.size());
    for (const auto& n : out->notes) out->reach.push_back(out->reach.empty() ? n.end : std::max(out->reach.back(), n.end));
    for (auto& [kind, points] : controls.lanes) {
        tidy(points, neutralControl(kind));
        if (!points.empty()) out->lanes.push_back({kind, std::move(points)});
    }
    return out->notes.empty() && out->lanes.empty() ? nullptr : out;
}

// ------------------------------------------------------------------------------------------- playing
std::array<float, kControlKinds> NotePlayer::restingControls() noexcept {
    std::array<float, kControlKinds> values{};
    for (int k = 0; k < kControlKinds; ++k) values[static_cast<std::size_t>(k)] = neutralControl(k);
    return values;
}

int NotePlayer::play(const NoteTimeline* timeline, const Segment& segment, bool chase, EventBuffer& out) noexcept {
    if (segment.jump || (wasPlaying_ && !segment.playing)) {
        for (int i = 0; i < soundingCount_; ++i) out.add(noteEvent(Event::Type::noteOff, sounding_[static_cast<std::size_t>(i)].pitch, sounding_[static_cast<std::size_t>(i)].id, 0));
        soundingCount_ = 0;
        resync_ = true;
    }
    if (resync_) sync(segment.playing ? timeline : nullptr, segment.song, out);
    resync_ = false;
    wasPlaying_ = segment.playing;
    if (!segment.playing) return 0;

    // Ends come before starts, so that a repeated note is released before it is struck again.
    const std::int64_t end = segment.song + segment.frames;
    for (int i = 0; i < soundingCount_;) {
        Sounding& s = sounding_[static_cast<std::size_t>(i)];
        if (s.end >= end) {
            ++i;
            continue;
        }
        out.add(noteEvent(Event::Type::noteOff, s.pitch, s.id, static_cast<int>(std::max<std::int64_t>(0, s.end - segment.song))));
        s = sounding_[static_cast<std::size_t>(--soundingCount_)];
    }
    if (timeline == nullptr) return 0;

    for (const auto& lane : timeline->lanes) {
        auto p = std::lower_bound(lane.points.begin(), lane.points.end(), segment.song, [](const PlayControl& c, std::int64_t f) { return c.frame < f; });
        for (; p != lane.points.end() && p->frame < end; ++p) sendControl(lane.kind, p->value, static_cast<int>(p->frame - segment.song), out);
    }

    int started = 0;
    const auto& notes = timeline->notes;
    const auto first = std::lower_bound(notes.begin(), notes.end(), segment.song, [](const PlayNote& n, std::int64_t f) { return n.start < f; });
    const auto play = [&](const PlayNote& n) {
        if (!chanceAllows(n, segment.pass)) return;
        start(n, segment, out);
        ++started;
    };
    if (chase && segment.jump)
        for (auto i = first - notes.begin(); i-- > 0 && timeline->reach[static_cast<std::size_t>(i)] > segment.song;)
            if (notes[static_cast<std::size_t>(i)].end > segment.song) play(notes[static_cast<std::size_t>(i)]);
    for (auto n = first; n != notes.end() && n->start < end; ++n) play(*n);
    return started;
}

void NotePlayer::start(const PlayNote& note, const Segment& segment, EventBuffer& out) noexcept {
    // When there is no room to remember the note or to announce it, it stays silent: better than hanging.
    const bool endsHere = note.end < segment.song + segment.frames;
    if (!endsHere && soundingCount_ == kMaxSounding) return;
    const int at = static_cast<int>(std::max<std::int64_t>(0, note.start - segment.song));
    if (!out.add(noteEvent(Event::Type::noteOn, note.pitch, note.id, at, static_cast<float>(note.velocity) / 127.0f))) return;
    if (endsHere) out.add(noteEvent(Event::Type::noteOff, note.pitch, note.id, static_cast<int>(note.end - segment.song)));
    else sounding_[static_cast<std::size_t>(soundingCount_++)] = {note.end, note.id, note.clip, note.pitch};
}

void NotePlayer::sync(const NoteTimeline* timeline, std::int64_t position, EventBuffer& out) noexcept {
    std::size_t next = 0;
    for (int kind = 0; kind < kControlKinds; ++kind) {
        float value = neutralControl(kind);
        if (timeline != nullptr && next < timeline->lanes.size() && timeline->lanes[next].kind == kind) {
            const auto& points = timeline->lanes[next++].points;
            const auto after = std::lower_bound(points.begin(), points.end(), position, [](const PlayControl& c, std::int64_t f) { return c.frame < f; });
            if (after != points.begin()) value = (after - 1)->value;
        }
        sendControl(kind, value, 0, out);
    }
}

void NotePlayer::sendControl(int kind, float value, int frame, EventBuffer& out) noexcept {
    float& sent = sent_[static_cast<std::size_t>(kind)];
    if (sent == value) return;
    Event e;
    e.type = kind == ControlPoint::pitchBend ? Event::Type::pitchBend : kind == ControlPoint::pressure ? Event::Type::pressure : Event::Type::control;
    e.pitch = static_cast<std::uint8_t>(kind < 128 ? kind : 0);
    e.frame = frame;
    e.value = value;
    if (out.add(e)) sent = value;
}

void NotePlayer::adopt(const NoteTimeline* timeline, std::int64_t position) noexcept {
    resync_ = true;
    for (int i = 0; i < soundingCount_; ++i) {
        Sounding& s = sounding_[static_cast<std::size_t>(i)];
        s.end = position;       // not found: ends now
        if (timeline == nullptr) continue;
        const auto& notes = timeline->notes;
        auto n = std::lower_bound(notes.begin(), notes.end(), position, [](const PlayNote& p, std::int64_t f) { return p.start < f; }) - notes.begin();
        while (n-- > 0 && timeline->reach[static_cast<std::size_t>(n)] > position) {
            const PlayNote& p = notes[static_cast<std::size_t>(n)];
            if (p.end <= position || p.id != s.id || p.clip != s.clip || p.pitch != s.pitch) continue;
            s.end = p.end;
            break;
        }
    }
}

int NotePlayer::live(const LiveRouting& routing, const LiveEvent* events, int count, std::uint32_t focus, int from, int frames, EventBuffer& out) noexcept {
    int started = 0;
    for (int i = 0; i < count; ++i) {
        const LiveEvent& e = events[i];
        if (e.event.frame < from || e.event.frame >= from + frames) continue;
        Event event = e.event;
        event.frame -= from;
        event.noteId = 0;
        if (e.track == LiveEvent::kReleaseAuditioned || e.track == LiveEvent::kReleaseLive) {
            releaseKeys(e.track == LiveEvent::kReleaseLive ? held_ : auditioned_, event.frame, out);
            continue;
        }
        const bool auditioned = e.track == routing.track, mine = auditioned || routing.accepts(e, focus);
        Keys& keys = e.track == LiveEvent::kByRouting ? held_ : auditioned_;
        bool& down = keys[event.pitch & 127u];
        switch (event.type) {
            case Event::Type::noteOn:
                if (!mine) break;
                if (down) {
                    out.add(noteEvent(Event::Type::noteOff, event.pitch, 0, event.frame));
                    down = false;
                    --heldCount_;
                }
                if (!out.add(event)) break;
                down = true;
                ++heldCount_;
                ++started;
                break;
            case Event::Type::noteOff:
                if (!down || (!auditioned && e.track != LiveEvent::kByRouting)) break;
                down = false;
                --heldCount_;
                out.add(event);
                break;
            case Event::Type::allNotesOff:
            case Event::Type::allSoundOff:
                if (!mine) break;
                releaseKeys(held_, event.frame, out);
                releaseKeys(auditioned_, event.frame, out);
                out.add(event);
                break;
            case Event::Type::control:
            case Event::Type::pitchBend:
            case Event::Type::pressure: {
                const int kind = kindOf(event);
                bool& touched = touched_[static_cast<std::size_t>(kind)];
                if (!mine && !(touched && e.track == LiveEvent::kByRouting)) break;
                touched = springsBack(kind) && event.value != neutralControl(kind);
                out.add(event);
                break;
            }
        }
    }
    return started;
}

void NotePlayer::releaseKeys(Keys& keys, int frame, EventBuffer& out) noexcept {
    for (std::size_t pitch = 0; pitch < keys.size(); ++pitch) {
        if (!keys[pitch]) continue;
        keys[pitch] = false;
        --heldCount_;
        out.add(noteEvent(Event::Type::noteOff, static_cast<std::uint8_t>(pitch), 0, frame));
    }
}

void NotePlayer::forget() noexcept {
    soundingCount_ = heldCount_ = 0;
    held_.fill(false);
    auditioned_.fill(false);
    touched_.fill(false);
    for (int k = 0; k < kControlKinds; ++k)
        if (sent_[static_cast<std::size_t>(k)] != neutralControl(k)) sent_[static_cast<std::size_t>(k)] = std::numeric_limits<float>::quiet_NaN();
    resync_ = true;
}

}  // namespace bitlody::engine
