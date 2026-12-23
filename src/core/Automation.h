#pragma once
// Evaluation of automation curves, shared by the engine, the UI and the API so that what is drawn is
// what is heard. Curves are defined in the NORMALISED domain (0..1) of the parameter: convert the
// point values with ParamSpec::toNormal before calling, and the result back with fromNormal.
#include "core/Model.h"

namespace bitlody {

// Bends t (0..1) by curve (-1..1). 0 is a straight line, positive starts slowly, negative starts fast.
inline double bendCurve(double t, double curve) noexcept {
    if (curve == 0.0) return t;
    const double k = std::exp(5.0 * std::clamp(curve, -1.0, 1.0));      // curve and -curve mirror each other
    return t / (t + k * (1.0 - t) + 1.0e-12);
}

// points sorted by pos, values already normalised. Before the first and after the last point the
// value is constant. Returns `fallback` for an empty list.
inline double automationAt(const std::vector<AutomationPoint>& points, double tick, double fallback) noexcept {
    if (points.empty()) return fallback;
    const auto after = std::upper_bound(points.begin(), points.end(), tick, [](double t, const AutomationPoint& p) { return t < static_cast<double>(p.pos); });
    if (after == points.begin()) return points.front().value;
    const AutomationPoint& a = *(after - 1);
    if (after == points.end() || a.hold) return a.value;
    const double t = (tick - static_cast<double>(a.pos)) / static_cast<double>(after->pos - a.pos);
    return a.value + (after->value - a.value) * bendCurve(t, a.curve);
}

}  // namespace bitlody
