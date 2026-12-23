#include "engine/graph/Transport.h"

namespace bitlody::engine {

void Transport::adopt(const SongTime& time, const LoopFrames& loop) noexcept {
    if (time_ != &time) {
        if (time_ != nullptr && playing_) {
            const double at = time_->tickAt(song_), from = time_->tickAt(origin_);
            song_ = time.frameAt(at);
            origin_ = time.frameAt(from);
        } else {
            song_ = time.frameAt(tick_);
        }
        resync_ = true;
        time_ = &time;
    }
    loop_ = loop;
    if (cameFromLoop_ > 0) cameFromLoop_ = loop.enabled ? loop.end - loop.start : 0;
}

void Transport::locate(double tick) noexcept {
    tick_ = tick;
    song_ = origin_ = time_->frameAt(tick);
    cameFromLoop_ = 0;
    pass_ = 0;
    jump_ = playing_;
}

void Transport::play() noexcept {
    if (playing_) return;
    playing_ = jump_ = true;
    origin_ = song_;
    cameFromLoop_ = 0;
    pass_ = 0;
}

void Transport::stop() noexcept {
    if (!playing_) return;
    tick_ = time_->tickAt(song_);
    playing_ = jump_ = false;
}

double Transport::tickArriving(int latency) const noexcept {
    if (!playing_) return tick_;
    Segment now;
    now.playing = true;
    now.origin = origin_;
    now.loop = cameFromLoop_;
    return time_->tickAt(now.arriving(song_, latency));
}

int Transport::advance(int frames, Block& block) noexcept {
    frames = std::min(frames, kMaxBlock);
    block.time = time_;
    block.segmentCount = block.sliceCount = 0;
    int done = 0;
    while (done < frames && block.segmentCount < Block::kMaxSegments && block.sliceCount < Block::kMaxSlices) {
        const bool looping = playing_ && loop_.enabled && song_ < loop_.end;
        const int wanted = looping ? static_cast<int>(std::min<std::int64_t>(frames - done, loop_.end - song_)) : frames - done;

        Segment& segment = block.segments[static_cast<std::size_t>(block.segmentCount++)];
        segment = {};
        segment.offset = done;
        segment.playing = playing_;
        segment.jump = jump_;
        segment.song = song_;
        segment.origin = origin_;
        segment.loop = cameFromLoop_;
        segment.pass = pass_;
        segment.firstSlice = block.sliceCount;

        double tick = playing_ ? time_->tickAt(song_) : tick_;
        while (segment.frames < wanted && block.sliceCount < Block::kMaxSlices) {
            Slice& slice = block.slices[static_cast<std::size_t>(block.sliceCount++)];
            slice.offset = done + segment.frames;
            slice.song = playing_ ? song_ + segment.frames : song_;
            const int inGrid = playing_ ? static_cast<int>(floorMod(slice.song, kGrid)) : 0;
            slice.toGrid = kGrid - inGrid;
            slice.grid = inGrid == 0 || (segment.frames == 0 && (jump_ || resync_));
            slice.frames = std::min(slice.toGrid, wanted - segment.frames);
            slice.tick = tick;
            slice.bpm = time_->map.bpmAt(tick);
            if (playing_) tick = time_->tickAt(slice.song + slice.frames);
            slice.endTick = tick;
            segment.frames += slice.frames;
            ++segment.sliceCount;
        }
        jump_ = resync_ = false;
        done += segment.frames;
        if (!playing_) continue;
        song_ += segment.frames;
        if (looping && song_ == loop_.end) {
            song_ = origin_ = loop_.start;
            cameFromLoop_ = loop_.end - loop_.start;
            ++pass_;
            jump_ = true;
        }
    }
    block.frames = done;
    return done;
}

}  // namespace bitlody::engine
