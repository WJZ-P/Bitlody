#pragma once
// A window with nothing but the audio editor in it: a complete session with a recording, the overlay services, made-up
// mouse and keyboard, and a clock that runs only when a test says so.
//
// The recording is 8 seconds long (mono, 44.1 kHz) and has a hit every half second, every second one softer. At the
// 120 BPM of a new song a clip of it begins at bar 1 (from 0) and is 4 bars long.
#include "api/Session.h"
#include "gfx/Image.h"
#include "ui/Frame.h"
#include "ui/Input.h"
#include "ui/Panels.h"
#include "ui/audioclip/WaveView.h"
#include "ui/overlay/OverlayLayer.h"

#include <catch_amalgamated.hpp>

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace bitlody::testing {

using namespace bitlody::ui;

gfx::Resources& resources();                    // fonts and icons, loaded once for all tests

inline constexpr int kCtrl = juce::ModifierKeys::commandModifier, kShift = juce::ModifierKeys::shiftModifier, kAlt = juce::ModifierKeys::altModifier, kRight = juce::ModifierKeys::rightButtonModifier,
                     kMiddle = juce::ModifierKeys::middleButtonModifier;
inline constexpr Tick kBar = 4 * kTicksPerBeat;

AudioData hits(double seconds = 8.0, int channels = 1);          // the recording

struct Rig {
    explicit Rig(int width = 1100, int height = 420);
    ~Rig();

    // ---- Time. Frames are only made when somebody asks for one, as in the real window.
    bool frame(double seconds = 1.0 / 60.0);    // false: nobody wanted it
    void run(double seconds);                   // so many seconds of frames, asked for or not
    void settle();                              // frames until nobody asks any more, and the messages of other threads
    bool waitUntil(const std::function<bool()>& there);      // for what comes from other threads

    // ---- The song
    Document& doc() const { return session->document(); }
    const Project& song() const { return doc().project(); }
    EditorState& editor() const { return session->editor(); }
    std::size_t undoSteps() const { return doc().historyPosition(); }
    CommandOutput command(const std::string& name, Json params = Json::object());    // as the user; has to work
    void ai(const std::string& name, Json params);                                   // the same as an AI
    MediaId addMedia(const AudioData& audio, const std::string& name);
    ClipId open();                                                                   // the clip on a new track, and shows it
    void show(ClipId clip);
    const Clip& clip() const;                                                        // the one on show
    const AudioContent& audio() const { return clip().audio; }

    // ---- Looking
    audioclip::WaveView& wave() const;
    View* find(const std::string& id) const { return input.findById(id); }
    bool isShown(const std::string& id) const;
    RectF where(const std::string& id) const;
    float xOf(Tick tick) const;                                                      // in the window
    gfx::Point at(Tick tick) const;                                                  // in the middle of the wave
    std::vector<MenuItem> menu() const;                                              // of the menu that is open, or nothing
    static const MenuItem* item(const std::vector<MenuItem>& items, const std::string& text);      // also in submenus

    // ---- Doing. With kRight or kMiddle in the modifiers it is that button.
    void click(gfx::Point p, int mods = 0, int clicks = 1);
    void click(const std::string& id, int mods = 0, int clicks = 1);
    void press(gfx::Point p, int mods = 0);                                          // and holds
    void move(gfx::Point p, int mods = 0);                                           // with the button down
    void release(int mods = 0);
    void drag(gfx::Point from, gfx::Point to, int mods = 0);                         // all three, in steps
    void wheel(gfx::Point p, float dx, float dy, int mods = 0);                      // in notches of a mouse wheel
    bool key(const std::string& description);                                        // "ctrl+shift+left"
    void choose(const std::string& text);                                            // from the open menu, and closes it

    std::unique_ptr<Session> session;
    mutable UiContext ui;
    View root;
    OverlayLayer layer;
    FrameMaker frames;
    InputSimulator input;
    std::unique_ptr<View> panel;
    double now = 100.0;

private:
    gfx::DrawList list_;
    gfx::Point held_{};
};

}  // namespace bitlody::testing
