#pragma once
// The horizontal axis of the arrangement: which part of the song is visible, and where a position is on the
// screen. Zooming, scrolling and turning pages glide. Everything that is drawn or hit uses the axis as it is at
// that moment, so what is under the pointer is what gets clicked.
//
//     axis.zoom(1.15, mouseX, true);          // closer, the position under the pointer stays where it is
//     if (axis.step(dt)) requestFrame();
//     const float x = axis.xOf(clip.start);
#include "core/Types.h"

namespace bitlody::ui::arrange {

class TimeAxis {
public:
    struct Motion { double response, damping; };                // as in Spring
    static constexpr double kClosest = 1.0;                     // units per tick: a 1/64 note is 60 units wide

    TimeAxis() { place(); }
    void setWidth(double units) noexcept;                       // keeps the scale: a wider view shows more of the song
    void setDensity(double pixelsPerUnit) noexcept;             // while it scrolls everything moves by whole pixels and stays crisp
    void setContent(double ticks) noexcept { content_ = ticks; }  // end of the last object. The view can go a little further
    bool still = false;                                         // no animations

    // ---- Now, as it is drawn. Positions are relative to the left edge of the view
    double width() const noexcept { return width_; }
    double start() const noexcept { return target_.start + rest_.start; }
    double span() const noexcept { return target_.span + rest_.span; }
    double end() const noexcept { return start() + span(); }
    double perTick() const noexcept { return perTick_; }
    float perBeat() const noexcept { return static_cast<float>(perTick_ * static_cast<double>(kTicksPerBeat)); }
    float xOf(double tick) const noexcept { return static_cast<float>(tick * perTick_ - origin_); }
    float xOf(Tick tick) const noexcept { return xOf(static_cast<double>(tick)); }
    double tickAt(double x) const noexcept { return (x + origin_) / perTick_; }

    // ---- Where it is going
    double targetStart() const noexcept { return target_.start; }
    double targetSpan() const noexcept { return target_.span; }

    // ---- Moving. smooth: glides there
    void scroll(double units, bool smooth) noexcept;
    void moveTo(double start, bool smooth) noexcept;
    void turnTo(double start) noexcept;                         // another page, while the playhead is followed
    void zoom(double factor, double anchorX, bool smooth) noexcept;       // > 1: closer
    void show(double from, double to, bool smooth) noexcept;    // exactly this part
    void reveal(double from, double to, double margin, bool smooth) noexcept;     // no more than necessary; margin in units
    bool step(double dt) noexcept;                              // true while moving
    bool moving() const noexcept { return rest_.start != 0.0 || rest_.span != 0.0; }
    void finish() noexcept;                                     // arrives at once

private:
    struct Place { double start = 0.0, span = 80.0 * static_cast<double>(kTicksPerBeat); };
    double longest() const noexcept;                            // the most that fits into the view
    void go(Place next, bool smooth, Motion motion) noexcept;
    void place() noexcept;                                      // works out the two numbers behind xOf()

    double width_ = 800.0, density_ = 1.0, content_ = 0.0;
    Place target_;
    Place rest_{0.0, 0.0}, speed_{0.0, 0.0};                    // both ends of the way have the same rhythm, so the anchor of a zoom does not move
    Motion motion_{0.12, 1.0};
    double perTick_ = 1.0, origin_ = 0.0;
};

}  // namespace bitlody::ui::arrange
