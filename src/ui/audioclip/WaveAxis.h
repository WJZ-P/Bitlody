#pragma once
// The part of the recording that is on screen: places (see ClipTime.h) to units and back. Scrolling and zooming
// glide. Doubles all the way: single samples of an hour of audio have to stay where they are.
//
//     axis.zoomBy(1.15, x);                   // the place under x stays under x
//     if (axis.step(dt)) requestFrame();
#include <algorithm>
#include <cmath>

namespace bitlody::ui::audioclip {

class WaveAxis {
public:
    // What can be shown at all, and how close one can get. Another recording begins with all of it on screen.
    void setRange(double low, double high, double sampleRate) noexcept {
        low_ = low;
        high_ = std::max(high, low + 1.0e-3);
        closest_ = 1.0 / (std::max(1.0, sampleRate) * kUnitsPerSample);
        limit();
    }
    void setWidth(float width) noexcept {
        if (width == width_) return;
        const bool whole = isWhole();
        width_ = std::max(1.0f, width);
        if (whole) showAll(false);
        limit();
        finish();
    }

    float width() const noexcept { return width_; }
    double low() const noexcept { return low_; }
    double high() const noexcept { return high_; }

    // ---- Now
    double perUnit() const noexcept { return scale_; }              // seconds
    double start() const noexcept { return start_; }
    double end() const noexcept { return start_ + scale_ * width_; }
    float xOf(double place) const noexcept { return static_cast<float>((place - start_) / scale_); }
    double placeAt(float x) const noexcept { return start_ + scale_ * x; }

    // ---- Where it is going
    double targetStart() const noexcept { return toStart_; }
    double targetEnd() const noexcept { return toStart_ + toScale_ * width_; }
    double targetScale() const noexcept { return toScale_; }
    bool isWhole() const noexcept { return toStart_ <= low_ + 1.0e-6 && targetEnd() >= high_ - 1.0e-6; }

    void zoomBy(double factor, float x) noexcept {
        const double place = toStart_ + toScale_ * x;
        toScale_ /= factor;
        limitScale();
        toStart_ = place - toScale_ * x;
        limit();
        aim();
    }
    void scrollBy(double units, bool smooth = true) noexcept { scrollTo(toStart_ + units * toScale_, smooth); }
    void scrollTo(double start, bool smooth = true) noexcept {
        toStart_ = start;
        limit();
        aim();
        if (!smooth) finish();
    }
    void show(double from, double to, bool smooth = true) noexcept {
        toScale_ = std::max(to - from, 1.0e-9) / width_;
        limitScale();
        toStart_ = (from + to) / 2.0 - toScale_ * width_ / 2.0;
        limit();
        aim();
        if (!smooth) finish();
    }
    // All of it, with a little air at both ends.
    void showAll(bool smooth = true) noexcept {
        const double air = (high_ - low_) * kAir;
        show(low_ - air, high_ + air, smooth);
    }

    bool moving() const noexcept { return scale_ != toScale_ || start_ != toStart_; }
    void finish() noexcept {
        scale_ = toScale_;
        start_ = toStart_;
    }
    bool step(double seconds) noexcept {
        if (!moving()) return false;
        const double way = 1.0 - std::exp(-std::min(seconds, 0.1) * kSpeed);
        if (anchored_) {
            // One place stays where it is on screen, so that zooming does not swim.
            scale_ = std::exp(std::log(scale_) + (std::log(toScale_) - std::log(scale_)) * way);
            start_ = toStart_ + (toScale_ - scale_) * anchor_;
            if (std::abs(scale_ / toScale_ - 1.0) < 0.0005) finish();
        } else {
            start_ += (toStart_ - start_) * way;
            if (std::abs(toStart_ - start_) < 0.05 * scale_) finish();
        }
        return true;
    }

private:
    static constexpr double kUnitsPerSample = 28.0, kAir = 0.015, kSpeed = 26.0;

    void limitScale() noexcept { toScale_ = std::clamp(toScale_, closest_, std::max(closest_, (high_ - low_) * (1.0 + 2.0 * kAir) / width_)); }
    void limit() noexcept {
        limitScale();
        const double visible = toScale_ * width_, air = std::min((high_ - low_) * kAir, visible * 0.1);
        const double first = low_ - air, last = high_ + air - visible;
        toStart_ = last > first ? std::clamp(toStart_, first, last) : (first + last) / 2.0;
    }
    // From here to there the picture is only scaled around one point; without a change of scale it moves sideways.
    void aim() noexcept {
        const double change = scale_ - toScale_;
        anchored_ = std::abs(change) > 1.0e-4 * toScale_;
        if (anchored_) anchor_ = (toStart_ - start_) / change;
    }

    float width_ = 1.0f;
    double low_ = 0.0, high_ = 1.0, closest_ = 1.0e-6;
    double start_ = 0.0, scale_ = 1.0, toStart_ = 0.0, toScale_ = 1.0;
    double anchor_ = 0.0;                                           // units from the left edge
    bool anchored_ = false;
};

}  // namespace bitlody::ui::audioclip
