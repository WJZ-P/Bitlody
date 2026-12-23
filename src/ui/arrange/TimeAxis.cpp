#include "ui/arrange/TimeAxis.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace bitlody::ui::arrange {

namespace {

constexpr TimeAxis::Motion kScroll{0.12, 1.0}, kZoom{0.12, 0.9}, kPage{0.16, 0.9}, kShow{0.20, 0.9};
constexpr double kLeastContent = 32.0 * 4.0 * static_cast<double>(kTicksPerBeat);      // an empty song has room to look around, too

// Damped spring towards 0 with the exact solution, like ui::Spring, but in double: songs are long.
void approach(double& x, double& v, TimeAxis::Motion m, double dt) noexcept {
    const double w = 2.0 * std::numbers::pi / m.response, z = m.damping;
    if (z >= 0.999) {
        const double e = std::exp(-w * dt), b = v + w * x;
        v = (v - w * b * dt) * e;
        x = (x + b * dt) * e;
        return;
    }
    const double wd = w * std::sqrt(1.0 - z * z), e = std::exp(-z * w * dt), c = std::cos(wd * dt), s = std::sin(wd * dt), b = (v + z * w * x) / wd;
    const double next = e * (x * c + b * s);
    v = e * (v * c - (w * w * x + z * w * v) / wd * s);
    x = next;
}

}  // namespace

double TimeAxis::longest() const noexcept { return std::max({content_ * 1.08, kLeastContent, width_ / kClosest}); }

void TimeAxis::place() noexcept {
    perTick_ = width_ / std::max(1.0, span());
    origin_ = std::round(start() * perTick_ * density_) / density_;
}

void TimeAxis::setWidth(double units) noexcept {
    if (units <= 0.0 || units == width_) return;
    const double k = units / width_;
    target_.span *= k;
    rest_.span *= k;
    speed_.span *= k;
    width_ = units;
    place();
}

void TimeAxis::setDensity(double pixelsPerUnit) noexcept {
    if (density_ == pixelsPerUnit || pixelsPerUnit <= 0.0) return;
    density_ = pixelsPerUnit;
    place();
}

void TimeAxis::go(Place next, bool smooth, Motion motion) noexcept {
    next.span = std::clamp(next.span, width_ / kClosest, longest());
    // The end of the song can be brought to the middle of the view. A view that is further out already stays there.
    const double last = std::max({0.0, std::max(content_, kLeastContent) - next.span * 0.5, std::min(target_.start, next.start)});
    next.start = std::clamp(next.start, 0.0, last);
    if (smooth && !still) {
        rest_ = {start() - next.start, span() - next.span};
        motion_ = motion;
    } else {
        rest_ = speed_ = {0.0, 0.0};
    }
    target_ = next;
    place();
}

void TimeAxis::scroll(double units, bool smooth) noexcept {
    const double by = units / width_ * target_.span;
    if (smooth) {
        go({target_.start + by, target_.span}, true, kScroll);
        return;
    }
    // A trackpad moves on top of a glide that is still going on.
    const Place rest = rest_, speed = speed_;
    const double before = target_.start;
    go({target_.start + by, target_.span}, false, kScroll);
    if (target_.start != before && !still) {
        rest_ = rest;
        speed_ = speed;
        place();
    }
}

void TimeAxis::moveTo(double start, bool smooth) noexcept { go({start, target_.span}, smooth, kScroll); }

void TimeAxis::turnTo(double start) noexcept { go({start, target_.span}, true, kPage); }

void TimeAxis::zoom(double factor, double anchorX, bool smooth) noexcept {
    const double at = tickAt(anchorX), wanted = std::clamp(target_.span / std::max(1.0e-6, factor), width_ / kClosest, longest());
    go({at - anchorX / width_ * wanted, wanted}, smooth, kZoom);
}

void TimeAxis::show(double from, double to, bool smooth) noexcept { go({from, std::max(1.0, to - from)}, smooth, kShow); }

void TimeAxis::reveal(double from, double to, double margin, bool smooth) noexcept {
    const double room = std::min(margin / width_, 0.3) * target_.span, low = from - room, high = to + room;
    if (low < target_.start || high - low > target_.span) moveTo(std::max(0.0, low), smooth);
    else if (high > target_.start + target_.span) go({high - target_.span, target_.span}, smooth, kScroll);
}

bool TimeAxis::step(double dt) noexcept {
    if (!moving()) return false;
    const double t = std::min(dt, 0.1);
    approach(rest_.start, speed_.start, motion_, t);
    approach(rest_.span, speed_.span, motion_, t);
    const double tiny = 0.02 / perTick_;                        // a fiftieth of a unit
    if (std::abs(rest_.start) < tiny && std::abs(rest_.span) < tiny && std::abs(speed_.start) < tiny * 50.0 && std::abs(speed_.span) < tiny * 50.0) finish();
    place();
    return true;
}

void TimeAxis::finish() noexcept {
    rest_ = speed_ = {0.0, 0.0};
    place();
}

}  // namespace bitlody::ui::arrange
