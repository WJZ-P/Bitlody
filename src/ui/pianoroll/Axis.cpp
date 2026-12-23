#include "ui/pianoroll/Axis.h"

#include <numbers>

namespace bitlody::ui::roll {

namespace {

// Critically damped spring towards 0, solved exactly, so that every frame rate gives the same motion.
bool settle(double& rest, double& speed, double dt, double seconds, double close) noexcept {
    if (rest == 0.0) return false;
    const double w = 2.0 * std::numbers::pi / seconds, e = std::exp(-w * dt), b = speed + w * rest;
    speed = (speed - w * b * dt) * e;
    rest = (rest + b * dt) * e;
    if (std::abs(rest) < close && std::abs(speed) < close * w * 4.0) rest = speed = 0.0;
    return true;
}

}  // namespace

void Axis::setContent(double low, double high) noexcept {
    low_ = low;
    high_ = std::max(low, high);
    limit();
}

void Axis::setLength(double view) noexcept {
    length_ = std::max(0.0, view);
    limit();
}

void Axis::setScales(double smallest, double largest) noexcept {
    smallest_ = smallest;
    largest_ = std::max(smallest, largest);
    if (const double s = std::clamp(scale_, smallest_, largest_); s != scale_) place(start_, s, false);
}

void Axis::limit() noexcept { start_ = std::clamp(start_, low_, std::max(low_, high_ - length_ / scale_)); }

void Axis::go(double start, double scale, double anchor, bool smooth, double seconds) noexcept {
    const double shownScale = this->scale(), under = toContent(anchor);
    anchor_ = anchor;
    start_ = start;
    scale_ = std::clamp(scale, smallest_, largest_);
    limit();
    seconds_ = seconds;
    if (!smooth) {
        finish();
        return;
    }
    rest_ = under - anchorContent();
    restZoom_ = std::log(shownScale / scale_);
    if (std::abs(rest_) * scale_ < 0.01 && std::abs(restZoom_) < 1.0e-5) finish();
}

void Axis::scrollTo(double start, bool smooth, double seconds) noexcept { go(start, scale_, anchor_, smooth, seconds); }

void Axis::scrollBy(double view, bool smooth) noexcept {
    if (smooth) {
        scrollTo(start_ + view / scale_, true);
        return;
    }
    // On top of a motion that is still going on.
    start_ += view / scale_;
    limit();
}

void Axis::zoomAt(double factor, double view, bool smooth) noexcept {
    const double scale = std::clamp(scale_ * factor, smallest_, largest_);
    go(start_ + view / scale_ - view / scale, scale, view, smooth, kWheel);
}

void Axis::place(double start, double scale, bool smooth) noexcept { go(start, scale, length_ * 0.5, smooth, kJump); }

void Axis::show(double from, double to, bool smooth) noexcept {
    const double scale = std::clamp(length_ / std::max(1.0e-9, to - from), smallest_, largest_);
    // What does not fill the view completely sits in its middle.
    place((from + to) * 0.5 - length_ / scale * 0.5, scale, smooth);
}

void Axis::reveal(double from, double to, double margin, bool smooth) noexcept {
    const double m = margin / scale_, view = length_ / scale_;
    if (from - m < start_ || to - from + 2.0 * m > view) scrollTo(from - m, smooth);
    else if (to + m > start_ + view) scrollTo(to + m - view, smooth);
}

bool Axis::step(double dt) noexcept {
    dt = std::min(dt, 0.1);
    const bool a = settle(rest_, speed_, dt, seconds_, 0.02 / scale_), b = settle(restZoom_, speedZoom_, dt, seconds_, 1.0e-4);
    return a || b;
}

}  // namespace bitlody::ui::roll
