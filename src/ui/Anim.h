#pragma once
// Animation values. They are plain numbers advanced once per frame in View::tick(dt); every step()
// returns true while still moving, so the caller knows whether to ask for another frame:
//
//     if (width_.step(dt)) requestFrame();
//
// Input is never delayed by an animation: change the model at once and let the picture catch up.
#include <algorithm>
#include <cmath>

namespace bitlody::ui {

// Damped spring with the exact solution, so any frame rate gives the same motion.
// response: seconds until it roughly arrives. damping: 1 = no overshoot, 0.6 = lively bounce.
class Spring {
public:
    explicit Spring(float value = 0.0f, float response = 0.22f, float damping = 1.0f) noexcept
        : value_(value), target_(value), response_(response), damping_(damping) {}

    void set(float target) noexcept { target_ = target; }
    void snap(float value) noexcept { value_ = target_ = value; velocity_ = 0.0f; }
    void kick(float velocity) noexcept { velocity_ += velocity; }         // units per second
    void configure(float response, float damping) noexcept { response_ = response; damping_ = damping; }

    float value() const noexcept { return value_; }
    float target() const noexcept { return target_; }
    operator float() const noexcept { return value_; }
    bool moving() const noexcept { return value_ != target_ || velocity_ != 0.0f; }

    bool step(double seconds) noexcept {
        if (!moving()) return false;
        const double dt = std::min(seconds, 0.1), w = 6.283185307 / std::max(0.001f, response_), z = damping_;
        const double x = static_cast<double>(value_) - target_, v = velocity_;
        double nx = 0, nv = 0;
        if (z >= 0.999) {
            const double e = std::exp(-w * dt), b = v + w * x;
            nx = (x + b * dt) * e;
            nv = (v - w * b * dt) * e;
        } else {
            const double wd = w * std::sqrt(1.0 - z * z), e = std::exp(-z * w * dt), c = std::cos(wd * dt), s = std::sin(wd * dt), b = (v + z * w * x) / wd;
            nx = e * (x * c + b * s);
            nv = e * (v * c - (w * w * x + z * w * v) / wd * s);
        }
        value_ = static_cast<float>(target_ + nx);
        velocity_ = static_cast<float>(nv);
        // Small enough not to be seen as a jump, also for positions far to the right; never finer than a float can tell.
        const float size = std::abs(target_), scale = std::max(0.001f * std::clamp(size, 1.0f, 50.0f), 4.0e-7f * size);
        if (std::abs(nx) < scale && std::abs(nv) < scale * 10.0f) snap(target_);
        return true;
    }

private:
    float value_, velocity_ = 0.0f, target_, response_, damping_;
};

// Jumps to 1 when triggered and fades back to 0. For flashes: a note played, a value changed.
class Flash {
public:
    explicit Flash(float seconds = 0.3f) noexcept : seconds_(seconds) {}
    void trigger(float amount = 1.0f) noexcept { value_ = std::max(value_, amount); }
    float value() const noexcept { return value_ * value_; }              // eased
    operator float() const noexcept { return value(); }
    bool step(double dt) noexcept {
        if (value_ <= 0.0f) return false;
        value_ = std::max(0.0f, value_ - static_cast<float>(dt) / seconds_);
        return true;
    }

private:
    float value_ = 0.0f, seconds_;
};

// Runs once from 0 to 1. For appearing and disappearing.
class Progress {
public:
    explicit Progress(float seconds = 0.18f, bool finished = true) noexcept : value_(finished ? 1.0f : 0.0f), seconds_(seconds) {}
    void restart() noexcept { value_ = 0.0f; }
    void finish() noexcept { value_ = 1.0f; }
    bool done() const noexcept { return value_ >= 1.0f; }
    float linear() const noexcept { return value_; }
    float easeOut() const noexcept { const float u = 1.0f - value_; return 1.0f - u * u * u; }
    float easeInOut() const noexcept { return value_ * value_ * (3.0f - 2.0f * value_); }
    float backOut() const noexcept { const float u = value_ - 1.0f; return 1.0f + 2.2f * u * u * u + 1.2f * u * u; }   // small overshoot
    bool step(double dt) noexcept {
        if (done()) return false;
        value_ = std::min(1.0f, value_ + static_cast<float>(dt) / seconds_);
        return true;
    }

private:
    float value_, seconds_;
};

}  // namespace bitlody::ui
