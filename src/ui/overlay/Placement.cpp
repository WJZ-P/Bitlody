#include "ui/overlay/Placement.h"

#include <algorithm>

namespace bitlody::ui {

namespace {

// Moves [at, at + size] into [from, to]; when it is too long its start stays visible.
float fit(float at, float size, float from, float to) { return std::max(from, std::min(at, to - size)); }

}  // namespace

Placed placeBelow(RectF anchor, float w, float h, RectF window, float gap) {
    const RectF in = window.inset(kWindowMargin);
    const float below = in.bottom() - anchor.bottom() - gap, above = anchor.y - gap - in.y;
    const bool up = h > below && above > below;
    const float y = up ? anchor.y - gap - h : anchor.bottom() + gap;
    return {{fit(anchor.x, w, in.x, in.right()), fit(y, h, in.y, in.bottom()), w, h}, up ? Edge::bottom : Edge::top};
}

Placed placeAtPointer(float x, float y, float w, float h, RectF window) {
    const RectF in = window.inset(kWindowMargin);
    const bool left = x + w > in.right() && x - w >= in.x;
    const bool up = y + h > in.bottom() && y - h >= in.y;
    return {{fit(left ? x - w : x, w, in.x, in.right()), fit(up ? y - h : y, h, in.y, in.bottom()), w, h}, up ? Edge::bottom : Edge::top};
}

Placed placeBeside(RectF row, float w, float h, RectF window, bool preferRight, float overlap, float inset) {
    const RectF in = window.inset(kWindowMargin);
    const float rightX = row.right() - overlap, leftX = row.x + overlap - w;
    const bool fitsRight = rightX + w <= in.right(), fitsLeft = leftX >= in.x;
    // With no room on either side take the wider one; the box then covers part of its parent.
    const bool right = fitsRight && fitsLeft ? preferRight : fitsRight != fitsLeft ? fitsRight : in.right() - row.right() >= row.x - in.x;
    return {{fit(right ? rightX : leftX, w, in.x, in.right()), fit(row.y - inset, h, in.y, in.bottom()), w, h}, right ? Edge::left : Edge::right};
}

Placed placeCentred(RectF anchor, float w, float h, RectF window, bool preferAbove, float gap) {
    const RectF in = window.inset(kWindowMargin);
    const float aboveY = anchor.y - gap - h, belowY = anchor.bottom() + gap;
    const bool fitsAbove = aboveY >= in.y, fitsBelow = belowY + h <= in.bottom();
    const bool above = fitsAbove && fitsBelow ? preferAbove : fitsAbove != fitsBelow ? fitsAbove : anchor.y - in.y > in.bottom() - anchor.bottom();
    return {{fit(anchor.cx() - w / 2, w, in.x, in.right()), fit(above ? aboveY : belowY, h, in.y, in.bottom()), w, h}, above ? Edge::bottom : Edge::top};
}

float roomBelow(RectF anchor, RectF window, float gap) {
    const RectF in = window.inset(kWindowMargin);
    return std::max(in.bottom() - anchor.bottom() - gap, anchor.y - gap - in.y);
}

bool headsFor(RectF submenu, float ax, float ay, float px, float py) {
    // A little taller than the submenu: aiming at its corner is aiming at it.
    constexpr float kSlack = 10.0f;
    const bool toRight = submenu.cx() >= ax;
    const float edge = toRight ? submenu.x : submenu.right(), distance = std::abs(edge - ax), travelled = toRight ? px - ax : ax - px;
    if (travelled <= 0 || distance <= 0 || travelled > distance) return false;
    const float t = travelled / distance;
    const float top = ay + (submenu.y - kSlack - ay) * t, bottom = ay + (submenu.bottom() + kSlack - ay) * t;
    return py >= top && py <= bottom;
}

}  // namespace bitlody::ui
