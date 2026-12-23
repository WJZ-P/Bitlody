#include "ui/stepgrid/StepLane.h"

#include "ui/Overlay.h"
#include "ui/controls/Control.h"
#include "ui/controls/Paint.h"
#include "ui/controls/Scroll.h"
#include "ui/stepgrid/StepLook.h"

#include <algorithm>
#include <cmath>

namespace bitlody::ui::stepgrid {

StepLane::StepLane(UiContext& context, StepModel& model) : View(context), model_(model) { id = "steps.lane"; }

float StepLane::heightOf(int value) const noexcept {
    switch (model_.lane) {
        case steps::Value::velocity: return static_cast<float>(value) / 127.0f;
        case steps::Value::chance: return static_cast<float>(value) / 100.0f;
        case steps::Value::repeats: return static_cast<float>(value) / static_cast<float>(steps::kMostRepeats);
    }
    return 0.0f;
}

int StepLane::valueAt(float y) const noexcept {
    const RectF r = plot();
    const float up = std::clamp((r.bottom() - y) / std::max(1.0f, r.h), 0.0f, 1.0f);
    switch (model_.lane) {
        case steps::Value::velocity: return steps::limited(model_.lane, static_cast<int>(std::lround(up * 127.0f)));
        case steps::Value::chance: return static_cast<int>(std::lround(up * 20.0f)) * 5;               // in steps of 5 percent
        case steps::Value::repeats: return steps::limited(model_.lane, static_cast<int>(std::ceil(up * static_cast<float>(steps::kMostRepeats))));
    }
    return 0;
}

void StepLane::draw(Canvas& c) {
    const Theme& t = theme();
    const auto& pager = model_.pager;
    if (!model_.clip() || pager.columns() == 0 || model_.rows().count() == 0) return;
    const float edge = left - 2.0f, width = pager.width() + 4.0f;
    paint::inset(c, t, {edge, 0.0f, width, area().h}, t.controlRadius * 1.25f);
    const RectF r = plot();
    for (const float at : {0.5f, 1.0f}) c.rect({edge + 6.0f, r.bottom() - r.h * at, width - 12.0f, c.hairline()}, t.gridSub.mix(t.textFaint, 0.18f));

    const int row = std::clamp(model_.row, 0, model_.rows().count() - 1);
    const Color own = t.track(model_.rows()[row].color).base;
    const auto& list = model_.table().row(row);
    const float cell = pager.cell(), bar = std::clamp(cell * 0.42f, 5.0f, 16.0f);
    if (list.empty()) c.textIn(gfx::fonts::small, {edge, 0.0f, width, area().h}, model_.rows()[row].name + ui.tr(" has no steps yet", " 还没有点亮的格子"), t.textFaint, Align::center);
    for (int column = pager.first(); column <= pager.last(); ++column) {
        const float x = left + pager.xOf(column);
        if (model_.isOffBeat(column)) c.rect({x, 3.0f, cell, area().h - 6.0f}, steplook::dark(t, true).withAlpha(0.35f));
        if (column == over_ && !list.empty()) c.rect({x + 1.0f, 3.0f, cell - 2.0f, area().h - 6.0f}, t.highlight.fade(1.4f));
    }
    for (auto it = std::lower_bound(list.begin(), list.end(), pager.first(), [](const Step& s, int column) { return s.column < column; }); it != list.end() && it->column <= pager.last(); ++it) {
        const auto slot = static_cast<std::size_t>(it->column - firstShown_);
        const float up = it->column >= firstShown_ && slot < heights_.size() ? heights_[slot].value() : heightOf(steps::valueOf(*it, model_.lane));
        const float x = left + pager.xOf(it->column) + cell / 2.0f, h = std::max(2.0f, r.h * up);
        const RectF b{x - bar / 2.0f, r.bottom() - h, bar, h};
        const Color face = steplook::lit(t, own, t.inset, model_.lane == steps::Value::velocity ? it->velocity : 100, it->muted);
        const bool hot = it->column == over_, picked = model_.isSelected(*it);
        gfx::BoxStyle s;
        s.fill = face.lighter(hot ? 0.25f : 0.10f);
        s.fillBottom = face.mix(t.inset, 0.35f);
        s.radius = std::min(2.5f, h / 2.0f);
        c.setSnap(false);
        if (model_.lane == steps::Value::repeats) {             // as many blocks as hits
            const int count = std::max(1, it->hits);
            const float block = r.h / static_cast<float>(steps::kMostRepeats);
            for (int i = 0; i < std::min(count, steps::kMostRepeats); ++i) c.box({b.x, r.bottom() - block * static_cast<float>(i + 1) + 1.0f, bar, block - 1.5f}, s);
        } else {
            c.box(b, s);
            c.box({b.x - 1.0f, b.y - 1.0f, bar + 2.0f, 2.5f}, picked ? t.accent : face.lighter(0.35f), 1.25f);
        }
        c.setSnap(true);
        if (picked) c.outline(b.inset(-1.5f), t.accent, 3.0f, 1.0f);
    }
}

void StepLane::tick(double dt) {
    if (!model_.clip() || model_.rows().count() == 0) return;
    const auto& pager = model_.pager;
    const int first = pager.first(), count = std::max(0, pager.last() - first + 1), row = std::clamp(model_.row, 0, model_.rows().count() - 1);
    const bool jump = first != firstShown_ || row != rowShown_ || model_.lane != valueShown_ || static_cast<int>(heights_.size()) != count || ui.reducedMotion;
    // Another row or value grows out of the ground, a turned page is simply there.
    const bool grows = jump && !ui.reducedMotion && rowShown_ >= 0 && first == firstShown_ && static_cast<int>(heights_.size()) == count;
    if (static_cast<int>(heights_.size()) != count) heights_.assign(static_cast<std::size_t>(count), Spring(0.0f, 0.13f, 0.95f));
    firstShown_ = first;
    rowShown_ = row;
    valueShown_ = model_.lane;
    const auto& list = model_.table().row(row);
    auto it = std::lower_bound(list.begin(), list.end(), first, [](const Step& s, int column) { return s.column < column; });
    bool moving = false;
    for (int i = 0; i < count; ++i) {
        auto& h = heights_[static_cast<std::size_t>(i)];
        const bool lit = it != list.end() && it->column == first + i;
        const float to = lit ? heightOf(steps::valueOf(*it, model_.lane)) : 0.0f;
        if (lit) ++it;
        if (jump && !grows) h.snap(to);
        else h.set(to);
        if (dragging_) h.snap(to);                              // the bar sticks to the pointer
        moving |= h.step(dt);
    }
    if (moving) requestFrame();
    if (wheelUntil_ > 0.0) {
        requestFrame();
        if (ui.now >= wheelUntil_) {
            wheelUntil_ = 0.0;
            ui.doc().endGesture();
            if (ui.overlay != nullptr && !dragging_) ui.overlay->hideValue();
        }
    }
}

// ----------------------------------------------------------------------------------------- editing
// Gives every lit step between two columns the value for its column. fromStart: computed from the notes as they were
// when the drag began, for shapes that change as a whole.
void StepLane::apply(int from, int to, const std::function<int(int column)>& value, bool fromStart) {
    if (from > to) std::swap(from, to);
    const int row = std::clamp(model_.row, 0, model_.rows().count() - 1), pitch = model_.rows()[row].pitch;
    std::vector<int> columns;
    bool anySelected = false;
    for (const auto& s : model_.table().row(row)) anySelected |= model_.isSelected(s);
    for (const auto& s : model_.table().row(row))
        if (s.column >= from && s.column <= to && (!anySelected || model_.isSelected(s))) columns.push_back(s.column);
    if (columns.empty() && !fromStart) return;
    const StepLayout layout = model_.layout();
    const auto kind = model_.lane;
    const std::string label = kind == steps::Value::velocity ? ui.tr("Velocity", "力度") : kind == steps::Value::chance ? ui.tr("Chance", "触发概率") : ui.tr("Repeats", "连击次数");
    model_.edit(label, [&](MidiContent& m) -> Result<void> {
        if (fromStart) m = content_.get();
        for (const int column : columns)
            if (auto r = steps::set(m, layout, pitch, column, kind, value(column)); !r) return r;
        return {};
    });
    if (kind == steps::Value::velocity && !columns.empty()) ui.editor().lastVelocity = steps::limited(kind, value(columns.back()));
}

// The way of the pointer since the last event, so that a fast mouse leaves no bar out.
void StepLane::drawTo(float x, float y) {
    const int from = columnAt(lastX_), to = columnAt(x);
    const float x0 = lastX_, y0 = lastY_;
    const bool level = drag_.mods().isCommandDown();
    const float held = drag_.startY();
    apply(from, to, [&](int column) {
        if (level) return valueAt(held);
        if (column == to) return valueAt(y);
        const float centre = left + model_.pager.xOf(column + 0.5), along = std::abs(x - x0) < 1.0f ? 1.0f : std::clamp((centre - x0) / (x - x0), 0.0f, 1.0f);
        return valueAt(y0 + (y - y0) * along);
    }, false);
    lastX_ = x;
    lastY_ = y;
    showNumber(to, valueAt(level ? held : y));
}

void StepLane::line() {
    const float x0 = drag_.startX(), y0 = drag_.startY(), x1 = drag_.x(), y1 = drag_.y();
    apply(columnAt(x0), columnAt(x1), [&](int column) {
        const float centre = left + model_.pager.xOf(column + 0.5), along = std::abs(x1 - x0) < 1.0f ? 1.0f : std::clamp((centre - x0) / (x1 - x0), 0.0f, 1.0f);
        return valueAt(y0 + (y1 - y0) * along);
    }, true);
    showNumber(columnAt(x1), valueAt(y1));
}

void StepLane::showNumber(int column, int value) {
    if (ui.overlay == nullptr) return;
    column = std::clamp(column, model_.pager.first(), std::max(model_.pager.first(), model_.pager.last()));
    const std::string text = model_.lane == steps::Value::chance ? std::to_string(value) + "%" : model_.lane == steps::Value::repeats ? "\xC3\x97" + std::to_string(value) : std::to_string(value);
    const RectF r = plot();
    ui.overlay->showValue(*this, {left + model_.pager.xOf(column), r.bottom() - r.h * heightOf(value) - 2.0f, model_.pager.cell(), 4.0f}, text);
}

void StepLane::letGo() {
    if (!dragging_) return;
    model_.gesture.end();
    end();
}

bool StepLane::cancelDrag() {
    if (!dragging_) return false;
    model_.gesture.cancel();
    model_.refresh();
    end();
    return true;
}

void StepLane::end() {
    dragging_ = resets_ = false;
    drag_.cancel();
    content_ = {};
    if (ui.overlay != nullptr) ui.overlay->hideValue();
    requestFrame();
}

// -------------------------------------------------------------------------------------------- mouse
void StepLane::mouseMove(const juce::MouseEvent& e) {
    const int column = columnAt(mouseX(e));
    if (column != over_) requestFrame();
    over_ = column;
}

void StepLane::mouseExit(const juce::MouseEvent& e) {
    over_ = -1;
    View::mouseExit(e);
}

void StepLane::mouseDown(const juce::MouseEvent& e) {
    Control::finishTyping(ui);
    if (auto* panel = dynamic_cast<View*>(getParentComponent())) panel->takeFocus();
    View::mouseDown(e);
    if (dragging_ || !model_.clip() || model_.rows().count() == 0) return;
    if (e.mods.isPopupMenu()) {
        if (const auto open = onMenu) open(mouseX(e), mouseY(e));
        return;
    }
    if (!e.mods.isLeftButtonDown()) return;
    drag_.begin(e);
    dragging_ = true;
    content_ = model_.clip()->midi;
    lastX_ = mouseX(e);
    lastY_ = mouseY(e);
    resets_ = e.mods.isAltDown();
    if (!resets_) drawTo(lastX_, lastY_);
}

void StepLane::mouseDrag(const juce::MouseEvent& e) {
    View::mouseDrag(e);
    if (!dragging_) return;
    if (e.mods.isRightButtonDown()) {
        cancelDrag();
        return;
    }
    over_ = columnAt(mouseX(e));
    if (!drag_.update(e)) return;
    resets_ = false;
    if (drag_.mods().isAltDown()) line();
    else drawTo(drag_.x(), drag_.y());
}

void StepLane::mouseUp(const juce::MouseEvent& e) {
    View::mouseUp(e);
    if (!dragging_) return;
    if (resets_) {
        const int column = columnAt(mouseX(e));
        apply(column, column, [&](int) { return steps::standard(model_.lane); }, false);
    }
    model_.gesture.end();
    end();
}

void StepLane::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    if (!e.mods.isAltDown()) {
        View::mouseWheelMove(e, wheel);
        return;
    }
    if (wheel.isInertial || dragging_ || !model_.clip()) return;
    notches_ += wheelNotches(wheel);
    const int by = static_cast<int>(std::trunc(notches_)), column = columnAt(mouseX(e));
    notches_ -= static_cast<float>(by);
    const Step* step = model_.table().find(model_.row, column);
    if (by == 0 || !step) return;
    const int amount = model_.lane == steps::Value::repeats ? by : by * (e.mods.isShiftDown() ? 1 : 5), value = steps::limited(model_.lane, steps::valueOf(*step, model_.lane) + amount);
    const ClipId clip = model_.clip()->id;
    const int pitch = model_.rows()[model_.row].pitch;
    const StepLayout layout = model_.layout();
    const auto kind = model_.lane;
    model_.editMerged(ui.tr("Change step", "修改步进格"), "steps.lane." + clip.str() + "." + std::to_string(pitch) + "." + std::to_string(column),
                      [&](MidiContent& m) { return steps::set(m, layout, pitch, column, kind, value); });
    showNumber(column, value);
    wheelUntil_ = ui.now + 0.7;
}

std::string StepLane::hintText() {
    if (!model_.clip() || model_.rows().count() == 0) return {};
    const int row = std::clamp(model_.row, 0, model_.rows().count() - 1);
    const char* what = model_.lane == steps::Value::velocity ? ui.tr("velocity", "力度") : model_.lane == steps::Value::chance ? ui.tr("chance", "概率") : ui.tr("repeats", "连击");
    std::string text = model_.rows()[row].name;
    if (const Step* step = model_.table().find(row, over_)) {
        text += (ui.chinese ? " 第 " : " step ") + std::to_string(over_ + 1) + (ui.chinese ? " 步 " : " ") + what + " " + std::to_string(steps::valueOf(*step, model_.lane));
        if (model_.lane == steps::Value::chance) text += "%";
    } else {
        text += std::string(" ") + what;
    }
    return text + ui.tr(" · Drag sets the bars · ", " · 拖动画出高低 · ") + shortcutText("alt") + ui.tr("-drag a straight line · ", " 拖动拉直线 · ") + shortcutText("alt") + ui.tr("-click resets", " 点击复位");
}

}  // namespace bitlody::ui::stepgrid
