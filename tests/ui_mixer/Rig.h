#pragma once
// A window with nothing but the mixer in it: a complete session, the overlay services, made-up mouse and keyboard, a
// clock that runs only when a test says so, and levels that a test can choose while the engine stays silent.
#include "api/Session.h"
#include "gfx/Image.h"
#include "ui/Frame.h"
#include "ui/Input.h"
#include "ui/controls/Value.h"
#include "ui/mixer/MixerPanel.h"
#include "ui/overlay/OverlayLayer.h"
#include "ui/overlay/OverlayView.h"

#include <catch_amalgamated.hpp>

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace bitlody::testing {

using namespace bitlody::ui;
using mixer::MixerPanel;
using mixer::Strip;
using mixer::StripLayout;
using mixer::StripWidth;

gfx::Resources& resources();                    // fonts and icons, loaded once for all tests

inline constexpr int kCtrl = juce::ModifierKeys::commandModifier, kShift = juce::ModifierKeys::shiftModifier, kAlt = juce::ModifierKeys::altModifier, kRight = juce::ModifierKeys::rightButtonModifier;

struct Rig {
    explicit Rig(int width = 1160, int height = 364);
    ~Rig();

    // ---- Time. Frames are only made when somebody asks for one, as in the real window.
    bool frame(double seconds = 1.0 / 60.0);    // false: nobody wanted it
    void run(double seconds);                   // so many seconds of frames, asked for or not
    int settle();                               // until nobody asks any more; returns the number of frames
    bool waitUntil(const std::function<bool()>& there);      // for what comes from other threads

    // ---- The song
    Document& doc() const { return session->document(); }
    const Project& song() const { return doc().project(); }
    const Track& track(TrackId id) const;
    std::size_t steps() const { return doc().historyPosition(); }            // of undo
    CommandOutput command(const std::string& name, Json params = Json::object());    // as the user; has to work
    void ai(const std::string& name, Json params);                           // the same as an AI, directly on the song
    TrackId add(const std::string& name, const std::string& type = "instrument");
    DeviceId addDevice(TrackId track, const std::string& type);
    TrackId group(const std::vector<TrackId>& tracks, const std::string& name);
    void pick(const std::vector<TrackId>& tracks);                           // selects them; the last one was clicked last
    std::vector<std::string> order() const;                                  // the names of all tracks, "Drums/Kick" for members of groups

    // ---- Looking
    View* find(const std::string& id) const { return input.findById(id); }
    template <class T = View>
    T& view(const std::string& id) const {
        INFO("view " << id);
        auto* const v = dynamic_cast<T*>(find(id));
        REQUIRE(v != nullptr);
        return *v;
    }
    RectF where(const std::string& id) const { return view(id).areaIn(root); }
    Strip& strip(TrackId id) const;
    gfx::Point handle(TrackId id) const;                                     // the middle of its fader handle, in the window
    OverlayView& overlay() const { return dynamic_cast<OverlayView&>(*ui.overlay); }
    std::vector<MenuItem> menu() const;                                      // of the menu that is open, or nothing
    int bubbles() const;                                                     // values and tooltips that are showing
    static const MenuItem* item(const std::vector<MenuItem>& items, const std::string& text);      // also in submenus

    // ---- Doing
    void click(const std::string& id, int mods = 0, int clicks = 1);
    void press(const std::string& id, int mods = 0);                         // and holds
    void pressAt(gfx::Point at, int mods = 0, int clicks = 1);
    void move(float dx, float dy, int mods = 0);                             // to this distance from the press, with a frame behind it
    void release(int mods = 0);                                              // where it is
    void drag(const std::string& id, float dx, float dy, int mods = 0);      // all three, in steps
    void wheel(const std::string& id, float dy, int mods = 0);
    bool key(const std::string& description);                                // "ctrl+shift+z", "left"
    void choose(const std::string& text);                                    // from the open menu, and closes it

    std::unique_ptr<Session> session;
    mutable UiContext ui;
    View root;
    OverlayLayer layer;
    FrameMaker frames;
    InputSimulator input;
    std::map<TrackId, MeterReading> levels;                                  // what the meters show
    std::unique_ptr<MixerPanel> panel;
    double now = 100.0;
    std::vector<std::string> toasts;                                         // errors of commands

private:
    gfx::DrawList list_;
    float downX_ = 0.0f, downY_ = 0.0f, atX_ = 0.0f, atY_ = 0.0f;
};

MeterReading levelOf(double peakDb, double averageDb = kSilenceDb);

}  // namespace bitlody::testing
