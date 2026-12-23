#pragma once
// Several long delay lines that are written in step. Clearing takes no time, however long they are: what
// was not written since then reads as silence. That matters because devices are reset on the audio thread.
//
//     bank.write(channel, x);                  // the current frame, for every channel
//     y = bank.at(channel, 480);               // what was written 480 frames before it
//     bank.advance();                          // on to the next frame
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace bitlody::fx {

// Smooth curve through four neighbours, between b (fraction 0) and c (fraction 1). Its gain is never above
// 1 at any frequency, so it is safe in feedback loops.
inline float cubicBetween(float a, float b, float c, float d, float fraction) noexcept {
    const float k1 = 0.5f * (c - a), k2 = a - 2.5f * b + 2.0f * c - 0.5f * d, k3 = 0.5f * (d - a) + 1.5f * (b - c);
    return ((k3 * fraction + k2) * fraction + k1) * fraction + b;
}

class DelayBank {
public:
    void resize(int channels, int maxFrames) {      // allocates
        size_ = 16;
        while (size_ < static_cast<std::size_t>(std::max(1, maxFrames)) + 4) size_ *= 2;
        mask_ = size_ - 1;
        data_.assign(static_cast<std::size_t>(channels) * (size_ + kStagger), 0.0f);
        head_ = 0;
        clear();
    }
    void clear() noexcept { filled_ = 0; }

    void write(int channel, float x) noexcept {
        const std::size_t at = offset(channel) + head_;
        data_[at] = x;
        if (head_ < kOverlap) data_[at + size_] = x;
    }
    void advance() noexcept {
        head_ = (head_ + 1) & mask_;
        filled_ = std::min(filled_ + 1, static_cast<int>(size_) - 1);
    }

    // `frames` before the current one; 0 is the current one itself, once it has been written.
    float at(int channel, int frames) const noexcept {
        return frames <= filled_ ? data_[offset(channel) + place(frames)] : 0.0f;
    }
    // Between `frames` and `frames` + 1 (fraction 0..1). Needs one newer frame, `frames` - 1.
    float cubic(int channel, int frames, float fraction) const noexcept {
        float a, b, c, d;
        if (frames + 2 <= filled_) {
            const float* x = data_.data() + offset(channel) + place(frames + 2);     // the overlap makes four frames in a row readable
            d = x[0]; c = x[1]; b = x[2]; a = x[3];
        } else {
            a = at(channel, frames - 1); b = at(channel, frames); c = at(channel, frames + 1); d = 0.0f;
        }
        return cubicBetween(a, b, c, d, fraction);
    }
    float cubic(int channel, double frames) const noexcept {
        const double whole = std::floor(frames);
        return cubic(channel, static_cast<int>(whole), static_cast<float>(frames - whole));
    }

private:
    static constexpr std::size_t kOverlap = 3;      // the first frames are kept a second time behind the last one
    // Lines whose starts are a power of two apart would compete for the same few places in the CPU cache.
    static constexpr std::size_t kStagger = 80;
    std::size_t offset(int channel) const noexcept { return static_cast<std::size_t>(channel) * (size_ + kStagger); }
    std::size_t place(int frames) const noexcept { return (head_ - static_cast<std::size_t>(frames)) & mask_; }

    std::vector<float> data_;
    std::size_t size_ = 0, mask_ = 0, head_ = 0;
    int filled_ = 0;
};

}  // namespace bitlody::fx
