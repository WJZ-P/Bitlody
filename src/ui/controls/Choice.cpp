#include "ui/controls/Choice.h"

#include "ui/controls/Paint.h"
#include "ui/controls/Scroll.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

namespace bitlody::ui {

namespace fonts = gfx::fonts;

namespace {

float clamp01(float v) noexcept { return std::clamp(v, 0.0f, 1.0f); }

constexpr float kTabGap = 4.0f, kBadgeHeight = 14.0f;

}  // namespace

// -------------------------------------------------------------------------------------- segmented
Segmented::Segmented(UiContext& context, std::vector<Item> items, int index) : Control(context) {
    setItems(std::move(items));
    index_ = std::clamp(index, 0, std::max(0, count() - 1));
}

void Segmented::setItems(std::vector<Item> items) {
    items_ = std::move(items);
    glow_.assign(items_.size(), Spring(0.0f, 0.09f));
    index_ = std::clamp(index_, 0, std::max(0, count() - 1));
    over_ = -1;
    placed_ = false;
    requestFrame();
}

void Segmented::setIndex(int index) {
    index = std::clamp(index, 0, std::max(0, count() - 1));
    if (index == index_) return;
    index_ = index;
    requestFrame();
}

float Segmented::contentWidth(const Item& item) const {
    const auto& text = item.text.in(ui);
    return (item.icon.empty() ? 0.0f : 14.0f) + (text.empty() ? 0.0f : ui.gfx.text.measure(fonts::body, text)) + (item.icon.empty() || text.empty() ? 0.0f : 6.0f);
}

int Segmented::idealWidth() const {
    float w = 4.0f;
    for (const auto& i : items_) w += i.text.empty() ? 31.0f : contentWidth(i) + 22.0f;
    return static_cast<int>(std::ceil(w));
}

RectF Segmented::itemArea(int index) const {
    const RectF in = area().inset(2.0f);
    float all = 0.0f, before = 0.0f, own = 0.0f;
    for (int i = 0; i < count(); ++i) {
        const float w = item(i).text.empty() ? 31.0f : contentWidth(item(i)) + 22.0f;
        if (i < index) before += w;
        if (i == index) own = w;
        all += w;
    }
    return all <= 0.0f ? in : RectF{in.x + in.w * before / all, in.y, in.w * own / all, in.h};
}

int Segmented::itemAt(float x) const {
    for (int i = 0; i < count(); ++i)
        if (const RectF r = itemArea(i); x >= r.x && x < r.right()) return i;
    return -1;
}

float Segmented::glow(int index) const noexcept { return glow_[static_cast<std::size_t>(index)]; }

float Segmented::closeness(int index) const {
    const RectF q = itemArea(index);
    return clamp01(1.0f - std::abs(marker().cx() - q.cx()) / std::max(1.0f, q.w));
}

std::string Segmented::describe() const {
    const int at = over_ >= 0 ? over_ : index_;             // no item under the pointer: what is chosen
    if (at < 0 || at >= count()) return {};
    return item(at).tip.empty() ? item(at).text.in(ui) : item(at).tip.in(ui);
}

void Segmented::hoverItem(int index) {
    if (over_ == index) return;
    over_ = index;
    tooltip = index >= 0 ? describe() : std::string();
    requestFrame();
}

void Segmented::languageChanged() {
    placed_ = false;
    if (over_ >= 0) tooltip = describe();
}

void Segmented::choose(int index, float x) {
    if (index < 0 || index >= count() || index == index_) return;
    index_ = index;
    startRipple(x, area().cy());
    fire(onChange, index);
}

void Segmented::tick(double dt) {
    Control::tick(dt);
    for (int i = 0; i < count(); ++i) {
        Spring& g = glow_[static_cast<std::size_t>(i)];
        g.set(isEnabled() && i == over_ && (pose ? pose->hover > 0.0f : isHovered()) ? 1.0f : 0.0f);
        animate(g, dt);
    }
    const RectF at = count() > 0 ? itemArea(index_) : RectF{};
    x_.set(at.x);
    w_.set(at.w);
    if (!placed_) {
        x_.snap(at.x);
        w_.snap(at.w);
        placed_ = true;
    }
    animate(x_, dt);
    animate(w_, dt);
}

void Segmented::mouseMove(const juce::MouseEvent& e) { hoverItem(itemAt(mouseX(e))); }

void Segmented::mouseExit(const juce::MouseEvent& e) {
    hoverItem(-1);
    Control::mouseExit(e);
}

void Segmented::mouseDown(const juce::MouseEvent& e) {
    if (!acceptPress(e)) return;
    const int at = itemAt(mouseX(e));
    if (at < 0) return;
    sinkWithoutRipple();
    choose(at, mouseX(e));
}

void Segmented::mouseUp(const juce::MouseEvent&) { rise(); }

bool Segmented::keyPressed(const juce::KeyPress& key) {
    const int step = key.isKeyCode(juce::KeyPress::rightKey) ? 1 : key.isKeyCode(juce::KeyPress::leftKey) ? -1 : 0;
    if (step == 0 || key.getModifiers().isAnyModifierKeyDown() || !isEnabled() || count() == 0) return Control::keyPressed(key);
    const int next = std::clamp(index_ + step, 0, count() - 1);
    choose(next, itemArea(next).cx());
    return true;
}

void Segmented::drawItem(Canvas& c, int index, RectF r, gfx::Font font, float iconSize) const {
    const Theme& t = theme();
    const Item& it = item(index);
    const auto& text = it.text.in(ui);
    // Items light up while the marker passes behind them.
    const float g = glow(index), on = closeness(index);
    const Color words = t.textDim.mix(t.text, std::max(on, g)), picture = t.textDim.mix(t.text, g).mix(tint.in(t), on);
    if (text.empty()) {
        c.iconIn(it.icon, r, iconSize, picture);
        return;
    }
    const float icon = it.icon.empty() ? 0.0f : iconSize + 6.0f, badge = it.badge.empty() ? 0.0f : std::max(kBadgeHeight, c.measure(fonts::tiny, it.badge) + 8.0f);
    const float w = std::min(r.w - 10.0f, icon + c.measure(font, text) + (badge > 0.0f ? badge + 5.0f : 0.0f));
    float x = r.cx() - w / 2.0f;
    if (icon > 0.0f) c.icon(it.icon, x, r.cy() - iconSize / 2.0f, iconSize, picture);
    x += icon;
    const float room = w - icon - (badge > 0.0f ? badge + 5.0f : 0.0f);
    c.textIn(font, {x, r.y, room + 0.5f, r.h}, text, words);
    if (badge > 0.0f) {
        const RectF b{x + room + 5.0f, r.cy() - kBadgeHeight / 2.0f, badge, kBadgeHeight};
        c.box(b, tint.in(t).fade(0.85f), kBadgeHeight / 2.0f);
        c.textIn(fonts::tiny, b, it.badge, paint::onFill(t, tint.in(t)), Align::center);
    }
}

void Segmented::draw(Canvas& c) {
    const Theme& t = theme();
    const gfx::ScopedAlpha dim(c, fade());
    const Overdraw room(c, area());
    const RectF r = area();
    const float rad = paint::radius(t, r.h + 4.0f);
    paint::inset(c, t, r, rad);
    drawFocus(c, r, rad);
    if (count() == 0) return;

    const RectF m = marker();
    const float inner = paint::radius(t, m.h), h = glow(index_);
    for (int i = 0; i < count(); ++i)
        if (const float g = glow(i) * (1.0f - closeness(i)); g > 0.01f) c.box(itemArea(i), t.raised.withAlpha(0.45f * g), inner);
    const RectF face = paint::raised(c, t, m, paint::face(t, t.raised, 0.0f, h, press() * 0.6f), inner, h * 0.5f, press() * 0.5f, isSliding());
    drawRipple(c, face, inner, t.text);
    for (int i = 0; i < count(); ++i) {
        const RectF q = itemArea(i);
        drawItem(c, i, q, fonts::body, item(i).text.in(ui).empty() ? std::clamp(std::round(q.h * 0.64f), 12.0f, 18.0f) : 14.0f);
    }
}

// ------------------------------------------------------------------------------------------ tabs
float Tabs::wish(const Item& item) const {
    const float badge = item.badge.empty() ? 0.0f : std::max(kBadgeHeight, ui.gfx.text.measure(fonts::tiny, item.badge) + 8.0f) + 5.0f;
    // Measured in bold, so that nothing moves when a tab becomes active.
    const auto& text = item.text.in(ui);
    return (item.icon.empty() ? 0.0f : 20.0f) + (text.empty() ? -6.0f : ui.gfx.text.measure(fonts::strong, text)) + badge + 20.0f;
}

int Tabs::idealWidth() const {
    float w = 0.0f;
    for (const auto& i : items()) w += wish(i) + kTabGap;
    return static_cast<int>(std::ceil(std::max(0.0f, w - kTabGap)));
}

RectF Tabs::itemArea(int index) const {
    const float gaps = kTabGap * static_cast<float>(std::max(0, count() - 1));
    float all = 0.0f;
    for (const auto& i : items()) all += wish(i);
    const float squeeze = all > 0.0f ? std::min(1.0f, std::max(0.0f, area().w - gaps) / all) : 1.0f;
    float x = 0.0f;
    for (int i = 0; i < index; ++i) x += wish(item(i)) * squeeze + kTabGap;
    return {x, 0.0f, index < count() ? wish(item(index)) * squeeze : 0.0f, area().h};
}

void Tabs::draw(Canvas& c) {
    if (count() == 0) return;
    const Theme& t = theme();
    const gfx::ScopedAlpha dim(c, fade());
    const Overdraw room(c, area());
    const RectF m{marker().x, 0.0f, marker().w, area().h};
    const float rad = paint::radius(t, m.h), h = glow(index());
    for (int i = 0; i < count(); ++i)
        if (const float g = glow(i) * (1.0f - closeness(i)); g > 0.01f) c.box(itemArea(i), t.raised.withAlpha(0.5f * g), rad);
    const RectF face = paint::raised(c, t, m, paint::face(t, t.raised, 0.0f, h, press() * 0.6f), rad, h * 0.5f, press() * 0.5f, isSliding());
    drawRipple(c, face, rad, t.text);
    drawFocus(c, m, rad);
    for (int i = 0; i < count(); ++i) drawItem(c, i, itemArea(i), closeness(i) > 0.5f ? fonts::strong : fonts::body, 14.0f);
}

// -------------------------------------------------------------------------------------- dropdown
Dropdown::Dropdown(UiContext& context, std::vector<Option> options, int index) : Control(context), options_(std::move(options)), index_(options_.empty() ? -1 : std::clamp(index, -1, static_cast<int>(options_.size()) - 1)) {}

std::vector<Dropdown::Option> Dropdown::optionsOf(const ParamSpec& spec) {
    std::vector<Option> options;
    options.reserve(spec.choices.size());
    for (std::size_t i = 0; i < spec.choices.size(); ++i) options.push_back({Caption(spec.choices[i], i < spec.choicesZh.size() ? spec.choicesZh[i] : std::string())});
    return options;
}

const std::string& Dropdown::shownText() const {
    static const std::string none;
    if (!text_.empty()) return text_.in(ui);
    return index_ >= 0 && index_ < static_cast<int>(options_.size()) ? options_[static_cast<std::size_t>(index_)].text.in(ui) : none;
}

std::string Dropdown::describe() const {
    const auto& now = shownText();
    return tooltip.empty() ? now : now.empty() ? tooltip : tooltip + "  " + now;
}

void Dropdown::setOptions(std::vector<Option> options) {
    options_ = std::move(options);
    index_ = std::min(index_, static_cast<int>(options_.size()) - 1);
    requestFrame();
}

void Dropdown::setIndex(int index) {
    index = std::clamp(index, -1, static_cast<int>(options_.size()) - 1);
    if (index == index_) return;
    index_ = index;
    swap_.restart();
    requestFrame();
}

void Dropdown::setText(Caption text) {
    if (text_ == text) return;
    text_ = std::move(text);
    swap_.restart();
    requestFrame();
}

int Dropdown::idealWidth() const {
    float w = ui.gfx.text.measure(font, shownText());
    bool pictures = !icon.empty();
    for (const auto& o : options_) {
        w = std::max(w, ui.gfx.text.measure(font, o.text.in(ui)));
        pictures = pictures || !o.icon.empty();
    }
    return static_cast<int>(std::ceil(w)) + (pictures ? 18 : 0) + 34;
}

void Dropdown::choose(int index) {
    if (index < 0 || index >= static_cast<int>(options_.size()) || index == index_) return;
    setIndex(index);
    fire(onChange, index);
}

void Dropdown::open() {
    if (ui.overlay == nullptr || !isEnabled()) return;
    std::vector<MenuItem> items;
    if (makeMenu) {
        const juce::Component::SafePointer<juce::Component> alive(this);
        const auto make = makeMenu;
        items = make();
        if (alive == nullptr) return;
    } else {
        const juce::Component::SafePointer<Dropdown> self(this);
        for (int i = 0; i < static_cast<int>(options_.size()); ++i) {
            const auto& o = options_[static_cast<std::size_t>(i)];
            MenuItem m;
            m.text = o.text.in(ui);
            m.verbatim = verbatim;
            m.icon = o.icon;
            m.checked = i == index_;
            m.action = [self, i] { if (self != nullptr) self->choose(i); };
            items.push_back(std::move(m));
        }
    }
    if (!items.empty()) ui.overlay->showMenu(std::move(items), *this, area());
    requestFrame();
}

void Dropdown::tick(double dt) {
    Control::tick(dt);
    open_.set(ui.overlay != nullptr && ui.overlay->isOpenFor(*this) ? 1.0f : 0.0f);
    animate(open_, dt);
    animate(swap_, dt);
}

void Dropdown::mouseDown(const juce::MouseEvent& e) {
    if (!acceptPress(e)) return;
    sink(mouseX(e), mouseY(e));
    open();
}

void Dropdown::mouseUp(const juce::MouseEvent&) { rise(); }

void Dropdown::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    const auto* scrolled = findParentComponentOfClass<ScrollView>();
    if (!wheelChanges || makeMenu || !isEnabled() || e.mods.isCtrlDown() || e.mods.isCommandDown() || (scrolled != nullptr && scrolled->isScrolling())) {
        Control::mouseWheelMove(e, wheel);
        return;
    }
    if (wheel.isInertial) return;
    notches_ += wheelNotches(wheel);
    const int whole = static_cast<int>(std::trunc(notches_ + (notches_ > 0.0f ? 1.0e-3f : -1.0e-3f)));
    if (whole == 0) return;
    notches_ = 0.0f;
    choose(std::clamp(index_ - whole, 0, std::max(0, static_cast<int>(options_.size()) - 1)));
}

bool Dropdown::keyPressed(const juce::KeyPress& key) {
    if (!isEnabled()) return Control::keyPressed(key);
    if (isActivation(key)) {
        sink(area().cx(), area().cy());
        rise();
        open();
        return true;
    }
    const int step = key.isKeyCode(juce::KeyPress::downKey) ? 1 : key.isKeyCode(juce::KeyPress::upKey) ? -1 : 0;
    if (step == 0 || key.getModifiers().isAnyModifierKeyDown() || makeMenu) return Control::keyPressed(key);
    choose(std::clamp(index_ + step, 0, std::max(0, static_cast<int>(options_.size()) - 1)));
    return true;
}

void Dropdown::draw(Canvas& c) {
    const Theme& t = theme();
    const gfx::ScopedAlpha dim(c, fade());
    const Overdraw room(c, area());
    const RectF r = area();
    const float rad = paint::radius(t, r.h), h = std::max(hover(), open_.value()), opened = clamp01(open_);
    if (flat) c.box(r, t.raised.withAlpha(0.6f * clamp01(h)), rad);
    else paint::inset(c, t, r, rad, h);
    drawRipple(c, r, rad, t.text.fade(0.8f));
    drawFocus(c, r, rad);

    const auto* current = text_.empty() && index_ >= 0 && index_ < static_cast<int>(options_.size()) ? &options_[static_cast<std::size_t>(index_)] : nullptr;
    const auto& picture = current != nullptr && !current->icon.empty() ? current->icon : icon;
    const float pad = std::min(8.0f, r.h * 0.34f), caret = 10.0f;
    float x = r.x + pad;
    if (!picture.empty()) {
        c.icon(picture, x, r.cy() - 6.5f, 13.0f, iconTint.in(t).mix(t.text, 0.5f * h));
        x += 18.0f;
    }
    const float in = swap_.easeOut();
    const gfx::ScopedVerbatim literal(c, verbatim);
    c.textIn(font, {x, r.y + 3.0f * (1.0f - in), std::max(0.0f, r.right() - caret - pad - 3.0f - x), r.h}, shownText(), t.text.fade(in));
    c.icon("caret-down", r.right() - caret - pad + 1.0f, r.cy() - caret / 2.0f + 1.5f * opened, caret, t.textFaint.mix(t.text, 0.7f * h).mix(t.accent, opened));
}

}  // namespace bitlody::ui
