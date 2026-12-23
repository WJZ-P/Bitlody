#include "ui/devices/Picture.h"

#include "ui/Overlay.h"
#include "ui/controls/Paint.h"
#include "ui/controls/Scroll.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>

namespace bitlody::ui {

namespace fonts = gfx::fonts;

void drawScreen(Canvas& c, const Theme& t, RectF r) {
    gfx::BoxStyle style;
    style.fill = t.lcd;
    style.radius = t.controlRadius + 1.0f;
    style.border = t.line.withAlpha(t.dark ? 0.35f : 0.18f);
    c.box(r, style);
}

const Theme& screenTheme(const Theme& theme) {
    if (theme.dark) return theme;
    static Theme screen;
    static const Theme* from = nullptr;
    if (from == &theme && screen.lcd == theme.lcd) return screen;
    from = &theme;
    screen = theme;
    screen.dark = true;
    const Color white(255, 250, 242);
    const auto grey = [&](float amount) { return theme.lcd.mix(white, amount); };
    screen.text = grey(0.9f);
    screen.textDim = grey(0.62f);
    screen.textFaint = grey(0.42f);
    screen.lcdDim = grey(0.5f);
    screen.panel = screen.keyBlack = grey(0.08f);
    screen.panelHeader = grey(0.12f);
    screen.raised = grey(0.2f);
    screen.raisedHover = grey(0.26f);
    screen.raisedPressed = screen.meterOff = grey(0.15f);
    screen.inset = theme.lcd;
    screen.line = screen.lineSoft = screen.gridBar = grey(0.16f);
    screen.gridBeat = grey(0.12f);
    screen.gridSub = grey(0.07f);
    screen.rowWhite = screen.laneA = theme.lcd;
    screen.rowBlack = screen.laneB = screen.rowOutside = theme.lcd.darker(0.12f);
    screen.rowRoot = grey(0.06f);
    for (Color* c : {&screen.accent, &screen.ai, &screen.good, &screen.warn, &screen.danger}) *c = c->mix(white, 0.32f);
    return screen;
}

Picture::Picture(DeviceLink& link) : Control(link.ui), link_(link) { focusable = false; }

void Picture::tick(double dt) {
    Control::tick(dt);
    if (link_.isActive()) requestFrame();
    if (wheelRests_ <= 0.0) return;
    wheelRests_ -= dt;
    requestFrame();
    if (wheelRests_ <= 0.0 && ui.pressed == nullptr) link_.release();       // a drag that has begun meanwhile is a gesture of its own
}

void Picture::draw(Canvas& c) {
    const Theme& t = theme();
    drawnScale_ = c.scale();
    if (face) drawScreen(c, t, area());
    const gfx::ScopedClip inside(c, area().inset(1.0f));
    drawPicture(c, plotArea());
}

bool Picture::isStale() {
    const RectF a = area();
    if (seen_ == link_.shape() && width_ == a.w && height_ == a.h && scale_ == drawnScale_) return false;
    seen_ = link_.shape();
    width_ = a.w;
    height_ = a.h;
    scale_ = drawnScale_;
    return true;
}

void Picture::sample(Line& line, RectF plot, const std::function<float(float)>& y, float step) const {
    const int n = std::max(8, static_cast<int>(plot.w / step));
    line.resize(static_cast<std::size_t>(n) + 1);
    for (int i = 0; i <= n; ++i) {
        const float x = static_cast<float>(i) / static_cast<float>(n);
        line[static_cast<std::size_t>(i)] = {plot.x + plot.w * x, plot.bottom() - plot.h * std::clamp(y(x), -0.2f, 1.2f)};
    }
}

void Picture::drawCurve(Canvas& c, RectF plot, const Line& line, Color color, float from, float strength, float width) const {
    if (line.size() < 2) return;
    if (strength > 0.0f && from <= 0.0f) c.area(line, plot.bottom() + plot.h * 0.2f, color.withAlpha(strength), color.withAlpha(strength * 0.08f));      // the curve may leave the picture
    else if (strength > 0.0f) fillTo(c, line, plot.bottom() - plot.h * from, color.withAlpha(strength));
    stroke(c, line, color, width);
}

// The renderer draws every piece of a line on its own, so the ends of two pieces would show as beads where they
// overlap: the colour is solid here, and points on a straight line are left out.
void Picture::stroke(Canvas& c, const Line& line, Color color, float width) const {
    const Color solid = theme().lcd.mix(color.withAlpha(1.0f), static_cast<float>(color.a) / 255.0f);
    stroke_.clear();
    for (const auto& p : line) {
        if (stroke_.size() >= 2) {
            const auto a = stroke_[stroke_.size() - 2];
            auto& b = stroke_.back();
            const float length = std::hypot(p.x - a.x, p.y - a.y), off = std::abs((b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x)) / std::max(0.001f, length);
            const bool onward = (b.x - a.x) * (p.x - b.x) + (b.y - a.y) * (p.y - b.y) > 0.0f;
            if (onward && (off < 0.004f || (off < 0.03f && length < 10.0f))) {
                b = p;
                continue;
            }
        }
        stroke_.push_back(p);
    }
    c.polyline(stroke_, solid, width);
}

void Picture::fillTo(Canvas& c, const Line& line, float y, Color color) {
    for (std::size_t i = 1; i < line.size(); ++i) {
        const auto a = line[i - 1], b = line[i];
        c.trapezoid(a.x, b.x - a.x, std::min(a.y, y), std::min(b.y, y), std::max(a.y, y), std::max(b.y, y), color);
    }
}

void Picture::drawGrid(Canvas& c, RectF plot, int columns, int rows) const {
    const Color line = theme().gridBeat.fade(0.55f);
    const float hair = c.hairline();
    for (int i = 1; i < columns; ++i) c.rect({plot.x + plot.w * static_cast<float>(i) / static_cast<float>(columns), plot.y, hair, plot.h}, line);
    for (int i = 1; i < rows; ++i) c.rect({plot.x, plot.y + plot.h * static_cast<float>(i) / static_cast<float>(rows), plot.w, hair}, line);
}

void Picture::drawDot(Canvas& c, float x, float y, Color color, float radius) const {
    c.glow({x - radius * 0.6f, y - radius * 0.6f, radius * 1.2f, radius * 1.2f}, radius * 0.6f, radius * 2.6f, color.withAlpha(0.6f * theme().glow));
    c.circle(x, y, radius, theme().dark ? color.lighter(0.55f) : color);
}

void Picture::drawHandle(Canvas& c, float x, float y, Color color, float over, float held, std::string_view label) const {
    const float r = 4.6f + 1.2f * over - 0.5f * held + (label.empty() ? 0.0f : 1.6f);
    c.glow({x - 3.0f, y - 3.0f, 6.0f, 6.0f}, 3.0f, 8.0f + 3.0f * over, color.withAlpha((0.28f + 0.4f * over) * theme().glow));
    c.circle(x, y, r, color, theme().dark ? theme().text : theme().panel, 1.4f);
    if (!label.empty()) c.textIn(gfx::Font{gfx::Face::bold, 8.5f}, {x - r, y - r, 2.0f * r, 2.0f * r}, label, paint::onFill(theme(), color), Align::center);
}

void Picture::note(Canvas& c, RectF plot, std::string_view text, Align align, bool below) const {
    c.textIn(fonts::tiny, {plot.x, below ? plot.bottom() - 10.0f : plot.y - 1.0f, plot.w, 11.0f}, text, theme().lcdDim.mix(theme().textDim, 0.55f), align);
}

float Picture::level() const noexcept {
    const auto* v = link_.visuals();
    if (v == nullptr) return 0.0f;
    const float peak = std::max(v->peakL.load(std::memory_order_relaxed), v->peakR.load(std::memory_order_relaxed));
    return peak <= 0.001f ? 0.0f : std::clamp(1.0f + std::log10(peak) / 3.0f, 0.0f, 1.0f);
}

void Picture::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& details) {
    if (e.mods.isAltDown() && !details.isInertial && wheel(e, wheelNotches(details))) {
        wheelRests_ = 0.5;
        requestFrame();
        return;
    }
    Control::mouseWheelMove(e, details);
}

// ----------------------------------------------------------------------------------------- handles
void HandlePicture::tick(double dt) {
    Picture::tick(dt);
    for (std::size_t i = 0; i < glow_.size(); ++i) {
        glow_[i].set(static_cast<int>(i) == active() ? 1.0f : 0.0f);
        animate(glow_[i], dt);
    }
}

const std::vector<HandlePicture::Handle>& HandlePicture::handles() {
    handles_.clear();
    layHandles(handles_);
    return handles_;
}

int HandlePicture::find(float x, float y) {
    const RectF plot = plotArea();
    const auto& all = handles();
    int best = -1;
    float distance = handleReach;
    for (std::size_t i = 0; i < all.size(); ++i) {
        const float dx = x - (plot.x + plot.w * all[i].x), dy = y - (plot.bottom() - plot.h * all[i].y);
        const float d = all[i].row ? std::min(std::abs(dy) + 4.0f, std::hypot(dx, dy)) : all[i].column ? std::min(std::abs(dx) + 4.0f, std::hypot(dx, dy)) : std::hypot(dx, dy);       // a dot wins over a line
        if (d < distance) {
            distance = d;
            best = static_cast<int>(i);
        }
    }
    return best;
}

void HandlePicture::drawHandles(Canvas& c, RectF plot) {
    const auto& all = handles();
    glow_.resize(all.size(), Spring(0.0f, 0.10f));
    for (std::size_t i = 0; i < all.size(); ++i)
        drawHandle(c, plot.x + plot.w * all[i].x, plot.bottom() - plot.h * all[i].y, theme().accent, glow_[i], held_ == static_cast<int>(i) ? 1.0f : 0.0f);
}

void HandlePicture::mouseMove(const juce::MouseEvent& e) {
    const int now = find(mouseX(e), mouseY(e));
    if (now == over_) return;
    over_ = now;
    setMouseCursor(now >= 0 ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
    requestFrame();
}

void HandlePicture::mouseExit(const juce::MouseEvent& e) {
    over_ = -1;
    Control::mouseExit(e);
}

void HandlePicture::mouseDown(const juce::MouseEvent& e) {
    if (!acceptPress(e)) return;
    requestFrame();
    const int i = find(mouseX(e), mouseY(e));
    if (i < 0) {
        pressedBeside(e);
        return;
    }
    const Handle h = handles()[static_cast<std::size_t>(i)];
    if (e.getNumberOfClicks() == 2 || e.mods.isAltDown() || e.mods.isCommandDown()) {
        doubleClicked(i);
        return;
    }
    held_ = over_ = i;
    const RectF plot = plotArea();
    x_ = h.x;
    y_ = h.y;
    grabX_ = mouseX(e) - (plot.x + plot.w * h.x);
    grabY_ = mouseY(e) - (plot.bottom() - plot.h * h.y);
    lastX_ = mouseX(e);
    lastY_ = mouseY(e);
    showValue(i);
}

void HandlePicture::doubleClicked(int handle) {
    const Handle h = handles()[static_cast<std::size_t>(handle)];
    DeviceLink::Values values;
    for (const Param& p : h.params) values.emplace_back(p, p.spec().def);
    link_.change(values, ui.tr(h.name.en, h.name.zh));
    link_.release();
}

void HandlePicture::mouseDrag(const juce::MouseEvent& e) {
    if (held_ < 0) return;
    const RectF plot = plotArea();
    if (e.mods.isShiftDown()) {
        x_ += (mouseX(e) - lastX_) / plot.w * 0.1f;
        y_ -= (mouseY(e) - lastY_) / plot.h * 0.1f;
        grabX_ = mouseX(e) - (plot.x + plot.w * x_);        // no jump when Shift is let go
        grabY_ = mouseY(e) - (plot.bottom() - plot.h * y_);
    } else {
        x_ = (mouseX(e) - grabX_ - plot.x) / plot.w;
        y_ = (plot.bottom() - mouseY(e) + grabY_) / plot.h;
    }
    lastX_ = mouseX(e);
    lastY_ = mouseY(e);
    moveHandle(held_, std::clamp(x_, 0.0f, 1.0f), std::clamp(y_, 0.0f, 1.0f));
    showValue(held_);
    requestFrame();
}

void HandlePicture::mouseUp(const juce::MouseEvent& e) {
    Control::mouseUp(e);
    if (held_ < 0) return;
    held_ = -1;
    link_.release();
    if (ui.overlay != nullptr) ui.overlay->hideValue();
}

std::string HandlePicture::textOf(int handle) {
    const auto& all = handles();
    std::string text;
    if (handle < static_cast<int>(all.size()))
        for (const Param& p : all[static_cast<std::size_t>(handle)].params) text += (text.empty() ? "" : "   ") + ui.tr(p.spec().name, p.spec().nameZh) + " " + p.spec().format(p.value(), ui.chinese);
    return text;
}

void HandlePicture::showValue(int handle) {
    if (ui.overlay == nullptr || handle >= static_cast<int>(handles().size())) return;
    const Handle h = handles_[static_cast<std::size_t>(handle)];
    const RectF plot = plotArea();
    const float x = h.row ? lastX_ : plot.x + plot.w * h.x, y = h.column ? lastY_ : plot.bottom() - plot.h * h.y;
    ui.overlay->showValue(*this, {x - 6.0f, y - 6.0f, 12.0f, 12.0f}, textOf(handle));
}

std::string HandlePicture::hintText() {
    if (const int i = active(); i >= 0)
        if (const std::string text = textOf(i); !text.empty()) return text + ui.tr("   ·   Drag to change, Shift for fine steps, double click to reset", "   ·   拖动调整，Shift 微调，双击复位");
    return Control::hintText();
}

}  // namespace bitlody::ui
