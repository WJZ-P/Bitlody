#include "ui/overlay/Dialog.h"

#include "ui/overlay/OverlayView.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::ui {

namespace fonts = gfx::fonts;
using gfx::TextEngine;
using Role = DialogButton::Role;

namespace {

constexpr float kPad = 20.0f, kMinWidth = 320.0f, kMaxMessage = 420.0f;
constexpr int kButtonHeight = 28, kButtonGap = 8, kMinButton = 82;

Button::Look lookOf(Role role) {
    return role == Role::primary ? Button::Look::primary : role == Role::danger ? Button::Look::danger : Button::Look::normal;
}

}  // namespace

// --------------------------------------------------------------------------------------------- box
class DialogFloater::Box final : public View {
public:
    Box(DialogFloater& dialog, UiContext& context, std::string title, std::string message, std::unique_ptr<View> content)
        : View(context), content_(std::move(content)), dialog_(dialog), title_(std::move(title)), message_(std::move(message)) {
        id = "dialog";
        auto& text = ui.gfx.text;
        float buttons = 0.0f;
        for (std::size_t i = 0; i < dialog_.buttons_.size(); ++i) {
            const auto& b = dialog_.buttons_[i];
            auto button = std::make_unique<Button>(ui, Caption(b.text), std::string(), lookOf(b.role));
            button->id = "dialog." + std::to_string(i);
            button->onClick = [this, i] { dialog_.press(static_cast<int>(i)); };
            const int w = std::max(kMinButton, button->idealWidth());
            button->setSize(w, kButtonHeight);
            buttons += static_cast<float>(w + (i > 0 ? kButtonGap : 0));
            addAndMakeVisible(*button);
            buttons_.push_back(std::move(button));
        }
        // The button that destroys something stands apart on the left when there is a choice of three.
        const bool apart = dialog_.buttons_.size() > 2 && dialog_.buttons_.front().role == Role::danger;
        if (apart) buttons += 20.0f;
        const float titleWidth = std::min(kMaxMessage, text.measure(fonts::title, title_));
        float inner = std::max({kMinWidth - 2 * kPad, titleWidth, buttons, content_ ? static_cast<float>(content_->getWidth()) : 0.0f});
        if (!message_.empty()) {
            // A little text makes a narrow box, a lot of it a wide one, but never lines that are tiring to read.
            const float all = text.measure(fonts::body, message_);
            lines_ = text.wrap(fonts::body, message_, std::max(inner, std::min(kMaxMessage, all / 1.6f)));
            for (const auto& line : lines_) inner = std::max(inner, text.measure(fonts::body, line));
        }
        w_ = std::ceil(inner) + 2 * kPad;
        float y = kPad - 2.0f + TextEngine::lineHeight(fonts::title);
        if (!lines_.empty()) {
            messageY_ = y + 7.0f;
            y = messageY_ + lineHeight() * static_cast<float>(lines_.size());
        }
        if (content_) {
            y += 12.0f;
            content_->setTopLeftPosition(kShadowRoom + static_cast<int>(kPad), kShadowRoom + static_cast<int>(std::lround(y)));
            y += static_cast<float>(content_->getHeight());
            addAndMakeVisible(*content_);
        }
        y += 18.0f;
        int x = kShadowRoom + static_cast<int>(w_ - kPad);
        for (auto it = buttons_.rbegin(); it != buttons_.rend(); ++it) {
            x -= (*it)->getWidth();
            (*it)->setTopLeftPosition(x, kShadowRoom + static_cast<int>(std::lround(y)));
            x -= kButtonGap;
        }
        if (apart) buttons_.front()->setTopLeftPosition(kShadowRoom + static_cast<int>(kPad), buttons_.front()->getY());
        h_ = std::round(y) + static_cast<float>(kButtonHeight) + kPad - 4.0f;
        setSize(static_cast<int>(w_) + 2 * kShadowRoom, static_cast<int>(h_) + 2 * kShadowRoom);
    }

    RectF box() const { return {static_cast<float>(kShadowRoom), static_cast<float>(kShadowRoom), w_, h_}; }
    Button* button(int i) const { return i < 0 ? nullptr : buttons_[static_cast<std::size_t>(i)].get(); }
    std::unique_ptr<View> takeContent() {
        if (content_) removeChildComponent(content_.get());
        return std::move(content_);
    }

    void draw(Canvas& c) override {
        const float missing = dialog_.isOpen() ? 1.0f - dialog_.presence_.eased() : 0.0f;
        const RectF b = box().inset(missing * 9.0f);        // pops up from a slightly smaller box
        const float radius = theme().popupRadius + 2.0f;
        if (!dialog_.isOpen()) c.setDissolve((1.0f - dialog_.presence_.linear()) * 0.8f);
        c.shadow(b.moved(0, 12), radius, 28, theme().shadow);
        c.shadow(b.moved(0, 2), radius, 6, theme().shadow.fade(0.6f));
        drawFloatingBody(c, theme(), b, radius);
        const float inner = w_ - 2 * kPad + 2.0f;           // of the final box: texts are not shortened on the way there
        c.textIn(fonts::title, {b.x + kPad, b.y + kPad - 3.0f, inner, TextEngine::lineHeight(fonts::title)}, title_, theme().text);
        float y = b.y + messageY_;
        for (const auto& line : lines_) {
            c.textIn(fonts::body, {b.x + kPad, y, inner, lineHeight()}, line, theme().textDim);
            y += lineHeight();
        }
    }
    void drawOver(Canvas& c) override { c.setDissolve(0.0f); }      // the buttons crumble together with the box
    bool hitTest(int x, int y) override { return box().contains(static_cast<float>(x), static_cast<float>(y)); }

private:
    static float lineHeight() { return TextEngine::lineHeight(fonts::body) + 1.0f; }
    std::unique_ptr<View> content_;
    std::vector<std::unique_ptr<Button>> buttons_;
    DialogFloater& dialog_;
    std::string title_, message_;
    std::vector<std::string> lines_;
    float w_ = 0, h_ = 0, messageY_ = 0;
};

// ------------------------------------------------------------------------------------------ dialog
DialogFloater::DialogFloater(OverlayView& host, UiContext& context, std::string title, std::string message, std::unique_ptr<View> content, std::vector<DialogButton> buttons)
    : Floater(host, context, 0.14f, 0.09f), buttons_(std::move(buttons)) {
    id = "dialog_layer";
    if (buttons_.empty()) buttons_.push_back({ui.tr("OK", "好"), Role::primary, {}});
    box_ = std::make_unique<Box>(*this, ui, std::move(title), std::move(message), std::move(content));
    addAndMakeVisible(*box_);
    setFocusContainerType(FocusContainerType::keyboardFocusContainer);      // Tab stays inside
}

DialogFloater::~DialogFloater() = default;

void DialogFloater::opened() {
    place();
    takeFocus();
    focusFirstText(*box_);
}

void DialogFloater::place() {
    // A little above the middle, where the eye expects it.
    const int y = static_cast<int>(static_cast<float>(getHeight() - box_->getHeight()) * 0.44f);
    box_->setTopLeftPosition((getWidth() - box_->getWidth()) / 2, std::max(-kShadowRoom + static_cast<int>(kWindowMargin), y));
    requestFrame();
}

void DialogFloater::closing() {
    for (auto& b : buttons_) b.action = nullptr;
    if (auto content = box_->takeContent()) host_.deleteLater(std::move(content));
}

int DialogFloater::withRole(Role role) const {
    for (std::size_t i = 0; i < buttons_.size(); ++i)
        if (buttons_[i].role == role) return static_cast<int>(i);
    return -1;
}

void DialogFloater::press(int button) {
    if (!isOpen() || button < 0) return;
    const auto action = std::move(buttons_[static_cast<std::size_t>(button)].action);
    host_.close(*this);
    if (action) action();                                   // last: it may open the next dialog or close the window
}

void DialogFloater::pressMain() {
    // Never the one that deletes something: that takes a deliberate click, or Tab and Return.
    int main = withRole(Role::primary);
    if (main < 0) main = withRole(Role::normal);
    if (auto* b = box_->button(main)) b->click();
    else nudge();
}

void DialogFloater::nudge() {
    if (!ui.reducedMotion) nudge_.kick(260.0f);             // still waiting for an answer
    requestFrame();
}

bool DialogFloater::keyPressed(const juce::KeyPress& key) {
    if (!isOpen()) return false;
    const auto mods = key.getModifiers();
    if (key.isKeyCode(juce::KeyPress::escapeKey)) {
        const int cancel = withRole(Role::cancel);
        if (auto* b = box_->button(cancel >= 0 ? cancel : buttons_.size() == 1 ? 0 : -1)) b->click();
        else nudge();
    } else if (key.isKeyCode(juce::KeyPress::returnKey)) {
        pressMain();
    } else if (key.isKeyCode(juce::KeyPress::tabKey)) {
        moveFocus(*this, dynamic_cast<const Control*>(ui.focused.getComponent()), !mods.isShiftDown());
    } else if (key.isKeyCode(juce::KeyPress::leftKey) || key.isKeyCode(juce::KeyPress::rightKey)) {
        moveFocus(*this, dynamic_cast<const Control*>(ui.focused.getComponent()), key.isKeyCode(juce::KeyPress::rightKey));
    }
    requestFrame();
    return true;                                            // the window below has to wait
}

void DialogFloater::tick(double dt) {
    bool busy = presence_.step(dt);
    busy = nudge_.step(dt) || busy;
    if (busy) requestFrame();
    box_->opacity = isOpen() ? std::min(1.0f, 0.25f + presence_.eased()) : presence_.linear();
    box_->slideX = nudge_;
    box_->slideY = isOpen() ? (1.0f - presence_.eased()) * 9.0f : 0.0f;
}

void DialogFloater::draw(Canvas& c) { c.rect(area(), theme().overlay.fade(isOpen() ? presence_.eased() : presence_.linear())); }

}  // namespace bitlody::ui
