#include "ui/arrange/Lanes.h"

#include "api/ParamAccess.h"
#include "core/Automation.h"
#include "ui/arrange/SongIndex.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::ui::arrange {

namespace {

constexpr float kPointReach = 7.0f, kBendReach = 6.0f, kLineReach = 4.0f;       // ux.md 1.5

double normalOf(const LaneInfo& info, const AutomationPoint& p) noexcept { return std::clamp(info.normal(p.value), 0.0, 1.0); }

// The height of the curve between point `i` and the next one; `way` 0..1.
double between(const AutomationPoint& a, double from, double to, double way) noexcept { return a.hold ? from : from + (to - from) * bendCurve(way, a.curve); }

int lastPointBefore(const std::vector<AutomationPoint>& points, double tick) noexcept {
    return static_cast<int>(std::upper_bound(points.begin(), points.end(), tick, [](double t, const AutomationPoint& p) { return t < static_cast<double>(p.pos); }) - points.begin()) - 1;
}

}  // namespace

// ---------------------------------------------------------------------------------------- parameters
edit::ValueScale LaneInfo::scale() const {
    if (!known) return {};
    return {[s = spec](double v) { return s.toNormal(v); }, [s = spec](double n) { return s.fromNormal(n); }};
}

std::pair<std::string, std::string> nameOfParam(const UiContext& ui, const Project& song, const ParamRef& target, const ParamSpec& spec) {
    constexpr std::string_view send = "send:";
    if (!target.device && target.param.compare(0, send.size(), send) == 0) {
        const auto to = TrackId::parse(std::string_view(target.param).substr(send.size()));
        const Track* t = to ? song.findTrack(*to) : nullptr;
        return {ui.tr(std::string("Send to ") + (t ? t->name : "?"), std::string("发送到 ") + (t ? t->name : "?")), ui.tr("Mixer", "混音")};
    }
    std::string name = ui.tr(spec.name, spec.nameZh);
    if (name.empty()) name = target.param;
    if (!target.device) return {std::move(name), ui.tr("Mixer", "混音")};
    const Device* d = song.findDevice(target.device);
    return {std::move(name), d == nullptr ? std::string() : d->name.empty() ? deviceKind(ui, *d) : deviceName(ui, *d)};
}

const LaneInfo& LaneInfos::of(const SongIndex& song, const Track& track, const AutomationLane& lane) {
    Entry& e = entries_[lane.id];
    const bool same = e.version != 0 && e.info.target == lane.target && e.chinese == ui_.chinese;
    if (same && e.version == song.version() && (e.info.known || ui_.now - e.askedAt < 1.0)) return e.info;
    if (!same || !e.info.known) {
        const auto spec = findParamSpec(ui_.engine(), song.song(), lane.target);
        e.info.target = lane.target;
        e.info.known = spec.has_value();
        e.info.spec = spec ? *spec : ParamSpec();
        e.askedAt = ui_.now;
        e.chinese = ui_.chinese;
    }
    e.version = song.version();
    std::tie(e.info.name, e.info.detail) = nameOfParam(ui_, song.song(), lane.target, e.info.spec);
    juce::ignoreUnused(track);
    return e.info;
}

// --------------------------------------------------------------------------------------------- hits
std::optional<gfx::Point> LanePainter::bendHandle(const TimeAxis& axis, const AutomationLane& lane, const LaneInfo& info, LaneFrame frame, int from) {
    const auto& points = lane.points;
    if (from < 0 || from + 1 >= static_cast<int>(points.size()) || info.isStepped()) return std::nullopt;
    const AutomationPoint &a = points[static_cast<std::size_t>(from)], &b = points[static_cast<std::size_t>(from) + 1];
    const float x0 = axis.xOf(a.pos), x1 = axis.xOf(b.pos);
    const double n0 = normalOf(info, a), n1 = normalOf(info, b);
    if (a.hold || x1 - x0 < 28.0f || std::abs(frame.yOf(n0) - frame.yOf(n1)) < 5.0f) return std::nullopt;
    return gfx::Point{(x0 + x1) / 2.0f, frame.yOf(between(a, n0, n1, 0.5))};
}

LaneHit LanePainter::hit(const TimeAxis& axis, const AutomationLane& lane, const LaneInfo& info, LaneFrame frame, float x, float y, const std::vector<int>* selected) {
    const auto& points = lane.points;
    LaneHit best;
    if (points.empty()) return best;
    // Points first; of several the selected ones, then the nearest.
    const int first = std::max(0, lastPointBefore(points, axis.tickAt(x - kPointReach))), n = static_cast<int>(points.size());
    float nearest = kPointReach * kPointReach;
    bool chosen = false;
    for (int i = first; i < n; ++i) {
        const AutomationPoint& p = points[static_cast<std::size_t>(i)];
        const float dx = axis.xOf(p.pos) - x, dy = frame.yOf(normalOf(info, p)) - y;
        if (dx > kPointReach) break;
        const float distance = dx * dx + dy * dy;
        const bool isChosen = selected != nullptr && std::find(selected->begin(), selected->end(), i) != selected->end();
        if (distance > kPointReach * kPointReach || (chosen && !isChosen) || (distance > nearest && chosen == isChosen)) continue;
        best = {LaneHit::Part::point, i};
        nearest = distance;
        chosen = isChosen;
    }
    if (best.part == LaneHit::Part::point) return best;

    const double tick = axis.tickAt(x);
    const int from = lastPointBefore(points, tick);
    if (const auto handle = bendHandle(axis, lane, info, frame, from); handle && std::hypot(handle->x - x, handle->y - y) <= kBendReach) return {LaneHit::Part::bend, from};

    double at = 0.0;
    if (from < 0) at = normalOf(info, points.front());
    else if (from + 1 >= n) at = normalOf(info, points.back());
    else {
        const AutomationPoint &a = points[static_cast<std::size_t>(from)], &b = points[static_cast<std::size_t>(from) + 1];
        at = between(a, normalOf(info, a), normalOf(info, b), (tick - static_cast<double>(a.pos)) / std::max(1.0, static_cast<double>(b.pos - a.pos)));
    }
    // A steep curve is thin when measured upwards, so a little to the left and right counts as well.
    float reach = kLineReach;
    if (from >= 0 && from + 1 < n) {
        const AutomationPoint &a = points[static_cast<std::size_t>(from)], &b = points[static_cast<std::size_t>(from) + 1];
        const float slope = std::abs(frame.yOf(normalOf(info, a)) - frame.yOf(normalOf(info, b))) / std::max(1.0f, axis.xOf(b.pos) - axis.xOf(a.pos));
        reach = std::min(kLineReach * std::sqrt(1.0f + slope * slope), 24.0f);
        if (a.hold && std::abs(axis.xOf(b.pos) - x) <= kLineReach) return {LaneHit::Part::line, from};         // the riser of a step
    }
    if (std::abs(frame.yOf(at) - y) <= reach) return {LaneHit::Part::line, from};
    return best;
}

// ------------------------------------------------------------------------------------------- picture
void LanePainter::draw(Canvas& c, const TimeAxis& axis, const AutomationLane& lane, const LaneInfo& info, LaneFrame frame, const Look& look) {
    const Theme& t = *ui_.theme;
    const float left = c.clip().x - 2.0f, right = c.clip().right() + 2.0f, bottom = frame.top + frame.height - 1.0f;
    const Color line = !lane.enabled ? t.textFaint : look.ghost ? t.ai : look.color.lighter(t.dark ? 0.12f : 0.0f);
    const bool bipolar = info.known && info.spec.min < 0.0 && info.spec.max > 0.0 && info.spec.curve == ParamSpec::Curve::linear;
    const float zero = bipolar ? frame.yOf(info.normal(0.0)) : bottom;
    if (bipolar) c.rect({left, zero, right - left, c.hairline()}, t.gridBar.fade(0.8f));

    const auto& points = lane.points;
    if (points.empty()) {
        // Nothing is automated yet: the value that counts instead.
        const float y = frame.yOf(std::clamp(look.current, 0.0, 1.0));
        for (float x = std::floor(left / 9.0f) * 9.0f; x < right; x += 9.0f) c.rect({x, y - 0.5f, 5.0f, 1.0f}, line.fade(0.55f));
        return;
    }

    curve_.clear();
    const int n = static_cast<int>(points.size()), first = std::max(0, lastPointBefore(points, axis.tickAt(left)));
    if (const float x = axis.xOf(points.front().pos); x > left) curve_.push_back({left, frame.yOf(normalOf(info, points.front()))});
    for (int i = first; i < n; ++i) {
        const AutomationPoint& a = points[static_cast<std::size_t>(i)];
        const double from = normalOf(info, a);
        const float x0 = axis.xOf(a.pos), y0 = frame.yOf(from);
        curve_.push_back({x0, y0});
        if (i + 1 == n) {
            if (x0 < right) curve_.push_back({right, y0});
            break;
        }
        if (x0 > right) break;
        const AutomationPoint& b = points[static_cast<std::size_t>(i) + 1];
        const double to = normalOf(info, b);
        const float x1 = axis.xOf(b.pos);
        if (a.hold) {
            curve_.push_back({x1, y0});
        } else if (a.curve != 0.0 && x1 - x0 > 3.0f) {
            const int parts = std::clamp(static_cast<int>(std::min(x1 - x0, 2400.0f) / 4.0f), 2, 600);
            for (int k = 1; k < parts; ++k) {
                const double way = static_cast<double>(k) / parts;
                curve_.push_back({x0 + (x1 - x0) * static_cast<float>(way), frame.yOf(between(a, from, to, way))});
            }
        }
    }

    // The area between the curve and its zero line
    const Color fill = line.withAlpha(look.ghost ? 0.10f : lane.enabled ? 0.15f : 0.06f);
    for (std::size_t i = 0; i + 1 < curve_.size(); ++i) {
        gfx::Point a = curve_[i], b = curve_[i + 1];
        if (b.x - a.x < 0.05f || b.x < left || a.x > right) continue;
        const auto piece = [&](gfx::Point p, gfx::Point q) {
            if (q.x - p.x > 0.0f) c.trapezoid(p.x, q.x - p.x, std::min(p.y, zero), std::min(q.y, zero), std::max(p.y, zero), std::max(q.y, zero), fill);
        };
        if ((a.y - zero) * (b.y - zero) < 0.0f) {
            const gfx::Point middle{a.x + (b.x - a.x) * (zero - a.y) / (b.y - a.y), zero};
            piece(a, middle);
            piece(middle, b);
        } else {
            piece(a, b);
        }
    }
    c.polyline(curve_, line, 1.6f);

    // Points and handles
    const float handles = look.hover.part != LaneHit::Part::nothing ? 1.0f : 0.0f;
    if (handles > 0.0f && look.hover.point >= 0 && look.hover.part != LaneHit::Part::point)
        if (const auto h = bendHandle(axis, lane, info, frame, look.hover.point)) {
            const float r = look.hover.part == LaneHit::Part::bend ? 4.0f : 3.0f;
            c.circle(h->x, h->y, r, t.laneA, line, 1.4f);
        }
    float covered = -1.0e9f;
    for (int i = first; i < n; ++i) {
        const AutomationPoint& p = points[static_cast<std::size_t>(i)];
        const float x = axis.xOf(p.pos), y = frame.yOf(normalOf(info, p));
        if (x < left - 6.0f) continue;
        if (x > right + 6.0f) break;
        const bool chosen = look.selected != nullptr && std::find(look.selected->begin(), look.selected->end(), i) != look.selected->end();
        const bool hovered = look.hover.part == LaneHit::Part::point && look.hover.point == i;
        if (x - covered < 2.5f && !chosen && !hovered) continue;            // recorded automation is dense
        covered = x;
        if (chosen || hovered) c.glow({x - 4.0f, y - 4.0f, 8.0f, 8.0f}, 4.0f, 6.0f, line.withAlpha(0.6f * t.glow));
        const float r = hovered ? 4.6f : chosen ? 4.2f : 3.3f;
        c.circle(x, y, r, chosen ? t.text : line, chosen ? line : t.laneB, 1.3f);
    }
}

}  // namespace bitlody::ui::arrange
