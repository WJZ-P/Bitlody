#include "ui/topbar/Readout.h"

#include "ui/controls/Paint.h"
#include "ui/controls/Scroll.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::ui::topbar {

namespace fonts = gfx::fonts;

namespace {

constexpr float kPad = 7.0f;                    // from the edge to the text
constexpr float kUnderline = 2.0f;              // from the baseline of the value
constexpr float kUnitsPerStep = 4.0f;
constexpr double kWheelGesture = 0.6;           // seconds after the last notch: the undo step is complete

}  // namespace

Readout::Readout(UiContext& context, SongState& state, Caption name) : Control(context), state_(state), name_(std::move(name)) {}

Color Readout::ink() const { return paint::lcdInk(theme()); }

void Readout::flash(bool byAi) {
    (byAi ? aiFlash_ : flash_).trigger();
    requestFrame();
}

void Readout::tick(double dt) {
    Control::tick(dt);
    label_.set(labelIsHovered() ? 1.0f : 0.0f);
    animate(label_, dt);
    animate(flash_, dt);
    animate(aiFlash_, dt);
    if (wheelEndsIn_ > 0.0) {
        requestFrame();
        wheelEndsIn_ -= dt;
        if (wheelEndsIn_ <= 0.0) endSteps(true);
    }
    // Clicked somewhere else with something unreadable in the field: forget it.
    if (isTyping() && !editor_->hasFocus() && (ui.overlay == nullptr || !ui.overlay->isOpenFor(*editor_))) closeEditor();
}

// ------------------------------------------------------------------------------------------ places
void Readout::placeParts(Parts& parts) const {
    const float room = area().w - kPad - 1.0f;
    for (int attempt = 0; attempt < 4; ++attempt) {
        float x = kPad;
        for (int i = 0; i < parts.count; ++i) {
            Part& p = parts.items[static_cast<std::size_t>(i)];
            if (attempt > 0) p.font.size = std::round(p.font.size * 0.86f);
            p.x = x;
            p.w = ui.gfx.text.measure(p.font, p.text.view());
            x += p.w;
        }
        if (x <= room) return;
    }
}

int Readout::partAt(float x) const {
    Parts parts;
    read(parts);
    placeParts(parts);
    int at = -1;
    for (int i = 0; i < parts.count; ++i) {
        const Part& p = parts.items[static_cast<std::size_t>(i)];
        if (p.index >= 0 && (at < 0 || x >= p.x - 1.0f)) at = p.index;
    }
    return at;
}

void Readout::resized() {
    // One unit to the left: that is where a text field without a face begins its text.
    if (editor_ != nullptr) editor_->setBounds(static_cast<int>(kPad) - 1, 2, getWidth() - static_cast<int>(kPad), 26);
    requestFrame();
}

// ------------------------------------------------------------------------------------------ mouse
void Readout::mouseMove(const juce::MouseEvent& e) {
    if (stepping_) return;
    const bool overLabel = mouseY(e) >= kLabelTop && labelCanBeClicked();
    const int part = partAt(mouseX(e));
    setMouseCursor(overLabel || part < 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::UpDownResizeCursor);
    if (overLabel == overLabel_ && part == part_) return;
    overLabel_ = overLabel;
    part_ = part;
    requestFrame();
}

void Readout::mouseExit(const juce::MouseEvent& e) {
    overLabel_ = false;
    Control::mouseExit(e);
}

void Readout::mouseDown(const juce::MouseEvent& e) {
    if (!acceptPress(e)) return;
    mouseMove(e);
    if (overLabel_) {
        startRipple(mouseX(e), mouseY(e));
        labelClicked();
        return;
    }
    if (e.mods.isCommandDown() || e.mods.isAltDown()) {
        startRipple(mouseX(e), mouseY(e));
        reset();
        return;
    }
    if (part_ < 0) {
        startRipple(mouseX(e), mouseY(e));
        clicked();
        return;
    }
    if (e.getNumberOfClicks() == 2) {
        type();
        return;
    }
    sinkWithoutRipple();
    drag_.begin(e);
}

void Readout::beginStepping(const juce::MouseEvent& e) {
    endWheel();
    stepping_ = true;
    lastY_ = drag_.startY();
    travelled_ = 0.0f;
    showsFocus_ = false;
    enterFocus();                                       // for Esc
    // The pointer stays where it is, so that there is no end to the way. Only for a real mouse: input made up by
    // tests and AIs must not move the pointer of the user.
    if (e.source.isDragging()) {
        cursorHidden_ = true;
        e.source.enableUnboundedMouseMovement(true);
    }
    beginSteps();
}

void Readout::mouseDrag(const juce::MouseEvent& e) {
    if (!drag_.active()) return;
    if (stepping_ && e.mods.isRightButtonDown()) {
        drag_.cancel();
        endStepping(false);
        return;
    }
    if (!drag_.update(e)) return;
    if (!stepping_) beginStepping(e);
    travelled_ += (lastY_ - mouseY(e)) / kUnitsPerStep;
    lastY_ = mouseY(e);
    const float whole = std::trunc(travelled_);
    if (whole == 0.0f) return;
    travelled_ -= whole;
    step(part_, static_cast<int>(whole), e.mods.isShiftDown());
    requestFrame();
}

void Readout::mouseUp(const juce::MouseEvent& e) {
    rise();
    if (!drag_.active()) return;
    drag_.finish(e);
    if (!stepping_) return;
    const bool moved = cursorHidden_;
    endStepping(true);
    if (moved) {
        auto source = e.source;
        source.setScreenPosition(e.getMouseDownScreenPosition().toFloat());
    }
}

void Readout::endStepping(bool keep) {
    if (!std::exchange(stepping_, false)) return;
    if (std::exchange(cursorHidden_, false)) juce::Desktop::getInstance().getMainMouseSource().enableUnboundedMouseMovement(false);
    endSteps(keep);
    rise();
    leaveFocus();
}

void Readout::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    if (!isEnabled() || !e.mods.isAltDown() || part_ < 0 || stepping_) {
        Control::mouseWheelMove(e, wheel);
        return;
    }
    const float turned = wheelNotches(wheel);
    if (wheel.isInertial || turned == 0.0f) return;     // values do not coast
    notches_ = notches_ * turned < 0.0f ? turned : notches_ + turned;       // trackpads send fractions
    const float whole = std::trunc(notches_ + (notches_ > 0.0f ? 1.0e-3f : -1.0e-3f));
    notches_ -= whole;
    if (whole == 0.0f) return;
    if (wheelEndsIn_ <= 0.0) beginSteps();
    wheelEndsIn_ = kWheelGesture;
    step(part_, static_cast<int>(whole), e.mods.isShiftDown());
    requestFrame();
}

void Readout::endWheel() {
    if (std::exchange(wheelEndsIn_, 0.0) > 0.0) endSteps(true);
}

// ------------------------------------------------------------------------------------------- keys
bool Readout::keyPressed(const juce::KeyPress& key) {
    if (stepping_) {
        if (!key.isKeyCode(juce::KeyPress::escapeKey)) return false;
        drag_.cancel();
        endStepping(false);
        return true;
    }
    if (hasFocus() && !key.getModifiers().isAnyModifierKeyDown()) {
        const auto typed = key.getTextCharacter();
        const int by = key.isKeyCode(juce::KeyPress::upKey) ? 1 : key.isKeyCode(juce::KeyPress::downKey) ? -1 : 0;
        if (by != 0 && part_ >= 0) {
            endWheel();
            beginSteps();
            step(part_, by, false);
            endSteps(true);
            return true;
        }
        if (key.isKeyCode(juce::KeyPress::returnKey)) return type(), true;
        if (typed >= '0' && typed <= '9') return type(std::string(1, static_cast<char>(typed))), true;
    }
    return Control::keyPressed(key);
}

void Readout::type(const std::string& initial) {
    if (!isEnabled() || isTyping()) return;
    editor_ = std::make_unique<TextField>(ui);
    editor_->id = id + ".entry";
    editor_->bare = true;
    editor_->font = fonts::display;
    editor_->ink = Tint(ink());
    editor_->staysOnReturn = true;                      // closed below, when the text can be read
    editor_->focusable = false;
    editor_->setText(typedText());
    editor_->onChange = [this](const std::string&) { editor_->setInvalid(false); };
    editor_->onCommit = [this](const std::string&) { takeTyped(); };
    editor_->onCancel = [this] { closeEditor(); };
    editor_->onKey = [this](const juce::KeyPress& key) {
        const auto mods = key.getModifiers();
        if (!key.isKeyCode(juce::KeyPress::tabKey) || mods.isCommandDown() || mods.isCtrlDown() || mods.isAltDown()) return typingKey(key);
        Readout* const to = mods.isShiftDown() ? previous : next;
        if (takeTyped() && to != nullptr) to->type();
        return true;
    };
    addAndMakeVisible(*editor_);
    resized();
    editor_->startTyping(true);
    if (!initial.empty()) editor_->replaceAll(initial);
}

void Readout::refresh() {
    if (!isTyping()) return;
    editor_->setText(typedText());                      // what Esc returns to
    editor_->replaceAll(typedText());
    editor_->selectAll();
}

bool Readout::takeTyped() {
    if (!isTyping()) return true;
    if (!take(editor_->text())) {
        editor_->setInvalid(true);
        return false;
    }
    closeEditor();
    return true;
}

// Runs inside callbacks of the editor, so it is only hidden here and deleted when the next one opens.
void Readout::closeEditor() {
    if (!isTyping()) return;
    editor_->setVisible(false);
    if (editor_->hasFocus()) editor_->leaveFocus();
    requestFrame();
}

void Readout::contextMenu(float x, float y) {
    if (ui.overlay == nullptr) return;
    const juce::Component::SafePointer<Readout> self(this);
    std::vector<MenuItem> items;
    items.push_back(item(ui.tr("Type a value...", "输入数值…"), "pencil-simple", [self] { if (self != nullptr) self->type(); }));
    items.push_back(item(ui.tr("Copy value", "复制值"), "copy", [self] { if (self != nullptr) clipboard().write(self->typedText()); }));
    items.push_back(item(ui.tr("Paste value", "粘贴值"), "clipboard", [self] { if (self != nullptr) self->take(clipboard().read()); }));
    items.back().enabled = !clipboard().read().empty();
    addMenuItems(items);
    if (ui.askAi) {
        UiContext* const u = &ui;
        items.push_back(MenuItem::line());
        items.push_back(item(ui.tr("Ask AI...", "问 AI…"), "sparkle", [u, about = name() + ui.tr(": ", "：")] { if (u->askAi) u->askAi({}, about); }));
    }
    ui.overlay->showContextMenu(std::move(items), *this, x, y);
}

// ---------------------------------------------------------------------------------------- drawing
void Readout::draw(Canvas& c) {
    const Theme& t = theme();
    const float h = hover(), glow = aiFlash_.value();
    const bool open = ui.overlay != nullptr && ui.overlay->isOpenFor(*this);
    const RectF face = area().inset(0.0f, 3.0f);
    if (h > 0.01f || open) c.box(face, t.lcdDim.withAlpha(0.16f * (open ? 1.0f : h)), 5.0f);
    drawRipple(c, face, 5.0f, paint::lcdInk(t).fade(0.6f));
    if (showsFocus_) drawFocus(c, face.inset(2.0f), 4.0f);
    if (glow > 0.0f) c.glow({kPad, 8.0f, area().w - 2.0f * kPad, 16.0f}, 6.0f, 9.0f, t.ai.withAlpha(0.34f * t.glow * glow));

    if (isTyping()) {
        c.box({kPad, kValueBaseline + kUnderline, area().w - 2.0f * kPad, 1.5f}, editor_->isInvalid() ? t.danger : t.accent, 0.75f);
    } else {
        Parts parts;
        read(parts);
        placeParts(parts);
        const Color ink = this->ink().mix(t.accent, std::max(flash_.value(), stepping_ ? 0.6f : 0.0f)).mix(t.ai, glow);
        for (int i = 0; i < parts.count; ++i) {
            const Part& p = parts.items[static_cast<std::size_t>(i)];
            c.text(p.font, p.x, kValueBaseline, p.text.view(), p.index < 0 && parts.count > 1 ? ink.fade(0.62f) : ink);
            // The part that a drag or the wheel would change.
            if (p.index >= 0 && p.index == part_ && (h > 0.01f || stepping_)) {
                const float strength = stepping_ ? 1.0f : 0.85f * h * (1.0f - label_);
                c.box({p.x, kValueBaseline + kUnderline, p.w, 1.5f}, t.accent.fade(strength), 0.75f);
            }
        }
    }

    const ShortText proposed = ghost();
    const Color dim = t.lcdDim.mix(paint::lcdInk(t), std::max(0.2f * h, 0.75f * label_));
    if (proposed.empty()) c.textIn(fonts::tiny, {kPad, kLabelBaseline - 10.0f, area().w - kPad, 14.0f}, label().view(), dim);
    else c.text(fonts::tiny, kPad, kLabelBaseline, proposed.view(), t.ai);
}

}  // namespace bitlody::ui::topbar
