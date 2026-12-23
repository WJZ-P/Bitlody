#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

namespace bitlody::dsp {

// Circular buffer with fractional reads. resize() allocates; the rest is audio-thread safe.
class DelayLine {
public:
    void resize(int maxFrames) {
        std::size_t n = 4;
        while (n < static_cast<std::size_t>(std::max(1, maxFrames)) + 4) n *= 2;
        data_.assign(n, 0.0f);
        write_ = 0;
    }
    void clear() noexcept { std::fill(data_.begin(), data_.end(), 0.0f); }
    void push(float x) noexcept { data_[write_] = x; write_ = (write_ + 1) & (data_.size() - 1); }
    // Sample written `frames` pushes ago; 1 = the latest.
    float at(int frames) const noexcept { return data_[(write_ + data_.size() - static_cast<std::size_t>(frames)) & (data_.size() - 1)]; }
    // Fractional delay (>= 1) with 4-point cubic interpolation (needs one frame of headroom on both sides: use >= 2 for exactness).
    float read(float frames) const noexcept {
        const int i = static_cast<int>(frames);
        const float f = frames - static_cast<float>(i);
        const float a = at(std::max(1, i - 1)), b = at(std::max(1, i)), c = at(i + 1), d = at(i + 2);
        const float k1 = 0.5f * (c - a), k2 = a - 2.5f * b + 2.0f * c - 0.5f * d, k3 = 0.5f * (d - a) + 1.5f * (b - c);
        return ((k3 * f + k2) * f + k1) * f + b;
    }
    int capacity() const noexcept { return static_cast<int>(data_.size()) - 4; }
private:
    std::vector<float> data_ = std::vector<float>(4, 0.0f);
    std::size_t write_ = 0;
};

}  // namespace bitlody::dsp
