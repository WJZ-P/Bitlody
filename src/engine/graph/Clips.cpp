#include "engine/graph/Clips.h"
#include "core/AudioTime.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>

namespace bitlody::engine {

namespace {

constexpr double kSoftIn = 0.0007, kSoftOut = 0.0027;       // seconds

// Song frames in, frames of the source out.
double sourcePosition(const PlayClip& c, std::int64_t frame, double tick, float* seam = nullptr, double ticksPerFrame = 0.0, const SincKernel** kernel = nullptr) noexcept {
    if (c.timing) {
        const double local = std::max(0.0, tick - c.origin);
        const double phase = loopPhase(local, c.period);
        if (c.period > 0 && seam && ticksPerFrame > 0) {
            // Smooth discontinuities at internal repeats only. Keep the initial attack.
            const double width = std::min(0.05 * static_cast<double>(c.period), 0.001 * c.timing->sampleRate * ticksPerFrame);
            const double edge = std::min(local >= c.period ? phase : width, static_cast<double>(c.period) - phase);
            *seam = static_cast<float>(std::clamp(edge / width, 0.0, 1.0));
        }
        std::size_t interval;
        const double mapped = warpTick(c.warp, phase, false, &interval);
        if (kernel && interval < c.warpKernels.size()) *kernel = c.warpKernels[interval];
        const double frames = c.source.followsTempo ? mapped * c.source.perTick
            : (c.timing->map.ticksToSeconds(c.origin + mapped) - c.originSeconds) * c.timing->sampleRate * c.source.step;
        return c.source.position + frames;
    }
    return c.source.followsTempo ? c.source.position + (tick - c.startTick) * c.source.perTick : c.source.position + static_cast<double>(frame - c.start) * c.source.step;
}

float fadeCurve(std::int64_t done, std::int64_t length, bool straight) noexcept {
    const float x = static_cast<float>(done) / static_cast<float>(length);
    return straight ? x : std::sin(x * 0.5f * std::numbers::pi_v<float>);       // equal power
}

// Reads frames [from, from + frames) of a clip without gain; at most kGrid frames.
// Ticks are given for the first frame and per frame.
void readClip(const PlayClip& c, std::int64_t from, int frames, double tick, double ticksPerFrame, float* l, float* r) noexcept {
    const AudioData& audio = *c.source.audio;
    const std::int64_t size = audio.frames();
    const float* left = audio.channel(0);
    const float* right = audio.channel(1);
    if (c.kernel == nullptr && !c.timing) {
        const std::int64_t direction = c.source.step < 0.0 ? -1 : 1;
        std::int64_t at = std::llround(c.source.position) + (from - c.start) * direction;
        for (int i = 0; i < frames; ++i, at += direction) {
            const bool inside = at >= 0 && at < size;
            l[i] = inside ? left[at] : 0.0f;
            r[i] = inside ? right[at] : 0.0f;
        }
        return;
    }
    const double first = sourcePosition(c, from, tick);
    const double step = c.source.followsTempo ? ticksPerFrame * c.source.perTick : c.source.step;
    std::array<float, SincKernel::kMaxTaps> weights;
    for (int i = 0; i < frames; ++i) {
        float seam = 1.0f;
        const auto* kernel = c.kernel;
        const double at = c.timing ? sourcePosition(c, from + i, tick + ticksPerFrame * i, &seam, ticksPerFrame, &kernel) : first + step * i;
        if (!kernel) {
            const auto index = std::llround(at);
            const bool inside = index >= 0 && index < size;
            l[i] = inside ? seam * left[index] : 0.0f;
            r[i] = inside ? seam * right[index] : 0.0f;
            continue;
        }
        const double whole = std::floor(at);
        const auto index = static_cast<std::int64_t>(whole);
        if (index < -kernel->taps() || index > size + kernel->taps()) {
            l[i] = r[i] = 0.0f;
            continue;
        }
        kernel->weights(at - whole, weights.data());
        l[i] = seam * kernel->apply(weights.data(), left, size, index);
        r[i] = right == left ? l[i] : seam * kernel->apply(weights.data(), right, size, index);
    }
}

// Adds [song, song + frames) to l/r; at most kGrid frames. Clips that began before `join` fade in from
// there. runningOnly: leave out clips that would only begin now.
void mixClips(const ClipTimeline& t, std::int64_t song, int frames, double tick, double endTick, std::int64_t join, bool runningOnly, float* l, float* r) noexcept {
    const std::int64_t end = song + frames;
    const double ticksPerFrame = (endTick - tick) / frames;
    std::array<float, kGrid> a, b;
    auto i = std::lower_bound(t.clips.begin(), t.clips.end(), end, [](const PlayClip& c, std::int64_t f) { return c.start < f; }) - t.clips.begin();
    while (i-- > 0 && t.reach[static_cast<std::size_t>(i)] > song) {
        const PlayClip& c = t.clips[static_cast<std::size_t>(i)];
        if (c.end <= song || !c.source.audio || (runningOnly && c.start >= song)) continue;
        const std::int64_t from = std::max(song, c.start), to = std::min(end, c.end);
        const int n = static_cast<int>(to - from), offset = static_cast<int>(from - song);
        readClip(c, from, n, tick + ticksPerFrame * offset, ticksPerFrame, a.data(), b.data());

        const bool fadingIn = c.fadeIn > 0 && from < c.start + c.fadeIn, fadingOut = c.fadeOut > 0 && to > c.end - c.fadeOut;
        const bool joining = c.start < join && from < join + ClipPlayer::kJoin;
        for (int k = 0; k < n; ++k) {
            float g = c.gain;
            if (fadingIn || fadingOut || joining) {
                const std::int64_t at = from + k;
                if (at < c.start + c.fadeIn) g *= fadeCurve(at - c.start, c.fadeIn, c.softIn);
                if (at > c.end - c.fadeOut) g *= fadeCurve(c.end - at, c.fadeOut, c.softOut);
                if (joining && at < join + ClipPlayer::kJoin) g *= static_cast<float>(at - join) / static_cast<float>(ClipPlayer::kJoin);
            }
            l[offset + k] += a[static_cast<std::size_t>(k)] * g;
            r[offset + k] += b[static_cast<std::size_t>(k)] * g;
        }
    }
}

// Does b go on in the source exactly where a stops, as the two halves of a split clip do?
bool continues(const PlayClip& a, const PlayClip& b) noexcept {
    if (a.end != b.start || a.fadeOut > 0 || b.fadeIn > 0 || a.source.audio != b.source.audio || a.gain != b.gain || a.source.followsTempo != b.source.followsTempo) return false;
    if (a.source.followsTempo ? a.source.perTick != b.source.perTick : std::abs(a.source.step - b.source.step) > 1.0e-9) return false;
    return std::abs(sourcePosition(a, a.end, a.endTick) - sourcePosition(b, b.start, b.startTick)) < 1.5;
}

}  // namespace

void ClipTimeline::finish(double sampleRate) {
    const auto byStart = [](const PlayClip& a, const PlayClip& b) { return a.start < b.start; };
    std::stable_sort(clips.begin(), clips.end(), byStart);
    reach.clear();
    for (auto& c : clips) {
        reach.push_back(reach.empty() ? c.end : std::max(reach.back(), c.end));
        // A short fast interval needs a lower cutoff, but applying that filter to the whole
        // recording would darken the unchanged parts. Resolve every kernel before playback.
        const auto kernel = [&](double speed) -> const SincKernel* {
            const double step = std::abs(c.source.step) * speed;
            if (!c.source.followsTempo && std::abs(step - 1.0) < 1.0e-9 && !c.period) return nullptr;
            return &SincKernel::forSpeed(step);
        };
        c.kernel = kernel(1.0);
        c.warpKernels.clear();
        AudioAnchor last;
        for (const auto& point : c.warp) {
            c.warpKernels.push_back(kernel(static_cast<double>(point.source - last.source) / static_cast<double>(point.at - last.at)));
            last = point;
        }
    }

    // An edge in the middle of a recording gets a very short fade against clicks. Not where the recording
    // itself begins or ends, so that a drum loop keeps its first attack, and not where a clip was split.
    std::vector<bool> smoothStart(clips.size()), smoothEnd(clips.size());
    for (std::size_t i = 0; i < clips.size(); ++i) {
        PlayClip at;
        at.start = clips[i].end;
        const auto [first, last] = std::equal_range(clips.begin(), clips.end(), at, byStart);
        for (auto next = first; next != last; ++next)
            if (continues(clips[i], *next)) smoothEnd[i] = smoothStart[static_cast<std::size_t>(next - clips.begin())] = true;
    }
    for (std::size_t i = 0; i < clips.size(); ++i) {
        PlayClip& c = clips[i];
        if (!c.source.audio) continue;
        const bool backwards = (c.source.followsTempo ? c.source.perTick : c.source.step) < 0.0;
        const double size = static_cast<double>(c.source.audio->frames()), begin = sourcePosition(c, c.start, c.startTick), end = sourcePosition(c, c.end, c.endTick);
        const bool startsInside = backwards ? begin < size - 1.5 : begin > 0.5, endsInside = backwards ? end > 0.5 : end < size - 1.5;
        if (c.fadeIn <= 0 && startsInside && !smoothStart[i]) {
            c.fadeIn = std::max<std::int64_t>(1, std::llround(kSoftIn * sampleRate));
            c.softIn = true;
        }
        if (c.fadeOut <= 0 && endsInside && !smoothEnd[i]) {
            c.fadeOut = std::max<std::int64_t>(1, std::llround(kSoftOut * sampleRate));
            c.softOut = true;
        }
    }
}

void ClipPlayer::play(const ClipTimeline* timeline, const Block& block, const Segment& segment, float* l, float* r) noexcept {
    if (running_ && (segment.jump || !segment.playing)) keepTail(timeline, *block.time);
    running_ = segment.playing;
    if (segment.jump) join_ = segment.song;
    if (segment.playing && timeline != nullptr) {
        for (int i = 0; i < segment.sliceCount; ++i) {
            const Slice& s = block.slices[static_cast<std::size_t>(segment.firstSlice + i)];
            const int at = s.offset - segment.offset;
            mixClips(*timeline, s.song, s.frames, s.tick, s.endTick, join_, false, l + at, r + at);
        }
    }
    next_ = segment.song + (segment.playing ? segment.frames : 0);
    const int n = std::min(segment.frames, kJoin - tailAt_);
    for (int i = 0; i < n; ++i, ++tailAt_) {
        l[i] += tailL_[static_cast<std::size_t>(tailAt_)];
        r[i] += tailR_[static_cast<std::size_t>(tailAt_)];
    }
}

void ClipPlayer::keepTail(const ClipTimeline* timeline, const SongTime& time) noexcept {
    tailL_.fill(0.0f);
    tailR_.fill(0.0f);
    tailAt_ = 0;
    if (timeline == nullptr) return;
    mixClips(*timeline, next_, kJoin, time.tickAt(next_), time.tickAt(next_ + kJoin), join_, true, tailL_.data(), tailR_.data());
    for (std::size_t i = 0; i < static_cast<std::size_t>(kJoin); ++i) {
        const float g = 1.0f - static_cast<float>(i) / static_cast<float>(kJoin);
        tailL_[i] *= g;
        tailR_[i] *= g;
    }
}

void ClipPlayer::adopt(const ClipTimeline* before, const SongTime& timeBefore, std::int64_t position) noexcept {
    if (!running_) return;
    keepTail(before, timeBefore);
    join_ = next_ = position;
}

bool anyClipAt(const ClipTimeline* timeline, std::int64_t song, std::int64_t frames) noexcept {
    if (timeline == nullptr) return false;
    auto i = std::lower_bound(timeline->clips.begin(), timeline->clips.end(), song + frames, [](const PlayClip& c, std::int64_t f) { return c.start < f; }) - timeline->clips.begin();
    while (i-- > 0 && timeline->reach[static_cast<std::size_t>(i)] > song)
        if (timeline->clips[static_cast<std::size_t>(i)].end > song) return true;
    return false;
}

}  // namespace bitlody::engine
