// Everything the mouse does with automation curves.
#include "core/Automation.h"
#include "ui/arrange/Gesture.h"
#include "ui/arrange/SongDrag.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

namespace bitlody::ui::arrange {

using Cursor = juce::MouseCursor;

namespace {

std::string modKey() { return shortcutText("ctrl"); }

// What all of them know about their lane. The numbers are those at the beginning of the gesture.
class LaneGesture : public Gesture {
public:
    LaneGesture(Stage& stage, const Pointer& at, LaneId lane, std::string label) : s(stage), from(at), lane(lane), label_(std::move(label)) {
        const Track* owner = nullptr;
        if (const AutomationLane* l = stage.index.song().findLane(lane, &owner)) {
            info = stage.lanes.of(stage.index, *owner, *l);
            old = l->points;
        }
    }
    void finish(const Pointer&) override {
        if (drag) drag->finish();
    }
    void cancel() override { drag.reset(); }
    void abandon() override {
        if (drag) drag->abandon();
        drag.reset();
    }

protected:
    SongDrag& song() {
        if (!drag) drag = std::make_unique<SongDrag>(s.ui, label_);
        return *drag;
    }
    LaneFrame frame() const {
        const Row* row = s.rows.find(lane);
        return row != nullptr ? LaneFrame{s.yOf(*row), row->height} : LaneFrame{};
    }
    double normalAt(float y) const { return std::clamp(frame().normalAt(y), 0.0, 1.0); }
    void choose(std::vector<int> points) {
        s.pointsOf = points.empty() ? LaneId() : lane;
        s.points = std::move(points);
    }
    std::string valueText(double normal) const { return info.text(info.value(std::clamp(normal, 0.0, 1.0)), s.ui.chinese); }

    Stage& s;
    const Pointer from;
    const LaneId lane;
    LaneInfo info;
    std::vector<AutomationPoint> old;
    std::unique_ptr<SongDrag> drag;

private:
    std::string label_;
};

// -------------------------------------------------------------------------------------------- points
class MovePoints final : public LaneGesture {
public:
    // fresh: a point that this gesture adds first, on the curve or at the pointer
    MovePoints(Stage& stage, View& owner, const Pointer& at, LaneId lane, int point, std::optional<NewPoint> fresh)
        : LaneGesture(stage, at, lane, fresh ? stage.ui.tr("Add automation point", "添加自动化点") : stage.ui.tr("Move automation points", "移动自动化点")), owner_(owner), fresh_(fresh), grabbed_(point), lastY_(at.y) {
        if (!fresh) {
            const AutomationPoint& p = old[static_cast<std::size_t>(point)];
            pos_ = p.pos;
            normal_ = std::clamp(info.normal(p.value), 0.0, 1.0);
        }
    }
    ~MovePoints() override {
        if (s.ui.overlay != nullptr) s.ui.overlay->hideValue();
    }

    void press(const Pointer& at) override {
        if (!fresh_) {
            const bool chosen = s.pointsOf == lane && std::find(s.points.begin(), s.points.end(), grabbed_) != s.points.end();
            if (at.mods.isShiftDown() || at.mods.isCommandDown()) {
                auto points = s.pointsOf == lane ? s.points : std::vector<int>();
                if (chosen) points.erase(std::find(points.begin(), points.end(), grabbed_));
                else points.push_back(grabbed_);
                choose(std::move(points));
                toggled_ = true;
            } else if (!chosen) {
                choose({grabbed_});
            } else {
                onlyThis_ = true;
            }
            moved_ = s.points;
            std::sort(moved_.begin(), moved_.end());
            return;
        }
        pos_ = s.snapped(at.tick, at.mods);
        value_ = info.value(normalAt(at.y));
        song().step([this](Project& p) { return apply(p, 0, 0.0); });
        s.refresh();
        if (const AutomationLane* l = s.index.song().findLane(lane); l != nullptr && !s.points.empty() && s.points.front() < static_cast<int>(l->points.size())) normal_ = std::clamp(info.normal(l->points[static_cast<std::size_t>(s.points.front())].value), 0.0, 1.0);
        show(at);
    }

    void move(const Pointer& at) override {
        if (!fresh_ && moved_.empty()) return;                  // Shift or Ctrl has just taken it out of the selection
        onlyThis_ = false;
        // Shift: finer, and off the grid. Counted from step to step, so that it can come and go without a jump.
        const bool fine = at.mods.isShiftDown() && !(toggled_ && !fineReady_);
        if (!at.mods.isShiftDown()) fineReady_ = true;
        byNormal_ += static_cast<double>(lastY_ - at.y) / static_cast<double>(frame().room()) * (fine ? 0.1 : 1.0);
        lastY_ = at.y;
        juce::ModifierKeys mods = at.mods;
        if (!fine) mods = mods.withoutFlags(juce::ModifierKeys::shiftModifier);
        Tick ticks = s.snapped(static_cast<double>(pos_) + at.tick - from.tick, mods) - pos_;
        double normal = byNormal_;
        // A click with a trembling hand must not move the point to the grid.
        if (std::abs(at.x - from.x) < 3.0f && ticks_ == 0) ticks = 0;
        if (mods.isCommandDown()) {
            if (std::abs(at.x - from.x) >= std::abs(at.y - from.y)) normal = 0.0;
            else ticks = 0;
        }
        if (!fine && normal != 0.0) normal = detent(normal_ + normal) - normal_;
        ticks_ = ticks;
        copies_ = at.mods.isAltDown() && !fresh_;
        if (copies_ && ticks == 0) normal = 0.0;                // a copy needs a place of its own
        if (ticks == 0 && normal == 0.0 && !fresh_) {
            if (drag) drag->rest();
            choose(moved_);
        } else {
            song().step([this, ticks, normal](Project& p) { return apply(p, ticks, normal); });
        }
        show(at);
    }

    void click(const Pointer& at) override {
        if (onlyThis_) choose({grabbed_});
        finish(at);
    }
    void cancel() override {
        LaneGesture::cancel();
        choose(moved_);
    }

    void finish(const Pointer&) override {
        if (drag) drag->finish(copies_ ? s.ui.tr("Copy automation points", "复制自动化点") : std::string());
    }

    juce::MouseCursor::StandardCursorType cursor(juce::ModifierKeys mods) const override { return mods.isAltDown() && !fresh_ ? Cursor::CopyingCursor : Cursor::DraggingHandCursor; }
    std::string readout() const override {
        return info.name + " " + text_ + " @ " + s.position(static_cast<double>(pos_ + ticks_)) + " · Shift " + s.ui.tr("finer", "更细") + " · " + modKey() + " " + s.ui.tr("lock axis", "锁轴") + " · " + shortcutText("alt") + " " + s.ui.tr("copy", "复制") + " · Esc "
               + s.ui.tr("cancel", "取消");
    }

private:
    Result<void> apply(Project& p, Tick ticks, double normal) {
        std::vector<int> points = moved_;
        if (fresh_) {
            const auto added = *fresh_ == NewPoint::onCurve ? edit::addPointOnCurve(p, lane, pos_, info.scale()) : edit::addPoint(p, lane, {pos_, value_, 0.0, info.isStepped()});
            if (!added) return added.error();
            points = {*added};
        }
        if (ticks != 0 || normal != 0.0) {
            auto now = edit::movePoints(p, lane, points, ticks, normal, info.scale());
            if (!now) return now.error();
            points = std::move(*now);
        }
        if (copies_ && ticks != 0) {
            // The ones that have moved are the copies: the old ones come back, except where a copy is now.
            for (const int i : moved_) {
                const AutomationPoint& was = old[static_cast<std::size_t>(i)];
                const auto& now = p.findLane(lane)->points;
                if (std::any_of(points.begin(), points.end(), [&](int k) { return now[static_cast<std::size_t>(k)].pos == was.pos; })) continue;
                const std::size_t count = now.size();
                const auto back = edit::addPoint(p, lane, was);
                if (!back) return back.error();
                const int more = static_cast<int>(p.findLane(lane)->points.size()) - static_cast<int>(count);
                for (int& k : points)
                    if (k >= *back) k += more;
            }
        }
        choose(std::move(points));
        return {};
    }

    // Important values hold on to the point for a moment: 0 dB, the middle, the default.
    double detent(double normal) const {
        const double reach = 4.0 / static_cast<double>(frame().room());
        double best = normal, distance = reach;
        const auto look = [&](double place) {
            if (std::abs(place - normal) < distance) {
                distance = std::abs(place - normal);
                best = place;
            }
        };
        if (info.known) look(info.normal(info.spec.def));
        if (info.known && info.spec.min < 0.0 && info.spec.max > 0.0) look(info.normal(0.0));
        look(0.5);
        return best;
    }

    void show(const Pointer& at) {
        const AutomationLane* l = s.ui.project().findLane(lane);
        if (l == nullptr || s.points.empty()) return;
        // Of several points the one that was taken.
        std::size_t index = 0;
        if (!fresh_)
            for (std::size_t i = 0; i < moved_.size() && i < s.points.size(); ++i)
                if (moved_[i] == grabbed_) index = i;
        const int point = s.points[index];
        if (point >= static_cast<int>(l->points.size())) return;
        text_ = info.text(l->points[static_cast<std::size_t>(point)].value, s.ui.chinese);
        if (s.ui.overlay != nullptr) s.ui.overlay->showValue(owner_, {at.x - 5.0f, at.y - 5.0f, 10.0f, 10.0f}, text_);
    }

    View& owner_;
    const std::optional<NewPoint> fresh_;
    const int grabbed_;
    float lastY_;
    Tick pos_ = 0, ticks_ = 0;
    double normal_ = 0.0, byNormal_ = 0.0, value_ = 0.0;
    bool toggled_ = false, onlyThis_ = false, fineReady_ = false, copies_ = false;
    std::vector<int> moved_;                        // as they were numbered at the beginning
    std::string text_;
};

// --------------------------------------------------------------------------------------- bending
class Bend final : public LaneGesture {
public:
    Bend(Stage& stage, const Pointer& at, LaneId lane, int point) : LaneGesture(stage, at, lane, stage.ui.tr("Bend automation", "弯曲自动化")), point_(point) {
        const AutomationPoint &a = old[static_cast<std::size_t>(point)], &b = old[static_cast<std::size_t>(point) + 1];
        rises_ = info.normal(b.value) >= info.normal(a.value);
        curve_ = a.hold ? 0.0 : a.curve;
    }
    void move(const Pointer& at) override {
        // The curve follows the hand: 60 units are all of it.
        const double way = static_cast<double>(at.y - from.y) / 60.0 * (at.mods.isShiftDown() ? 0.1 : 1.0);
        now_ = std::clamp(curve_ + (rises_ ? way : -way), -1.0, 1.0);
        if (std::abs(now_) < 0.03) now_ = 0.0;
        song().step([lane = lane, point = static_cast<std::size_t>(point_), curve = now_](Project& p) -> Result<void> {
            AutomationLane* l = p.editLane(lane);
            if (l == nullptr || point >= l->points.size()) return makeError("not_found", "The point is gone.");
            l->points[point].curve = curve;
            l->points[point].hold = false;
            return {};
        });
    }
    juce::MouseCursor::StandardCursorType cursor(juce::ModifierKeys) const override { return Cursor::UpDownResizeCursor; }
    std::string readout() const override { return s.ui.tr("Curve ", "弯曲 ") + std::to_string(static_cast<int>(std::lround(now_ * 100.0))) + "% · Shift " + s.ui.tr("finer", "更细") + " · " + s.ui.tr("Double-click straightens", "双击拉直") + " · Esc " + s.ui.tr("cancel", "取消"); }
    Follow follows() const override { return Follow::nowhere; }

private:
    const int point_;
    bool rises_ = true;
    double curve_ = 0.0, now_ = 0.0;
};

// --------------------------------------------------------------------------------------------- pencil
class DrawAutomation final : public LaneGesture {
public:
    DrawAutomation(Stage& stage, View& owner, const Pointer& at, LaneId lane) : LaneGesture(stage, at, lane, stage.ui.tr("Draw automation", "画自动化")), owner_(owner), last_(at) {}
    ~DrawAutomation() override {
        if (s.ui.overlay != nullptr) s.ui.overlay->hideValue();
    }
    void press(const Pointer& at) override {
        steps_ = s.snaps(at.mods) || info.isStepped();
        straight_ = at.mods.isCommandDown();
        s.dropPoints();
        move(at);
    }
    void move(const Pointer& at) override {
        if (straight_) {
            // One line from where the pencil was put down
            values_.clear();
            put(from.tick, from.y);
            put(at.tick, at.y);
        } else {
            const double way = std::abs(at.tick - last_.tick), step = steps_ ? static_cast<double>(s.grid.stepAt(s.index.tempo(), static_cast<Tick>(at.tick))) * 0.5 : 4.0 / s.axis.perTick();
            const int parts = std::clamp(static_cast<int>(way / std::max(1.0, step)), 1, 2000);
            if (!steps_) {                          // going back over the line draws it again
                const Tick low = static_cast<Tick>(std::min(at.tick, last_.tick)), high = static_cast<Tick>(std::max(at.tick, last_.tick));
                values_.erase(values_.lower_bound(low), values_.upper_bound(high));
            }
            for (int i = values_.empty() ? 0 : 1; i <= parts; ++i) {
                const double k = static_cast<double>(i) / parts;
                put(last_.tick + (at.tick - last_.tick) * k, last_.y + (at.y - last_.y) * static_cast<float>(k));
            }
        }
        last_ = at;
        write(false);
        if (s.ui.overlay != nullptr) s.ui.overlay->showValue(owner_, {at.x - 5.0f, at.y - 5.0f, 10.0f, 10.0f}, valueText(normalAt(at.y)));
    }
    void finish(const Pointer&) override { done(); }
    void click(const Pointer&) override { done(); }
    juce::MouseCursor::StandardCursorType cursor(juce::ModifierKeys) const override { return Cursor::CrosshairCursor; }
    std::string readout() const override {
        return s.ui.tr("Draw ", "画 ") + info.name + " " + valueText(normalAt(last_.y)) + " · Shift " + (s.ui.editor().snap ? s.ui.tr("freehand", "自由手绘") : s.ui.tr("steps", "台阶")) + " · " + modKey() + " " + s.ui.tr("straight line", "直线") + " · Esc "
               + s.ui.tr("cancel", "取消");
    }

private:
    void put(double tick, float y) {
        const Tick t = std::max<Tick>(0, static_cast<Tick>(std::llround(tick)));
        values_[steps_ && !straight_ ? s.grid.snap(s.index.tempo(), t, Grid::Round::down) : t] = info.value(normalAt(y));
    }
    void write(bool last) {
        if (values_.empty()) return;
        const bool steps = steps_ && !straight_;
        std::vector<AutomationPoint> points;
        for (const auto& [tick, value] : values_) points.push_back({tick, value, 0.0, steps || info.isStepped()});
        const Tick begin = points.front().pos;
        Tick end = points.back().pos;
        if (steps) end = s.grid.snap(s.index.tempo(), end + 1, Grid::Round::up);
        else if (last && points.size() > 2) points = edit::simplified(points, 0.005, info.scale());
        song().step([lane = lane, begin, end, points = std::move(points), scale = info.scale()](Project& p) { return edit::replacePoints(p, lane, begin, std::max(end, begin), points, scale); });
    }
    void done() {
        write(true);
        if (drag) drag->finish();
    }
    View& owner_;
    Pointer last_;
    bool steps_ = true, straight_ = false;
    std::map<Tick, double> values_;
};

// --------------------------------------------------------------------------------------------- eraser
class ErasePoints final : public LaneGesture {
public:
    ErasePoints(Stage& stage, const Pointer& at, LaneId lane) : LaneGesture(stage, at, lane, stage.ui.tr("Delete automation points", "删除自动化点")), last_(at) {}
    void press(const Pointer& at) override {
        s.dropPoints();
        move(at);
    }
    void move(const Pointer& at) override {
        // Everything close to the way of the pointer
        const LaneFrame f = frame();
        const float dx = at.x - last_.x, dy = at.y - last_.y, whole = std::max(1.0e-3f, dx * dx + dy * dy);
        const std::size_t before = gone_.size();
        for (std::size_t i = 0; i < old.size(); ++i) {
            const float x = s.axis.xOf(old[i].pos), y = f.yOf(std::clamp(info.normal(old[i].value), 0.0, 1.0));
            const float way = std::clamp(((x - last_.x) * dx + (y - last_.y) * dy) / whole, 0.0f, 1.0f);
            const int index = static_cast<int>(i);
            if (std::hypot(last_.x + dx * way - x, last_.y + dy * way - y) <= 8.0f && std::find(gone_.begin(), gone_.end(), index) == gone_.end()) gone_.push_back(index);
        }
        last_ = at;
        if (gone_.size() != before) song().step([lane = lane, gone = gone_](Project& p) { return edit::removePoints(p, lane, gone); });
    }
    void click(const Pointer& at) override { finish(at); }
    juce::MouseCursor::StandardCursorType cursor(juce::ModifierKeys) const override { return Cursor::CrosshairCursor; }
    std::string readout() const override { return s.ui.tr("Points deleted: ", "删除的点：") + std::to_string(gone_.size()); }

private:
    Pointer last_;
    std::vector<int> gone_;
};

// ----------------------------------------------------------------------------------------- selecting
class SelectPoints final : public LaneGesture {
public:
    SelectPoints(Stage& stage, const Pointer& at, LaneId lane) : LaneGesture(stage, at, lane, {}), at_(at), before_(stage.pointsOf == lane ? stage.points : std::vector<int>()) {}
    void move(const Pointer& at) override {
        at_ = at;
        shown_ = true;
        const LaneFrame f = frame();
        const double low = std::min(from.tick, at.tick), high = std::max(from.tick, at.tick);
        const float up = std::min(from.y, at.y), down = std::max(from.y, at.y);
        std::vector<int> chosen = from.mods.isShiftDown() ? before_ : std::vector<int>();
        for (std::size_t i = 0; i < old.size(); ++i) {
            const double t = static_cast<double>(old[i].pos);
            const float y = f.yOf(std::clamp(info.normal(old[i].value), 0.0, 1.0));
            const int index = static_cast<int>(i);
            if (t >= low && t <= high && y >= up && y <= down && std::find(chosen.begin(), chosen.end(), index) == chosen.end()) chosen.push_back(index);
        }
        std::sort(chosen.begin(), chosen.end());
        choose(std::move(chosen));
        s.ui.requestFrame();
    }
    void click(const Pointer& at) override {
        s.dropPoints();
        if (at.mods.isShiftDown() || at.mods.isCommandDown()) return;
        EditorState& e = s.ui.editor();
        if (const Row* row = s.rows.find(lane)) {
            e.track = row->track;
            e.tracks.clear();
        }
        s.clearSelection();
    }
    void draw(Canvas& c) override {
        if (!shown_) return;
        const Theme& t = s.theme();
        const float x0 = s.axis.xOf(from.tick);
        const RectF r{std::min(x0, at_.x), std::min(from.y, at_.y), std::abs(at_.x - x0), std::abs(at_.y - from.y)};
        c.box(r, t.accent.withAlpha(0.12f), 2.0f);
        c.outline(r, t.accent.withAlpha(0.85f), 2.0f, 1.0f);
    }
    juce::MouseCursor::StandardCursorType cursor(juce::ModifierKeys) const override { return Cursor::NormalCursor; }
    std::string readout() const override { return shown_ ? std::to_string(s.points.size()) + s.ui.tr(" points selected", " 个点已选") : std::string(); }

private:
    Pointer at_;
    const std::vector<int> before_;
    bool shown_ = false;
};

}  // namespace

std::unique_ptr<Gesture> movePointsGesture(Stage& stage, View& owner, const Pointer& at, LaneId lane, int point) { return std::make_unique<MovePoints>(stage, owner, at, lane, point, std::nullopt); }
std::unique_ptr<Gesture> addPointGesture(Stage& stage, View& owner, const Pointer& at, LaneId lane, NewPoint where) { return std::make_unique<MovePoints>(stage, owner, at, lane, -1, where); }
std::unique_ptr<Gesture> bendGesture(Stage& stage, const Pointer& at, LaneId lane, int from) { return std::make_unique<Bend>(stage, at, lane, from); }
std::unique_ptr<Gesture> drawAutomationGesture(Stage& stage, View& owner, const Pointer& at, LaneId lane) { return std::make_unique<DrawAutomation>(stage, owner, at, lane); }
std::unique_ptr<Gesture> erasePointsGesture(Stage& stage, const Pointer& at, LaneId lane) { return std::make_unique<ErasePoints>(stage, at, lane); }
std::unique_ptr<Gesture> selectPointsGesture(Stage& stage, const Pointer& at, LaneId lane) { return std::make_unique<SelectPoints>(stage, at, lane); }

}  // namespace bitlody::ui::arrange
