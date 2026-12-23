#include "ui/overlay/DragLayer.h"

#include "ui/Particles.h"
#include "ui/overlay/OverlayView.h"

#include <algorithm>
#include <cmath>

namespace bitlody::ui {

namespace fonts = gfx::fonts;

namespace {
constexpr float kHeight = 28.0f, kMaxText = 190.0f;
constexpr float kOffsetX = 12.0f, kOffsetY = 10.0f;     // the pointer stays free: what lies under it decides
}  // namespace

DragLayer::DragLayer(OverlayView& host, UiContext& context) : View(context), host_(host) {}

void DragLayer::start(DragItem item, View& source, std::optional<gfx::Point> pointer) {
    if (active_) {
        if (source_ == &source) return;             // sources may call this from every mouseDrag()
        end(false);
    }
    if (!canStart()) return;
    spent_ = ui.pressed;
    item_ = std::move(item);
    source_ = &source;
    external_ = &source == &host_.root();           // files from outside: the system draws them already
    active_ = true;
    returning_ = false;
    target_ = nullptr;
    asked_.clear();
    buttonAtStart_ = 0;
    const RectF home = host_.inWindow(source, source.area());
    homeX_ = home.cx();
    homeY_ = home.cy();
    placed_ = false;
    presence_.hide(true);
    presence_.show(ui.reducedMotion);
    welcome_.snap(0.0f);
    x_.snap(homeX_);
    y_.snap(homeY_);
    before_ = KeyboardOwner::current(ui);
    if (!external_) host_.dragStarted(source);
    setVisible(true);
    takeFocus();                                    // for Esc
    if (!external_) {
        sourceCursor_ = source.getMouseCursor();
        source.setMouseCursor(juce::MouseCursor::DraggingHandCursor);
    }
    if (pointer) move(pointer->x, pointer->y);
    requestFrame();
}

void DragLayer::leaveAll(const std::vector<Target>& except) {
    const auto before = std::move(asked_);
    asked_ = except;
    for (const auto& old : before)
        if (old != nullptr && std::none_of(except.begin(), except.end(), [&](const Target& t) { return t.getComponent() == old.getComponent(); }))
            dynamic_cast<DropTarget&>(*old).dragLeft();
}

void DragLayer::move(float x, float y) {
    if (!active_) return;
    pointerX_ = x;
    pointerY_ = y;
    if (!placed_) {
        placed_ = true;
        x_.snap(x + kOffsetX);
        y_.snap(y + kOffsetY);
    }
    x_.set(x + kOffsetX);
    y_.set(y + kOffsetY);

    // The innermost view that takes it wins; a view that says no leaves the decision to its parents.
    std::vector<Target> asked;
    target_ = nullptr;
    if (!host_.isModal())
        for (Target c(host_.below(x, y)); c != nullptr && target_ == nullptr; c = c->getParentComponent())
            if (auto* t = dynamic_cast<DropTarget*>(c.getComponent())) {
                const auto p = c->getLocalPoint(this, juce::Point<float>(x, y));
                asked.push_back(c);
                const bool takes = t->canDrop(item_, p.x, p.y);
                if (!active_ || c == nullptr) return;       // it ended the drag, or rebuilt itself
                if (takes) target_ = c;
            }
    leaveAll(asked);
    welcome_.set(target_ != nullptr ? 1.0f : 0.0f);
    requestFrame();
}

void DragLayer::moveWithButtons(float x, float y, juce::ModifierKeys buttons) {
    const int now = buttons.getRawFlags() & juce::ModifierKeys::allMouseButtonModifiers;
    if (buttonAtStart_ == 0) buttonAtStart_ = now;
    if ((now & ~buttonAtStart_) != 0) end(false);
    else move(x, y);
}

void DragLayer::end(bool dropped) {
    if (!active_) return;
    active_ = false;
    if (source_ != nullptr && !external_) source_->setMouseCursor(sourceCursor_);
    before_.restore(ui);
    const bool accepted = dropped && target_ != nullptr;
    returning_ = !accepted && placed_ && !external_;
    presence_.hide(ui.reducedMotion);
    if (returning_) {
        if (source_ != nullptr) {                   // it may have scrolled meanwhile
            const RectF home = host_.inWindow(*source_, source_->area());
            homeX_ = home.cx();
            homeY_ = home.cy();
        }
        x_.set(homeX_ - kHeight / 2);
        y_.set(homeY_ - kHeight / 2);
    }
    requestFrame();
    if (!external_) host_.dragStopped(source_.getComponent(), accepted);
    if (!accepted) {
        target_ = nullptr;
        leaveAll({});
        return;
    }
    leaveAll({target_});
    asked_.clear();
    if (ui.particles != nullptr && !external_) ui.particles->sparkle(pointerX_, pointerY_, item_.color.visible() ? item_.color : theme().accent, 9);
    // Last, because the target may do anything now, including starting the next drag.
    const DragItem item = item_;
    auto* const component = target_.getComponent();
    target_ = nullptr;
    if (component == nullptr) return;
    const auto p = component->getLocalPoint(this, juce::Point<float>(pointerX_, pointerY_));
    dynamic_cast<DropTarget&>(*component).drop(item, p.x, p.y);
}

void DragLayer::releasedAt(const juce::MouseEvent& e) {
    // While a button is down, events go to the source. One that arrives here means that the button was released
    // without anybody telling us: simulated input, or the source was deleted during the drag.
    if (!active_ || external_ || ui.pressed != nullptr) return;
    move(mouseX(e), mouseY(e));
    end(true);
}

bool DragLayer::keyPressed(const juce::KeyPress& key) {
    if (!active_) return false;
    if (key.isKeyCode(juce::KeyPress::escapeKey)) end(false);
    return true;
}

void DragLayer::tick(double dt) {
    if (active_ && !external_ && source_ == nullptr) {
        // Rebuilt while something from it is in the air, such as a list that was refreshed. The mouse events went to
        // it and end with it, so the pointer has to be asked.
        const auto mouse = juce::Desktop::getInstance().getMainMouseSource();
        if (mouse.isDragging()) {
            const auto p = getLocalPoint(nullptr, mouse.getScreenPosition());
            move(p.x, p.y);
        }
    }
    bool busy = presence_.step(dt);
    if (ui.reducedMotion) {
        x_.snap(x_.target());
        y_.snap(y_.target());
    }
    busy = x_.step(dt) || busy;
    busy = y_.step(dt) || busy;
    busy = welcome_.step(dt) || busy;
    if (busy) requestFrame();
    if (!active_ && presence_.gone()) {
        setVisible(false);
        item_ = {};
    }
}

void DragLayer::draw(Canvas& c) {
    if (external_ || !placed_) return;
    const float there = presence_.eased(), lift = active_ ? there : 1.0f;
    const gfx::ScopedAlpha fade(c, active_ ? there * (0.72f + 0.28f * welcome_) : there);
    if (!active_ && !returning_) c.setDissolve((1.0f - presence_.linear()) * 0.8f);
    const Color tint = item_.color.visible() ? item_.color : theme().accent;
    const std::string label = ui.gfx.text.elide(fonts::strong, item_.label, kMaxText);
    const float w = c.measure(fonts::strong, label) + (item_.icon.empty() ? 24.0f : 44.0f);
    const RectF box{x_, y_ - 2.0f * lift, w, kHeight};

    c.setSnap(false);                               // it glides
    drawFloatingBox(c, theme(), box, theme().controlRadius + 2.0f);
    c.outline(box, tint.withAlpha(0.35f + 0.6f * welcome_), theme().controlRadius + 2.0f, 1.0f + 0.5f * welcome_);
    if (!item_.icon.empty()) c.icon(item_.icon, box.x + 10.0f, box.cy() - 7.5f, 15.0f, tint);
    c.textIn(fonts::strong, {box.x + (item_.icon.empty() ? 12.0f : 31.0f), box.y, w, box.h}, label, theme().text);
    c.setSnap(true);
    c.setDissolve(0.0f);
}

}  // namespace bitlody::ui
