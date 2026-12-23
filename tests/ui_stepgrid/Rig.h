#pragma once
// A window with nothing but the step grid in it: a complete session, the overlay services, made-up mouse and keyboard,
// and a clock that runs only when a test says so.
//
// A row of steps is written as "x---x---": x for a lit step, - for a dark one.
#include "api/Session.h"
#include "gfx/Image.h"
#include "ui/Frame.h"
#include "ui/Input.h"
#include "ui/Panels.h"
#include "ui/overlay/OverlayLayer.h"
#include "ui/stepgrid/StepCells.h"
#include "ui/stepgrid/StepPattern.h"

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
inline constexpr Tick kStep = kTicks16th, kBar = 4 * kTicksPerBeat;
inline constexpr int kKick = 36, kSnare = 38;

// Rows of the standard drum kit.
inline constexpr int kKickRow = 0, kSnareRow = 1;

struct Rig {
    explicit Rig(int width = 1100, int height = 420);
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
    std::size_t undoSteps() const { return doc().historyPosition(); }
    CommandOutput command(const std::string& name, Json params = Json::object());    // as the user; has to work
    void ai(const std::string& name, Json params);                                   // the same as an AI
    TrackId addTrack(const std::string& name, const std::string& sound);
    ClipId addClip(TrackId track, int bar, int bars, const std::string& name = "Pattern");         // bar: from 0
    ClipId openDrums(int bars = 1);                                                  // an empty pattern on a new drum track
    void show(ClipId clip);
    const Clip& clip() const;                                                        // the one on show
    Clip& change(Project& p) const { return *p.editClip(editor().clip); }
    void note(int pitch, Tick start, Tick length = kStep, int velocity = 100);       // written into the clip on show
    std::string row(int pitch, Tick step = kStep) const;                             // "x---x---"
    std::vector<Note> notes(int pitch) const;
    int selected() const { return static_cast<int>(editor().notes.size()); }

    // ---- Looking
    stepgrid::StepCells& cells() const;
    View* find(const std::string& id) const { return input.findById(id); }
    RectF where(const std::string& id) const;
    gfx::Point at(int row, int column) const;                                        // the middle of a cell, in the window
    std::vector<MenuItem> menu() const;                                              // of the menu that is open, or nothing
    static const MenuItem* item(const std::vector<MenuItem>& items, const std::string& text);      // also in submenus

    // ---- Doing. With kRight or kMiddle in the modifiers it is that button.
    void click(gfx::Point p, int mods = 0, int clicks = 1);
    void click(const std::string& id, int mods = 0, int clicks = 1);
    void press(gfx::Point p, int mods = 0);                                          // and holds
    void move(gfx::Point p, int mods = 0);                                           // with the button down
    void release(int mods = 0);
    void drag(gfx::Point from, gfx::Point to, int mods = 0);                         // all three, in steps
    void hover(gfx::Point p, int mods = 0);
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
