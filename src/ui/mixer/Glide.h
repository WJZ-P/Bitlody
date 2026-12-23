#pragma once
// Moves a place along the row of strips smoothly to where it belongs. Like a Spring, but it keeps the distance that is
// left and not the place: a song may have hundreds of strips, and a Spring stops earlier the larger its target is.
// Some thousand units to the right that would be a visible jerk.
#include <algorithm>
#include <cmath>
#include <numbers>

namespace bitlody::ui::mixer {

class Glide {
public:
    explicit Glide(float at = 0.0f) noexcept : target_(at) {}

    void set(float target) noexcept {                        // keeps its speed
        rest_ += target_ - target;
        target_ = target;
    }
    void snap(float at) noexcept {
        target_ = at;
        rest_ = speed_ = 0.0f;
    }
    float target() const noexcept { return target_; }
    float value() const noexcept { return target_ + rest_; }
    operator float() const noexcept { return value(); }

    bool step(double seconds) noexcept {                     // true while moving
        if (rest_ == 0.0f && speed_ == 0.0f) return false;
        // Critically damped, solved exactly.
        constexpr double pull = 2.0 * std::numbers::pi / 0.16;
        const double t = std::min(seconds, 0.1), fade = std::exp(-pull * t), b = speed_ + pull * rest_;
        rest_ = static_cast<float>((rest_ + b * t) * fade);
        speed_ = static_cast<float>((speed_ - pull * b * t) * fade);
        if (std::abs(rest_) < 0.05f && std::abs(speed_) < 2.0f) rest_ = speed_ = 0.0f;
        return true;
    }

private:
    float target_, rest_ = 0.0f, speed_ = 0.0f;
};

}  // namespace bitlody::ui::mixer
