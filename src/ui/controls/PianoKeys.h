#pragma once
// Piano keys: standing beside a piano roll, where every key is as high as a row, or lying as a keyboard to
// play on. Clicking plays, dragging glides over the keys; nearer to the front edge is louder.
//
//     keys->onNoteOn = [this](int pitch, int velocity) { ui.engine().auditionNote(track, pitch, velocity, true); };
//     keys->onNoteOff = [this](int pitch) { ui.engine().auditionNote(track, pitch, 0, false); };
#include "ui/controls/Control.h"

#include <array>
#include <bitset>
#include <functional>
#include <string>

namespace bitlody::ui {

class PianoKeys : public Control {
public:
    PianoKeys(UiContext& context, bool vertical);
    ~PianoKeys() override;

    std::function<void(int pitch, int velocity)> onNoteOn;               // velocity 1..127
    std::function<void(int pitch)> onNoteOff;                            // always follows. When the view goes away while a key is held, the owner has to end the note

    // ---- What is visible
    void setView(double topPitch, float rowHeight);                      // vertical: what is at the upper edge; 128 is the top of the highest key, 60 the line between B3 and C4
    void setRange(int lowest, int highest);                              // horizontal: these keys share the width
    void setLabels(bool labels);                                         // C3, C4... Default: on
    std::function<bool(int pitch)> inScale;                              // others are dimmed

    // ---- What sounds
    void setSounding(const std::bitset<128>& notes);
    bool isDown(int pitch) const noexcept;
    Tint tint = &Theme::keyDown;                                         // of sounding keys

    RectF keyArea(int pitch) const noexcept;                             // also of keys outside of the bounds
    int pitchAt(float x, float y) const noexcept;                        // -1: none

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void visibilityChanged() override { release(); }
    void enablementChanged() override { release(); Control::enablementChanged(); }

protected:
    std::string describe() const override;

private:
    float whiteWidth() const noexcept;
    void play(int pitch, float x, float y);
    void release();
    void drawKey(Canvas& c, int pitch) const;
    const bool vertical_;
    double top_ = 128.0;
    float rowHeight_ = 13.0f;
    int lowest_ = 48, highest_ = 84;
    bool labels_ = true;
    std::bitset<128> sounding_;
    std::array<float, 128> light_{};                                     // fades after a note ends
    int played_ = -1, over_ = -1;
};

}  // namespace bitlody::ui
