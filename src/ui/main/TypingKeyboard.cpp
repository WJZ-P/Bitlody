#include "ui/main/TypingKeyboard.h"

#include "core/Music.h"
#include "engine/Engine.h"
#include "ui/overlay/Shortcuts.h"

#include <algorithm>
#include <cstddef>
#include <string_view>
#include <utility>

namespace bitlody::ui {

namespace {

struct Key { char code; int step; };                // semitones above the lowest C
constexpr std::array<Key, TypingKeyboard::kKeys> kMap = {{
    {'Z', 0}, {'S', 1}, {'X', 2}, {'D', 3}, {'C', 4}, {'V', 5}, {'G', 6}, {'B', 7}, {'H', 8}, {'N', 9}, {'J', 10}, {'M', 11},
    {'Q', 12}, {'2', 13}, {'W', 14}, {'3', 15}, {'E', 16}, {'R', 17}, {'5', 18}, {'T', 19}, {'6', 20}, {'Y', 21}, {'7', 22}, {'U', 23}, {'I', 24}, {'9', 25}, {'O', 26}, {'0', 27}, {'P', 28},
}};
constexpr int kHighestOctave = 8;                   // the last key is still a MIDI note

}  // namespace

TypingKeyboard::TypingKeyboard(UiContext& context)
    : isDown([](int code) { return juce::KeyPress::isKeyCurrentlyDown(code); }), modifiers([] { return juce::ModifierKeys::getCurrentModifiersRealtime(); }), isInFront([] { return juce::Process::isForegroundProcess(); }), ui_(context) {
    held_.fill(-1);
    juce::Desktop::getInstance().addFocusChangeListener(this);
    // Switched off by a menu or an AI while keys are down.
    editorChanged_ = ui_.editor().changed.connect([this] { if (!isOn()) releaseAll(); });
}

TypingKeyboard::~TypingKeyboard() {
    juce::Desktop::getInstance().removeFocusChangeListener(this);
    releaseAll();
}

void TypingKeyboard::setOn(bool on) {
    if (on == isOn()) return;
    if (!on) releaseAll();
    ui_.editor().typingKeyboard = on;
    ui_.editor().notify();
}

bool TypingKeyboard::isPlaying() const noexcept { return std::any_of(held_.begin(), held_.end(), [](int pitch) { return pitch >= 0; }); }

bool TypingKeyboard::mayPlay() const {
    if (!isOn()) return false;
    auto* const focused = ui_.focused.getComponent();
    if (const auto* text = dynamic_cast<juce::TextInputTarget*>(focused); text != nullptr && text->isTextInputActive()) return false;
    // Menus, popups and dialogs live in the overlay and have the keyboard while they are open.
    return ui_.overlay == nullptr || (!ui_.overlay->isModal() && !ui_.overlay->isParentOf(focused));
}

void TypingKeyboard::send(int pitch, bool on) {
    Event e;
    e.type = on ? Event::Type::noteOn : Event::Type::noteOff;
    e.pitch = static_cast<std::uint8_t>(pitch);
    e.value = on ? static_cast<float>(velocity_) / 127.0f : 0.0f;
    ui_.engine().midi().inject(e);
    ui_.requestFrame();
}

void TypingKeyboard::keysMoved() {
    if (!isOn() && !isPlaying()) return;
    if (!mayPlay() || (isPlaying() && !isInFront())) {
        releaseAll();
        return;
    }
    // With Shift a letter is a shortcut, with Ctrl or Alt as well. Notes that sound already go on until the key is up.
    const bool plain = !modifiers().isAnyModifierKeyDown();
    for (std::size_t i = 0; i < kMap.size(); ++i) {
        const bool down = isDown(kMap[i].code);
        if (down && held_[i] < 0 && plain) {
            const int pitch = lowestPitch() + kMap[i].step;
            // C sharp on the lower row and the same note on the upper one after an octave change: one key, one note.
            if (pitch < 0 || pitch > 127 || std::find(held_.begin(), held_.end(), pitch) != held_.end()) continue;
            held_[i] = pitch;
            send(pitch, true);
        } else if (!down && held_[i] >= 0) {
            send(std::exchange(held_[i], -1), false);
        }
    }
    // Key-up events get lost, for instance while Cmd is held on a Mac, so somebody has to look.
    if (isPlaying() && !isTimerRunning()) startTimerHz(30);
    else if (!isPlaying()) stopTimer();
}

void TypingKeyboard::releaseAll() {
    stopTimer();
    for (int& pitch : held_)
        if (pitch >= 0) send(std::exchange(pitch, -1), false);
}

void TypingKeyboard::shiftOctave(int by) {
    auto& octave = ui_.editor().typingOctave;
    const int next = std::clamp(octave + by, 0, kHighestOctave);
    if (next == octave) return;
    octave = next;
    ui_.editor().notify();
}

bool TypingKeyboard::keyPressed(const juce::KeyPress& key) {
    if (!mayPlay() || key.getModifiers().isAnyModifierKeyDown()) return false;
    const KeyCombo combo = KeyCombo::from(key);
    if (combo.code == '-' || combo.code == '=') {
        shiftOctave(combo.code == '=' ? 1 : -1);
        return true;
    }
    if (combo.code == '[' || combo.code == ']') {
        velocity_ = std::clamp(velocity_ + (combo.code == ']' ? 10 : -10), 10, 127);
        ui_.requestFrame();
        return true;
    }
    // All letters and digits, also those between the black keys that play nothing: hitting one by accident must not
    // mute a track in the middle of a melody.
    if (!((combo.code >= 'A' && combo.code <= 'Z') || (combo.code >= '0' && combo.code <= '9'))) return false;
    keysMoved();
    return true;
}

std::string TypingKeyboard::hint() const {
    if (!isOn()) return {};
    const std::string range = noteName(lowestPitch()) + "–" + noteName(std::min(127, lowestPitch() + kMap.back().step));
    const std::string off = shortcuts(ui_).text("typing_keyboard"), velocity = std::to_string(velocity_);
    return ui_.chinese ? "键盘演奏 " + range + " · - = 换八度 · [ ] 力度 " + velocity + " · Shift+字母用快捷键 · " + off + " 关闭"
                       : "Typing keyboard " + range + " · - = octave · [ ] velocity " + velocity + " · Shift+letter for shortcuts · " + off + " off";
}

}  // namespace bitlody::ui
