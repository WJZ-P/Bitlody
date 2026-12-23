#pragma once
// One axis of a view that scrolls and zooms, together with the motion from one position to the next.
//
// Content has a unit of its own (ticks, rows); `scale` is how many units of the view one of them takes. Zooming
// keeps the content under one point of the view in place, also while it is still moving there:
//
//     time.zoomAt(1.15, mouseX, true);                  // one notch of the wheel
//     if (time.step(dt)) requestFrame();
//     const float x = time.toView(tick);
//
// Targets are exact and take effect at once, only the picture follows. A new target continues from where the
// picture is, so nothing is ever waited for.
#include <algorithm>
#include <cmath>

namespace bitlody::ui::roll {

class Axis {
public:
    // Seconds until a motion has roughly arrived.
    static constexpr double kWheel = 0.12, kPage = 0.16, kJump = 0.20;

    // ---- Limits
    void setContent(double low, double high) noexcept;              // what can be scrolled to
    void setLength(double view) noexcept;                           // of the view
    void setScales(double smallest, double largest) noexcept;

    // ---- Now
    double scale() const noexcept { return restZoom_ == 0.0 ? scale_ : scale_ * std::exp(restZoom_); }
    double start() const noexcept { return anchorContent() + rest_ - anchor_ / scale(); }           // content at the beginning of the view
    double end() const noexcept { return toContent(length_); }
    float toView(double content) const noexcept { return static_cast<float>((content - start()) * scale()); }
    double toContent(double view) const noexcept { return start() + view / scale(); }

    // ---- Where it is going
    double targetScale() const noexcept { return scale_; }
    double targetStart() const noexcept { return start_; }
    double targetEnd() const noexcept { return start_ + length_ / scale_; }

    double length() const noexcept { return length_; }
    double low() const noexcept { return low_; }
    double high() const noexcept { return high_; }
    double smallest() const noexcept { return smallest_; }
    double largest() const noexcept { return largest_; }

    // ---- Moving. `smooth` false: at once, for trackpads and things that are held.
    void scrollBy(double view, bool smooth) noexcept;
    void scrollTo(double start, bool smooth, double seconds = kWheel) noexcept;
    void zoomAt(double factor, double view, bool smooth) noexcept;
    void show(double from, double to, bool smooth) noexcept;        // fills the view with this part, as far as the limits allow
    void place(double start, double scale, bool smooth) noexcept;
    void reveal(double from, double to, double margin, bool smooth) noexcept;    // scrolls just enough; margin in units of the view

    bool moving() const noexcept { return rest_ != 0.0 || restZoom_ != 0.0; }
    bool step(double dt) noexcept;                                  // true while moving
    void finish() noexcept { rest_ = restZoom_ = speed_ = speedZoom_ = 0.0; }

private:
    double anchorContent() const noexcept { return start_ + anchor_ / scale_; }
    void go(double start, double scale, double anchor, bool smooth, double seconds) noexcept;
    void limit() noexcept;

    double low_ = 0.0, high_ = 1.0, length_ = 0.0, smallest_ = 1.0e-6, largest_ = 1.0e6;
    double start_ = 0.0, scale_ = 1.0;                              // the target
    double anchor_ = 0.0;                                           // point of the view that stays in place while the zoom moves
    double rest_ = 0.0, speed_ = 0.0;                               // content under the anchor, minus where it will be
    double restZoom_ = 0.0, speedZoom_ = 0.0;                       // logarithm of the scale, the same
    double seconds_ = kWheel;
};

}  // namespace bitlody::ui::roll
