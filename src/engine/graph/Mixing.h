#pragma once
// Small pieces of the signal path: sums, levels, click-free gain changes, latency compensation.
// Everything here runs on the audio thread; only the constructor of CompDelay allocates.
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

namespace bitlody::engine {

// The graph works in blocks of at most kMaxBlock frames. Built-in devices and automation run in steps of
// at most kGrid frames whose borders are multiples of kGrid in SONG time, so that a render and live
// playback with any buffer size split the music in the same places and sound the same.
inline constexpr int kMaxBlock = 1024;
inline constexpr int kGrid = 128;

inline constexpr float kQuiet = 1.0e-5f;     // -100 dBFS: treated as silence when deciding what may sleep

inline void clearAudio(float* a, int frames) noexcept { std::memset(a, 0, static_cast<std::size_t>(frames) * sizeof(float)); }
inline void copyAudio(const float* from, float* to, int frames) noexcept { std::memmove(to, from, static_cast<std::size_t>(frames) * sizeof(float)); }
inline void addAudio(const float* from, float* to, int frames) noexcept { for (int i = 0; i < frames; ++i) to[i] += from[i]; }

// Largest absolute sample. Infinity when there is a NaN or an infinity in the signal. Works on the bit
// patterns, which compilers turn into vector code without being allowed to reorder float arithmetic.
inline float peakOf(const float* a, int frames) noexcept {
    std::int32_t top = 0;
    for (int i = 0; i < frames; ++i) top = std::max(top, std::bit_cast<std::int32_t>(a[i]) & 0x7fffffff);
    return top >= 0x7f800000 ? std::numeric_limits<float>::infinity() : std::bit_cast<float>(top);
}

inline float energyOf(const float* a, int frames) noexcept {
    float s0 = 0, s1 = 0, s2 = 0, s3 = 0;
    int i = 0;
    for (; i + 4 <= frames; i += 4) {
        s0 += a[i] * a[i];
        s1 += a[i + 1] * a[i + 1];
        s2 += a[i + 2] * a[i + 2];
        s3 += a[i + 3] * a[i + 3];
    }
    for (; i < frames; ++i) s0 += a[i] * a[i];
    return s0 + s1 + s2 + s3;
}

// A gain that moves to its target in a straight line and then stays exactly there. The value depends
// only on the number of frames since the target was set, never on how they were split into blocks.
class GainRamp {
public:
    void snap(float value) noexcept { from_ = to_ = value; position_ = length_ = 0; }
    void glide(float target, int frames) noexcept {
        if (target == to_) return;
        from_ = value();
        to_ = target;
        position_ = 0;
        length_ = std::max(1, frames);
    }
    float target() const noexcept { return to_; }
    float value() const noexcept { return at(0); }
    bool moving() const noexcept { return position_ < length_; }
    void advance(int frames) noexcept { position_ = std::min(length_, position_ + frames); }
    float next() noexcept { const float v = value(); advance(1); return v; }

    // out = in * gain. In place is fine.
    void apply(const float* in, float* out, int frames) noexcept {
        const int ramp = std::min(frames, length_ - position_);
        for (int i = 0; i < ramp; ++i) out[i] = in[i] * at(i);
        const float g = to_;
        if (g == 0.0f) clearAudio(out + ramp, frames - ramp);
        else if (g == 1.0f) { if (in != out) copyAudio(in + ramp, out + ramp, frames - ramp); }
        else for (int i = ramp; i < frames; ++i) out[i] = in[i] * g;
        advance(frames);
    }

private:
    float at(int ahead) const noexcept {
        const int p = position_ + ahead;
        return p < length_ ? from_ + (to_ - from_) * (static_cast<float>(p) / static_cast<float>(length_)) : to_;
    }
    float from_ = 0.0f, to_ = 0.0f;
    int position_ = 0, length_ = 0;
};

// Hides the step in a signal whose source was exchanged: the difference between the last old and the
// first new sample is added to the new signal and faded out.
class Splice {
public:
    static constexpr int kFrames = 256;
    void arm() noexcept { armed_ = true; }
    // For a step of known size: a part of the signal ends (its last sample) or begins (minus its first one).
    void add(float l, float r) noexcept {
        const float g = static_cast<float>(left_) / static_cast<float>(kFrames);    // of a fade that is still going on
        stepL_ = stepL_ * g + l;
        stepR_ = stepR_ * g + r;
        left_ = kFrames;
    }
    // The signal so far is over. What follows begins by itself, so only the old one is faded out.
    void finish() noexcept { add(lastL_, lastR_); }
    void reset() noexcept { armed_ = false; left_ = 0; lastL_ = lastR_ = 0.0f; }
    bool busy() const noexcept { return armed_ || left_ > 0; }
    void process(float* l, float* r, int frames) noexcept {
        if (frames <= 0) return;
        if (armed_) {
            armed_ = false;
            stepL_ = lastL_ - l[0];
            stepR_ = lastR_ - r[0];
            left_ = kFrames;
        }
        const int n = std::min(frames, left_);
        for (int i = 0; i < n; ++i) {
            const float g = static_cast<float>(left_ - i) / static_cast<float>(kFrames);
            l[i] += stepL_ * g;
            r[i] += stepR_ * g;
        }
        left_ -= n;
        lastL_ = l[frames - 1];
        lastR_ = r[frames - 1];
    }

private:
    bool armed_ = false;
    int left_ = 0;
    float lastL_ = 0, lastR_ = 0, stepL_ = 0, stepR_ = 0;
};

// Delays a stereo signal by a whole number of frames, to line up paths with different plug-in latencies.
// A new delay takes effect once enough of the signal has been recorded, and then with a short crossfade,
// so that inserting a plug-in with latency somewhere in the song leaves no hole in the other tracks.
class CompDelay {
public:
    explicit CompDelay(int longestDelay) {
        std::size_t n = 2048;
        while (n < static_cast<std::size_t>(longestDelay) + 2 * static_cast<std::size_t>(kMaxBlock)) n *= 2;
        l_.assign(n, 0.0f);
        r_.assign(n, 0.0f);
    }
    int longestDelay() const noexcept { return static_cast<int>(l_.size()) - kMaxBlock; }
    int delay() const noexcept { return target_; }
    bool quiet() const noexcept { return silent_ >= std::max(delay_, target_) && fade_ == 0; }

    void setDelay(int frames, bool smooth) noexcept {
        if (fade_ > 0) {        // the last change is still fading: jump to its end
            delay_ = target_;
            fade_ = 0;
        }
        target_ = std::clamp(frames, 0, longestDelay());
        if (!smooth || quiet()) delay_ = target_;
    }
    void clear() noexcept {
        std::fill(l_.begin(), l_.end(), 0.0f);
        std::fill(r_.begin(), r_.end(), 0.0f);
        delay_ = target_;
        fade_ = 0;
        recorded_ = silent_ = longestDelay();
    }
    // Another signal comes through from now on. Its delay takes effect smoothly, as in a new line.
    void restart() noexcept {
        delay_ = target_ = fade_ = 0;
        recorded_ = silent_ = 0;
    }
    // Takes over the signal of a line that became too short.
    void continueFrom(const CompDelay& old) noexcept {
        const std::size_t n = std::min(old.l_.size(), l_.size());
        for (std::size_t i = 1; i <= n; ++i) {
            l_[(write_ - i) & (l_.size() - 1)] = old.l_[(old.write_ - i) & (old.l_.size() - 1)];
            r_[(write_ - i) & (r_.size() - 1)] = old.r_[(old.write_ - i) & (old.r_.size() - 1)];
        }
        delay_ = target_ = old.fade_ > 0 ? old.target_ : old.delay_;
        fade_ = 0;
        recorded_ = std::min(old.recorded_, static_cast<int>(n) - kMaxBlock);
        silent_ = std::min(old.silent_, static_cast<int>(n) - kMaxBlock);
    }

    // At most kMaxBlock frames. In place is fine.
    void process(const float* inL, const float* inR, float* outL, float* outR, int frames) noexcept {
        const bool silent = peakOf(inL, frames) == 0.0f && peakOf(inR, frames) == 0.0f;
        write(l_, inL, frames);
        write(r_, inR, frames);
        recorded_ = std::min(recorded_ + frames, longestDelay());
        silent_ = silent ? std::min(silent_ + frames, longestDelay()) : 0;
        if (fade_ == 0 && delay_ != target_ && recorded_ - frames >= target_) fade_ = kFade;
        read(l_, outL, frames);
        read(r_, outR, frames);
        write_ += static_cast<std::size_t>(frames);
        if (fade_ > 0) {
            fade_ = std::max(0, fade_ - frames);
            if (fade_ == 0) delay_ = target_;
        }
    }

private:
    static constexpr int kFade = 256;

    void write(std::vector<float>& ring, const float* in, int frames) const noexcept {
        const std::size_t mask = ring.size() - 1, at = write_ & mask, first = std::min(static_cast<std::size_t>(frames), ring.size() - at);
        std::memcpy(ring.data() + at, in, first * sizeof(float));
        std::memcpy(ring.data(), in + first, (static_cast<std::size_t>(frames) - first) * sizeof(float));
    }
    void read(const std::vector<float>& ring, float* out, int frames) const noexcept {
        const std::size_t mask = ring.size() - 1, at = (write_ - static_cast<std::size_t>(delay_)) & mask, first = std::min(static_cast<std::size_t>(frames), ring.size() - at);
        std::memcpy(out, ring.data() + at, first * sizeof(float));
        std::memcpy(out + first, ring.data(), (static_cast<std::size_t>(frames) - first) * sizeof(float));
        if (fade_ == 0) return;
        for (int i = 0; i < frames; ++i) {
            const float g = std::min(1.0f, static_cast<float>(kFade - fade_ + i) / static_cast<float>(kFade));
            out[i] += (ring[(write_ + static_cast<std::size_t>(i) - static_cast<std::size_t>(target_)) & mask] - out[i]) * g;
        }
    }

    std::vector<float> l_, r_;
    std::size_t write_ = 0;
    int delay_ = 0, target_ = 0, fade_ = 0;
    int recorded_ = 0;      // frames of real signal in the line
    int silent_ = 0;        // how long the input has been exactly zero
};

}  // namespace bitlody::engine
