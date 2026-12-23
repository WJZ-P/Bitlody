#include "ui/arrange/Overview.h"

#include "engine/Engine.h"
#include "ui/controls/Control.h"
#include "ui/controls/Paint.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::ui::arrange {

using Cursor = juce::MouseCursor;

namespace {

constexpr float kMargin = 3.0f;
constexpr double kLeast = 16.0 * 4.0 * static_cast<double>(kTicksPerBeat);

}  // namespace

Overview::Overview(UiContext& context, Stage& stage) : View(context), stage_(stage) {
    id = "arrange.overview";
    setMouseClickGrabsKeyboardFocus(false);
}

double Overview::length() const noexcept { return std::max({kLeast, static_cast<double>(stage_.index.end()) * 1.02, stage_.axis.end()}); }
float Overview::xOf(double tick) const noexcept { return kMargin + static_cast<float>(tick / length()) * (area().w - 2.0f * kMargin); }
double Overview::tickAt(float x) const noexcept { return static_cast<double>((x - kMargin) / std::max(1.0f, area().w - 2.0f * kMargin)) * length(); }

RectF Overview::frame() const noexcept {
    const float x0 = xOf(stage_.axis.start()), x1 = xOf(stage_.axis.end());
    const float w = std::max(10.0f, x1 - x0), x = std::min(x0, area().w - kMargin - w);
    return {std::max(kMargin - 1.0f, x), 1.5f, w, area().h - 3.0f};
}

Overview::Part Overview::partAt(float x) const noexcept {
    const RectF f = frame();
    const float reach = std::min(5.0f, f.w / 4.0f);
    if (x < f.x - 4.0f || x > f.right() + 4.0f) return Part::beside;
    return x < f.x + reach ? Part::start : x > f.right() - reach ? Part::end : Part::frame;
}

void Overview::collect() {
    const RectF a = area();
    if (version_ == stage_.index.version() && width_ == a.w && height_ == a.h && std::abs(length_ - length()) < length() * 1.0e-4) return;
    version_ = stage_.index.version();
    width_ = a.w;
    height_ = a.h;
    length_ = length();
    blocks_.clear();
    std::vector<const Track*> tracks;
    for (const auto& t : stage_.index.song().tracks)
        if (!t->clips.empty()) tracks.push_back(&*t);
    if (tracks.empty()) return;
    // Several tracks share a line when there are more of them than lines.
    const float room = a.h - 6.0f;
    const int lines = std::clamp(static_cast<int>(tracks.size()), 1, std::max(1, static_cast<int>(room / 2.0f)));
    const float each = std::min(5.0f, room / static_cast<float>(lines)), top = 3.0f + (room - each * static_cast<float>(lines)) / 2.0f, h = std::max(1.0f, each - 0.75f);
    for (std::size_t i = 0; i < tracks.size(); ++i) {
        const int line = static_cast<int>(i) * lines / static_cast<int>(tracks.size());
        const float y = top + static_cast<float>(line) * each;
        const std::size_t first = blocks_.size();
        for (const auto& c : tracks[i]->clips) {
            const float x0 = xOf(static_cast<double>(c->start)), x1 = xOf(static_cast<double>(c->end()));
            const int color = c->color >= 0 ? c->color : tracks[i]->color;
            if (blocks_.size() > first && blocks_.back().color == color && x0 - (blocks_.back().x + blocks_.back().w) < 0.4f) blocks_.back().w = std::max(blocks_.back().w, x1 - blocks_.back().x);
            else blocks_.push_back({x0, y, std::max(0.75f, x1 - x0), h, color});
        }
    }
}

void Overview::tick(double dt) {
    hover_.set(isHovered() || held_ ? 1.0f : 0.0f);
    if (ui.reducedMotion) hover_.snap(hover_.target());
    else if (hover_.step(dt)) requestFrame();
}

void Overview::draw(Canvas& c) {
    collect();
    const Theme& t = theme();
    const RectF a = area(), f = frame();
    const float light = std::clamp(hover_.value(), 0.0f, 1.0f);
    paint::inset(c, t, a, 5.0f, 0.4f * light);
    const Project& p = stage_.index.song();
    for (const auto& m : p.markers)
        if (m.length > 0) {
            const float x0 = xOf(static_cast<double>(m.pos)), x1 = xOf(static_cast<double>(m.pos + m.length));
            c.rect({x0 + 0.5f, 1.5f, std::max(1.0f, x1 - x0 - 1.0f), 1.5f}, t.track(m.color).base.withAlpha(0.8f));
        }
    if (p.loop.enabled) {
        const float x0 = xOf(static_cast<double>(p.loop.start)), x1 = xOf(static_cast<double>(p.loop.end));
        c.rect({x0, a.h - 3.0f, x1 - x0, 1.5f}, t.loop.withAlpha(0.8f));
    }
    c.setSnap(false);
    for (const Block& b : blocks_) c.rect({b.x, b.y, b.w, b.h}, t.track(b.color).base.withAlpha(b.x + b.w > f.x && b.x < f.right() ? 0.95f : 0.55f));
    c.box(f, t.text.withAlpha(0.07f + 0.05f * light), 4.0f);
    c.outline(f, t.text.withAlpha(0.50f + 0.35f * light), 4.0f, 1.0f);
    if (light > 0.01f)
        for (const float x : {f.x + 2.0f, f.right() - 3.5f}) c.box({x, f.cy() - 4.0f, 1.5f, 8.0f}, t.text.withAlpha(0.8f * light), 0.75f);
    const float x = xOf(ui.engine().transport().tick);
    c.rect({x - 0.5f, 2.0f, 1.25f, a.h - 4.0f}, t.playhead);
    c.setSnap(true);
}

std::string Overview::hintText() {
    return ui.tr("Overview · Drag the frame to scroll · Drag its ends to zoom · Double-click shows everything", "全曲概览 · 拖动方框滚动 · 拖两端缩放 · 双击看全部");
}

void Overview::mouseMove(const juce::MouseEvent& e) {
    const Part p = partAt(mouseX(e));
    setMouseCursor(Cursor(p == Part::start || p == Part::end ? Cursor::LeftRightResizeCursor : p == Part::frame ? Cursor::DraggingHandCursor : Cursor::PointingHandCursor));
}

void Overview::mouseDown(const juce::MouseEvent& e) {
    requestFrame();
    const juce::Component::SafePointer<juce::Component> alive(this);
    Control::finishTyping(ui);
    if (alive == nullptr || !e.mods.isLeftButtonDown() || e.mods.isPopupMenu()) return;
    stage_.refresh();
    stage_.followPaused = true;
    if (e.getNumberOfClicks() == 2) {
        stage_.axis.show(0.0, std::max(kLeast * 0.5, static_cast<double>(stage_.index.end()) * 1.02), true);
        return;
    }
    part_ = partAt(mouseX(e));
    drag_.begin(e);
    held_ = true;
    if (part_ == Part::beside) {
        // The view comes to the pointer, and can be dragged on from there.
        stage_.axis.moveTo(tickAt(mouseX(e)) - stage_.axis.targetSpan() / 2.0, true);
        part_ = Part::frame;
    }
    start_ = stage_.axis.targetStart();
    span_ = stage_.axis.targetSpan();
}

void Overview::mouseDrag(const juce::MouseEvent& e) {
    if (!held_ || !drag_.update(e)) return;
    stage_.refresh();
    const double by = static_cast<double>(drag_.dx()) / std::max(1.0, static_cast<double>(area().w - 2.0f * kMargin)) * length();
    if (part_ == Part::frame) {
        stage_.axis.moveTo(start_ + by, false);
    } else {
        double from = start_, to = start_ + span_;
        const double least = stage_.axis.width() / TimeAxis::kClosest;
        if (part_ == Part::start) from = std::clamp(from + by, 0.0, to - least);
        else to = std::max(from + least, to + by);
        stage_.axis.show(from, to, false);
    }
    requestFrame();
}

void Overview::mouseUp(const juce::MouseEvent& e) {
    if (!held_) return;
    (void) drag_.finish(e);
    held_ = false;
    requestFrame();
}

}  // namespace bitlody::ui::arrange
