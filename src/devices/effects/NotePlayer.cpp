#include "devices/effects/NotePlayer.h"

#include <algorithm>

namespace bitlody::fx {

namespace {

constexpr std::size_t idx(int i) noexcept { return static_cast<std::size_t>(i); }

Event eventOf(Event::Type type, const NotePlayer::Note& note, std::int64_t frame, float value) noexcept {
    Event e;
    e.type = type;
    e.pitch = note.pitch;
    e.channel = note.channel;
    e.frame = static_cast<std::int32_t>(std::max<std::int64_t>(0, frame));
    e.value = value;
    e.noteId = note.noteId;
    return e;
}

}  // namespace

bool NotePlayer::add(const Note& note) noexcept {
    if (waitingCount_ == kMaxWaiting) return false;
    int i = waitingCount_++;
    for (; i > 0 && waiting_[idx(i - 1)].start > note.start; --i) waiting_[idx(i)] = waiting_[idx(i - 1)];
    waiting_[idx(i)] = note;
    waiting_[idx(i)].held = note.end == kOpen;
    return true;
}

void NotePlayer::release(std::uint32_t press, std::int64_t time) noexcept {
    const auto lift = [&](Note& n) {
        if (n.press == press && n.end == kOpen) n.end = std::max(n.start + 1, time + n.offset);
    };
    for (int i = 0; i < waitingCount_; ++i) lift(waiting_[idx(i)]);
    for (int i = 0; i < soundingCount_; ++i) lift(sounding_[idx(i)]);
}

void NotePlayer::shorten(std::uint32_t press, std::int64_t length) noexcept {
    for (int i = 0; i < waitingCount_; ++i) {
        Note& n = waiting_[idx(i)];
        if (n.press == press && n.end != kOpen) n.end = std::min(n.end, n.start + std::max<std::int64_t>(1, length));
    }
}

void NotePlayer::cut(std::int64_t time, bool songOnly) noexcept {
    int kept = 0;
    for (int i = 0; i < waitingCount_; ++i) {
        Note n = waiting_[idx(i)];
        if (!songOnly || n.noteId != 0) {
            if (n.start >= time) continue;
            n.end = std::min(n.end, time);
        }
        waiting_[idx(kept++)] = n;
    }
    waitingCount_ = kept;
    for (int i = 0; i < soundingCount_; ++i) {
        Note& n = sounding_[idx(i)];
        if (!songOnly || n.noteId != 0) n.end = std::min(n.end, time);
    }
}

void NotePlayer::finish(int index, std::int64_t time, EventBuffer& out, std::int64_t from) noexcept {
    out.add(eventOf(Event::Type::noteOff, sounding_[idx(index)], time - from, 0.0f));
    sounding_[idx(index)] = sounding_[idx(--soundingCount_)];
}

void NotePlayer::start(const Note& note, EventBuffer& out, std::int64_t from) noexcept {
    for (int i = 0; i < soundingCount_; ++i) {
        const Note& other = sounding_[idx(i)];
        if (other.pitch != note.pitch || other.channel != note.channel) continue;
        if (note.yields && other.held) return;
        finish(i, note.start, out, from);
        break;
    }
    if (soundingCount_ == kMaxSounding || !out.add(eventOf(Event::Type::noteOn, note, note.start - from, note.velocity))) return;
    sounding_[idx(soundingCount_++)] = note;
}

void NotePlayer::play(EventBuffer& out, std::int64_t from, int frames) noexcept {
    // In the order of time, and ends before starts: events of the same frame keep the order in which they are added.
    const std::int64_t until = from + frames;
    int started = 0;
    for (;;) {
        int next = -1;
        for (int i = 0; i < soundingCount_; ++i)
            if (sounding_[idx(i)].end < until && (next < 0 || sounding_[idx(i)].end < sounding_[idx(next)].end)) next = i;
        const bool starts = started < waitingCount_ && waiting_[idx(started)].start < until;
        if (next >= 0 && (!starts || sounding_[idx(next)].end <= waiting_[idx(started)].start)) finish(next, sounding_[idx(next)].end, out, from);
        else if (starts) start(waiting_[idx(started++)], out, from);
        else break;
    }
    if (started > 0) {
        std::move(waiting_.begin() + started, waiting_.begin() + waitingCount_, waiting_.begin());
        waitingCount_ -= started;
    }
}

}  // namespace bitlody::fx
