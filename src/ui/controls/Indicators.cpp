#include "ui/controls/Indicators.h"

#include "ui/controls/Paint.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <utility>
#include <vector>

namespace bitlody::ui {

namespace fonts = gfx::fonts;

namespace {

float clamp01(float v) noexcept { return std::clamp(v, 0.0f, 1.0f); }

}  // namespace

// ---------------------------------------------------------------------------------- progress bar
ProgressBar::ProgressBar(UiContext& context, Tint tint) : Control(context), tint_(tint) { focusable = false; }

void ProgressBar::setValue(std::optional<float> value) {
    if (value) value = clamp01(*value);
    if (value == value_) return;
    // A new task does not run backwards from the end of the last one.
    if (value && (!value_ || *value < shown_.value() - 0.3f)) shown_.snap(*value);
    value_ = value;
    if (value) shown_.set(*value);
    requestFrame();
}

std::string ProgressBar::describe() const {
    const std::string percent = value_ ? std::to_string(static_cast<int>(std::lround(*value_ * 100.0f))) + "%" : std::string();
    return tooltip.empty() ? percent : percent.empty() ? tooltip : tooltip + "  " + percent;
}

void ProgressBar::tick(double dt) {
    Control::tick(dt);
    animate(shown_, dt);
    if (!ui.reducedMotion && !pose && (!value_ || (shown_ > 0.0f && *value_ < 1.0f))) requestFrame();
}

void ProgressBar::draw(Canvas& c) {
    const Theme& t = theme();
    const gfx::ScopedAlpha dim(c, fade());
    const RectF r{0.0f, area().cy() - thickness / 2.0f, area().w, thickness};
    const float rad = thickness / 2.0f;
    const Color color = tint_.in(t);
    c.box(r, t.inset.mix(paint::groove(t), 0.5f), rad);
    c.setSnap(false);
    if (value_) {
        const float w = std::max(shown_ > 0.001f ? thickness : 0.0f, r.w * clamp01(shown_));
        c.box({r.x, r.y, w, r.h}, color, rad);
        // Squares of light run along it while there is still something to do.
        if (!ui.reducedMotion && *value_ < 1.0f && w > 24.0f) {
            const gfx::ScopedClip clip(c, {r.x + rad, r.y, w - 2.0f * rad, r.h});
            const float cell = thickness / 2.0f, head = static_cast<float>(std::fmod(c.time * 0.55, 1.0)) * (w + 60.0f) - 30.0f;
            for (int i = 0; i < 12; ++i) {
                const float x = std::floor((head - static_cast<float>(i) * cell) / cell) * cell, glow = 1.0f - static_cast<float>(i) / 12.0f;
                for (int row = 0; row < 2; ++row)
                    if ((static_cast<int>(x / cell) + row) % 2 == 0) c.rect({r.x + x, r.y + static_cast<float>(row) * cell, cell, cell}, t.highlight.withAlpha(0.45f * glow));
            }
        }
    } else {
        // Unknown: a group of cells goes back and forth and thins out at its ends.
        const float phase = ui.reducedMotion ? 0.5f : 0.5f - 0.5f * static_cast<float>(std::cos(c.time * 2.4)), cell = thickness + 1.0f, length = std::min(r.w * 0.45f, 90.0f), at = (r.w - length) * phase;
        const int n = static_cast<int>(length / cell);
        for (int i = 0; i < n; ++i) {
            const float u = (static_cast<float>(i) + 0.5f) / static_cast<float>(n);
            c.box({r.x + at + static_cast<float>(i) * cell, r.y, thickness, r.h}, color.fade(std::sin(u * std::numbers::pi_v<float>)), rad * 0.5f);
        }
    }
    c.setSnap(true);
}

// --------------------------------------------------------------------------------------- spinner
Spinner::Spinner(UiContext& context, Tint tint) : Control(context), tint_(tint) { focusable = false; }

void Spinner::setSpinning(bool spinning) {
    if (spinning_ == spinning) return;
    spinning_ = spinning;
    requestFrame();
}

void Spinner::tick(double dt) {
    Control::tick(dt);
    there_.set(spinning_ ? 1.0f : 0.0f);
    animate(there_, dt);
    if (spinning_ && !pose) requestFrame();
}

void Spinner::draw(Canvas& c) {
    if (there_ < 0.01f) return;
    constexpr int n = 8;
    const float size = std::min(area().w, area().h), cell = std::max(2.0f, std::round(size * 0.17f)), r = size / 2.0f - cell * 0.6f;
    // It moves in steps, like everything made of pixels, but calmer when less motion is wanted.
    const int head = static_cast<int>(std::fmod(c.time * (ui.reducedMotion ? 2.0 : 12.0), static_cast<double>(n)));
    for (int i = 0; i < n; ++i) {
        const float a = static_cast<float>(i) / n * 2.0f * std::numbers::pi_v<float>;
        const int behind = (head - i + n) % n;
        const float light = std::pow(1.0f - static_cast<float>(behind) / n, 1.6f), s = cell * (0.7f + 0.3f * light);
        c.box({area().cx() + std::sin(a) * r - s / 2.0f, area().cy() - std::cos(a) * r - s / 2.0f, s, s}, tint_.in(theme()).fade((0.14f + 0.86f * light) * there_), s * 0.25f);
    }
}

// ----------------------------------------------------------------------------------------- badge
Badge::Badge(UiContext& context, Caption text, Tint tint) : Control(context), text_(std::move(text)), tint_(tint) {
    focusable = false;
    if (text_.empty()) size_.snap(0.0f);
}

void Badge::setText(Caption text) {
    if (text_ == text) return;
    if (!text.empty()) {
        // From nothing it grows, a different number hops.
        if (text_.empty() || ui.reducedMotion) size_.set(1.0f);
        else size_.kick(9.0f);
        text_ = std::move(text);
    } else {
        text_ = {};
        size_.snap(0.0f);
    }
    requestFrame();
}

int Badge::idealWidth() const { return std::max(16, static_cast<int>(std::ceil(ui.gfx.text.measure({gfx::Face::bold, 9.5f}, text_.in(ui)))) + 10); }

void Badge::tick(double dt) {
    Control::tick(dt);
    if (!text_.empty()) size_.set(1.0f);
    animate(size_, dt);
}

void Badge::draw(Canvas& c) {
    if (text_.empty() || size_ < 0.05f) return;
    const Theme& t = theme();
    const Overdraw room(c, area());
    const float h = 15.0f * size_, w = std::max(15.0f, area().w - 1.0f) * size_;
    const RectF r{area().cx() - w / 2.0f, area().cy() - h / 2.0f, w, h};
    const Color fill = tint_.in(t);
    c.setSnap(!size_.moving());
    c.box(r, fill, h / 2.0f);
    c.setSnap(true);
    c.textIn({gfx::Face::bold, 9.5f * clamp01(size_)}, r, text_.in(ui), paint::onFill(t, fill), Align::center);
}

// ------------------------------------------------------------------------------------------ chip
Chip::Chip(UiContext& context, Caption text, std::string icon) : Control(context), text_(std::move(text)), icon_(std::move(icon)) {}

int Chip::idealWidth() const { return static_cast<int>(std::ceil(ui.gfx.text.measure(fonts::small, text_.in(ui)))) + 20 + (icon_.empty() ? 0 : 16) + (onRemove ? 12 : 0); }

void Chip::setOn(bool on) {
    if (on_ == on) return;
    on_ = on;
    requestFrame();
}

void Chip::activate() {
    if (toggles) {
        on_ = !on_;
        if (on_) sparkle(area().cx(), area().cy(), tint.in(theme()), 4);
        requestFrame();
        if (!fire(onToggle, on_)) return;
    }
    fire(onClick);
}

void Chip::tick(double dt) {
    Control::tick(dt);
    lit_.set(on_ ? 1.0f : 0.0f);
    animate(lit_, dt);
}

void Chip::mouseMove(const juce::MouseEvent& e) {
    if (const bool over = onCross(mouseX(e)); over != overCross_) {
        overCross_ = over;
        requestFrame();
    }
}

void Chip::mouseDown(const juce::MouseEvent& e) {
    if (!acceptPress(e)) return;
    held_ = true;
    overCross_ = onCross(mouseX(e));
    sink(mouseX(e), mouseY(e));
}

void Chip::mouseUp(const juce::MouseEvent& e) {
    if (!std::exchange(held_, false)) return;
    rise();
    if (!isEnabled() || !area().contains(mouseX(e), mouseY(e))) return;
    if (overCross_ && onCross(mouseX(e))) fire(onRemove);
    else if (!overCross_) activate();
}

bool Chip::keyPressed(const juce::KeyPress& key) {
    if (!isEnabled()) return Control::keyPressed(key);
    if (isActivation(key)) {
        sink(area().cx(), area().cy());
        rise();
        activate();
        return true;
    }
    if (onRemove && (key.isKeyCode(juce::KeyPress::deleteKey) || key.isKeyCode(juce::KeyPress::backspaceKey))) {
        fire(onRemove);
        return true;
    }
    return Control::keyPressed(key);
}

void Chip::draw(Canvas& c) {
    const Theme& t = theme();
    const gfx::ScopedAlpha dim(c, fade());
    const Overdraw room(c, area());
    const float h = std::min(area().h, 22.0f), on = clamp01(lit_), g = hover(), rad = h / 2.0f;
    const RectF r{0.0f, area().cy() - h / 2.0f, area().w, h}, f = r.inset(press());
    const Color color = tint.in(t);
    c.setSnap(press() == 0.0f || press() == 1.0f);
    c.box(f, t.raised.mix(t.raisedHover, g).withAlpha(0.75f + 0.25f * g).mix(color.lighter(0.08f * g), on), rad);
    c.setSnap(true);
    drawRipple(c, f, rad, t.text);
    drawFocus(c, r, rad);
    const Color ink = t.textDim.mix(t.text, g).mix(paint::onFill(t, color), on);
    float x = r.x + 10.0f;
    if (!icon_.empty()) {
        c.icon(icon_, x, r.cy() - 6.0f, 12.0f, color.mix(ink, on));
        x += 16.0f;
    }
    c.textIn(fonts::small, {x, r.y, std::max(0.0f, r.right() - (onRemove ? 21.0f : 9.0f) - x), r.h}, text_.in(ui), ink);
    if (onRemove) c.icon("x", r.right() - 18.0f, r.cy() - 5.0f, 10.0f, ink.fade(overCross_ && g > 0.0f ? 1.0f : 0.6f));
}

// -------------------------------------------------------------------------------- tooltip content
TooltipContent::TooltipContent(UiContext& context, Caption title, std::string shortcut, Caption body, std::string icon)
    : View(context), title_(std::move(title)), body_(std::move(body)), shortcut_(std::move(shortcut)), icon_(std::move(icon)) {
    fit();
}

namespace {

std::vector<std::string> keysOf(const std::string& shortcut) {
    std::vector<std::string> keys;
    for (std::size_t from = 0; from < shortcut.size();) {
        auto plus = shortcut.find('+', from + 1);             // "+" itself can be a key
        if (plus == std::string::npos) plus = shortcut.size();
        keys.push_back(shortcut.substr(from, plus - from));
        from = plus + 1;
    }
    return keys;
}

constexpr float kTipPad = 12.0f;

}  // namespace

void TooltipContent::fit(int maxWidth) {
    auto& text = ui.gfx.text;
    float head = (icon_.empty() ? 0.0f : 20.0f) + text.measure(fonts::strong, title_.in(ui));
    for (const auto& k : keysOf(shortcut_)) head += std::max(18.0f, text.measure(fonts::small, k) + 10.0f) + 4.0f;
    if (!shortcut_.empty()) head += 12.0f;
    const float room = static_cast<float>(maxWidth) - 2.0f * kTipPad;
    float w = std::min(head, room), h = 18.0f;
    if (!body_.empty()) {
        const auto lines = text.wrap(fonts::small, body_.in(ui), room);
        for (const auto& l : lines) w = std::max(w, text.measure(fonts::small, l));
        h += 5.0f + gfx::TextEngine::lineHeight(fonts::small) * static_cast<float>(lines.size());
    }
    setSize(static_cast<int>(std::ceil(w + 2.0f * kTipPad)) + 1, static_cast<int>(std::ceil(h + 2.0f * kTipPad - 4.0f)));
}

void TooltipContent::draw(Canvas& c) {
    const Theme& t = theme();
    const RectF line{kTipPad, kTipPad - 2.0f, area().w - 2.0f * kTipPad, 18.0f};
    float x = line.x, right = line.right();
    const auto keys = keysOf(shortcut_);
    for (auto k = keys.rbegin(); k != keys.rend(); ++k) {
        const float w = std::max(18.0f, c.measure(fonts::small, *k) + 10.0f);
        const RectF cap{right - w, line.y, w, line.h};
        paint::raised(c, t, cap, t.raised, 4.0f);
        c.textIn(fonts::small, cap, *k, t.text, Align::center);
        right = cap.x - 4.0f;
    }
    if (!icon_.empty()) {
        c.icon(icon_, x, line.cy() - 7.0f, 14.0f, t.accent);
        x += 20.0f;
    }
    c.textIn(fonts::strong, {x, line.y, right - x + 1.0f, line.h}, title_.in(ui), t.text);
    if (!body_.empty()) c.textBlock(fonts::small, {line.x, line.bottom() + 5.0f, line.w + 0.5f, area().h}, body_.in(ui), t.textDim);
}

// ----------------------------------------------------------------------------------- empty state
EmptyState::EmptyState(UiContext& context, std::string icon, Caption title, Caption message) : View(context), icon_(std::move(icon)), title_(std::move(title)), message_(std::move(message)), chinese_(context.chinese) {}

Button& EmptyState::setAction(Caption text, std::string icon, std::function<void()> action) {
    action_ = std::make_unique<Button>(ui, std::move(text), std::move(icon));
    action_->onClick = std::move(action);
    addAndMakeVisible(*action_);
    resized();
    return *action_;
}

EmptyState::Layout EmptyState::layout() const {
    Layout l{};
    l.width = std::min(320.0f, std::max(0.0f, area().w - 32.0f));
    const float picture = 52.0f, line = gfx::TextEngine::lineHeight(fonts::small);
    const float message = message_.empty() ? 0.0f : 4.0f + line * static_cast<float>(ui.gfx.text.wrap(fonts::small, message_.in(ui), l.width).size()), action = action_ == nullptr ? 0.0f : 42.0f;
    const float all = picture + 10.0f + 20.0f + message + action;
    l.picture = std::max(4.0f, (area().h - all) / 2.0f);
    l.title = l.picture + picture + 10.0f;
    l.message = l.title + 20.0f + 4.0f;
    l.action = l.title + 20.0f + message + 12.0f;
    return l;
}

void EmptyState::resized() {
    if (action_ == nullptr) return;
    const int w = action_->idealWidth() + 8;
    action_->setBounds((getWidth() - w) / 2, static_cast<int>(std::round(layout().action)), w, 30);
    requestFrame();
}

void EmptyState::tick(double) {
    if (chinese_ == ui.chinese) return;
    chinese_ = ui.chinese;
    resized();
}

void EmptyState::draw(Canvas& c) {
    const Theme& t = theme();
    const Layout l = layout();
    const float x = area().cx();
    if (sprite.empty() && icon_ == "bitlody-note") {
        c.brand(std::round(x - 24.0f), std::round(l.picture + 2.0f), 48.0f);
    } else if (sprite.empty()) {
        c.circle(x, l.picture + 26.0f, 26.0f, t.inset);
        c.icon(icon_, x - 13.0f, l.picture + 13.0f, 26.0f, t.textDim);
    } else {
        const auto& s = ui.gfx.sprites.get(sprite);
        const float zoom = std::max(1.0f, std::floor(52.0f / static_cast<float>(std::max(1, s.h))));
        c.sprite(sprite, std::round(x - static_cast<float>(s.w) * zoom / 2.0f), std::round(l.picture + 52.0f - static_cast<float>(s.h) * zoom), zoom);
    }
    c.textIn(fonts::strong, {16.0f, l.title, area().w - 32.0f, 20.0f}, title_.in(ui), t.text, Align::center);
    if (message_.empty()) return;
    const float line = gfx::TextEngine::lineHeight(fonts::small);
    float y = l.message;
    for (const auto& words : ui.gfx.text.wrap(fonts::small, message_.in(ui), l.width)) {
        c.textIn(fonts::small, {x - l.width / 2.0f, y, l.width, line}, words, t.textDim, Align::center);
        y += line;
    }
}

// -------------------------------------------------------------------------------------- splitter
Splitter::Splitter(UiContext& context, bool vertical) : Control(context), vertical_(vertical) {
    focusable = false;
    setMouseCursor(vertical ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::UpDownResizeCursor);
}

std::string Splitter::describe() const {
    if (!tooltip.empty()) return tooltip;
    return onReset ? ui.tr("Drag to resize · Double-click for the standard size", "拖动调整大小 · 双击恢复默认") : ui.tr("Drag to resize", "拖动调整大小");
}

// The splitter itself moves during the drag, so positions are those of the parent.
float Splitter::place(const juce::MouseEvent& e) const {
    const auto p = getParentComponent() != nullptr ? getParentComponent()->getLocalPoint(this, e.position) : e.position;
    return vertical_ ? p.x : p.y;
}

void Splitter::mouseDown(const juce::MouseEvent& e) {
    if (!acceptPress(e)) return;
    if (e.getNumberOfClicks() == 2) {
        fire(onReset);
        return;
    }
    held_ = true;
    start_ = place(e);
    sinkWithoutRipple();
    fire(onBegin);
}

void Splitter::mouseDrag(const juce::MouseEvent& e) {
    if (!held_) return;
    requestFrame();
    fire(onDrag, place(e) - start_);
}

void Splitter::mouseUp(const juce::MouseEvent&) {
    if (!std::exchange(held_, false)) return;
    rise();
    fire(onEnd);
}

void Splitter::draw(Canvas& c) {
    const Theme& t = theme();
    const float h = std::max(hover(), clamp01(press())), p = clamp01(press());
    const RectF r = area();
    if (h > 0.01f) {
        const float length = (vertical_ ? r.h : r.w) * (0.35f + 0.65f * h);
        c.setSnap(false);
        c.box(vertical_ ? RectF{r.cx() - 1.0f, r.cy() - length / 2.0f, 2.0f, length} : RectF{r.cx() - length / 2.0f, r.cy() - 1.0f, length, 2.0f}, t.textFaint.mix(t.accent, p).fade(0.75f * h), 1.0f);
        c.setSnap(true);
    }
    // Three little squares to take hold of.
    for (int i = -1; i <= 1; ++i) {
        const float d = static_cast<float>(i) * (5.0f + h), s = 2.0f + h;
        const float x = r.cx() + (vertical_ ? 0.0f : d), y = r.cy() + (vertical_ ? d : 0.0f);
        c.box({x - s / 2.0f, y - s / 2.0f, s, s}, t.textFaint.mix(t.text, h).mix(t.accent, p), 0.6f);
    }
}

}  // namespace bitlody::ui
