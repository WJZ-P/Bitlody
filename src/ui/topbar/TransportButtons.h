#pragma once
// The two round buttons of the transport, the metronome that moves with the beat, and the switches for what the
// window shows.
#include "ui/controls/Button.h"
#include "ui/topbar/SongState.h"

#include <functional>
#include <string>

namespace bitlody::ui::topbar {

// Play: shows a pause sign while playing and lights up with every beat. Before a recording it counts down.
class PlayButton final : public Control {
public:
    PlayButton(UiContext& context, SongState& state);
    std::function<void()> onPress;

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    bool keyPressed(const juce::KeyPress& key) override;

protected:
    std::string describe() const override;

private:
    SongState& state_;
    int count_ = 0;                                          // the number that is shown
    Spring playing_{0.0f, 0.12f}, counting_{0.0f, 0.12f}, fall_{0.0f, 0.18f, 0.6f};
    Flash beat_{0.18f};
};

// Record: breathes while it records.
class RecordButton final : public Control {
public:
    RecordButton(UiContext& context, SongState& state);
    std::function<void()> onPress;

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    bool keyPressed(const juce::KeyPress& key) override;

protected:
    std::string describe() const override;

private:
    SongState& state_;
    Spring on_{0.0f, 0.12f};
};

class MetronomeButton final : public Button {
public:
    MetronomeButton(UiContext& context, SongState& state);
    void tick(double dt) override;

protected:
    std::string describe() const override;

private:
    SongState& state_;
    Flash beat_{0.22f};
};

// A switch for the window, such as opening a panel. While it is on the icon is lit and a small lamp glows below it,
// but the face stays as it is: most of these are on all the time, and the few buttons that change what is heard
// should stand out among them.
class LampSwitch final : public IconButton {
public:
    LampSwitch(UiContext& context, std::string icon);
    void setNews(bool news);                                 // a dot in the corner: something waits behind it

    void draw(Canvas& c) override;
    void drawOver(Canvas& c) override;
    void tick(double dt) override;
    bool fills = false;                                      // like other buttons after all

private:
    const std::string icon_;
    bool news_ = false;
    Spring lit_{0.0f, 0.12f}, dot_{0.0f, 0.25f, 0.5f};
};

// The tracks a recording would go to, or goes to: "Bass, Voice". Empty when there is none.
std::string recordingTracks(UiContext& ui);

}  // namespace bitlody::ui::topbar
