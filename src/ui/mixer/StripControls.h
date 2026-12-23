#pragma once
// The fader, the pan slider, the send knob and the level in numbers, with the manners they need in a mixer:
//
//  - The wheel belongs to the mixer, which scrolls. Only with Alt it changes the value under the pointer.
//  - Alt and drag moves only this track although several are selected; Alt and click resets.
//  - Esc, or the right button during a drag, takes the whole drag back and leaves nothing in the history.
//  - A press selects the track.
//
// A SongParam connects them with the song. Call groupDrags() afterwards.
#include "ui/controls/Scroll.h"
#include "ui/controls/Value.h"
#include "ui/mixer/Levels.h"

#include <cmath>
#include <functional>
#include <optional>
#include <string>
#include <utility>

namespace bitlody::ui::mixer {

// The same event with other modifier keys.
juce::MouseEvent withMods(const juce::MouseEvent& e, juce::ModifierKeys mods);

// "Ctrl" or "⌘", "Alt" or "⌥": what is printed on the key, for hints. `modifier` as in shortcutText().
std::string modifierText(const char* modifier);

// As much of a name as fits. Without dots: in so little room they would take the place of a letter or two.
std::string cutTo(gfx::TextEngine& text, std::string name, float width);

// Something whose drag can be taken back.
class Cancellable {
public:
    virtual ~Cancellable() = default;
    virtual bool cancelDrag() = 0;               // false: nothing was being dragged
};

template <class Base>
class StripValue : public Base, public Cancellable {
public:
    template <class... A>
    explicit StripValue(UiContext& context, A&&... args) : Base(context, std::forward<A>(args)...) {}
    ~StripValue() override { closeGroup(); }     // deleted during a drag, with its track: the history must not wait for the end

    std::function<void(juce::ModifierKeys)> onPress;         // first of all
    std::function<std::string()> owner;                      // name of the track, in front of the hint
    Caption more;                                            // behind it: what else this control can do

    // True while a gesture is meant for this track only.
    bool movesAlone() const noexcept { return alone_; }

    // Makes every drag one step of undo that can be cancelled. `label` names it: "Volume of Bass".
    void groupDrags(std::function<std::string()> label) {
        this->onBegin = [this, label = std::move(label), begin = std::move(this->onBegin)] {
            if (this->isHeld() && !grouped_) {
                grouped_ = true;
                this->ui.doc().beginGroup(EditInfo(label()));
            }
            if (begin) begin();
        };
        this->onEnd = [this, end = std::move(this->onEnd)] {
            if (end) end();
            closeGroup();
        };
    }

    bool cancelDrag() override {
        if (!this->isHeld() || !last_) return false;
        if (std::exchange(grouped_, false)) this->ui.doc().cancelGroup();
        letGo();
        return true;
    }

    std::string hintText() override {
        const auto& spec = this->spec();
        return (owner ? owner() + " " : std::string()) + this->ui.tr(spec.name, spec.nameZh) + "  " + this->valueText() + this->ui.tr(" · Drag · Shift fine · Double-click resets", " · 拖动 · Shift 微调 · 双击复位") + more.in(this->ui);
    }

    void mouseDown(const juce::MouseEvent& e) override {
        const juce::Component::SafePointer<juce::Component> alive(this);
        alone_ = altClick_ = moved_ = false;
        if (onPress) {
            const auto press = onPress;          // a copy: it may rebuild the mixer
            press(e.mods);
            if (alive == nullptr) return;
        }
        if (e.mods.isAltDown() && !e.mods.isCommandDown() && !e.mods.isPopupMenu() && e.getNumberOfClicks() == 1) {
            alone_ = altClick_ = true;           // a click or the start of a drag? That turns out later
            Base::mouseDown(withMods(e, e.mods.withoutFlags(juce::ModifierKeys::altModifier)));
        } else {
            Base::mouseDown(e);
        }
        if (alive != nullptr) last_.emplace(e);
    }

    void mouseDrag(const juce::MouseEvent& e) override {
        if (!this->isHeld()) return;
        if (e.mods.isRightButtonDown() && e.mods.isLeftButtonDown()) {
            cancelDrag();
            return;
        }
        last_.emplace(e);
        // A finger trembles while it clicks. That must not change anything. What it moved until then is not lost.
        moved_ = moved_ || std::hypot(e.position.x - e.mouseDownPosition.x, e.position.y - e.mouseDownPosition.y) >= 2.0f;
        if (moved_) Base::mouseDrag(e);
    }

    void mouseUp(const juce::MouseEvent& e) override {
        const juce::Component::SafePointer<juce::Component> alive(this);
        const bool resets = altClick_ && !moved_ && this->isHeld();
        Base::mouseUp(e);
        if (alive == nullptr) return;
        last_.reset();
        if (resets) this->reset();
    }

    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override {
        if (!e.mods.isAltDown()) {
            this->Control::mouseWheelMove(e, wheel);         // on to the mixer
            return;
        }
        alone_ = true;
        if (!wheel.isInertial && wheelNotches(wheel) > 0.0f) leaveSilence();
        Base::mouseWheelMove(e, wheel);
    }

    bool keyPressed(const juce::KeyPress& key) override {
        alone_ = false;
        if (key.isKeyCode(juce::KeyPress::upKey) || key.isKeyCode(juce::KeyPress::rightKey) || key.isKeyCode(juce::KeyPress::pageUpKey)) leaveSilence();
        return Base::keyPressed(key);
    }

private:
    // The lowest part of the scale is all silence, and longer than a step of the wheel or a key: they would never get
    // out of it. So they begin where one can hear something.
    void leaveSilence() {
        if (this->isEnabled() && this->spec().curve == ParamSpec::Curve::fader && this->value() <= this->spec().min) this->apply(kFirstLevel, ValueControl::Motion::glide);
    }
    void closeGroup() {
        if (std::exchange(grouped_, false)) this->ui.doc().endGroup();
    }
    void letGo() {
        const juce::MouseEvent e = *last_;
        last_.reset();
        Base::mouseUp(e);
    }
    std::optional<juce::MouseEvent> last_;
    bool alone_ = false, altClick_ = false, moved_ = false, grouped_ = false;
};

// Stays exactly under the pointer: it moves with it one to one from where it was grabbed, waits at the ends until the
// pointer comes back, and rests for a moment at 0 dB. Shift makes it ten times finer.
class StripFader final : public StripValue<Fader> {
public:
    explicit StripFader(UiContext& context);

protected:
    void beginDrag(const juce::MouseEvent& e) override { anchor(e); }
    void dragBy(const juce::MouseEvent& e, float dx, float dy) override;

private:
    void anchor(const juce::MouseEvent& e);
    float grabbedAt_ = 0.0f, handleAt_ = 0.0f;               // the pointer and the handle at that moment
    bool fine_ = false;
};

// The same sideways, resting in the centre.
class PanSlider final : public StripValue<Slider> {
public:
    explicit PanSlider(UiContext& context);
    float xOf(double pan) const noexcept;

protected:
    void beginDrag(const juce::MouseEvent& e) override { anchor(e); }
    void dragBy(const juce::MouseEvent& e, float dx, float dy) override;

private:
    void anchor(const juce::MouseEvent& e);
    float grabbedAt_ = 0.0f, gripAt_ = 0.0f;
    bool fine_ = false;
};

// One knob per return track. It is grey while nothing is sent; turning it switches the send on.
class SendKnob final : public StripValue<Knob> {
public:
    explicit SendKnob(UiContext& context);
    void setState(bool on, bool preFader);
    void draw(Canvas& c) override;
    void tick(double dt) override;

private:
    bool on_ = false, preFader_ = false, drawing_ = false;
    Spring lit_{0.0f, 0.12f};
};

// The level in numbers: can be dragged, and typed into after a double click.
class LevelField final : public StripValue<NumberField> {
public:
    explicit LevelField(UiContext& context);
    void setCompact(bool compact);               // without the unit
    void draw(Canvas& c) override;
    std::string hintText() override;
};

}  // namespace bitlody::ui::mixer
