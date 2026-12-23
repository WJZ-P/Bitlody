#include "ui/audioclip/WaveOverview.h"

#include "engine/Engine.h"
#include "ui/controls/Control.h"
#include "ui/controls/Paint.h"
#include "ui/controls/Scroll.h"

#include <algorithm>
#include <cmath>

namespace bitlody::ui::audioclip {

RectF WaveOverview::frame() const {
    const float left = std::clamp(axis_.xOf(model_.axis.start()), 0.0f, area().w), right = std::clamp(axis_.xOf(model_.axis.end()), left, area().w);
    // Never too narrow to be seen and taken.
    const float width = std::max(8.0f, right - left), x = std::clamp((left + right - width) / 2.0f, 0.0f, std::max(0.0f, area().w - width));
    return {x, 0.0f, width, area().h};
}

void WaveOverview::tick(double dt) {
    axis_.setRange(model_.axis.low(), model_.axis.high(), 48000.0);
    axis_.setWidth(std::max(1.0f, area().w));
    axis_.showAll(false);
    lift_.set(over_ != Grip::none || held_ != Grip::none ? 1.0f : 0.0f);
    if (ui.reducedMotion) lift_.snap(lift_.target());
    if (lift_.step(dt)) requestFrame();
}

void WaveOverview::draw(Canvas& c) {
    const Theme& t = theme();
    const RectF r = area();
    c.box(r, paint::screen(t), t.controlRadius);
    if (model_.clip() == nullptr) return;
    const gfx::ScopedClip clip(c, r);
    const ClipTime& time = model_.time();
    WaveLook look;
    look.begin = time.begin();
    look.end = time.end();
    look.gain = 1.0f / std::max(0.05f, model_.overview.loudest());              // as large as fits: this is for finding places
    look.inside = t.track(model_.color()).base;
    look.outside = t.textFaint.withAlpha(0.5f);
    look.over = Color(0, 0, 0, 0);
    if (!model_.overview.isEmpty()) model_.overview.draw(c, axis_, r.inset(0.0f, 4.0f), model_.overview.channels() > 1 ? -1 : 0, look);
    const float from = axis_.xOf(time.begin()), to = axis_.xOf(time.end());
    c.rect({from, r.h - 2.0f, to - from, 2.0f}, look.inside.withAlpha(0.8f));

    // What is not on screen lies in the shade.
    const RectF f = frame();
    if (!model_.axis.isWhole()) {
        const Color shade = t.panel.withAlpha(0.5f);
        c.rect({0.0f, 0.0f, f.x, r.h}, shade);
        c.rect({f.right(), 0.0f, r.w - f.right(), r.h}, shade);
    }
    c.box(f, t.text.withAlpha(0.05f + 0.05f * lift_), t.controlRadius);
    c.outline(f, t.text.withAlpha(0.35f + 0.35f * lift_), t.controlRadius);
    if (lift_ > 0.02f && f.w > 16.0f)
        for (const float x : {f.x + 3.0f, f.right() - 4.5f}) c.box({x, r.cy() - 5.0f, 1.5f, 10.0f}, t.text.withAlpha(0.7f * lift_), 0.75f);

    if (const auto head = model_.playhead()) {
        const float x = axis_.xOf(time.placeAt(*head));
        c.setSnap(false);
        if (x >= 0.0f && x <= r.w) c.rect({x - 0.5f, 0.0f, 1.0f, r.h}, t.playhead);
        c.setSnap(true);
    }
}

WaveOverview::Grip WaveOverview::gripAt(float x) const {
    const RectF f = frame();
    if (f.w > 14.0f || !model_.axis.isWhole()) {
        if (std::abs(x - f.x) <= 5.0f) return Grip::left;
        if (std::abs(x - f.right()) <= 5.0f) return Grip::right;
    }
    return x > f.x && x < f.right() ? Grip::frame : Grip::beside;
}

void WaveOverview::setGrip(Grip grip) {
    if (grip != over_) requestFrame();
    over_ = grip;
    const Grip now = held_ != Grip::none ? held_ : over_;
    setMouseCursor(now == Grip::left || now == Grip::right ? juce::MouseCursor::LeftRightResizeCursor : held_ == Grip::frame ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
}

void WaveOverview::mouseMove(const juce::MouseEvent& e) { setGrip(model_.clip() != nullptr ? gripAt(mouseX(e)) : Grip::none); }

void WaveOverview::mouseExit(const juce::MouseEvent& e) {
    View::mouseExit(e);
    if (held_ == Grip::none) setGrip(Grip::none);
}

void WaveOverview::mouseDown(const juce::MouseEvent& e) {
    Control::finishTyping(ui);
    View::mouseDown(e);
    if (model_.clip() == nullptr || e.mods.isPopupMenu()) return;
    held_ = gripAt(mouseX(e));
    drag_.begin(e);
    if (held_ == Grip::beside) {
        const double half = (model_.axis.targetEnd() - model_.axis.targetStart()) / 2.0;
        model_.axis.scrollTo(axis_.placeAt(mouseX(e)) - half);
        held_ = Grip::frame;
    }
    from_ = model_.axis.targetStart();
    to_ = model_.axis.targetEnd();
    setGrip(held_);
}

void WaveOverview::mouseDrag(const juce::MouseEvent& e) {
    View::mouseDrag(e);
    if (held_ == Grip::none || !drag_.update(e)) return;
    const double by = static_cast<double>(drag_.dx()) * axis_.perUnit(), least = 1.0e-4;
    if (held_ == Grip::left) model_.axis.show(std::min(from_ + by, to_ - least), to_, false);
    else if (held_ == Grip::right) model_.axis.show(from_, std::max(to_ + by, from_ + least), false);
    else model_.axis.scrollTo(from_ + by, false);
}

void WaveOverview::mouseUp(const juce::MouseEvent& e) {
    View::mouseUp(e);
    held_ = Grip::none;
    drag_.cancel();
    setGrip(model_.clip() != nullptr && area().contains(mouseX(e), mouseY(e)) ? gripAt(mouseX(e)) : Grip::none);
}

void WaveOverview::mouseDoubleClick(const juce::MouseEvent&) {
    model_.axis.showAll();
    requestFrame();
}

void WaveOverview::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    if (model_.clip() == nullptr) return;
    if (e.mods.isCommandDown()) model_.axis.zoomBy(std::pow(1.15, static_cast<double>(wheelNotches(wheel))), model_.axis.width() / 2.0f);
    else model_.axis.scrollBy(-static_cast<double>(wheelDistance(std::abs(wheel.deltaX) > std::abs(wheel.deltaY) ? wheel.deltaX : wheel.deltaY, wheel)), !wheel.isSmooth);
    requestFrame();
}

std::string WaveOverview::hintText() {
    return ui.tr("The whole recording \xC2\xB7 Drag the frame to scroll, its ends to zoom \xC2\xB7 Double-click shows everything", "整个素材 \xC2\xB7 拖动框滚动，拖两端缩放 \xC2\xB7 双击看全部");
}

}  // namespace bitlody::ui::audioclip
