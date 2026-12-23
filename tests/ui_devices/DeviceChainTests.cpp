// The device chain as a person uses it: with mouse and keyboard on the finished panel, and a complete session behind it.
#include "Rig.h"

#include "ui/song/DragItems.h"

#include <algorithm>
#include <cstddef>
#include <map>
#include <string>
#include <vector>

using namespace bitlody;
using namespace bitlody::testing;
using Catch::Approx;

TEST_CASE("the cards follow the song") {
    Rig r;
    const DeviceId eq = r.device(r.audio, "eq"), delay = r.device(r.audio, "delay");
    r.frames();
    REQUIRE(r.find("device." + eq.str()) != nullptr);
    CHECK(r.find("device." + eq.str())->getX() < r.find("device." + delay.str())->getX());
    REQUIRE(r.session->run("device_move", {{"device", delay.str()}, {"by", -1}}));
    r.frames();
    CHECK(r.find("device." + eq.str())->getX() > r.find("device." + delay.str())->getX());
    REQUIRE(r.session->run("device_remove", {{"device", eq.str()}}));
    r.frames();
    CHECK(r.find("device." + eq.str()) == nullptr);
    REQUIRE(r.doc().undo());
    r.frames();
    CHECK(r.find("device." + eq.str()) != nullptr);

    // Another track, an empty song, no track at all.
    r.select(r.synth);
    r.frames(3);
    CHECK(r.find("device." + eq.str()) == nullptr);
    CHECK(r.find("devices.add_instrument") == nullptr);        // it has one
    r.removeAll(r.synth);
    r.frames(3);
    CHECK(r.find("devices.add_instrument") != nullptr);
    REQUIRE(r.session->run("track_remove", {{"track", r.synth.str()}}));
    r.frames(3);
    r.session->newSong();
    r.frames(3);
    CHECK(r.find("device." + eq.str()) == nullptr);
}

// ------------------------------------------------------------------------------------- whole devices
TEST_CASE("the light bypasses, Alt leaves only this one on") {
    Rig r;
    const DeviceId eq = r.device(r.audio, "eq"), delay = r.device(r.audio, "delay"), reverb = r.device(r.audio, "reverb");
    r.frames();
    r.click("device." + eq.str() + ".power");
    CHECK_FALSE(r.model(eq).enabled);
    REQUIRE(r.doc().undo());
    CHECK(r.model(eq).enabled);
    r.frames(3);
    r.click("device." + delay.str() + ".power", kAlt);
    CHECK(r.model(delay).enabled);
    CHECK_FALSE(r.model(eq).enabled);
    CHECK_FALSE(r.model(reverb).enabled);
    r.click("device." + delay.str() + ".power", kAlt);
    CHECK(r.model(eq).enabled);
    CHECK(r.model(reverb).enabled);
}

TEST_CASE("cards are dragged by their title, Alt makes a copy, Esc gives up") {
    Rig r(2400);
    const DeviceId eq = r.device(r.audio, "eq"), delay = r.device(r.audio, "delay"), reverb = r.device(r.audio, "reverb");
    r.frames();
    const auto from = r.title(eq);
    const RectF last = r.find("device." + reverb.str())->areaIn(r.root);
    const auto drag = [&](juce::ModifierKeys mods, bool drop) {
        r.input.press(from.x, from.y);
        for (int i = 1; i <= 8; ++i) {
            r.input.drag(from.x + (last.right() - 20.0f - from.x) * static_cast<float>(i) / 8.0f, from.y + 40.0f, mods);
            r.frames(2);
        }
        if (!drop) r.input.key(juce::KeyPress(juce::KeyPress::escapeKey));
        r.input.release(last.right() - 20.0f, from.y + 40.0f, mods);
        r.frames();
    };
    const auto before = r.steps();
    drag({}, false);
    CHECK(r.order(r.audio) == std::vector<DeviceId>{eq, delay, reverb});
    CHECK(r.steps() == before);
    drag({}, true);
    CHECK(r.order(r.audio) == std::vector<DeviceId>{delay, reverb, eq});
    CHECK(r.steps() == before + 1);
    REQUIRE(r.doc().undo());
    r.frames();
    drag(kAlt, true);
    CHECK(r.order(r.audio).size() == 4);
    CHECK(r.model(r.order(r.audio).back()).type == "eq");
}

TEST_CASE("devices stay in their order: note effects, instrument, audio effects") {
    Rig r(2400);
    const DeviceId chip = r.device(r.synth, "chip"), eq = r.device(r.synth, "eq"), arp = r.device(r.synth, "arp");
    r.select(r.synth);
    r.frames();
    CHECK(r.order(r.synth) == std::vector<DeviceId>{arp, chip, eq});
    // An effect dropped in front of the instrument lands behind it.
    const DragItem effect = deviceDrag(r.ui, *findDeviceSpec("delay"));
    CHECK(r.chain->canDrop(effect, 80.0f, 100.0f));
    r.chain->drop(effect, 80.0f, 100.0f);
    r.frames();
    REQUIRE(r.order(r.synth).size() == 4);
    CHECK(r.model(r.order(r.synth)[2]).type == "delay");
    // An instrument takes the place of the old one.
    const DragItem instrument = deviceDrag(r.ui, *findDeviceSpec("fm"));
    CHECK(r.chain->canDrop(instrument, 900.0f, 100.0f));
    const auto before = r.steps();
    r.chain->drop(instrument, 900.0f, 100.0f);
    CHECK(r.steps() == before + 1);
    REQUIRE(r.order(r.synth).size() == 4);
    CHECK(r.model(r.order(r.synth)[1]).type == "fm");
    CHECK(r.session->document().project().findDevice(chip) == nullptr);
    // No instruments on audio tracks.
    r.select(r.audio);
    r.frames(3);
    CHECK_FALSE(r.chain->canDrop(instrument, 300.0f, 100.0f));
    r.chain->dragLeft();
}

TEST_CASE("several cards are selected with Shift and Ctrl and act together") {
    Rig r(3000);
    const DeviceId eq = r.device(r.audio, "eq"), delay = r.device(r.audio, "delay"), reverb = r.device(r.audio, "reverb"), gate = r.device(r.audio, "gate");
    r.frames();
    const auto click = [&](DeviceId id, juce::ModifierKeys mods = {}) {
        const auto p = r.title(id);
        r.input.click(p.x, p.y, mods);
        r.ui.now += 1.0;
        r.frames(3);
    };
    click(eq);
    CHECK(r.ui.editor().device == eq);
    click(reverb, kShift);
    CHECK(r.chain->selection() == devices::Ids{eq, delay, reverb});
    click(delay, kCommand);
    CHECK(r.chain->selection() == devices::Ids{eq, reverb});
    const auto before = r.steps();
    r.click("device." + eq.str() + ".power");
    CHECK_FALSE(r.model(eq).enabled);
    CHECK_FALSE(r.model(reverb).enabled);
    CHECK(r.model(delay).enabled);
    CHECK(r.steps() == before + 1);
    r.chain->takeFocus();
    r.key("delete");
    CHECK(r.order(r.audio) == std::vector<DeviceId>{delay, gate});
    REQUIRE(r.doc().undo());
    CHECK(r.order(r.audio).size() == 4);
    r.frames();
    // Copied to another track.
    click(eq);
    click(delay, kShift);
    r.chain->takeFocus();
    r.key("ctrl+c");
    r.select(r.synth);
    r.frames(3);
    r.chain->takeFocus();
    r.key("ctrl+v");
    REQUIRE(r.order(r.synth).size() == 3);                      // behind the instrument
    CHECK(r.model(r.order(r.synth)[1]).type == "eq");
    CHECK(r.model(r.order(r.synth)[2]).type == "delay");
    r.key("ctrl+d");
    CHECK(r.order(r.synth).size() == 5);
}

TEST_CASE("folding belongs to the song but not to its history") {
    Rig r;
    const DeviceId eq = r.device(r.audio, "eq");
    r.frames();
    const int wide = r.find("device." + eq.str())->getWidth();
    const auto before = r.steps();
    const auto p = r.title(eq);
    r.input.click(p.x, p.y, {}, 2);
    r.frames(60);
    CHECK(r.find("device." + eq.str())->getWidth() == DeviceCard::kFoldedWidth);
    CHECK(r.steps() == before);
    CHECK(r.doc().project().viewState->dump().find(eq.str()) != std::string::npos);
    r.ui.now += 1.0;
    const auto folded = r.find("device." + eq.str())->areaIn(r.root);
    r.input.click(folded.cx(), folded.cy(), {}, 2);
    r.frames(60);
    CHECK(r.find("device." + eq.str())->getWidth() == wide);
}

// ----------------------------------------------------------------------------------------- presets
TEST_CASE("the preset list plays what is selected; Return keeps it, Esc gives the old sound back") {
    Rig r;
    const DeviceId reverb = r.device(r.audio, "reverb");
    r.frames();
    const auto original = r.model(reverb).params;
    const auto name = r.centre("device." + reverb.str() + ".preset");
    const auto before = r.steps();
    r.input.click(name.x, name.y);
    r.frames(10);
    r.input.key(juce::KeyPress(juce::KeyPress::downKey));
    r.frames(3);
    r.input.key(juce::KeyPress(juce::KeyPress::downKey));
    r.frames(3);
    CHECK(r.steps() == before + 1);                             // two were tried, one step
    CHECK(r.model(reverb).name != "Reverb");
    r.input.key(juce::KeyPress(juce::KeyPress::escapeKey));
    r.frames(10);
    CHECK(r.model(reverb).params == original);
    CHECK(r.steps() == before);

    r.input.click(name.x, name.y);
    r.frames(10);
    r.input.key(juce::KeyPress(juce::KeyPress::downKey));
    r.frames(3);
    r.input.key(juce::KeyPress(juce::KeyPress::returnKey));
    r.frames(10);
    CHECK(r.model(reverb).name != "Reverb");
    CHECK(r.steps() == before + 1);
}

TEST_CASE("A and B hold two versions of a sound") {
    Rig r;
    const DeviceId comp = r.device(r.audio, "compressor");
    r.frames();
    const auto a = r.model(comp).params;
    r.click("device." + comp.str() + ".compare");
    CHECK(r.model(comp).params == a);
    REQUIRE(r.session->run("device_set_param", {{"device", comp.str()}, {"param", "ratio"}, {"value", 12}}));
    r.frames(3);
    r.click("device." + comp.str() + ".compare");
    CHECK(r.model(comp).params == a);
    r.click("device." + comp.str() + ".compare");
    CHECK(r.model(comp).params.at("ratio") == Approx(12.0));
}

TEST_CASE("randomise changes the sound but not its volume, reset brings it back") {
    Rig r;
    const DeviceId poly = r.device(r.synth, "poly");
    const auto before = r.model(poly).params;
    devices::randomise(r.ui, poly);
    const auto after = r.model(poly).params;
    CHECK(after != before);
    const auto value = [](const std::map<std::string, double>& params, const char* id) {
        const auto it = params.find(id);
        return it != params.end() ? it->second : findDeviceSpec("poly")->params[static_cast<std::size_t>(findDeviceSpec("poly")->paramIndex(id))].def;
    };
    CHECK(value(after, "gain") == Approx(value(before, "gain")));
    devices::reset(r.ui, poly);
    CHECK_FALSE(devices::isModified(r.model(poly)));
}

// ----------------------------------------------------------------------------------------- menus
TEST_CASE("the menu of a parameter offers automation, MIDI learn and the way back") {
    Rig r;
    const DeviceId comp = r.device(r.audio, "compressor");
    REQUIRE(r.session->run("device_set_param", {{"device", comp.str()}, {"param", "threshold"}, {"value", -30}}));
    r.frames();
    // A knob, a switch and a list.
    for (const std::string param : {"threshold", "auto_makeup", "detector"}) {
        INFO(param);
        auto at = r.centre("device." + comp.str() + "." + param);
        if (param == "threshold") at.y -= 6.0f;
        r.rightClick(at);
        const auto items = r.menu();
        for (const char* text : {"Reset to", "Automate", "MIDI learn"}) {
            INFO(text);
            CHECK(Rig::item(items, text) != nullptr);
        }
        REQUIRE(Rig::item(items, "MIDI learn") != nullptr);
        Rig::item(items, "MIDI learn")->action();
        CHECK(r.session->midiMapper().learning() == MidiMapper::Target{r.audio, {comp, param}});
        r.session->midiMapper().stopLearning();
        r.input.key(juce::KeyPress(juce::KeyPress::escapeKey));
        r.frames(20);
        CHECK(r.menu().empty());
    }
}

TEST_CASE("Automate in the menu of a parameter makes a lane for it") {
    Rig r;
    const DeviceId comp = r.device(r.audio, "compressor");
    r.frames();
    const auto at = r.centre("device." + comp.str() + ".threshold");
    r.rightClick({at.x, at.y - 6.0f});
    const auto items = r.menu();
    REQUIRE(Rig::item(items, "Automate") != nullptr);
    Rig::item(items, "Automate")->action();
    CHECK(r.track(r.audio).automation.size() == 1);
}

TEST_CASE("the menu of a card holds everything that can be done with a device") {
    Rig r;
    const DeviceId comp = r.device(r.audio, "compressor");
    r.frames();
    r.rightClick(r.title(comp));
    const auto items = r.menu();
    for (const char* text : {"Next preset", "Save as preset", "Listen to B", "Randomise", "Reset", "Fold", "Cut", "Copy", "Paste", "Bypassed", "Rename", "Duplicate", "Delete"}) {
        INFO(text);
        CHECK(Rig::item(items, text) != nullptr);
    }
    CHECK(r.ui.editor().device == comp);
    Rig::item(items, "Bypassed")->action();
    CHECK_FALSE(r.model(comp).enabled);
    Rig::item(items, "Fold")->action();
    r.input.key(juce::KeyPress(juce::KeyPress::escapeKey));
    r.frames(60);
    CHECK(r.find("device." + comp.str())->getWidth() == DeviceCard::kFoldedWidth);
}

TEST_CASE("a sound is saved as a preset and found in the list") {
    Rig r;
    const DeviceId comp = r.device(r.audio, "compressor");
    REQUIRE(r.session->run("device_set_param", {{"device", comp.str()}, {"param", "threshold"}, {"value", -31}}));
    r.frames();
    devices::savePreset(r.ui, comp);
    r.frames(10);
    r.key("ctrl+a");
    r.input.type("Mine");
    r.input.key(juce::KeyPress(juce::KeyPress::returnKey));
    r.frames(10);
    const auto presets = devices::presetsOf(r.ui, r.model(comp));
    CHECK(std::any_of(presets.begin(), presets.end(), [](const devices::Preset& p) { return p.user && p.name == "Mine"; }));
    CHECK(r.model(comp).name == "Mine");
}

// ------------------------------------------------------------------------------------- proposals
TEST_CASE("what an AI proposes is shown and changes nothing until it is accepted") {
    Rig r;
    const DeviceId comp = r.device(r.audio, "compressor"), gate = r.device(r.audio, "gate");
    r.frames();
    const auto revision = r.doc().revision();
    const std::string proposal = r.session->proposals().begin("Warmer", Actor::ai("Claude")).id;
    r.propose(proposal, "device_set_param", {{"device", comp.str()}, {"param", "threshold"}, {"value", -30}});
    r.propose(proposal, "device_remove", {{"device", gate.str()}});
    r.propose(proposal, "device_add", {{"track", r.audio.str()}, {"device", "reverb"}, {"before", comp.str()}});
    r.frames(30);
    CHECK(r.doc().revision() == revision);
    CHECK(r.order(r.audio) == std::vector<DeviceId>{comp, gate});
    DeviceId added;
    for (const auto& d : r.ui.watch->proposed()->findTrack(r.audio)->devices)
        if (d->type == "reverb") added = d->id;
    REQUIRE(added);
    View* ghost = r.find("device." + added.str() + ".proposed");
    REQUIRE(ghost != nullptr);
    CHECK(ghost->getX() < r.find("device." + comp.str())->getX());
    r.draw(true);
    REQUIRE(r.session->proposals().accept(proposal));
    r.frames(60);
    CHECK(r.find("device." + added.str() + ".proposed") == nullptr);
    CHECK(r.find("device." + added.str()) != nullptr);
    CHECK(r.find("device." + gate.str()) == nullptr);
    CHECK(r.model(comp).params.at("threshold") == Approx(-30.0));
}

// ------------------------------------------------------------------------------------ rough handling
TEST_CASE("a track that disappears during a drag takes its cards along") {
    Rig r;
    const DeviceId eq = r.device(r.audio, "eq");
    r.frames();
    const auto p = r.title(eq);
    r.input.press(p.x, p.y);
    for (int i = 1; i <= 5; ++i) {
        r.input.drag(p.x + 20.0f * static_cast<float>(i), p.y + 10.0f);
        r.frames(1);
    }
    REQUIRE(r.session->run("track_remove", {{"track", r.audio.str()}}));
    r.frames(5);
    r.input.drag(p.x + 200.0f, p.y + 10.0f);
    r.input.release(p.x + 200.0f, p.y + 10.0f);
    r.frames(30);
    CHECK(r.find("device." + eq.str()) == nullptr);
}

TEST_CASE("a knob that is held while its device is deleted does no harm") {
    Rig r;
    const DeviceId comp = r.device(r.audio, "compressor");
    r.frames();
    const auto p = r.centre("device." + comp.str() + ".ratio");
    r.input.press(p.x, p.y - 6.0f);
    r.input.drag(p.x, p.y - 20.0f);
    REQUIRE(r.session->run("device_remove", {{"device", comp.str()}}));
    r.frames(2);
    r.input.drag(p.x, p.y - 40.0f);
    r.input.release(p.x, p.y - 40.0f);
    r.frames(30);
    CHECK(r.find("device." + comp.str()) == nullptr);
}

TEST_CASE("a plug-in that is not installed is explained and can be removed") {
    Rig r;
    REQUIRE(r.doc().edit(EditInfo("Add plug-in"), [&](Project& p) -> Result<void> {
        Device d;
        d.type = "plugin";
        d.name = "Gone Reverb";
        d.plugin.format = "VST3";
        d.plugin.identifier = "VST3-GoneReverb-1234";
        d.plugin.name = "Gone Reverb";
        d.plugin.vendor = "Nobody";
        const auto made = edit::addDevice(p, r.audio, d, devices::roles(r.ui));
        if (!made) return made.error();
        return {};
    }));
    const DeviceId id = r.order(r.audio).back();
    REQUIRE(r.waitUntil([&] { return r.session->engine().deviceStatus(id).state == DeviceState::missing; }));
    r.frames(20);
    REQUIRE(r.find("device." + id.str() + ".remove") != nullptr);
    r.click("device." + id.str() + ".remove");
    r.frames(30);
    CHECK(r.order(r.audio).empty());
}

TEST_CASE("the first unknown plug-in of an instrument track counts as its instrument") {
    Rig r;
    r.removeAll(r.synth);
    REQUIRE(r.doc().edit(EditInfo("Add plug-ins"), [&](Project& p) -> Result<void> {
        for (const char* name : {"Gone Synth", "Gone Reverb"}) {
            auto d = Cow<Device>();
            Device& made = d.edit();
            made.id = p.makeId<DeviceId>();
            made.type = "plugin";
            made.name = made.plugin.name = name;
            made.plugin.format = "VST3";
            made.plugin.identifier = std::string("VST3-") + name;
            p.editTrack(r.synth)->devices.push_back(d);
        }
        return {};
    }));
    r.select(r.synth);
    r.frames(3);
    CHECK(devices::roleOf(r.ui, r.model(r.order(r.synth)[0])) == edit::DeviceRole::instrument);
    CHECK(devices::roleOf(r.ui, r.model(r.order(r.synth)[1])) == edit::DeviceRole::audioEffect);
    CHECK(r.find("devices.add_instrument") == nullptr);
}
