#include "ui/devices/bodies/StepBars.h"

#include "ui/Overlay.h"
#include "ui/controls/Paint.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

namespace bitlody::ui {

namespace fonts = gfx::fonts;

namespace { constexpr float kLoopRoom = 8.0f; }

StepBars::StepBars(DeviceLink& link, Range range) : Picture(link), range_(range) { setMouseCursor(juce::MouseCursor::CrosshairCursor); }

RectF StepBars::plotArea() const {
    RectF r = area().inset(5.0f, 5.0f);
    if (loopStart) r.h -= kLoopRoom - 2.0f;
    return r;
}

void StepBars::setRange(Range range) {
    range_ = range;
    requestFrame();
}

void StepBars::refresh() {
    if (seen_ == link_.shape() && !target_.empty()) return;
    const bool first = seen_ == 0;
    seen_ = link_.shape();
    if (read) target_ = read();
    if (target_.empty()) target_.push_back(range_.base);
    const auto n = target_.size();
    if (first || shown_.size() != n || ui.reducedMotion) shown_ = target_;
    light_.resize(n, 0.0f);
    over_ = std::min(over_, static_cast<int>(n) - 1);
    requestFrame();
}

void StepBars::tick(double dt) {
    Picture::tick(dt);
    refresh();
    bool moving = false;
    const float follow = 1.0f - static_cast<float>(std::exp(-dt / 0.035)), fade = static_cast<float>(std::exp(-dt / 0.09));
    const int now = current && link_.isActive() ? current() : -1;
    for (std::size_t i = 0; i < shown_.size(); ++i) {
        const float way = target_[i] - shown_[i];
        if (std::abs(way) > 0.0005f * (range_.max - range_.min)) {
            shown_[i] += hold_ == Hold::draw ? way : way * follow;
            moving = true;
        } else {
            shown_[i] = target_[i];
        }
        if (static_cast<int>(i) == now) light_[i] = 1.0f;
        else if (light_[i] > 0.01f) {
            light_[i] *= fade;
            moving = true;
        } else {
            light_[i] = 0.0f;
        }
    }
    if (moving) requestFrame();
}

int StepBars::stepAt(float x) const noexcept {
    const RectF plot = plotArea();
    const int n = static_cast<int>(target_.size());
    return n == 0 ? -1 : std::clamp(static_cast<int>(std::floor((x - plot.x) / plot.w * static_cast<float>(n))), 0, n - 1);
}

float StepBars::valueAt(float y) const noexcept {
    const RectF plot = plotArea();
    float v = range_.min + (range_.max - range_.min) * std::clamp((plot.bottom() - y) / plot.h, 0.0f, 1.0f);
    if (range_.step > 0.0f) v = std::round(v / range_.step) * range_.step;
    return std::clamp(v, range_.min, range_.max);
}

// Everything between the last position and this one, so that quick movements leave no gaps.
void StepBars::drawTo(float x, float y) {
    const int from = stepAt(lastX_), to = stepAt(x);
    if (from < 0) return;
    auto next = target_;
    const int way = to >= from ? 1 : -1, count = std::abs(to - from);
    for (int k = 0; k <= count; ++k) {
        const float u = count == 0 ? 1.0f : static_cast<float>(k) / static_cast<float>(count);
        next[static_cast<std::size_t>(from + k * way)] = valueAt(lastY_ + (y - lastY_) * u);
    }
    lastX_ = x;
    lastY_ = y;
    over_ = to;
    if (next != target_) {
        target_ = next;
        if (write) write(target_);
    }
    showValue(to);
    requestFrame();
}

void StepBars::change(std::vector<float> values) {
    target_ = std::move(values);
    if (write) write(target_);
    link_.release();
    requestFrame();
}

void StepBars::showValue(int step) {
    if (ui.overlay == nullptr || !text || step < 0 || step >= static_cast<int>(target_.size())) return;
    const RectF plot = plotArea();
    const float w = plot.w / static_cast<float>(target_.size()), v = target_[static_cast<std::size_t>(step)];
    ui.overlay->showValue(*this, {plot.x + w * static_cast<float>(step), plot.bottom() - plot.h * place(std::max(v, range_.base)) - 4.0f, w, 4.0f}, std::to_string(step + 1) + ":  " + text(step, v));
}

void StepBars::mouseMove(const juce::MouseEvent& e) {
    const bool loop = loopStart && mouseY(e) >= plotArea().bottom() + 1.0f;
    const int step = stepAt(mouseX(e));
    if (step == over_ && loop == overLoop_) return;
    over_ = step;
    overLoop_ = loop;
    setMouseCursor(loop ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::CrosshairCursor);
    requestFrame();
}

void StepBars::mouseExit(const juce::MouseEvent& e) {
    over_ = -1;
    overLoop_ = false;
    Picture::mouseExit(e);
}

void StepBars::mouseDown(const juce::MouseEvent& e) {
    if (!acceptPress(e)) return;
    refresh();
    lastX_ = mouseX(e);
    lastY_ = mouseY(e);
    over_ = stepAt(lastX_);
    requestFrame();
    if (loopStart && lastY_ >= plotArea().bottom() + 1.0f) {
        hold_ = Hold::loop;
        if (moveLoop) moveLoop(over_);
        return;
    }
    if (standard && (e.getNumberOfClicks() == 2 || e.mods.isAltDown() || e.mods.isCommandDown())) {
        auto next = target_;
        next[static_cast<std::size_t>(over_)] = *standard;
        change(std::move(next));
        return;
    }
    hold_ = Hold::draw;
    drawTo(lastX_, lastY_);
}

void StepBars::mouseDrag(const juce::MouseEvent& e) {
    if (hold_ == Hold::draw) drawTo(mouseX(e), mouseY(e));
    else if (hold_ == Hold::loop) {
        const int step = stepAt(mouseX(e));
        if (step != over_ && moveLoop) moveLoop(step);
        over_ = step;
        requestFrame();
    }
}

void StepBars::mouseUp(const juce::MouseEvent& e) {
    Picture::mouseUp(e);
    if (std::exchange(hold_, Hold::none) == Hold::none) return;
    link_.release();
    if (ui.overlay != nullptr) ui.overlay->hideValue();
}

std::string StepBars::hintText() {
    std::string words;
    if (over_ >= 0 && over_ < static_cast<int>(target_.size()) && text && !overLoop_) words = std::to_string(over_ + 1) + ":  " + text(over_, target_[static_cast<std::size_t>(over_)]) + "   ·   ";
    if (overLoop_) return ui.tr("Drag to set where the sequence starts again after its last step", "拖动设定序列播完后从哪一步重新开始");
    return words + ui.tr("Draw with the mouse, right click for more", "按住鼠标绘制，右键更多操作");
}

void StepBars::drawPicture(Canvas& c, RectF plot) {
    refresh();
    const Theme& t = theme();
    const auto n = shown_.size();
    const float w = plot.w / static_cast<float>(n), gap = w > 7.0f ? 1.5f : w > 4.0f ? 1.0f : 0.0f, base = plot.bottom() - plot.h * place(range_.base);
    if (over_ >= 0 && !overLoop_ && isHovered()) c.rect({plot.x + w * static_cast<float>(over_), plot.y, w, plot.h}, t.text.withAlpha(0.07f));
    if (group > 0)
        for (std::size_t i = static_cast<std::size_t>(group); i < n; i += static_cast<std::size_t>(group)) c.rect({plot.x + w * static_cast<float>(i), plot.y, c.hairline(), plot.h}, t.gridBeat.fade(0.7f));
    if (range_.base > range_.min) c.rect({plot.x, base, plot.w, c.hairline()}, t.gridBar.fade(0.8f));

    const Color color = ink();
    for (std::size_t i = 0; i < n; ++i) {
        const float x = plot.x + w * static_cast<float>(i), y = plot.bottom() - plot.h * std::clamp(place(shown_[i]), 0.0f, 1.0f), lit = light_[i];
        const float top = std::min(y, base), high = std::max(std::abs(base - y), 2.0f);
        const RectF bar{x + gap * 0.5f, y > base ? base : base - high, w - gap, high};
        const Color fill = color.mix(t.text, 0.55f * lit);
        if (lit > 0.05f) c.glow(bar, 2.0f, 6.0f, color.withAlpha(0.5f * lit * t.glow));
        c.gradient(bar, fill.withAlpha(y <= base ? 0.62f + 0.3f * lit : 0.26f), fill.withAlpha(y <= base ? 0.26f : 0.62f + 0.3f * lit));
        c.rect({bar.x, y <= base ? top : bar.bottom() - 2.0f, bar.w, 2.0f}, fill);
    }
    if (!loopStart) return;
    // The part that repeats, as a bracket.
    const float from = plot.x + w * static_cast<float>(std::clamp(loopStart(), 0, static_cast<int>(n) - 1)), y = plot.bottom() + 4.0f;
    const Color line = overLoop_ || hold_ == Hold::loop ? t.accent : t.textFaint;
    c.box({from, y, plot.right() - from, 2.0f}, line, 1.0f);
    c.box({from, y - 2.0f, 2.0f, 6.0f}, line, 1.0f);
}

}  // namespace bitlody::ui
