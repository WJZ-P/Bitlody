#pragma once
// A window with nothing but the device chain, and a complete session behind it.
#include "api/Session.h"
#include "core/Edit.h"
#include "devices/Device.h"
#include "engine/Engine.h"
#include "ui/Frame.h"
#include "ui/Input.h"
#include "ui/SongWatch.h"
#include "ui/devices/DeviceActions.h"
#include "ui/devices/DeviceChain.h"
#include "ui/overlay/Menu.h"
#include "ui/overlay/OverlayLayer.h"

#include <juce_events/juce_events.h>

#include <catch_amalgamated.hpp>

#include <cstddef>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::testing {

using namespace bitlody::ui;

inline gfx::Resources& resources() {
    static gfx::Resources r;
    return r;
}

// The song has an instrument track with the instrument that every new one gets, and an audio track without devices.
struct Rig {
    juce::ScopedJuceInitialiser_GUI init;
    std::unique_ptr<Session> session = createSession([] { SessionOptions o; o.openAudioDevice = false; o.startServer = false; return o; }());
    UiContext ui{*session, resources()};
    View root{ui};
    OverlayLayer overlay{ui, root};
    InputSimulator input{ui, root};
    FrameMaker maker{ui, root};
    gfx::DrawList list;
    std::unique_ptr<DeviceChain> chain;
    TrackId synth = add("Synth", "instrument"), audio = add("Voice", "audio");

    explicit Rig(int width = 1600, int height = 364) {
        ui.chinese = false;
        root.setBounds(0, 0, width, height);
        root.setVisible(true);
        chain = std::make_unique<DeviceChain>(ui);
        root.addAndMakeVisible(*chain);
        chain->setBounds(root.getLocalBounds());
        overlay.attach();
        overlay.resize();
        select(audio);
        frames();
    }
    TrackId add(const std::string& name, const std::string& type) {
        const auto r = session->run("track_add", {{"name", name}, {"type", type}});
        REQUIRE(r);
        return *TrackId::parse(r->data.at("track").get<std::string>());
    }
    DeviceId device(TrackId track, const std::string& type) {
        const auto r = session->run("device_add", {{"track", track.str()}, {"device", type}});
        REQUIRE(r);
        const auto& devices = this->track(track).devices;
        DeviceId newest;
        for (const auto& d : devices)
            if (d->type == type && d->id.value > newest.value) newest = d->id;
        REQUIRE(newest);
        return newest;
    }
    void removeAll(TrackId track) {
        for (const DeviceId id : order(track)) REQUIRE(session->run("device_remove", {{"device", id.str()}}));
    }
    void select(TrackId track) {
        ui.editor().track = track;
        ui.editor().device = {};
        ui.editor().notify();
    }
    const Track& track(TrackId id) { return *session->document().project().findTrack(id); }
    const Device& model(DeviceId id) {
        const Device* d = session->document().project().findDevice(id);
        REQUIRE(d != nullptr);
        return *d;
    }
    std::vector<DeviceId> order(TrackId id) {
        std::vector<DeviceId> out;
        for (const auto& d : track(id).devices) out.push_back(d->id);
        return out;
    }
    Document& doc() { return session->document(); }
    std::size_t steps() { return doc().historyPosition(); }
    void frames(int count = 40) {
        for (int i = 0; i < count; ++i) {
            ui.now += 1.0 / 60.0;
            tickTree(root, 1.0 / 60.0);
        }
    }
    // A whole frame with drawing. Returns whether one was wanted.
    bool draw(bool force = false) { return maker.make(ui.now + 1.0 / 60.0, root.getWidth(), root.getHeight(), 1.0f, list, force); }
    bool waitUntil(const std::function<bool()>& there) {
        for (int i = 0; i < 500 && !there(); ++i) {
            juce::MessageManager::getInstance()->runDispatchLoopUntil(10);
            frames(1);
        }
        return there();
    }
    View* find(const std::string& id) { return input.findById(id); }
    juce::Point<float> centre(const std::string& id) {
        View* v = find(id);
        INFO(id);
        REQUIRE(v != nullptr);
        const RectF r = v->areaIn(root);
        return {r.cx(), r.cy()};
    }
    void click(const std::string& id, juce::ModifierKeys mods = {}, int clicks = 1) {
        const auto p = centre(id);
        input.click(p.x, p.y, mods, clicks);
        frames(3);
    }
    // In the title of a card, on its icon, where nothing else is.
    juce::Point<float> title(DeviceId id) {
        View* v = find("device." + id.str());
        REQUIRE(v != nullptr);
        const RectF r = v->areaIn(root);
        return {r.x + 34.0f, r.y + 15.0f};
    }
    void key(const std::string& text) {
        REQUIRE(input.run({{"type", "key"}, {"key", text}}));
        frames(3);
    }
    void rightClick(juce::Point<float> at) {
        input.click(at.x, at.y, juce::ModifierKeys(juce::ModifierKeys::rightButtonModifier));
        frames(12);
    }
    // The menu that is open, or nothing.
    std::vector<MenuItem> menu() {
        const auto* panel = dynamic_cast<const MenuPanel*>(find("menu"));
        return panel != nullptr ? panel->items() : std::vector<MenuItem>();
    }
    static const MenuItem* item(const std::vector<MenuItem>& items, const std::string& text) {      // also in submenus
        for (const auto& i : items) {
            if (i.text.find(text) != std::string::npos) return &i;
            if (const auto* inside = item(i.submenu, text)) return inside;
        }
        return nullptr;
    }
    // Runs a command on the branch of a proposal, as an AI does.
    void propose(const std::string& proposal, const std::string& name, Json params) {
        bool done = false;
        session->runAs(Actor::ai("Claude"), proposal, name, std::move(params), [&](CommandResult result) {
            INFO(name << ": " << (result.ok() ? std::string() : result.error().message));
            CHECK(result.ok());
            done = true;
        });
        REQUIRE(waitUntil([&] { return done; }));
    }
};

inline void collect(const View& view, std::set<std::string>& ids) {
    if (!view.id.empty()) ids.insert(view.id);
    for (auto* child : view.getChildren())
        if (const auto* v = dynamic_cast<const View*>(child)) collect(*v, ids);
}

inline const juce::ModifierKeys kAlt(juce::ModifierKeys::altModifier), kShift(juce::ModifierKeys::shiftModifier), kCommand(juce::ModifierKeys::commandModifier), kRight(juce::ModifierKeys::rightButtonModifier);

}  // namespace bitlody::testing
