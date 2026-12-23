#pragma once
// The keyboard to the left of the notes. For drums it is a list of what each row plays.
#include "ui/controls/PianoKeys.h"
#include "ui/pianoroll/Roll.h"

#include <bitset>
#include <string>

namespace bitlody::ui::roll {

class RollKeys final : public PianoKeys {
public:
    RollKeys(UiContext& context, Roll& roll);
    ~RollKeys() override;

    // Every frame: scrolls along with the notes. `sounding`: keys that the song holds down.
    void follow(const std::bitset<128>& sounding);

    void draw(Canvas& c) override;
    std::string hintText() override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;

private:
    void drawNames(Canvas& c);
    Roll& roll_;
    TrackId played_;                            // the track that got the note, which may no longer be the one on show
    std::bitset<128> sounding_;
    bool selecting_ = false;                    // Ctrl/Cmd-click: takes the notes of a key instead of playing it
    int mine_ = -1;                             // key held with the mouse
};

}  // namespace bitlody::ui::roll
