#pragma once
// The top bar in a small window with a complete session behind it: real commands, a real engine without a sound
// card, menus and dialogs, made-up input, and a clock that only runs when a test says so.
#include "api/Session.h"
#include "gfx/Image.h"
#include "ui/Frame.h"
#include "ui/Input.h"
#include "ui/overlay/OverlayLayer.h"
#include "ui/topbar/TopBar.h"

#include <catch_amalgamated.hpp>

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace bitlody::testing {

using namespace bitlody::ui;
using namespace bitlody::ui::topbar;

gfx::Resources& resources();                    // fonts and icons, loaded once for all tests

struct Rig {
    explicit Rig(int width = 1720, int height = 700);
    ~Rig();

    // ---- The song
    Document& doc() { return session->document(); }
    const Project& song() { return session->document().project(); }
    Engine& engine() { return session->engine(); }
    TrackId addTrack(const std::string& name, bool notes = true);          // with one clip of four bars at the start: a scale in quarters
    std::size_t steps() { return doc().historyPosition(); }

    // ---- Time
    bool frame(double seconds = 1.0 / 60.0, bool force = false);            // false: nobody wanted one
    void frames(int count);                                                 // asked for or not
    int settle();                                                           // until nobody asks any more
    void play(double seconds);                                              // the engine and the interface run together
    bool waitUntil(const std::function<bool()>& there, int milliseconds = 20000);   // for other threads
    double frameMs() const noexcept { return maker->lastMs(); }

    // ---- Input
    View* find(const std::string& id) const { return input->findById(id); }
    RectF where(const std::string& id) const;                               // fails the test when it is not there or not visible
    bool shows(const std::string& id) const;
    void hover(const std::string& id) { const RectF r = where(id); input->move(r.cx(), r.cy()); }
    void click(const std::string& id, juce::ModifierKeys mods = {}, int clicks = 1) { const RectF r = where(id); input->click(r.cx(), r.cy(), mods, clicks); }
    void rightClick(const std::string& id) { click(id, juce::ModifierKeys::rightButtonModifier); }
    void drag(const std::string& id, float fromX, float up, juce::ModifierKeys mods = {}, bool release = true);    // from a place inside the view
    bool key(const std::string& description);                               // "ctrl+shift+z"
    void type(const std::string& text) { input->type(text); }
    std::string hint();                                                     // what the hint line would say now

    // ---- Menus. "Language>English": opens nothing, looks into the items.
    static const MenuItem* item(const std::vector<MenuItem>& items, const std::string& path);

    juce::ScopedJuceInitialiser_GUI init;
    std::unique_ptr<Session> session;
    UiContext ui;
    View root;
    std::unique_ptr<TopBar> bar;
    std::unique_ptr<OverlayLayer> layer;
    std::unique_ptr<FrameMaker> maker;
    std::unique_ptr<InputSimulator> input;
    double now = 100.0;
    std::vector<std::string> errors;                                        // of commands

private:
    gfx::DrawList list_;
};

}  // namespace bitlody::testing
