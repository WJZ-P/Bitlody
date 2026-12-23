#include "ui/controls/Value.h"

#include "ui/controls/Paint.h"
#include "ui/controls/Scroll.h"
#include "ui/controls/TextField.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <utility>

namespace bitlody::ui {

namespace fonts = gfx::fonts;

namespace {

constexpr double kRest = 0.024;                 // length of the detent, as a part of the scale
constexpr double kGestureEnd = 0.6;             // seconds after the last notch or key
constexpr double kStep = 0.02;                  // per notch or key
constexpr double kAudible = -60.0;              // dB: where the wheel and the keys leave silence. Nobody hears less in a mix

float clamp01(float v) noexcept { return std::clamp(v, 0.0f, 1.0f); }

// Only one control is being changed at a time. When another one starts, a wheel gesture that has not
// ended yet ends, so that its undo step and its value bubble do not get in the way.
juce::Component::SafePointer<ValueControl>& currentGesture() {
    static juce::Component::SafePointer<ValueControl> current;
    return current;
}

// The little box in which a value is typed.
class Entry final : public View {
public:
    explicit Entry(UiContext& context) : View(context), field(context) {
        field.setAlign(Align::center);
        field.staysOnReturn = true;
        addAndMakeVisible(field);
        setSize(116, 38);
    }
    void resized() override { field.setBounds(getLocalBounds().reduced(6)); }
    TextField field;
};

}  // namespace

// --------------------------------------------------------------------------------- value control
ValueControl::ValueControl(UiContext& context, ParamSpec spec) : Control(context), spec_(std::move(spec)) { readSpec(); }

ValueControl::~ValueControl() {
    // No callbacks from here: the owner is probably going away as well.
    if (cursorHidden_) juce::Desktop::getInstance().getMainMouseSource().enableUnboundedMouseMovement(false);
}

void ValueControl::readSpec() {
    value_ = std::clamp(spec_.def, spec_.min, spec_.max);
    const double origin = spec_.toNormal(0.0);
    bipolar_ = !spec_.isChoice() && spec_.min < 0.0 && spec_.max > 0.0 && spec_.curve == ParamSpec::Curve::linear && origin > 0.2 && origin < 0.8;
    detent_.reset();
    if (!isDiscrete() && (bipolar_ || spec_.curve == ParamSpec::Curve::fader)) detent_ = origin;
    travel_ = toTravel(spec_.toNormal(value_));
    shown_.snap(static_cast<float>(spec_.toNormal(value_)));
    const std::string help = spec_.help.empty() ? std::string() : "\n" + spec_.help;
    setTip({spec_.name + help, (spec_.nameZh.empty() ? spec_.name : spec_.nameZh) + help});
}

void ValueControl::setSpec(ParamSpec spec) {
    if (!end()) return;
    held_ = false;
    spec_ = std::move(spec);
    outside_.reset();
    live_.reset();
    placed_ = false;
    readSpec();
    requestFrame();
}

int ValueControl::steps() const noexcept { return isDiscrete() ? std::max(1, static_cast<int>(std::lround(spec_.max - spec_.min))) : 0; }
float ValueControl::shown() const noexcept { return clamp01(shown_); }
float ValueControl::zero() const noexcept { return bipolar_ ? static_cast<float>(spec_.toNormal(0.0)) : 0.0f; }

double ValueControl::toTravel(double n) const noexcept {
    if (!detent_) return n;
    return n < *detent_ - 1.0e-9 ? n : n > *detent_ + 1.0e-9 ? n + kRest : *detent_ + kRest / 2.0;
}

double ValueControl::fromTravel(double t) const noexcept {
    if (!detent_) return std::clamp(t, 0.0, 1.0);
    return std::clamp(t <= *detent_ ? t : t >= *detent_ + kRest ? t - kRest : *detent_, 0.0, 1.0);
}

double ValueControl::valueAt(double n) const noexcept { return detent_ && std::abs(n - *detent_) < 1.0e-9 ? 0.0 : spec_.fromNormal(n); }

void ValueControl::setValue(double value) {
    value = spec_.clamp(value);
    if (isChanging()) {
        outside_ = value;
        return;
    }
    if (value == value_) return;
    value_ = value;
    const auto n = static_cast<float>(spec_.toNormal(value));
    if (placed_) {
        shown_.set(n);
        flash_.trigger();
    } else {
        shown_.snap(n);
    }
    requestFrame();
}

void ValueControl::setLive(std::optional<double> value) {
    std::optional<float> n;
    if (value) n = static_cast<float>(spec_.toNormal(spec_.clamp(*value)));
    if (n.has_value() == live_.has_value() && (!n || std::abs(*n - *live_) < 0.0005f)) return;
    live_ = n;
    requestFrame();
}

void ValueControl::setLearning(bool learning) {
    if (learning_ == learning) return;
    learning_ = learning;
    requestFrame();
}

// -------------------------------------------------------------------------------------- gestures
bool ValueControl::begin() {
    if (gesture_) return true;
    const juce::Component::SafePointer<juce::Component> alive(this);
    if (auto* other = currentGesture().getComponent(); other != nullptr && other != this) other->end();
    if (alive == nullptr) return false;
    gesture_ = true;
    currentGesture() = this;
    return fire(onBegin);
}

bool ValueControl::end() {
    endsIn_ = 0.0;
    hideBubble();
    if (currentGesture() == this) currentGesture() = nullptr;
    if (!gesture_) return true;
    gesture_ = false;
    if (!fire(onEnd)) return false;
    if (const auto value = std::exchange(outside_, std::nullopt)) setValue(*value);
    return true;
}

bool ValueControl::apply(double value, Motion motion) {
    value = spec_.clamp(isDiscrete() ? std::round(value) : value);
    if (value != value_) {
        if (!begin()) return false;
        value_ = value;
        travel_ = toTravel(spec_.toNormal(value));
        const auto n = static_cast<float>(spec_.toNormal(value));
        // The knob is in the hand of the user: it follows without delay. Steps click into place.
        if (motion == Motion::follow && !isDiscrete()) shown_.snap(n);
        else shown_.set(n);
        requestFrame();
        if (!fire(onChange, value)) return false;
    }
    if (isChanging()) showBubble();
    return true;
}

bool ValueControl::nudge(double amount, bool fine) {
    const double travel = fine ? toTravel(std::clamp(fromTravel(travel_) + amount * 0.1, 0.0, 1.0)) : std::clamp(travel_ + amount, 0.0, detent_ ? 1.0 + kRest : 1.0);
    if (!apply(valueAt(fromTravel(travel)), Motion::follow)) return false;
    travel_ = travel;                                       // also what is too little for a step, or lost in the detent
    return true;
}

void ValueControl::change(double value) {
    const bool held = held_;
    if (apply(value, Motion::glide) && !held) end();
}

bool ValueControl::stepBy(double count, bool fine) {
    double next = value_;
    if (isDiscrete()) {
        partialStep_ = partialStep_ * count < 0.0 ? count : partialStep_ + count;      // trackpads send fractions of a step
        const double whole = std::trunc(partialStep_ + (partialStep_ > 0.0 ? 1.0e-6 : -1.0e-6));
        partialStep_ -= whole;
        next = value_ + whole;
    } else {
        // The lowest part of a fader is all silence, and longer than a step: that would never get out of there.
        const bool silent = spec_.curve == ParamSpec::Curve::fader && value_ <= spec_.min;
        const double from = spec_.toNormal(silent && count > 0.0 ? std::max(spec_.min, kAudible) : value_);
        double to = std::clamp(from + count * (fine ? kStep * 0.1 : kStep), 0.0, 1.0);
        if (detent_ && (from - *detent_) * (to - *detent_) < -1.0e-12) to = *detent_;       // never skips the centre
        next = valueAt(to);
    }
    return apply(next, Motion::glide);
}

void ValueControl::showBubble() {
    if (!showsBubble || ui.overlay == nullptr) return;
    bubble_ = true;
    ui.overlay->showValue(*this, bubbleArea(), valueText());
}

void ValueControl::hideBubble() {
    if (std::exchange(bubble_, false) && ui.overlay != nullptr) ui.overlay->hideValue();
}

void ValueControl::tick(double dt) {
    Control::tick(dt);
    placed_ = true;
    animate(shown_, dt);
    animate(flash_, dt);
    if (learning_ && !ui.reducedMotion) requestFrame();
    if (endsIn_ > 0.0) {
        requestFrame();
        endsIn_ -= dt;
        if (endsIn_ <= 0.0) later([this] { if (endsIn_ <= 0.0 && !held_) end(); });
    }
}

// ----------------------------------------------------------------------------------------- input
void ValueControl::hideCursorFor(const juce::MouseEvent& e) {
    // Only for a real mouse: input made up by tests and AIs must not move the pointer of the user.
    if (cursorHidden_ || !e.source.isDragging()) return;
    cursorHidden_ = true;
    e.source.enableUnboundedMouseMovement(true);
}

void ValueControl::mouseDown(const juce::MouseEvent& e) {
    if (!acceptPress(e)) return;
    if (!end()) return;                                     // the wheel was used a moment ago
    if (e.getNumberOfClicks() == 2) {
        doubleClicked();
        return;
    }
    if (e.mods.isCommandDown() || e.mods.isAltDown()) {
        startRipple(mouseX(e), mouseY(e));
        reset();
        return;
    }
    held_ = true;
    lastX_ = mouseX(e);
    lastY_ = mouseY(e);
    travel_ = toTravel(spec_.toNormal(value_));
    sink(lastX_, lastY_);
    showBubble();
    beginDrag(e);
}

void ValueControl::mouseDrag(const juce::MouseEvent& e) {
    if (!held_) return;
    const float dx = mouseX(e) - lastX_, dy = mouseY(e) - lastY_;
    lastX_ = mouseX(e);
    lastY_ = mouseY(e);
    if (dx != 0.0f || dy != 0.0f) dragBy(e, dx, dy);
}

void ValueControl::mouseUp(const juce::MouseEvent& e) {
    if (!held_) return;
    held_ = false;
    rise();
    if (std::exchange(cursorHidden_, false)) {
        auto source = e.source;
        source.enableUnboundedMouseMovement(false);
        source.setScreenPosition(e.getMouseDownScreenPosition().toFloat());
    }
    end();
}

// The wheel belongs to the page, which scrolls. With Alt it changes the value under the pointer.
void ValueControl::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    if (!isEnabled() || !e.mods.isAltDown() || e.mods.isCtrlDown() || e.mods.isCommandDown()) {
        Control::mouseWheelMove(e, wheel);
        return;
    }
    const float notches = wheelNotches(wheel);
    if (wheel.isInertial || notches == 0.0f) return;        // values do not coast
    if (stepBy(notches, e.mods.isShiftDown()) && !held_ && gesture_) {
        endsIn_ = kGestureEnd;
        requestFrame();
    }
}

bool ValueControl::keyPressed(const juce::KeyPress& key) {
    const auto mods = key.getModifiers();
    if (!isEnabled() || mods.isCommandDown() || mods.isCtrlDown() || mods.isAltDown()) return Control::keyPressed(key);
    double count = 0.0;
    if (key.isKeyCode(juce::KeyPress::upKey) || key.isKeyCode(juce::KeyPress::rightKey)) count = 1.0;
    else if (key.isKeyCode(juce::KeyPress::downKey) || key.isKeyCode(juce::KeyPress::leftKey)) count = -1.0;
    else if (key.isKeyCode(juce::KeyPress::pageUpKey)) count = steps() > 0 && steps() < 20 ? 2.0 : 10.0;
    else if (key.isKeyCode(juce::KeyPress::pageDownKey)) count = steps() > 0 && steps() < 20 ? -2.0 : -10.0;
    else if (key.isKeyCode(juce::KeyPress::homeKey)) return change(spec_.min), true;
    else if (key.isKeyCode(juce::KeyPress::endKey)) return change(spec_.max), true;
    else if (key.isKeyCode(juce::KeyPress::deleteKey) || key.isKeyCode(juce::KeyPress::backspaceKey)) return reset(), true;
    else if (key.isKeyCode(juce::KeyPress::returnKey)) {
        if (spec_.isChoice()) contextMenu(area().cx(), area().cy());      // a name out of a list, not a number
        else typeValue();
        return true;
    }
    else {
        const auto c = key.getTextCharacter() != 0 ? key.getTextCharacter() : static_cast<juce::juce_wchar>(key.getKeyCode());
        if (!spec_.isChoice() && ((c >= '0' && c <= '9') || c == '-' || c == '.')) {
            openEntry(std::string(1, static_cast<char>(c)));
            return true;
        }
        return Control::keyPressed(key);
    }
    if (stepBy(count, mods.isShiftDown()) && !held_ && gesture_) {
        endsIn_ = kGestureEnd;
        requestFrame();
    }
    return true;
}

std::string ValueControl::describe() const {
    const auto& name = ui.tr(spec_.name, spec_.nameZh);
    return (name.empty() ? std::string() : name + "  ") + valueText() + ui.tr(" · Drag to change · Shift for fine steps · Double-click resets", " · 拖动调整 · Shift 微调 · 双击复位");
}

// The default for right clicks: type, reset, copy and paste, or the list of choices.
void ValueControl::contextMenu(float x, float y) {
    if (onMenu) {
        fire(onMenu, x, y);
        return;
    }
    if (ui.overlay == nullptr) return;
    const juce::Component::SafePointer<ValueControl> self(this);
    std::vector<MenuItem> items;
    const auto add = [&](std::string text, const char* icon, std::function<void()> action) {
        MenuItem m;
        m.text = std::move(text);
        m.icon = icon;
        m.action = std::move(action);
        items.push_back(std::move(m));
    };
    if (spec_.isChoice()) {
        const auto& names = ui.chinese && spec_.choicesZh.size() == spec_.choices.size() ? spec_.choicesZh : spec_.choices;
        for (std::size_t i = 0; i < names.size(); ++i) {
            add(names[i], "", [self, i] { if (self != nullptr) self->change(static_cast<double>(i)); });
            items.back().checked = static_cast<int>(i) == static_cast<int>(std::lround(value_));
        }
    } else {
        add(ui.tr("Type a value…", "输入数值…"), "pencil-simple", [self] { if (self != nullptr) self->typeValue(); });
        add(ui.tr(std::string("Copy value"), std::string("复制数值")), "copy", [self] { if (self != nullptr) clipboard().write(self->valueText()); });
        add(ui.tr(std::string("Paste value"), std::string("粘贴数值")), "clipboard", [self] {
            if (self == nullptr) return;
            const auto text = clipboard().read();
            if (const auto v = self->parse ? self->parse(text) : self->spec_.parse(text)) self->change(*v);
        });
    }
    items.push_back(MenuItem::line());
    const std::string standard = format ? format(spec_.def) : spec_.format(spec_.def, ui.chinese);
    add(ui.tr("Reset to ", "复位到 ") + standard, "arrow-counter-clockwise", [self] { if (self != nullptr) self->reset(); });
    items.back().enabled = value_ != spec_.def;
    if (onMenuItems && !fire(onMenuItems, items)) return;
    ui.overlay->showContextMenu(std::move(items), *this, x, y);
}

void ValueControl::openEntry(std::string initial) {
    if (ui.overlay == nullptr || !isEnabled()) return;
    if (!end()) return;
    auto entry = std::make_unique<Entry>(ui);
    TextField& field = entry->field;
    const juce::Component::SafePointer<ValueControl> self(this);
    const juce::Component::SafePointer<TextField> box(&field);
    field.id = "value_entry";
    field.setText(valueText());
    field.onChange = [box](const std::string&) { if (box != nullptr) box->setInvalid(false); };
    field.onKey = [self, box](const juce::KeyPress& key) {
        if (!key.isKeyCode(juce::KeyPress::returnKey)) return false;
        const auto v = self == nullptr || box == nullptr ? std::nullopt : self->parse ? self->parse(box->text()) : self->spec_.parse(box->text());
        if (!v) {
            if (box != nullptr) box->setInvalid(true);
            return true;
        }
        auto* const overlay = self->ui.overlay;
        self->change(*v);
        if (overlay != nullptr) overlay->close();
        return true;
    };
    ui.overlay->showPopup(std::move(entry), *this, bubbleArea());
    if (box == nullptr) return;
    box->startTyping(true);
    if (!initial.empty()) box->replaceAll(initial);
}

void ValueControl::drawLearning(Canvas& c, RectF r, float radius) const {
    if (!learning_) return;
    const float beat = ui.reducedMotion ? 1.0f : 0.5f - 0.5f * static_cast<float>(std::cos(c.time * 2.0 * std::numbers::pi * 1.4));
    c.glow(r, radius, 6.0f + 3.0f * beat, theme().accent.withAlpha((0.15f + 0.3f * beat) * theme().glow));
    c.outline(r.inset(-1.5f - 1.5f * beat), theme().accent.withAlpha(0.55f + 0.45f * beat), radius + 1.5f + 1.5f * beat, 1.5f);
}

// ------------------------------------------------------------------------------------------ knob
namespace {
constexpr float kLabelRoom = 14.0f, kSweep = 135.0f;
}

Knob::Knob(UiContext& context, ParamSpec spec) : ValueControl(context, std::move(spec)) {}

Knob::Shape Knob::shape() const noexcept {
    const RectF a = area();
    const float room = showsLabel ? kLabelRoom : 0.0f, r = radius > 0.0f ? radius : std::max(6.0f, std::min(a.w / 2.0f, (a.h - room) / 2.0f) - 0.5f);
    return {a.cx(), showsLabel ? std::max(r + 0.5f, (a.h - room) / 2.0f) : a.cy(), r};
}

RectF Knob::bubbleArea() const {
    // A little higher than the ring: the shadow of the bubble must not fall on it.
    const Shape s = shape();
    return {s.x - s.r, s.y - s.r - 4.0f, 2.0f * s.r, 2.0f * s.r + 4.0f};
}

void Knob::beginDrag(const juce::MouseEvent&) {
    circular_ = ui.session.settings().get<std::string>("ui.knob_drag", "vertical") == "circular";
    angle_.reset();
}

void Knob::dragBy(const juce::MouseEvent& e, float dx, float dy) {
    const bool fine = e.mods.isShiftDown();
    if (!circular_) {
        hideCursorFor(e);
        const double way = isDiscrete() ? std::clamp(steps() * 14.0, 160.0, 420.0) : 200.0;
        nudge(-dy / way, fine);
        return;
    }
    // Around the centre: by the angle between this event and the last one.
    const Shape s = shape();
    const float x = mouseX(e) - s.x, y = mouseY(e) - s.y;
    if (!angle_) angle_ = std::atan2(x - dx, -(y - dy)) * 180.0f / std::numbers::pi_v<float>;
    if (std::hypot(x, y) < 4.0f) return;                    // no direction so close to the centre
    const float now = std::atan2(x, -y) * 180.0f / std::numbers::pi_v<float>;
    float turned = now - *angle_;
    if (turned > 180.0f) turned -= 360.0f;
    if (turned < -180.0f) turned += 360.0f;
    angle_ = now;
    nudge(turned / (2.0f * kSweep), fine);
}

void Knob::draw(Canvas& c) {
    const Theme& t = theme();
    const gfx::ScopedAlpha dim(c, fade());
    const Overdraw room(c, area());
    const Shape s = shape();
    const float h = hover(), p = clamp01(press()), r = s.r, thick = std::clamp(r * 0.16f, 2.2f, 3.4f), lit = std::max(flash(), 0.35f * h);
    const Color color = tint.in(t).lighter(0.08f * h);
    const auto degrees = [](float n) { return -kSweep + 2.0f * kSweep * n; };
    const float at = degrees(shown());

    drawLearning(c, {s.x - r, s.y - r, r * 2.0f, r * 2.0f}, r);

    // The ring. A few choices are shown as segments, one of them lit.
    if (spec().isChoice() && steps() <= 11) {
        const int n = steps() + 1, now = static_cast<int>(std::lround(value()));
        const float each = 2.0f * kSweep / static_cast<float>(n), gap = std::min(each * 0.3f, 150.0f / r);
        for (int i = 0; i < n; ++i) {
            const float a = -kSweep + each * static_cast<float>(i);
            c.ring(s.x, s.y, r, thick, a + gap / 2.0f, a + each - gap / 2.0f, i == now ? color : paint::groove(t));
        }
    } else {
        c.ring(s.x, s.y, r, thick, -kSweep, kSweep, paint::groove(t));
        const float from = degrees(zero());
        if (std::abs(at - from) > 0.5f) c.ring(s.x, s.y, r, thick, std::min(from, at), std::max(from, at), color);
        else if (isBipolar()) c.ring(s.x, s.y, r, thick, from - 40.0f / r, from + 40.0f / r, color.fade(0.8f));      // zero is a value, too
    }
    if (lit > 0.02f) c.glow({s.x - r * 0.75f, s.y - r * 0.75f, r * 1.5f, r * 1.5f}, r * 0.75f, r * 0.55f, color.withAlpha((0.22f * h + 0.55f * flash()) * t.glow));

    // The cap
    const float cap = r - std::max(3.5f, r * 0.28f) + 0.5f * h * (1.0f - p) - 0.7f * press();
    c.shadow({s.x - cap, s.y - cap + 1.5f + 0.8f * h, cap * 2.0f, cap * 2.0f}, cap, 4.0f + 1.5f * h, t.shadow.fade(1.0f - 0.35f * p));
    const Color body = t.raised.mix(t.raisedHover, 0.8f * h);
    c.circle(s.x, s.y, cap, body.lighter(0.16f - 0.08f * p), body.darker(0.08f), t.line.withAlpha(0.35f), 1.0f);

    // The pointer
    const float a = at * std::numbers::pi_v<float> / 180.0f, sx = std::sin(a), cy = -std::cos(a), outer = cap - 1.5f, inner = std::max(1.0f, cap * 0.42f);
    c.line(s.x + sx * inner, s.y + cy * inner, s.x + sx * outer, s.y + cy * outer, paint::gripColor(t).mix(t.text, t.dark ? 0.0f : 0.8f), std::clamp(r * 0.13f, 1.8f, 2.4f));

    // What automation makes of it right now: a dot that rides on the ring.
    if (const auto now = live()) {
        const float b = degrees(clamp01(*now)), q = b * std::numbers::pi_v<float> / 180.0f;
        if (std::abs(b - at) > 1.0f) c.ring(s.x, s.y, r, thick, std::min(at, b), std::max(at, b), color.fade(0.45f));
        c.circle(s.x + std::sin(q) * (r - thick / 2.0f), s.y - std::cos(q) * (r - thick / 2.0f), std::max(2.0f, thick * 0.85f), t.text, paint::groove(t), 1.0f);
    }
    drawRipple(c, {s.x - cap, s.y - cap, cap * 2.0f, cap * 2.0f}, cap, t.text.fade(0.7f));
    drawFocus(c, {s.x - r, s.y - r, r * 2.0f, r * 2.0f}, r);

    if (!showsLabel) return;
    const float value = isChanging() ? 1.0f : clamp01(h), base = s.y + r + 11.0f;
    const RectF line{0.0f, base - 9.0f, area().w, 12.0f};
    const float baseline = line.y + (line.h + gfx::TextEngine::capHeight(fonts::tiny)) / 2.0f;
    const auto text = [&](const std::string& words, Color ink, float alpha) {
        if (alpha < 0.02f || words.empty()) return;
        c.text(fonts::tiny, area().cx(), baseline, c.measure(fonts::tiny, words) > area().w + 6.0f ? ui.gfx.text.elide(fonts::tiny, words, area().w + 6.0f) : words, ink.fade(alpha), Align::center);
    };
    const auto& name = label.empty() ? ui.tr(spec().name, spec().nameZh) : label.in(ui);
    text(name.empty() ? spec().name : name, t.textDim, 1.0f - value);
    text(valueText(), t.text, value);
}

// ---------------------------------------------------------------------------------------- slider
RectF Slider::bubbleArea() const { return {gripX() - gripRadius, area().cy() - gripRadius, gripRadius * 2.0f, gripRadius * 2.0f}; }

void Slider::beginDrag(const juce::MouseEvent& e) {
    grab_ = mouseX(e) - gripX();
    if (std::abs(grab_) <= gripRadius + 3.0f) return;
    grab_ = 0.0f;
    apply(spec().fromNormal(std::clamp((mouseX(e) - startX()) / length(), 0.0f, 1.0f)), Motion::glide);
}

void Slider::dragBy(const juce::MouseEvent& e, float dx, float) {
    if (e.mods.isShiftDown()) {
        if (nudge(dx / length(), true)) grab_ = mouseX(e) - gripX();       // no jump when Shift is let go
        return;
    }
    double n = std::clamp((mouseX(e) - grab_ - startX()) / length(), 0.0f, 1.0f);
    if (const auto rest = detent(); rest && std::abs(n - *rest) * length() < 3.0) n = *rest;
    apply(valueAt(n), Motion::follow);
}

void Slider::draw(Canvas& c) {
    const Theme& t = theme();
    const gfx::ScopedAlpha dim(c, fade());
    const Overdraw room(c, area());
    const float y = area().cy(), h = hover(), x = gripX(), from = startX() + length() * zero();
    const Color color = tint.in(t).lighter(0.08f * h);
    const RectF groove{startX() - 2.0f, y - 2.0f, length() + 4.0f, 4.0f};
    drawLearning(c, groove, 2.0f);
    c.box(groove, paint::groove(t).mix(t.inset, 0.35f), 2.0f);
    c.setSnap(false);
    if (std::abs(x - from) > 0.5f) c.box({isBipolar() ? std::min(from, x) : groove.x, y - 2.0f, isBipolar() ? std::abs(x - from) : x - groove.x, 4.0f}, color, 2.0f);
    c.setSnap(true);
    if (isBipolar()) c.box({from - 1.0f, y - 4.0f, 2.0f, 8.0f}, t.textFaint, 1.0f);
    if (const auto now = live()) c.circle(startX() + length() * clamp01(*now), y, 2.4f, t.text, paint::groove(t), 1.0f);
    if (const float lit = std::max(flash(), 0.3f * h); lit > 0.02f) c.glow({x - gripRadius, y - gripRadius, gripRadius * 2.0f, gripRadius * 2.0f}, gripRadius, 7.0f, color.withAlpha(0.6f * lit * t.glow));
    paint::grip(c, t, x, y, gripRadius + 0.8f * h * (1.0f - clamp01(press())) - 0.6f * press());
    drawFocus(c, {x - gripRadius, y - gripRadius, gripRadius * 2.0f, gripRadius * 2.0f}, gripRadius);
}

// ----------------------------------------------------------------------------------------- fader
float Fader::yOf(double value) const noexcept { return kHandleHeight / 2.0f + length() * (1.0f - static_cast<float>(spec().toNormal(value))); }

RectF Fader::bubbleArea() const { return {centreX() - kHandleWidth / 2.0f, length() * (1.0f - shown()), kHandleWidth, kHandleHeight}; }

void Fader::dragBy(const juce::MouseEvent& e, float, float dy) { nudge(-dy / length(), e.mods.isShiftDown()); }

void Fader::draw(Canvas& c) {
    const Theme& t = theme();
    const gfx::ScopedAlpha dim(c, fade());
    const Overdraw room(c, area());
    const float x = centreX(), h = hover(), p = clamp01(press()), top = kHandleHeight / 2.0f, y = top + length() * (1.0f - shown());
    const Color color = tint.in(t);

    if (showsScale) {
        float labelled = -100.0f;
        for (const int db : {12, 6, 0, -6, -12, -18, -24, -36, -48, -60}) {
            if (db < spec().min || db > spec().max) continue;
            const float at = yOf(db), unity = yOf(0.0);
            c.rect({x - 14.0f, at - c.hairline() / 2.0f, db == 0 ? 7.0f : 4.0f, c.hairline()}, db == 0 ? t.textDim : t.textFaint.fade(0.7f));
            // The marks get closer towards the bottom: not every one has room for its number.
            if (db != 0 && (at - labelled < 10.0f || std::abs(at - unity) < 10.0f)) continue;
            labelled = at;
            c.text(fonts::tiny, x - 17.0f, at + gfx::TextEngine::capHeight(fonts::tiny) / 2.0f, db > 0 ? "+" + std::to_string(db) : std::to_string(db), db == 0 ? t.textDim : t.textFaint, Align::right);
        }
    }
    c.box({x - 2.5f, top - 3.0f, 5.0f, length() + 6.0f}, paint::groove(t).mix(t.inset, 0.35f), 2.5f);
    c.setSnap(false);
    if (y < top + length()) c.box({x - 2.5f, y, 5.0f, top + length() + 3.0f - y}, color.withAlpha(0.72f + 0.2f * std::max(h, flash())), 2.5f);
    if (const auto now = live()) c.circle(x, top + length() * (1.0f - clamp01(*now)), 2.6f, t.text, paint::groove(t), 1.0f);

    const RectF full{x - kHandleWidth / 2.0f, y - kHandleHeight / 2.0f, kHandleWidth, kHandleHeight}, f = full.inset(0.8f * press(), 0.6f * press());
    drawLearning(c, f, 4.0f);
    if (const float lit = std::max(flash(), 0.25f * h); lit > 0.02f) c.glow(f, 4.0f, 8.0f, color.withAlpha(0.45f * lit * t.glow));
    gfx::BoxStyle s;
    const Color body = t.raised.mix(t.raisedHover, 0.8f * h);
    s.fill = body.lighter((t.dark ? 0.30f : 0.45f) - 0.12f * p);
    s.fillBottom = body.lighter(0.06f);
    s.radius = 4.0f;
    s.highlight = t.highlight;
    s.border = t.dark ? Color(0, 0, 0, 0) : t.line.withAlpha(0.5f);
    s.shadow = t.shadow;
    s.shadowBlur = 5.0f + 2.0f * h;
    s.shadowY = 2.0f + h - 1.2f * p;
    // Whole pixels at rest keep the line in the middle sharp.
    c.setSnap(!isHeld() && press() == 0.0f);
    c.box(f, s);
    c.box({f.x + 4.0f, f.cy() - 0.75f, f.w - 8.0f, 1.5f}, color, 0.75f);
    c.setSnap(true);
    drawRipple(c, f, 4.0f, t.text.fade(0.8f));
    drawFocus(c, f, 4.0f);
}

// ---------------------------------------------------------------------------------- number field
NumberField::NumberField(UiContext& context, ParamSpec spec) : ValueControl(context, std::move(spec)) { showsBubble = false; }

NumberField::~NumberField() = default;

bool NumberField::isTyping() const noexcept { return editor_ != nullptr && editor_->isVisible(); }

std::string NumberField::number() const {
    std::string text = valueText();
    if (const auto& unit = spec().unit; !showsUnit && !unit.empty() && text.size() > unit.size() && text.compare(text.size() - unit.size(), unit.size(), unit) == 0) {
        text.resize(text.size() - unit.size());
        while (!text.empty() && text.back() == ' ') text.pop_back();
    }
    return text;
}

// The text cut at its dots, each part with its place in the field.
std::vector<NumberField::Part> NumberField::split() const {
    const std::string text = number();
    const float pad = bare ? 0.0f : 8.0f, all = std::min(ui.gfx.text.measure(font, text), area().w - 2.0f * pad);
    float x = align == Align::left ? pad : align == Align::right ? area().w - pad - all : (area().w - all) / 2.0f;
    std::vector<Part> parts;
    for (std::size_t from = 0; from <= text.size();) {
        std::size_t dot = steps.size() > parts.size() + 1 ? text.find('.', from) : std::string::npos;
        if (dot == std::string::npos) dot = text.size();
        Part p;
        p.text = text.substr(from, dot - from + 1);
        p.x = x;
        p.w = ui.gfx.text.measure(font, p.text);
        x += p.w;
        parts.push_back(std::move(p));
        from = dot + 1;
    }
    return parts;
}

int NumberField::partAt(float x) const {
    const auto parts = split();
    int at = 0;
    for (std::size_t i = 1; i < parts.size(); ++i)
        if (x >= parts[i].x) at = static_cast<int>(i);
    return at;
}

bool NumberField::add(double count, bool fine) {
    if (steps.empty()) return ValueControl::stepBy(count, fine);
    const auto at = static_cast<std::size_t>(std::clamp(part_, 0, static_cast<int>(steps.size()) - 1));
    // Shift reaches for the next finer part.
    const double step = !fine ? steps[at] : at + 1 < steps.size() ? steps[at + 1] : isDiscrete() ? steps[at] : steps[at] * 0.1;
    return apply(std::round((value() + count * step) * 1.0e6) / 1.0e6, Motion::glide);      // sums of 0.1 should stay readable
}

bool NumberField::stepBy(double count, bool fine) {
    if (steps.empty()) return ValueControl::stepBy(count, fine);
    dragged_ = dragged_ * count < 0.0 ? static_cast<float>(count) : dragged_ + static_cast<float>(count);
    const float whole = std::trunc(dragged_ + (dragged_ > 0.0f ? 1.0e-3f : -1.0e-3f));
    dragged_ -= whole;
    return whole == 0.0f || add(whole, fine);
}

void NumberField::beginDrag(const juce::MouseEvent& e) {
    part_ = partAt(mouseX(e));
    dragged_ = 0.0f;
    axis_ = 0;
}

void NumberField::dragBy(const juce::MouseEvent& e, float dx, float dy) {
    if (axis_ == 0) {
        const float x = std::abs(mouseX(e) - e.mouseDownPosition.x), y = std::abs(mouseY(e) - e.mouseDownPosition.y);
        if (std::max(x, y) < 3.0f) return;
        axis_ = x > y ? 1 : 2;
        dragged_ = 0.0f;
    }
    hideCursorFor(e);
    const float way = axis_ == 1 ? dx : -dy;
    if (steps.empty()) {
        nudge(way / (isDiscrete() ? std::clamp(ValueControl::steps() * 6.0, 160.0, 420.0) : 200.0), e.mods.isShiftDown());
        return;
    }
    dragged_ += way / 4.0f;
    const float whole = std::trunc(dragged_);
    dragged_ -= whole;
    if (whole != 0.0f) add(whole, e.mods.isShiftDown());
}

void NumberField::mouseMove(const juce::MouseEvent& e) {
    if (const int at = partAt(mouseX(e)); at != part_) {
        part_ = at;
        requestFrame();
    }
}

void NumberField::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    if (!isHeld()) part_ = partAt(mouseX(e));
    ValueControl::mouseWheelMove(e, wheel);
}

void NumberField::openEntry(std::string initial) {
    if (!isEnabled() || isTyping()) return;
    editor_ = std::make_unique<TextField>(ui);
    editor_->id = id.empty() ? std::string() : id + ".entry";
    editor_->font = font;
    editor_->ink = ink;
    editor_->setAlign(align);
    editor_->staysOnReturn = true;
    editor_->focusable = false;
    editor_->setText(number());
    editor_->onChange = [this](const std::string&) { editor_->setInvalid(false); };
    editor_->onCommit = [this](const std::string& text) {
        const auto v = parse ? parse(text) : spec().parse(text);
        if (!v) {
            editor_->setInvalid(true);
            return;
        }
        const juce::Component::SafePointer<NumberField> alive(this);
        change(*v);
        if (alive != nullptr) closeEditor();
    };
    editor_->onCancel = [this] { closeEditor(); };
    addAndMakeVisible(*editor_);
    resized();
    editor_->startTyping(true);
    if (!initial.empty()) editor_->replaceAll(initial);
}

// Runs inside callbacks of the editor, so it is only hidden here and deleted when the next one opens.
void NumberField::closeEditor() {
    if (!isTyping()) return;
    editor_->setVisible(false);
    if (editor_->hasFocus()) editor_->leaveFocus();
    requestFrame();
}

void NumberField::resized() {
    if (editor_ != nullptr) editor_->setBounds(getLocalBounds());
}

void NumberField::tick(double dt) {
    ValueControl::tick(dt);
    // Clicked somewhere else with something unreadable in the box: forget it.
    if (isTyping() && !editor_->hasFocus() && (ui.overlay == nullptr || !ui.overlay->isOpenFor(*editor_))) closeEditor();
}

void NumberField::draw(Canvas& c) {
    if (isTyping()) return;
    const Theme& t = theme();
    const gfx::ScopedAlpha dim(c, fade());
    const Overdraw room(c, area());
    const RectF r = area();
    const float rad = paint::radius(t, r.h), h = hover();
    drawLearning(c, r, rad);
    if (!bare) paint::inset(c, t, r, rad, h);
    drawRipple(c, bare ? r.inset(-4.0f, 0.0f) : r, rad, t.text.fade(0.5f));
    drawFocus(c, bare ? r.inset(-3.0f, 0.0f) : r, rad);

    const auto parts = split();
    const Color color = ink.in(t).mix(t.accent, std::max(flash(), isHeld() ? 0.55f : 0.0f));
    const float baseline = r.cy() + gfx::TextEngine::capHeight(font) / 2.0f;
    if (parts.size() == 1) {
        const RectF line{parts[0].x, r.y, std::min(parts[0].w + 0.5f, r.right() - parts[0].x), r.h};
        c.textIn(font, line, parts[0].text, color);
    } else {
        for (const auto& p : parts) c.text(font, p.x, baseline, p.text, color);
    }
    // The part that the wheel and a drag would change.
    if (h > 0.02f && !parts.empty()) {
        const auto& p = parts[static_cast<std::size_t>(std::clamp(part_, 0, static_cast<int>(parts.size()) - 1))];
        c.box({p.x, baseline + 2.5f, std::max(4.0f, p.w - (parts.size() > 1 && p.text.back() == '.' ? ui.gfx.text.measure(font, ".") : 0.0f)), 1.5f}, t.accent.fade(0.8f * h), 0.75f);
    }
}

}  // namespace bitlody::ui
