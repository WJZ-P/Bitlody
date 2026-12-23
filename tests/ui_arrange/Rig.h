#pragma once
// A window with nothing but the arrangement in it, a small song, and helpers to find places on the screen.
#include "api/Session.h"
#include "core/Edit.h"
#include "ui/Input.h"
#include "ui/Overlay.h"
#include "ui/Panels.h"
#include "ui/View.h"
#include "ui/overlay/OverlayLayer.h"
#include "ui/overlay/Shortcuts.h"

#include <juce_events/juce_events.h>

#include <catch_amalgamated.hpp>

#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace arrange_test {

using namespace bitlody;
using namespace bitlody::ui;
using Catch::Approx;

inline gfx::Resources& resources() {
    static gfx::Resources r;
    return r;
}

inline const juce::ModifierKeys kNone{}, kShift{juce::ModifierKeys::shiftModifier}, kMod{juce::ModifierKeys::commandModifier}, kAlt{juce::ModifierKeys::altModifier};
inline juce::ModifierKeys both(juce::ModifierKeys a, juce::ModifierKeys b) { return juce::ModifierKeys(a.getRawFlags() | b.getRawFlags()); }

constexpr Tick kBar = kTicksPerBeat * 4;

struct Rig {
    juce::ScopedJuceInitialiser_GUI init;
    std::unique_ptr<Session> session = createSession([] { SessionOptions o; o.openAudioDevice = false; o.startServer = false; return o; }());
    UiContext ui{*session, resources()};
    View root{ui};
    OverlayLayer overlay{ui, root};
    InputSimulator input{ui, root};
    std::unique_ptr<View> panel;
    TrackId lead, bass, voice;          // two for notes, one for sound
    MediaId media;

    explicit Rig(int width = 1160, int height = 466) {
        ui.chinese = false;
        Project p = session->document().project();       // the empty song of the session, with its master
        const auto track = [&](TrackType type, const char* name) {
            edit::NewTrack t;
            t.type = type;
            t.name = name;
            return *edit::addTrack(p, t);
        };
        lead = track(TrackType::instrument, "Lead");
        bass = track(TrackType::instrument, "Bass");
        voice = track(TrackType::audio, "Voice");
        Media m;
        m.id = p.makeId<MediaId>();
        m.name = "voice.wav";
        m.frames = 48000 * 60;
        m.sampleRate = 48000.0;
        media = m.id;
        p.media.push_back(m);
        session->document().load(std::move(p));

        root.setBounds(0, 0, width, height);
        root.setVisible(true);
        panel = createArrangement(ui);
        root.addAndMakeVisible(*panel);
        panel->setBounds(root.getLocalBounds());
        overlay.attach();
        overlay.resize();
        editor().snap = true;
        editor().grid = kTicksPerBeat;          // quarter notes, whatever the zoom
        frames(30);
    }

    // ---- The song
    Document& doc() { return session->document(); }
    const Project& song() { return session->document().project(); }
    EditorState& editor() { return session->editor(); }
    const Track& track(TrackId id) { return *song().findTrack(id); }
    const Clip& clip(ClipId id) {
        const Clip* c = song().findClip(id);
        REQUIRE(c != nullptr);
        return *c;
    }
    bool has(ClipId id) { return song().findClip(id) != nullptr; }
    std::size_t steps() { return doc().historyPosition(); }

    ClipId notes(TrackId on, Tick start, Tick length) {
        ClipId made;
        REQUIRE(doc().edit({"Clip"}, [&](Project& p) -> Result<void> {
            const auto id = edit::addMidiClip(p, on, start, length, "Notes");
            if (!id) return id.error();
            made = *id;
            return edit::editNotes(p, *id, [&](MidiContent& c) -> Result<void> {
                for (Tick at = 0; at < length; at += kTicksPerBeat) {
                    Note n;
                    n.start = at;
                    n.length = kTicksPerBeat / 2;
                    n.pitch = 60 + static_cast<int>(at / kTicksPerBeat) % 12;
                    c.notes.push_back(n);
                }
                return {};
            });
        }));
        frames(20);
        return made;
    }
    ClipId sound(Tick start, Tick length) {
        ClipId made;
        REQUIRE(doc().edit({"Clip"}, [&](Project& p) -> Result<void> {
            edit::NewAudioClip a;
            a.media = media;
            a.start = start;
            a.length = length;
            const auto id = edit::addAudioClip(p, voice, a);
            if (!id) return id.error();
            made = *id;
            return {};
        }));
        frames(20);
        return made;
    }
    LaneId volumeLane(TrackId on, std::vector<AutomationPoint> points) {
        LaneId made;
        REQUIRE(doc().edit({"Lane"}, [&](Project& p) -> Result<void> {
            const auto id = edit::ensureLane(p, on, ParamRef{{}, "volume"});
            if (!id) return id.error();
            made = *id;
            p.editLane(*id)->points = points;
            p.editLane(*id)->visible = true;
            return {};
        }));
        frames(40);
        return made;
    }

    // ---- Places
    View& view(const std::string& id) {
        View* v = input.findById(id);
        REQUIRE(v != nullptr);
        return *v;
    }
    RectF placeOf(const std::string& id) { return view(id).areaIn(root); }
    float x(Tick at) {
        const RectF t = placeOf("arrange.timeline");
        const double beat = static_cast<double>(at) / static_cast<double>(kTicksPerBeat);
        return t.x + static_cast<float>((beat - editor().arrangeStartBeat) / (editor().arrangeEndBeat - editor().arrangeStartBeat)) * t.w;
    }
    float y(TrackId id, float way = 0.5f) {
        const RectF r = placeOf("arrange." + id.str());
        return r.y + r.h * way;
    }
    float y(LaneId id, float way = 0.5f) {
        const RectF r = placeOf("arrange." + id.str());
        return r.y + r.h * way;
    }
    float name(TrackId id) { return placeOf("arrange." + id.str()).y + 13.0f; }        // the first line of a header; below it are controls
    // Where a value is in a lane, 0 below .. 1 above
    float height(LaneId id, double normal) {
        const RectF r = placeOf("arrange." + id.str());
        return r.y + 7.0f + (1.0f - static_cast<float>(normal)) * (r.h - 14.0f);
    }

    // ---- The user
    void frames(int count = 1) {
        for (int i = 0; i < count; ++i) {
            ui.now += 1.0 / 60.0;
            tickTree(root, 1.0 / 60.0);
        }
    }
    void drag(float x0, float y0, float x1, float y1, juce::ModifierKeys mods = {}, int pieces = 8) {
        input.move(x0, y0, mods);
        input.press(x0, y0, mods);
        for (int i = 1; i <= pieces; ++i) {
            const float way = static_cast<float>(i) / static_cast<float>(pieces);
            input.drag(x0 + (x1 - x0) * way, y0 + (y1 - y0) * way, mods);
            frames();
        }
        input.release(x1, y1, mods);
        frames(20);
    }
    void click(float px, float py, juce::ModifierKeys mods = {}) {
        input.move(px, py, mods);
        input.click(px, py, mods);
        frames(20);
    }
    void doubleClick(float px, float py) {
        input.move(px, py);
        input.click(px, py);
        input.click(px, py, {}, 2);
        frames(20);
    }
    bool shortcut(const char* id) {
        if (ui.focused == nullptr) panel->takeFocus();
        const bool done = runShortcut(ui, id);
        frames(20);
        return done;
    }
};

}  // namespace arrange_test
