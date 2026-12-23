#include "ui/browser/Footer.h"

#include <utility>

namespace bitlody::ui::browser {

Footer::Footer(UiContext& context) : View(context), bar_(context) {
    id = "browser.footer";
    bar_.thickness = 3.0f;
    addChildComponent(bar_);
}

void Footer::setActions(std::vector<Action> actions) {
    buttons_.clear();
    for (auto& a : actions) {
        auto button = std::make_unique<IconButton>(ui, std::move(a.icon), std::move(a.tip), Button::Look::flat);
        button->id = std::move(a.id);
        button->iconSize = 14.0f;
        button->onClick = std::move(a.run);
        addAndMakeVisible(*button);
        buttons_.push_back(std::move(button));
    }
    resized();
}

void Footer::setEnabled(const std::string& id, bool enabled) {
    for (auto& b : buttons_)
        if (b->id == id) b->setEnabled(enabled);
}

void Footer::setText(std::string text, bool warns) {
    if (text == text_ && warns == warns_) return;
    text_ = std::move(text);
    warns_ = warns;
    requestFrame();
}

void Footer::setWork(std::optional<Work> work) {
    if (bar_.isVisible() != work.has_value()) bar_.setVisible(work.has_value());
    if (work) bar_.setValue(work->done);
}

void Footer::resized() {
    int x = getWidth() - 10;
    for (auto b = buttons_.rbegin(); b != buttons_.rend(); ++b) {
        x -= 24;
        (*b)->setBounds(x, 2, 23, kHeight - 6);
    }
    bar_.setBounds(12, kHeight - 8, getWidth() - 24, 6);
    requestFrame();
}

void Footer::mouseUp(const juce::MouseEvent& e) {
    View::mouseUp(e);
    if (onClick && mouseX(e) < textRight() && !e.mouseWasDraggedSinceMouseDown()) {
        const auto act = onClick;
        act();
    }
}

void Footer::draw(Canvas& c) {
    const Theme& t = theme();
    c.textIn(gfx::fonts::small, {14.0f, 0.0f, textRight() - 18.0f, static_cast<float>(kHeight) - 4.0f}, text_, warns_ ? t.warn : t.textFaint.mix(t.textDim, isHovered() && onClick ? 1.0f : 0.0f));
}

}  // namespace bitlody::ui::browser
