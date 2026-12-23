#pragma once
// The computer keyboard as an instrument, with the two rows of keys known from FL Studio: Z S X D C... from the C of the
// lower octave, Q 2 W 3 E... one octave higher. - and = change the octave, [ and ] the velocity.
//
// Notes follow what is really held down and not the key events, which repeat and get lost. They end when the key goes
// up, and all of them as soon as somebody else needs the keyboard: a text field, a menu, a dialog or another program.
#include "ui/View.h"

#include <array>
#include <functional>
#include <string>

namespace bitlody::ui {

class TypingKeyboard final : private juce::Timer, private juce::FocusChangeListener {
public:
    explicit TypingKeyboard(UiContext& context);
    ~TypingKeyboard() override;

    bool isOn() const { return ui_.editor().typingKeyboard; }
    void setOn(bool on);

    // Whether a key belongs to the instrument right now; also changes octave and velocity. Then nobody else may use it.
    bool keyPressed(const juce::KeyPress& key);
    // Some key went down or up: starts and ends notes.
    void keysMoved();
    void releaseAll();
    bool isPlaying() const noexcept;                // a note is held

    int velocity() const noexcept { return velocity_; }
    int lowestPitch() const { return ui_.editor().typingOctave * 12; }      // of Z
    std::string hint() const;

    // The real keyboard. Tests put their own in place.
    std::function<bool(int keyCode)> isDown;
    std::function<juce::ModifierKeys()> modifiers;
    std::function<bool()> isInFront;                // no other program has the keyboard

    static constexpr int kKeys = 29;

private:
    void timerCallback() override { keysMoved(); }
    void globalFocusChanged(juce::Component* focused) override { if (focused == nullptr) releaseAll(); }
    bool mayPlay() const;
    void send(int pitch, bool on);
    void shiftOctave(int by);

    UiContext& ui_;
    std::array<int, kKeys> held_{};                 // the pitch each key started, -1: up. Not computed again: the octave may have changed
    int velocity_ = 100;
    Connection editorChanged_;
};

}  // namespace bitlody::ui
