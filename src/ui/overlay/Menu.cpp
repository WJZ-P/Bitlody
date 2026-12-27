#include "ui/overlay/Menu.h"

#include "ui/overlay/OverlayView.h"
#include "ui/overlay/Search.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::ui {

namespace fonts = gfx::fonts;

namespace {

constexpr float kRowHeight = 25.0f, kSeparatorHeight = 9.0f;
constexpr float kPad = 5.0f;                // around the rows
constexpr float kPlainText = 10.0f, kTextAfterIcon = 31.0f, kIconX = 8.0f, kIconSize = 15.0f;     // inside a row
constexpr float kShortcutGap = 28.0f, kCaretRoom = 18.0f, kCheckRoom = 20.0f, kPadRight = 11.0f;
constexpr float kMaxText = 340.0f, kMinWidth = 112.0f;
constexpr float kArrow = 20.0f;             // height of the scroll arrows of a long menu
constexpr double kSubmenuDelay = 0.13, kCrossingTime = 0.22;
constexpr float kClickSlack = 4.0f;         // moved less than this: a click, not a drag

float distance(float ax, float ay, float bx, float by) { return std::hypot(ax - bx, ay - by); }

// The sparkle is the sign of the AI everywhere, and has its colour.
bool isAboutAi(const MenuItem& item) { return item.icon.compare(0, 7, "sparkle") == 0; }

void forgetActions(std::vector<MenuItem>& items) {
    for (auto& item : items) {
        item.action = nullptr;
        forgetActions(item.submenu);
    }
}

}  // namespace

// ------------------------------------------------------------------------------------------- rows
class MenuPanel::Row final : public View {
public:
    Row(MenuPanel& panel, UiContext& context, std::string rowId) : View(context), panel_(panel) { id = std::move(rowId); }
    void mouseEnter(const juce::MouseEvent& e) override { panel_.mouseEnter(e); }
    void mouseMove(const juce::MouseEvent& e) override { panel_.mouseMove(e); }
    void mouseDown(const juce::MouseEvent& e) override { panel_.mouseDown(e); }
    void mouseDrag(const juce::MouseEvent& e) override { panel_.mouseDrag(e); }
    void mouseUp(const juce::MouseEvent& e) override { panel_.mouseUp(e); }

private:
    MenuPanel& panel_;
};

// ------------------------------------------------------------------------------------------- panel
MenuPanel::MenuPanel(MenuFloater& menu, UiContext& context, const std::vector<MenuItem>& items, std::string path)
    : View(context), menu_(menu), items_(items), path_(std::move(path)), rowsArea_(context) {
    id = path_;
    float widestText = 0, widestShortcut = 0;
    bool submenus = false, checkRight = false;
    float y = 0;
    for (const auto& item : items_) {
        tops_.push_back(y);
        y += item.separator ? kSeparatorHeight : kRowHeight;
        if (item.separator) continue;
        const bool picture = !item.icon.empty() || item.swatch.visible();
        iconColumn_ = iconColumn_ || picture || item.checked;
        checkRight = checkRight || (picture && item.checked);
        submenus = submenus || !item.submenu.empty();
        widestText = std::max(widestText, std::min(kMaxText, (item.verbatim ? ui.gfx.text.measureAsIs(fonts::body, item.text) : ui.gfx.text.measure(fonts::body, item.text))));
        if (!item.shortcut.empty()) widestShortcut = std::max(widestShortcut, ui.gfx.text.measure(fonts::small, item.shortcut));
    }
    tops_.push_back(y);
    textX_ = iconColumn_ ? kTextAfterIcon : kPlainText;
    idealWidth_ = std::max(kMinWidth, std::ceil(2 * kPad + textX_ + widestText + (widestShortcut > 0 ? kShortcutGap + widestShortcut : 0.0f) + (submenus ? kCaretRoom : 0.0f) + (checkRight ? kCheckRoom : 0.0f) + kPadRight));
    idealHeight_ = y + 2 * kPad;

    rowsArea_.setInterceptsMouseClicks(false, true);
    addAndMakeVisible(rowsArea_);
    for (std::size_t i = 0; i < items_.size(); ++i) {
        rows_.push_back(items_[i].separator ? nullptr : std::make_unique<Row>(*this, ui, path_ + "." + std::to_string(i)));
        if (rows_.back()) rowsArea_.addAndMakeVisible(*rows_.back());
    }
}

MenuPanel::~MenuPanel() = default;

float MenuPanel::rowInset() noexcept { return kPad; }

void MenuPanel::place(const Placed& p, bool atOnce) {
    from_ = p.from;
    const juce::Rectangle<int> r(static_cast<int>(std::lround(p.box.x)), static_cast<int>(std::lround(p.box.y)), static_cast<int>(std::lround(p.box.w)), static_cast<int>(std::lround(p.box.h)));
    setBounds(r.expanded(kShadowRoom));
    rowsArea_.setBounds(kShadowRoom, kShadowRoom + static_cast<int>(kPad), r.getWidth(), r.getHeight() - 2 * static_cast<int>(kPad));
    placeRows();
    presence_.show(atOnce || ui.reducedMotion);
    requestFrame();
}

void MenuPanel::leave(bool atOnce) {
    presence_.hide(atOnce || ui.reducedMotion);
    setInterceptsMouseClicks(false, false);
    requestFrame();
}

RectF MenuPanel::box() const { return localBox().moved(static_cast<float>(getX()), static_cast<float>(getY())); }

RectF MenuPanel::rowBox(int row) const {
    const auto i = static_cast<std::size_t>(row);
    const RectF b = box();
    return {b.x + kPad, b.y + kPad + tops_[i] - scroll_.target(), b.w - 2 * kPad, tops_[i + 1] - tops_[i]};
}

float MenuPanel::maxScroll() const noexcept { return std::max(0.0f, tops_.back() - static_cast<float>(rowsArea_.getHeight())); }

void MenuPanel::placeRows() {
    for (std::size_t i = 0; i < rows_.size(); ++i)
        if (rows_[i]) rows_[i]->setBounds(static_cast<int>(kPad), static_cast<int>(std::lround(tops_[i] - scroll_)), rowsArea_.getWidth() - 2 * static_cast<int>(kPad), static_cast<int>(kRowHeight));
}

bool MenuPanel::canSelect(int row) const noexcept {
    if (row < 0 || row >= static_cast<int>(items_.size())) return false;
    const auto& item = items_[static_cast<std::size_t>(row)];
    return !item.separator && item.enabled;
}

int MenuPanel::scrollDirection(float x, float y) const {
    const RectF b = box();
    if (!b.contains(x, y) || maxScroll() <= 0) return 0;
    if (y < b.y + kArrow && scroll_.target() > 0.5f) return -1;
    if (y > b.bottom() - kArrow && scroll_.target() < maxScroll() - 0.5f) return 1;
    return 0;
}

int MenuPanel::rowAt(float x, float y) const {
    const RectF b = box();
    if (!b.contains(x, y) || scrollDirection(x, y) != 0) return -1;
    const float at = y - b.y - kPad + scroll_;
    for (std::size_t i = 0; i < items_.size(); ++i)
        if (at >= tops_[i] && at < tops_[i + 1]) return items_[i].separator ? -1 : static_cast<int>(i);
    return -1;
}

int MenuPanel::nextRow(int from, int direction) const {
    const int n = static_cast<int>(items_.size());
    for (int k = 1; k <= n; ++k) {
        const int row = ((from + direction * k) % n + n) % n;
        if (canSelect(row)) return row;
    }
    return -1;
}

void MenuPanel::select(int row, bool scrollTo) {
    if (row >= 0) {
        const auto i = static_cast<std::size_t>(row);
        if (scrollTo && maxScroll() > 0) {
            // With a neighbour or the arrow above and below, so that one sees that the list goes on.
            const float view = static_cast<float>(rowsArea_.getHeight());
            const float target = std::clamp(scroll_.target(), tops_[i + 1] + kArrow - view, std::max(tops_[i + 1] + kArrow - view, tops_[i] - kArrow));
            scroll_.set(std::clamp(target, 0.0f, maxScroll()));
        }
        if (selected_ < 0 && mark_ < 0.05f) markAtOnce_ = true;
        markY_.set(tops_[i]);
        markH_.set(tops_[i + 1] - tops_[i]);
        if (markAtOnce_ || ui.reducedMotion) {
            markY_.snap(markY_.target());
            markH_.snap(markH_.target());
            markAtOnce_ = false;
        }
    }
    if (selected_ != row) requestFrame();
    selected_ = row;
    mark_.set(row >= 0 ? 1.0f : 0.0f);
}

void MenuPanel::flash(int row, float x, float y) {
    flashRow_ = row;
    flashX_ = x - box().x;
    flashY_ = y - rowBox(row).y;
    if (!ui.reducedMotion) flash_.restart();
    requestFrame();
}

void MenuPanel::scrollBy(float units, bool smooth) {
    if (maxScroll() <= 0) return;
    scroll_.set(std::clamp(scroll_.target() + units, 0.0f, maxScroll()));
    if (smooth || ui.reducedMotion) scroll_.snap(scroll_.target());
    placeRows();
    requestFrame();
}

void MenuPanel::tick(double dt) {
    bool busy = presence_.step(dt);
    busy = markY_.step(dt) || busy;
    busy = markH_.step(dt) || busy;
    busy = mark_.step(dt) || busy;
    busy = flash_.step(dt) || busy;
    if (scroll_.step(dt)) {
        placeRows();
        busy = true;
    }
    const float p = presence_.eased(), away = (1.0f - p) * 5.0f;
    if (presence_.shown()) {
        opacity = std::min(1.0f, 0.45f + p);
        slideX = from_ == Edge::left ? -away : from_ == Edge::right ? away : 0.0f;
        slideY = from_ == Edge::top ? -away : from_ == Edge::bottom ? away : 0.0f;
    } else {
        opacity = presence_.linear();
    }
    if (busy) requestFrame();
}

void MenuPanel::draw(Canvas& c) {
    const RectF b = localBox();
    const float radius = theme().popupRadius;
    if (!presence_.shown()) {                       // on the way out: thins out where it is
        c.setDissolve((1.0f - presence_.linear()) * 0.8f);
        drawFloatingBox(c, theme(), b, radius);
        drawItems(c, b);
        c.setDissolve(0.0f);
        return;
    }
    const float p = presence_.eased();
    {
        const float there = 0.35f + 0.65f * p;      // the shadow grows with the box
        RectF part = b;
        if (from_ == Edge::top || from_ == Edge::bottom) part = {b.x, from_ == Edge::top ? b.y : b.bottom() - b.h * there, b.w, b.h * there};
        else part = {from_ == Edge::left ? b.x : b.right() - b.w * there, b.y, b.w * there, b.h};
        const gfx::ScopedAlpha fade(c, p);
        drawFloatingShadow(c, theme(), part, radius);
    }
    drawUnfolding(c, b, from_, p, static_cast<float>(getX()) + slideX, static_cast<float>(getY()) + slideY, [&] {
        drawFloatingBody(c, theme(), b, radius);
        drawItems(c, b);
    });
}

void MenuPanel::drawItems(Canvas& c, RectF b) {
    const Theme& t = theme();
    const RectF view{b.x, b.y + kPad, b.w, b.h - 2 * kPad};
    const float radius = t.controlRadius + 1.0f;
    {
        const gfx::ScopedClip clip(c, {b.x, b.y + 1.0f, b.w, b.h - 2.0f});
        const float origin = view.y - scroll_;
        const auto rowRect = [&](std::size_t i) { return RectF{b.x + kPad, origin + tops_[i], b.w - 2 * kPad, tops_[i + 1] - tops_[i]}; };

        const int marked = selected_ >= 0 ? selected_ : flashRow_;
        c.setSnap(!markY_.moving());
        drawRowHighlight(c, t, {b.x + kPad, origin + markY_, b.w - 2 * kPad, markH_}, mark_, marked >= 0 && items_[static_cast<std::size_t>(marked)].danger);
        c.setSnap(true);
        if (flashRow_ >= 0 && !flash_.done()) {
            const RectF r = rowRect(static_cast<std::size_t>(flashRow_));
            c.ripple(r, radius, b.x + flashX_, r.y + flashY_, 14.0f + flash_.easeOut() * (r.w + 20.0f), 54.0f, t.accent.withAlpha(0.75f * (1.0f - flash_.linear())));
        }

        for (std::size_t i = 0; i < items_.size(); ++i) {
            const RectF r = rowRect(i);
            if (r.bottom() < b.y || r.y > b.bottom()) continue;
            const MenuItem& item = items_[i];
            if (item.separator) {
                c.rect({r.x + 6.0f, r.cy() - 0.5f, r.w - 12.0f, c.hairline()}, t.lineSoft.mix(t.textFaint, 0.18f));
                continue;
            }
            const bool on = static_cast<int>(i) == selected_ || static_cast<int>(i) == flashRow_;
            const gfx::ScopedAlpha dim(c, item.enabled ? 1.0f : 0.42f);
            const RowInk ink = rowInk(t, on);
            const bool picture = !item.icon.empty() || item.swatch.visible();
            if (item.swatch.visible()) c.circle(r.x + kIconX + kIconSize / 2, r.cy(), 5.5f, item.swatch.lighter(0.1f), item.swatch.darker(0.05f), t.line.withAlpha(0.35f), 1.0f);
            else if (!item.icon.empty()) c.icon(item.icon, r.x + kIconX, r.cy() - kIconSize / 2, kIconSize, item.danger ? ink.danger : isAboutAi(item) ? t.ai : ink.icon);
            else if (item.checked) c.icon("check", r.x + kIconX + 1.0f, r.cy() - 6.5f, 13.0f, t.accent);

            float right = r.right() - kPadRight;
            if (!item.submenu.empty()) {
                c.icon("caret-right", right - 7.0f, r.cy() - 5.0f, 10.0f, on ? t.text : t.textFaint);
                right -= kCaretRoom;
            }
            if (picture && item.checked) {
                c.icon("check", right - 12.0f, r.cy() - 6.5f, 13.0f, t.accent);
                right -= kCheckRoom;
            }
            if (!item.shortcut.empty()) {
                c.textIn(fonts::small, {r.x, r.y, right - r.x, r.h}, item.shortcut, ink.detail, Align::right);
                right -= c.measure(fonts::small, item.shortcut) + 8.0f;
            }
            const gfx::ScopedVerbatim literal(c, item.verbatim);
            c.textIn(fonts::body, {r.x + textX_, r.y, right - r.x - textX_ + 1.0f, r.h}, item.text, item.danger ? ink.danger : ink.text);
        }
    }
    // A long menu: soft edges with arrows where it goes on.
    const BodyFill body = bodyFill(t);
    const float up = std::min(1.0f, scroll_ / 12.0f), down = std::min(1.0f, (maxScroll() - scroll_) / 12.0f);
    if (maxScroll() > 0 && up > 0) {
        const gfx::ScopedAlpha fade(c, up);
        gfx::BoxStyle s;
        s.fill = body.top; s.fillBottom = body.top; s.radius = theme().popupRadius - 1.0f; s.corners = gfx::topCorners;
        c.box({b.x + 1, b.y + 1, b.w - 2, kArrow - 7}, s);
        c.gradient({b.x + 1, b.y + kArrow - 6, b.w - 2, 12}, body.top, body.top.withAlpha(0.0f));
        c.icon("caret-up", b.cx() - 5.0f, b.y + 5.0f, 10.0f, t.textDim);
    }
    if (maxScroll() > 0 && down > 0) {
        const gfx::ScopedAlpha fade(c, down);
        gfx::BoxStyle s;
        s.fill = body.bottom; s.fillBottom = body.bottom; s.radius = theme().popupRadius - 1.0f; s.corners = gfx::bottomCorners;
        c.gradient({b.x + 1, b.bottom() - kArrow - 6, b.w - 2, 12}, body.bottom.withAlpha(0.0f), body.bottom);
        c.box({b.x + 1, b.bottom() - kArrow + 6, b.w - 2, kArrow - 7}, s);
        c.icon("caret-down", b.cx() - 5.0f, b.bottom() - 15.0f, 10.0f, t.textDim);
    }
}

bool MenuPanel::hitTest(int x, int y) { return presence_.shown() && localBox().contains(static_cast<float>(x), static_cast<float>(y)); }
void MenuPanel::mouseEnter(const juce::MouseEvent& e) { menu_.pointerEvent(e); }
void MenuPanel::mouseMove(const juce::MouseEvent& e) { menu_.pointerEvent(e); }
void MenuPanel::mouseDown(const juce::MouseEvent& e) {
    const auto p = e.getEventRelativeTo(&menu_).position;
    menu_.pointerPressed(p.x, p.y);
}
void MenuPanel::mouseDrag(const juce::MouseEvent& e) {
    const auto p = e.getEventRelativeTo(&menu_).position;
    menu_.pointerMoved(p.x, p.y);
}
void MenuPanel::mouseUp(const juce::MouseEvent& e) {
    const auto p = e.getEventRelativeTo(&menu_).position;
    menu_.pointerReleased(p.x, p.y);
}
void MenuPanel::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    scrollBy(-wheelUnits(wheel.deltaY, wheel), wheel.isSmooth);
    menu_.pointerEvent(e);
}

// ----------------------------------------------------------------------------------------- the menu
MenuFloater::MenuFloater(OverlayView& host, UiContext& context, std::vector<MenuItem> items, MenuPlace place)
    : Floater(host, context, 0.01f, 0.09f), items_(std::move(items)), place_(place), followsGesture_(place.buttonHeld) {
    id = "menu_layer";
    if (place_.atPointer) {                         // nothing is chosen just because the menu came up under the pointer
        resting_ = true;
        pointerX_ = place_.anchor.x;
        pointerY_ = place_.anchor.y;
    }
}

void MenuFloater::opened() {
    const RectF window = area();
    auto panel = std::make_unique<MenuPanel>(*this, ui, items_, "menu");
    float w = panel->idealWidth();
    Placed place;
    if (place_.atPointer) {
        place = placeAtPointer(place_.anchor.x, place_.anchor.y, w, std::min(panel->idealHeight(), window.h - 2 * kWindowMargin), window);
    } else {
        w = std::max(w, std::min(place_.anchor.w, 320.0f));      // as wide as the control it drops from
        const float least = std::min(panel->idealHeight(), 170.0f);
        place = placeBelow(place_.anchor, w, std::min(panel->idealHeight(), std::max(least, roomBelow(place_.anchor, window))), window);
    }
    addAndMakeVisible(*panel);
    panel->place(place, place_.atOnce);
    panels_.push_back(std::move(panel));
    for (std::size_t i = 0; i < items_.size(); ++i)
        if (items_[i].checked) {                    // a long list opens at the current choice
            panels_.front()->select(static_cast<int>(i), true);
            panels_.front()->select(-1, false);
            break;
        }
    takeFocus();
}

void MenuFloater::windowResized() { host_.close(*this); }

void MenuFloater::closing() {
    forgetActions(items_);                          // they may refer to things that go away while the picture fades
    followsGesture_ = pressedInside_ = false;
    submenuIn_ = -1.0;
    crossing_.reset();
    for (auto& p : panels_) p->leave(place_.atOnce);
}

int MenuFloater::levelAt(float x, float y) const {
    for (int i = levels() - 1; i >= 0; --i)
        if (panels_[static_cast<std::size_t>(i)]->box().contains(x, y)) return i;
    return -1;
}

void MenuFloater::pointerEvent(const juce::MouseEvent& event) {
    const auto e = event.getEventRelativeTo(this);
    // The button that opened the menu was released without anybody telling us: the input is simulated.
    if (followsGesture_ && ui.pressed == nullptr && !juce::Desktop::getInstance().getMainMouseSource().isDragging())
        gestureReleased(e.position.x, e.position.y, distance(e.position.x, e.position.y, e.mouseDownPosition.x, e.mouseDownPosition.y) >= kClickSlack);
    pointerMoved(e.position.x, e.position.y);
}

void MenuFloater::pointerMoved(float x, float y) {
    if (!isOpen()) return;
    if (resting_ && distance(x, y, pointerX_, pointerY_) < 2.0f) return;
    const bool moved = x != pointerX_ || y != pointerY_;       // entering a row is reported twice, and so is what scrolled below the pointer
    resting_ = false;
    pointerX_ = x;
    pointerY_ = y;
    scrolling_ = 0;
    const int level = levelAt(x, y);
    if (level < 0) {
        crossing_.reset();
        if (switchTitle(x, y)) return;
        // The mark goes with the pointer, unless a submenu hangs on it.
        if (panels_.back()->selected() >= 0) panels_.back()->select(-1, false);
        submenuIn_ = -1.0;
        return;
    }
    MenuPanel& panel = *panels_[static_cast<std::size_t>(level)];
    if (const int direction = panel.scrollDirection(x, y); direction != 0) {
        scrolling_ = direction;
        scrollingLevel_ = level;
        requestFrame();
        return;
    }
    const int row = panel.rowAt(x, y);
    if (level == levels() - 2 && row != panel.openRow && (moved ? headsFor(panels_.back()->box(), apexX_, apexY_, x, y) : crossing_.has_value())) {
        crossing_ = Pending{level, row};
        if (moved) crossingFor_ = 0.0;
        requestFrame();
    } else {
        crossing_.reset();
        hover(level, row);
    }
    if (distance(x, y, apexX_, apexY_) >= 4.0f) {
        apexX_ = x;
        apexY_ = y;
    }
}

void MenuFloater::hover(int level, int row) {
    if (level >= levels()) return;
    MenuPanel& panel = *panels_[static_cast<std::size_t>(level)];
    if (row >= 0 && row == panel.openRow) {
        panel.select(row, false);
        panels_[static_cast<std::size_t>(level) + 1]->select(-1, false);
        closeFrom(level + 2);
        return;
    }
    if (row < 0) {                                  // between rows: an open submenu stays
        if (panel.openRow < 0) panel.select(-1, false);
        submenuIn_ = -1.0;
        return;
    }
    if (row == panel.selected()) return;
    closeFrom(level + 1);
    const bool usable = panel.canSelect(row);
    panel.select(usable ? row : -1, false);
    submenuIn_ = usable && !panel.items()[static_cast<std::size_t>(row)].submenu.empty() ? kSubmenuDelay : -1.0;
    requestFrame();
}

void MenuFloater::closeFrom(int level) {
    while (levels() > std::max(1, level)) {
        panels_.back()->leave(false);
        leaving_.push_back(std::move(panels_.back()));
        panels_.pop_back();
        panels_.back()->openRow = -1;
    }
}

void MenuFloater::openSubmenu(int level, int row, bool selectFirst) {
    submenuIn_ = -1.0;
    MenuPanel& parent = *panels_[static_cast<std::size_t>(level)];
    if (parent.openRow != row) {
        closeFrom(level + 1);
        parent.select(row, true);
        const RectF window = area();
        auto panel = std::make_unique<MenuPanel>(*this, ui, parent.items()[static_cast<std::size_t>(row)].submenu, parent.id + "." + std::to_string(row));
        // Deeper levels keep going the way the first one went.
        const bool right = level == 0 || parent.box().x >= panels_[static_cast<std::size_t>(level) - 1]->box().x;
        const Placed place = placeBeside(parent.rowBox(row), panel->idealWidth(), std::min(panel->idealHeight(), window.h - 2 * kWindowMargin), window, right, 3.0f - kPad, MenuPanel::rowInset());
        addAndMakeVisible(*panel);
        panel->place(place, false);
        parent.openRow = row;
        panels_.push_back(std::move(panel));
    }
    if (selectFirst) panels_.back()->select(panels_.back()->edgeRow(false), true);
    requestFrame();
}

void MenuFloater::choose(int level, int row, float x, float y) {
    MenuPanel& panel = *panels_[static_cast<std::size_t>(level)];
    if (!panel.canSelect(row)) return;
    const MenuItem& item = panel.items()[static_cast<std::size_t>(row)];
    if (!item.submenu.empty()) {
        openSubmenu(level, row, false);
        return;
    }
    panel.select(row, false);
    panel.flash(row, x, y);
    const std::function<void()> action = item.action;
    host_.close(*this);
    if (action) action();                           // last: it may do anything, even close the window
}

void MenuFloater::pointerPressed(float x, float y) {
    if (!isOpen()) return;
    const int level = levelAt(x, y);
    if (level < 0) {                                // a click outside only closes, it does not reach what lies there
        host_.close(*this);
        return;
    }
    resting_ = false;
    pressedInside_ = true;
    crossing_.reset();
    hover(level, panels_[static_cast<std::size_t>(level)]->rowAt(x, y));
}

void MenuFloater::pointerReleased(float x, float y) {
    if (!isOpen() || !std::exchange(pressedInside_, false)) return;
    if (const int level = levelAt(x, y); level >= 0) choose(level, panels_[static_cast<std::size_t>(level)]->rowAt(x, y), x, y);
}

void MenuFloater::gestureMoved(float x, float y) {
    if (followsGesture_) pointerMoved(x, y);
}

void MenuFloater::gestureReleased(float x, float y, bool moved) {
    if (!std::exchange(followsGesture_, false) || !isOpen() || !moved) return;      // a plain click: the menu stays
    const int level = levelAt(x, y);
    if (level >= 0) choose(level, panels_[static_cast<std::size_t>(level)]->rowAt(x, y), x, y);
    else if (const View* from = openedFrom(); from == nullptr || place_.atPointer || !host_.inWindow(*from, from->area()).contains(x, y)) host_.close(*this);
}

bool MenuFloater::switchTitle(float x, float y) {
    auto* const mine = openedFrom();
    if (dynamic_cast<MenuBarTitle*>(mine) == nullptr) return false;
    for (auto* c = host_.below(x, y); c != nullptr; c = c->getParentComponent())
        if (auto* title = dynamic_cast<MenuBarTitle*>(c)) {
            if (c == mine || c->getParentComponent() != mine->getParentComponent()) return false;
            title->openMenu();                      // replaces this one
            return true;
        }
    return false;
}

void MenuFloater::stepTitle(int direction) {
    auto* const mine = openedFrom();
    if (dynamic_cast<MenuBarTitle*>(mine) == nullptr || mine->getParentComponent() == nullptr) return;
    std::vector<MenuBarTitle*> titles;
    int at = -1;
    for (auto* c : mine->getParentComponent()->getChildren())
        if (auto* title = dynamic_cast<MenuBarTitle*>(c); title != nullptr && c->isVisible() && c->isEnabled()) {
            if (c == mine) at = static_cast<int>(titles.size());
            titles.push_back(title);
        }
    const int n = static_cast<int>(titles.size());
    if (at >= 0 && n > 1) titles[static_cast<std::size_t>((at + direction + n) % n)]->openMenu();
}

bool MenuFloater::typeAhead(juce::juce_wchar character) {
    const auto now = juce::Time::getMillisecondCounter();
    if (now - typedAt_ > 900) typed_.clear();
    typedAt_ = now;
    typed_ += juce::String::charToString(juce::CharacterFunctions::toLowerCase(character)).toStdString();

    MenuPanel& panel = *panels_.back();
    const int n = static_cast<int>(panel.items().size());
    const auto find = [&](const std::string& wanted, int from) {
        for (int k = 0; k < n; ++k)
            if (const int row = (from + k) % n; panel.canSelect(row) && beginsWithTyped(panel.items()[static_cast<std::size_t>(row)].text, wanted)) return row;
        return -1;
    };
    const int current = std::max(0, panel.selected());
    int row = find(typed_, typed_.size() == 1 && panel.selected() >= 0 ? current + 1 : current);
    // The same letter again and again steps through everything that begins with it.
    if (row < 0 && typed_.find_first_not_of(typed_[0]) == std::string::npos) row = find(typed_.substr(0, 1), current + 1);
    if (row >= 0) panel.select(row, true);
    return true;
}

bool MenuFloater::keyPressed(const juce::KeyPress& key) {
    if (!isOpen()) return false;
    resting_ = true;                                // the pointer has no say until it moves
    crossing_.reset();
    int level = 0;                                  // the deepest level with a mark has the keyboard
    for (int i = 0; i < levels(); ++i)
        if (panels_[static_cast<std::size_t>(i)]->selected() >= 0) level = i;
    MenuPanel& panel = *panels_[static_cast<std::size_t>(level)];
    const int row = panel.selected();
    const auto go = [&](int target) {
        closeFrom(level + 1);
        submenuIn_ = -1.0;
        if (target >= 0) panel.select(target, true);
    };
    const auto step = [&](int direction) {
        int from = row;
        if (from < 0) {                             // start at the current choice of a list, otherwise at the end
            from = direction > 0 ? -1 : static_cast<int>(panel.items().size());
            for (std::size_t i = 0; i < panel.items().size(); ++i)
                if (panel.items()[i].checked) from = static_cast<int>(i) - direction;
        }
        go(panel.nextRow(from, direction));
    };

    const auto pressed = [&](int code) { return key.isKeyCode(code); };
    if (pressed(juce::KeyPress::escapeKey)) {
        if (levels() > 1) closeFrom(levels() - 1);
        else host_.close(*this);
    } else if (pressed(juce::KeyPress::downKey) || (pressed(juce::KeyPress::tabKey) && !key.getModifiers().isShiftDown())) {
        step(1);
    } else if (pressed(juce::KeyPress::upKey) || pressed(juce::KeyPress::tabKey)) {
        step(-1);
    } else if (pressed(juce::KeyPress::homeKey) || pressed(juce::KeyPress::pageUpKey)) {
        go(panel.edgeRow(false));
    } else if (pressed(juce::KeyPress::endKey) || pressed(juce::KeyPress::pageDownKey)) {
        go(panel.edgeRow(true));
    } else if (pressed(juce::KeyPress::rightKey)) {
        if (row >= 0 && !panel.items()[static_cast<std::size_t>(row)].submenu.empty()) openSubmenu(level, row, true);
        else stepTitle(1);
    } else if (pressed(juce::KeyPress::leftKey)) {
        if (level > 0) closeFrom(level);
        else stepTitle(-1);
    } else if (pressed(juce::KeyPress::returnKey)) {
        if (row >= 0) {
            if (!panel.items()[static_cast<std::size_t>(row)].submenu.empty()) openSubmenu(level, row, true);
            else choose(level, row, panel.rowBox(row).cx(), panel.rowBox(row).cy());
        }
    } else if (const auto character = key.getTextCharacter(); character >= ' ' && character != 127 && !key.getModifiers().isCommandDown() && !key.getModifiers().isCtrlDown()) {
        const bool inWord = !typed_.empty() && juce::Time::getMillisecondCounter() - typedAt_ <= 900;
        if (character == ' ' && !inWord) return false;      // play and stop work with an open menu, too
        return typeAhead(character);
    }
    requestFrame();
    return true;
}

void MenuFloater::tick(double dt) {
    if (presence_.step(dt)) requestFrame();
    leaving_.erase(std::remove_if(leaving_.begin(), leaving_.end(), [](const auto& p) { return p->isGone(); }), leaving_.end());
    if (!isOpen()) return;
    if (crossing_) {
        crossingFor_ += dt;
        if (crossingFor_ >= kCrossingTime) {        // stopped on the way: it wanted this row after all
            const Pending p = *crossing_;
            crossing_.reset();
            hover(p.level, p.row);
        }
        requestFrame();
    }
    if (submenuIn_ >= 0) {
        submenuIn_ -= dt;
        if (submenuIn_ < 0 && panels_.back()->selected() >= 0) openSubmenu(levels() - 1, panels_.back()->selected(), false);
        requestFrame();
    }
    if (scrolling_ != 0 && scrollingLevel_ < levels()) {
        panels_[static_cast<std::size_t>(scrollingLevel_)]->scrollBy(static_cast<float>(scrolling_ * dt * 420.0), true);
        if (panels_[static_cast<std::size_t>(scrollingLevel_)]->scrollDirection(pointerX_, pointerY_) == 0) scrolling_ = 0;
        requestFrame();
    }
}

}  // namespace bitlody::ui
