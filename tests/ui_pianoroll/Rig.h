#pragma once
// A window with nothing but the piano roll in it: a complete session, the overlay services, made-up mouse and
// keyboard, and a clock that runs only when a test says so.
//
// Notes are written as "pitch@start+length", in ticks from the start of the clip: "60@0+240 64@240+240".
#include "api/Session.h"
#include "gfx/Image.h"
#include "ui/Frame.h"
#include "ui/Input.h"
#include "ui/overlay/OverlayLayer.h"
#include "ui/overlay/OverlayView.h"
#include "ui/pianoroll/Lanes.h"
#include "ui/pianoroll/NoteArea.h"
#include "ui/pianoroll/PianoRoll.h"

#include <algorithm>
#include <catch_amalgamated.hpp>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::testing {

using namespace bitlody::ui;
using roll::PianoRoll;

gfx::Resources& resources();                    // fonts and icons, loaded once for all tests

inline constexpr int kCtrl = juce::ModifierKeys::commandModifier, kShift = juce::ModifierKeys::shiftModifier, kAlt = juce::ModifierKeys::altModifier, kRight = juce::ModifierKeys::rightButtonModifier,
                     kMiddle = juce::ModifierKeys::middleButtonModifier;
inline constexpr Tick kStep = kTicks16th, kBar = 4 * kTicksPerBeat;

struct Written { Tick start = 0, length = kStep; int pitch = 60, velocity = 100; };

struct Rig {
    explicit Rig(int width = 900, int height = 460);
    ~Rig();

    // ---- Time. Frames are only made when somebody asks for one, as in the real window.
    bool frame(double seconds = 1.0 / 60.0);    // false: nobody wanted it
    void run(double seconds);                   // so many seconds of frames, asked for or not
    int settle();                               // until nobody asks any more; returns the number of frames
    void play(double seconds);                  // the same as run() with the engine at work
    bool waitUntil(const std::function<bool()>& there);      // for what comes from other threads

    // ---- The song
    Document& doc() const { return session->document(); }
    const Project& song() const { return doc().project(); }
    EditorState& editor() const { return session->editor(); }
    std::size_t steps() const { return doc().historyPosition(); }            // of undo
    CommandOutput command(const std::string& name, Json params = Json::object());    // as the user; has to work
    void ai(const std::string& name, Json params);                           // the same as an AI
    TrackId addTrack(const std::string& name = "Lead", const std::string& type = "instrument");
    ClipId addClip(TrackId track, int bar, int bars, std::initializer_list<Written> notes);        // bar: from 0
    ClipId open(std::initializer_list<Written> notes, int bars = 4, int bar = 0);                  // on a new track, and shows it
    void show(ClipId clip);
    const Clip& clip() const;                                                // the one on show
    std::vector<Note> notes() const { return clip().midi->notes; }
    std::string text(bool velocity = false) const;                           // all notes, by start and pitch
    std::string selected() const;                                            // the selected ones
    void select(std::initializer_list<std::size_t> indices);                 // of the notes by start and pitch

    // ---- Looking
    roll::Roll& roll() const { return panel->roll(); }
    View* find(const std::string& id) const { return input.findById(id); }
    RectF where(const std::string& id) const;
    gfx::Point at(double tick, int pitch) const;                             // in the clip; the middle of the row, in the window
    std::vector<MenuItem> menu() const;                                      // of the menu that is open, or nothing
    static const MenuItem* item(const std::vector<MenuItem>& items, const std::string& text);      // also in submenus
    OverlayView& overlay() const { return dynamic_cast<OverlayView&>(*ui.overlay); }

    // ---- Doing. With kRight or kMiddle in the modifiers it is that button.
    void click(gfx::Point p, int mods = 0, int clicks = 1);
    void click(const std::string& id, int mods = 0, int clicks = 1);
    void press(gfx::Point p, int mods = 0, int clicks = 1);                  // and holds
    void move(gfx::Point p, int mods = 0);                                   // with the button down
    void release(int mods = 0);
    void drag(gfx::Point from, gfx::Point to, int mods = 0);                 // all three, in steps
    void hover(gfx::Point p, int mods = 0);
    void wheel(gfx::Point p, float dx, float dy, int mods = 0);              // in notches of a mouse wheel
    bool key(const std::string& description);                                // "ctrl+shift+z", "left"
    void choose(const std::string& text);                                    // from the open menu, and closes it

    std::unique_ptr<Session> session;
    mutable UiContext ui;
    View root;
    OverlayLayer layer;
    FrameMaker frames;
    InputSimulator input;
    std::unique_ptr<PianoRoll> panel;
    double now = 100.0;
    std::vector<std::string> toasts;                                         // errors of commands

private:
    gfx::DrawList list_;
    gfx::Point held_{};
};

std::string text(const std::vector<Note>& notes, bool velocity = false);

}  // namespace bitlody::testing
