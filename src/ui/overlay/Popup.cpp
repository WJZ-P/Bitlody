#include "ui/overlay/Popup.h"

#include "ui/controls/Control.h"
#include "ui/overlay/OverlayView.h"

#include <cmath>
#include <utility>

namespace bitlody::ui {

namespace {
constexpr float kPad = 6.0f;                                // between the edge of the box and the content
}  // namespace

PopupFloater::PopupFloater(OverlayView& host, UiContext& context, std::unique_ptr<View> content, RectF anchor)
    : Floater(host, context, 0.12f, 0.075f), content_(std::move(content)), anchor_(anchor) {
    id = "popup";
    setFocusContainerType(FocusContainerType::keyboardFocusContainer);      // Tab stays inside, and Esc means the popup even in a text field
}

PopupFloater::~PopupFloater() = default;

void PopupFloater::opened() {
    if (const View* from = openedFrom()) {
        const RectF at = host_.inWindow(*from, from->area());
        ownerX_ = at.x;
        ownerY_ = at.y;
    }
    addAndMakeVisible(*content_);
    place();
    takeFocus();                                            // for Esc; the content may want it for typing
    focusFirstText(*content_);
}

void PopupFloater::place() {
    if (content_ == nullptr) return;
    placed_ = placeBelow(anchor_, static_cast<float>(content_->getWidth()) + 2 * kPad, static_cast<float>(content_->getHeight()) + 2 * kPad, area());
    placing_ = true;
    content_->setTopLeftPosition(static_cast<int>(std::lround(placed_.box.x + kPad)), static_cast<int>(std::lround(placed_.box.y + kPad)));
    placing_ = false;
    placed_.box.x = static_cast<float>(content_->getX()) - kPad;
    placed_.box.y = static_cast<float>(content_->getY()) - kPad;
    requestFrame();
}

void PopupFloater::childBoundsChanged(juce::Component* child) {
    if (child == content_.get() && !placing_ && isOpen()) place();      // it grew or shrank
}

void PopupFloater::windowResized() {
    if (const View* from = openedFrom()) {                  // stay with the control it belongs to
        const RectF at = host_.inWindow(*from, from->area());
        anchor_ = anchor_.moved(at.x - ownerX_, at.y - ownerY_);
        ownerX_ = at.x;
        ownerY_ = at.y;
    }
    place();
}

void PopupFloater::closing() {
    // Whatever the content shows belongs to the caller and may be gone in a moment: only the empty box fades out.
    if (content_ == nullptr) return;
    removeChildComponent(content_.get());
    host_.deleteLater(std::move(content_));
}

void PopupFloater::draggedOut(bool away) {
    away_ = away;
    opacity = away ? 0.0f : 1.0f;
    setInterceptsMouseClicks(!away, !away);
    requestFrame();
}

bool PopupFloater::hitTest(int, int) { return isOpen() && !away_; }

void PopupFloater::mouseDown(const juce::MouseEvent& e) {
    if (!placed_.box.contains(mouseX(e), mouseY(e))) host_.close(*this);
}

bool PopupFloater::keyPressed(const juce::KeyPress& key) {
    if (!isOpen()) return false;
    const auto mods = key.getModifiers();
    if (key.isKeyCode(juce::KeyPress::escapeKey)) {
        host_.close(*this);
        return true;
    }
    if (key.isKeyCode(juce::KeyPress::tabKey) && !mods.isCommandDown() && !mods.isCtrlDown() && !mods.isAltDown()) return moveFocus(*this, dynamic_cast<const Control*>(ui.focused.getComponent()), !mods.isShiftDown());
    return false;                                           // everything else works as without the popup
}

void PopupFloater::tick(double dt) {
    if (presence_.step(dt)) requestFrame();
    if (!away_) opacity = isOpen() ? std::min(1.0f, 0.45f + presence_.eased()) : presence_.linear();
    slideY = isOpen() ? (1.0f - presence_.eased()) * (placed_.from == Edge::top ? -5.0f : 5.0f) : 0.0f;
}

void PopupFloater::draw(Canvas& c) {
    const RectF b = placed_.box;
    const float radius = theme().popupRadius, p = presence_.eased();
    if (!isOpen()) {
        c.setDissolve((1.0f - presence_.linear()) * 0.8f);
        drawFloatingBox(c, theme(), b, radius);
        c.setDissolve(0.0f);
        return;
    }
    {
        const gfx::ScopedAlpha fade(c, p);
        drawFloatingShadow(c, theme(), b, radius);
    }
    const float originX = static_cast<float>(getX()) + slideX, originY = static_cast<float>(getY()) + slideY;
    drawUnfolding(c, b, placed_.from, p, originX, originY, [&] { drawFloatingBody(c, theme(), b, radius); });
    if (p < 1.0f) {                                         // the content appears right behind the moving edge
        const UnfoldStrips parts = unfoldStrips(b, placed_.from, p, c.scale(), originX, originY);
        c.pushClip(parts.count > 0 && parts.strips[0].dissolve <= 0.0f ? parts.strips[0].clip : RectF{});
        clipped_ = true;
    }
}

void PopupFloater::drawOver(Canvas& c) {
    if (std::exchange(clipped_, false)) c.popClip();
}

}  // namespace bitlody::ui
