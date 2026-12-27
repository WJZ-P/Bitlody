// Plug-ins in a running song: arriving late, being edited in their own windows, undo.
#include "EngineRig.h"
#include "FakePlugins.h"
#include "engine/DeviceRack.h"

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace bitlody;
using namespace bitlody::testing;
using namespace bitlody::engine;
using Catch::Matchers::WithinAbs;

namespace {

Engine::Options with(FakePlugins& plugins) {
    Engine::Options o;
    o.createPlugin = plugins.factory();
    return o;
}

}  // namespace

TEST_CASE("A plug-in plays with the settings of the song as soon as it is there") {
    FakePlugins plugins;
    plugins.later = true;
    Project p = emptySong();
    const auto t = addTrack(p);
    const auto device = addPlugin(p, t, "synth", "0.8 0.1 Pad", {{"tone", 0.9}});
    EngineRig rig(p, with(plugins));
    std::vector<DeviceId> changed;
    const auto connection = rig.engine.deviceChanged.connect([&](DeviceId d) { changed.push_back(d); });
    CHECK(rig.engine.deviceStatus(device).state == DeviceState::loading);
    CHECK(rig.engine.deviceParams(device).empty());
    CHECK(rig.engine.plugin(device) == nullptr);
    CHECK(rig.run(1000).l.back() == 0.0f);
    plugins.deliver();
    // It sounds without a single note: instruments with a sequencer of their own do that.
    CHECK_THAT(rig.run(1000).l.back(), WithinAbs(0.8, 1.0e-6));
    CHECK(changed == std::vector<DeviceId>{device});
    CHECK(rig.engine.deviceStatus(device).state == DeviceState::ready);
    REQUIRE(rig.engine.plugin(device) == plugins.newest);
    CHECK(plugins.newest->restored == 1);
    CHECK(plugins.newest->preset == "Pad");
    CHECK_THAT(plugins.newest->paramValue(1), WithinAbs(0.9, 1.0e-6));      // on top of the state
    CHECK(plugins.newest->rate == 48000.0);
    CHECK(plugins.newest->frames == rig.engine.blockSize());
    CHECK(rig.engine.deviceParams(device).size() == 2);
    CHECK(rig.engine.paramValue(device, "tone") == 0.9);
    CHECK_THAT(rig.engine.paramValue(device, "level"), WithinAbs(0.8, 1.0e-6));
    CHECK(rig.engine.paramText(device, "level", 0.25) == "0:25");
    CHECK_FALSE(rig.document.canUndo());                                    // loading is not an edit

    // The override goes away: the value of the state comes back.
    rig.edit([&](Project& q) { q.editDevice(device)->params.clear(); });
    rig.run(500);
    CHECK_THAT(plugins.newest->paramValue(1), WithinAbs(0.1, 1.0e-6));
    rig.document.undo();
    rig.run(500);
    CHECK_THAT(plugins.newest->paramValue(1), WithinAbs(0.9, 1.0e-6));
    CHECK(plugins.newest->restored == 1);
}

TEST_CASE("Plug-ins that cannot be had are left out") {
    FakePlugins plugins;
    Project p = emptySong();
    const auto t = addPart(p, "hold", {note(0, 64)});
    const auto missing = addPlugin(p, t, "missing"), broken = addPlugin(p, t, "broken");
    EngineRig rig(p, with(plugins));
    rig.engine.play();
    CHECK(rig.run(1000).l.back() == 0.125f);
    CHECK(rig.engine.deviceStatus(missing).state == DeviceState::missing);
    CHECK(rig.engine.deviceStatus(missing).message.find("not installed") != std::string::npos);
    CHECK(rig.engine.deviceStatus(broken).state == DeviceState::failed);
}

TEST_CASE("A plug-in that was not installed is used when it is found later") {
    FakePlugins plugins;
    const auto specs = testDevices();
    DeviceRack::Setup setup;
    setup.specs = &specs;
    setup.createPlugin = plugins.factory();
    DeviceRack rack(setup);
    Project p = emptySong();
    const auto t = addTrack(p);
    const auto device = addPlugin(p, t, "missing", "0.7 0.1 Pad");
    rack.follow(std::make_shared<const Project>(p));
    CHECK(rack.poll() == std::vector<DeviceId>{device});
    CHECK(rack.slot(device) == nullptr);
    rack.retryMissing([](const PluginRef&) { return false; });
    CHECK(plugins.asked == 1);
    plugins.installed = true;
    rack.retryMissing([](const PluginRef&) { return true; });
    CHECK(plugins.asked == 2);
    CHECK(rack.status(device).state == DeviceState::ready);
    REQUIRE(rack.playable(device) != nullptr);
    CHECK(plugins.newest->preset == "Pad");
    rack.clear();
    CHECK(FakePlugin::alive == 0);
}

TEST_CASE("Knobs in the window of a plug-in are written into the song") {
    FakePlugins plugins;
    Project p = emptySong();
    const auto t = addTrack(p);
    const auto device = addPlugin(p, t, "synth", "0.8 0.1 Pad");
    AutomationLane lane;
    lane.id = p.makeId<LaneId>();
    lane.target = {device, "level"};
    lane.points = {{0, 0.2}};
    p.editTrack(t)->automation.emplace_back(lane);
    EngineRig rig(p, with(plugins));
    CHECK_THAT(rig.run(1000).l.back(), WithinAbs(0.2, 1.0e-6));
    plugins.newest->turn(1, 0.3);
    plugins.newest->turn(1, 0.35);
    plugins.newest->turn(1, 0.4);
    CHECK_THAT(rig.document.project().findDevice(device)->params.at("tone"), WithinAbs(0.4, 1.0e-6));
    CHECK(rig.document.history().size() == 1);          // one movement
    CHECK(rig.document.history()[0].label == "Tone");
    rig.document.undo();
    CHECK(rig.document.project().findDevice(device)->params.empty());
    rig.run(500);
    CHECK_THAT(plugins.newest->paramValue(1), WithinAbs(0.1, 1.0e-6));

    // Turning an automated knob takes it over.
    plugins.newest->turn(0, 0.6);
    CHECK_FALSE(rig.document.project().findTrack(t)->automation[0]->enabled);
    CHECK_THAT(rig.run(1000).l.back(), WithinAbs(0.6, 1.0e-6));
    rig.document.undo();
    CHECK_THAT(rig.run(1000).l.back(), WithinAbs(0.2, 1.0e-6));
    CHECK(plugins.newest->restored == 1);               // none of this needed the whole state
}

TEST_CASE("A preset chosen in the window of a plug-in is one undo step") {
    FakePlugins plugins;
    Project p = emptySong();
    const auto t = addTrack(p);
    const auto device = addPlugin(p, t, "synth", {}, {{"tone", 0.9}});
    EngineRig rig(p, with(plugins));
    rig.run(500);
    CHECK(plugins.newest->restored == 0);               // it starts with its own settings
    CHECK_THAT(rig.run(500).l.back(), WithinAbs(0.5, 1.0e-6));
    // Right after loading a plug-in reports changes by itself. A person needs longer.
    plugins.newest->choosePreset("Self", 0.5, 0.9);
    CHECK_FALSE(waitFor([&] { return rig.document.canUndo(); }, 0.8));
    CHECK_FALSE(waitFor([&] { return false; }, 1.3));
    plugins.newest->choosePreset("Lead", 0.3, 0.6);
    REQUIRE(waitFor([&] { return rig.document.canUndo(); }));
    const Device& model = *rig.document.project().findDevice(device);
    CHECK(model.pluginState->find("Lead") != std::string::npos);
    CHECK(model.params.empty());                        // the state holds everything now
    CHECK(rig.document.history().back().label == "Change synth");
    CHECK_THAT(rig.run(500).l.back(), WithinAbs(0.3, 1.0e-6));
    CHECK(plugins.newest->restored == 0);

    rig.document.undo();
    CHECK_THAT(rig.run(500).l.back(), WithinAbs(0.5, 1.0e-6));
    CHECK_THAT(plugins.newest->paramValue(1), WithinAbs(0.9, 1.0e-6));
    CHECK(plugins.newest->restored == 1);
    rig.document.redo();
    CHECK_THAT(rig.run(500).l.back(), WithinAbs(0.3, 1.0e-6));
    CHECK(plugins.newest->preset == "Lead");
}

TEST_CASE("The state of plug-ins is captured before saving") {
    FakePlugins plugins;
    Project p = emptySong();
    const auto t = addTrack(p);
    const auto device = addPlugin(p, t, "synth");
    EngineRig rig(p, with(plugins));
    rig.run(500);
    plugins.newest->preset = "Tweaked";                 // without telling anybody
    rig.engine.capturePluginStates();
    CHECK(rig.document.project().findDevice(device)->pluginState->find("Tweaked") != std::string::npos);
    CHECK_FALSE(rig.document.canUndo());
    CHECK_FALSE(rig.document.isModified());
    CHECK(plugins.newest->restored == 0);
    const auto revision = rig.document.revision();
    rig.engine.capturePluginStates();                   // nothing is new
    CHECK(rig.document.revision() == revision);
}

TEST_CASE("Undo brings a removed plug-in back as it was") {
    FakePlugins plugins;
    Project p = emptySong();
    const auto t = addTrack(p);
    const auto device = addPlugin(p, t, "synth", "0.8 0.1 Pad");
    EngineRig rig(p, with(plugins));
    rig.run(500);
    rig.edit([&](Project& q) { q.editTrack(t)->devices.clear(); });
    CHECK(rig.run(3000).l.back() == 0.0f);
    CHECK(FakePlugin::alive == 1);
    rig.document.undo();
    CHECK_THAT(rig.run(3000).l.back(), WithinAbs(0.8, 1.0e-6));
    CHECK(plugins.created == 1);
    CHECK(plugins.newest->restored == 1);
    CHECK(rig.engine.deviceStatus(device).state == DeviceState::ready);
    // A device that is exchanged for another plug-in under the same id is a new one.
    rig.edit([&](Project& q) { q.editDevice(device)->plugin.identifier = "effect"; });
    rig.run(500);
    CHECK(plugins.created == 2);
    rig.document.load(emptySong());
    rig.run(500);
    CHECK(FakePlugin::alive == 0);
}

TEST_CASE("A plug-in that changes its latency is waited for") {
    FakePlugins plugins;
    Project p = emptySong();
    const auto a = addPart(p, "impulse", {note(1, 0.5), note(3, 0.5)}), b = addPart(p, "impulse", {note(1, 0.5), note(3, 0.5)});
    addPlugin(p, a, "effect", "1.0 0.0 X");
    EngineRig rig(p, with(plugins));
    rig.run(1);
    CHECK(rig.engine.latencyMs() == 0.0);
    rig.engine.play();
    CHECK(hits(rig.run(48000).l) == std::vector<int>{24000});
    plugins.newest->changeLatency(480);
    CHECK(hits(rig.run(48000).l) == std::vector<int>{24000, 24480});        // the fake does not really delay
    CHECK(rig.engine.latencyMs() == 10.0);
    CHECK(b);
}

TEST_CASE("Plug-ins get whole blocks and know the bar and the loop") {
    FakePlugins plugins;
    Project p = emptySong();
    p.meters = {{0, 3, 4}};
    p.loop = {true, beatsToTicks(3), beatsToTicks(9)};
    const auto t = addTrack(p);
    const auto device = addPlugin(p, t, "synth");
    EngineRig rig(p, with(plugins));
    rig.engine.playFrom(beatsToTicks(4));
    rig.run(5000);
    CHECK(plugins.newest->longest == rig.engine.blockSize());
    CHECK(plugins.newest->timeline.meterNum == 3);
    CHECK(plugins.newest->timeline.barStart == 3.0);
    CHECK(plugins.newest->timeline.looping);
    CHECK(plugins.newest->timeline.loopEnd == 9.0);
    CHECK_FALSE(plugins.newest->offline);
    // Automated ones are called in shorter steps.
    plugins.newest->longest = 0;
    rig.edit([&](Project& q) {
        AutomationLane lane;
        lane.id = q.makeId<LaneId>();
        lane.target = {device, "level"};
        lane.points = {{0, 0.0}, {beatsToTicks(16), 1.0}};
        q.editTrack(t)->automation.emplace_back(lane);
    });
    const auto out = rig.run(5000);
    CHECK(plugins.newest->longest == kGrid);
    CHECK_THAT(out.l.back(), WithinAbs(rig.beat() / 16.0, 1.0e-3));
}

TEST_CASE("safe open never calls the plug-in factory even after the catalogue changes") {
    FakePlugins plugins;
    Project p = emptySong();
    const auto track = addTrack(p);
    const auto device = addPlugin(p, track, "synth", "0.8 0.1 Pad");
    p.bypassPlugins = true;
    EngineRig rig(p, with(plugins));
    rig.engine.plugins().catalogChanged();
    rig.run(1000);
    CHECK(plugins.created == 0);
    CHECK(rig.engine.plugin(device) == nullptr);
    CHECK(rig.engine.deviceStatus(device).state == DeviceState::failed);
}
