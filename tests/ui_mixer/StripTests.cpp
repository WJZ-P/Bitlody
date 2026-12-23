// What a single strip can do: devices, sends, mute, solo and record, name, output, meter.
#include "Rig.h"

#include "ui/mixer/DeviceSlots.h"
#include "ui/mixer/SendBank.h"
#include "ui/song/DragItems.h"

#include <algorithm>

using namespace bitlody;
using namespace bitlody::testing;
using Catch::Approx;

namespace {

struct Song : Rig {
    TrackId bass = add("Bass"), lead = add("Lead"), reverb = addReturn("Reverb", "reverb"), delay = addReturn("Delay", "delay");
    TrackId addReturn(const std::string& name, const std::string& sound) {
        const auto r = command("track_add", {{"type", "return"}, {"name", name}, {"sound", sound}});
        settle();
        return *TrackId::parse(r.data.at("track").get<std::string>());
    }
    std::string id(TrackId t, const std::string& part) const { return "mixer." + t.str() + "." + part; }
    std::string sendTo(TrackId from, TrackId to) const { return id(from, "send." + to.str()); }
    const Send* send(TrackId from, TrackId to) const {
        for (const auto& s : track(from).sends)
            if (s.target == to) return &s;
        return nullptr;
    }
    std::vector<std::string> devices(TrackId t) const {
        std::vector<std::string> types;
        for (const auto& d : track(t).devices) types.push_back(d->type);
        return types;
    }
};

using Names = std::vector<std::string>;

}  // namespace

// ------------------------------------------------------------------------------------------ sends
TEST_CASE("every return has a knob in every strip, and turning it makes the send") {
    Song r;
    REQUIRE(r.find(r.sendTo(r.bass, r.reverb)) != nullptr);
    REQUIRE(r.find(r.sendTo(r.bass, r.delay)) != nullptr);
    CHECK(r.find(r.sendTo(r.reverb, r.reverb)) == nullptr);                  // not to itself
    REQUIRE(r.send(r.bass, r.reverb) == nullptr);
    const auto steps = r.steps();
    r.drag(r.sendTo(r.bass, r.reverb), 0.0f, -100.0f);
    REQUIRE(r.send(r.bass, r.reverb) != nullptr);
    CHECK(r.send(r.bass, r.reverb)->levelDb > -40.0);
    CHECK(r.steps() == steps + 1);
    CHECK(r.doc().history().back().label == "Send to Reverb");
    REQUIRE(r.doc().undo());
    CHECK(r.send(r.bass, r.reverb) == nullptr);
    r.settle();
    CHECK(r.view<mixer::SendKnob>(r.sendTo(r.bass, r.reverb)).value() == kSilenceDb);
}

TEST_CASE("just clicking a send knob changes nothing") {
    Song r;
    const auto steps = r.steps();
    r.click(r.sendTo(r.bass, r.reverb));
    CHECK(r.send(r.bass, r.reverb) == nullptr);
    CHECK(r.steps() == steps);
}

TEST_CASE("Alt and the wheel turn a send in one step of undo") {
    Song r;
    const auto steps = r.steps();
    const RectF at = r.where(r.sendTo(r.bass, r.reverb));
    for (int i = 0; i < 5; ++i) {
        r.input.wheel(at.cx(), at.cy(), 0.0f, 0.5f, juce::ModifierKeys(kAlt));
        r.run(0.05);
    }
    r.settle();
    REQUIRE(r.send(r.bass, r.reverb) != nullptr);
    CHECK(r.steps() == steps + 1);
}

TEST_CASE("the menu of a send switches it off, puts it before the fader and removes it") {
    Song r;
    r.command("send_set", {{"track", r.bass.str()}, {"to", r.reverb.str()}, {"level", -10}});
    r.settle();
    const std::string knob = r.sendTo(r.bass, r.reverb);
    r.click(knob, kRight);
    r.choose("Before the fader");
    REQUIRE(r.send(r.bass, r.reverb) != nullptr);
    CHECK(r.send(r.bass, r.reverb)->preFader);
    r.click(knob, kRight);
    r.choose("Send is on");
    CHECK_FALSE(r.send(r.bass, r.reverb)->enabled);
    CHECK(r.send(r.bass, r.reverb)->levelDb == -10.0);
    // Turning it switches it on again.
    r.drag(knob, 0.0f, -10.0f);
    CHECK(r.send(r.bass, r.reverb)->enabled);
    CHECK(r.send(r.bass, r.reverb)->levelDb > -10.0);
    r.click(knob, kRight);
    r.choose("Remove the send");
    CHECK(r.send(r.bass, r.reverb) == nullptr);
    r.click(knob, kRight);
    r.choose("Go to Reverb");
    CHECK(r.ui.editor().track == r.reverb);
}

TEST_CASE("sends of selected tracks move together") {
    Song r;
    r.command("send_set", {{"track", r.bass.str()}, {"to", r.reverb.str()}, {"level", -20}});
    r.command("send_set", {{"track", r.lead.str()}, {"to", r.reverb.str()}, {"level", -10}});
    r.pick({r.bass, r.lead});
    r.drag(r.sendTo(r.bass, r.reverb), 0.0f, -10.0f);
    const double moved = r.send(r.bass, r.reverb)->levelDb + 20.0;
    CHECK(moved > 0.5);
    CHECK(r.send(r.lead, r.reverb)->levelDb == Approx(std::min(12.0, -10.0 + moved)));
}

TEST_CASE("a song without returns offers to make one") {
    Rig r;
    const TrackId bass = r.add("Bass");
    const auto steps = r.steps();
    r.click("mixer." + bass.str() + ".add_send");
    r.choose("Reverb");
    REQUIRE(r.song().tracks.size() == 2);
    const Track& made = *r.song().tracks.back();
    CHECK(made.type == TrackType::fxReturn);
    CHECK_FALSE(made.devices.empty());
    REQUIRE(r.track(bass).sends.size() == 1);
    CHECK(r.track(bass).sends.front().target == made.id);
    CHECK(r.steps() == steps + 1);
    CHECK(r.ui.editor().track == bass);
    CHECK(r.find("mixer." + bass.str() + ".send." + made.id.str()) != nullptr);
}

TEST_CASE("more returns than places: the last place shows all of them") {
    Song r;
    std::vector<TrackId> more;
    for (int i = 0; i < 6; ++i) more.push_back(r.addReturn("Room " + std::to_string(i), "reverb"));
    const std::string button = r.id(r.bass, "more_sends");
    REQUIRE(r.find(button) != nullptr);
    CHECK(r.find(r.sendTo(r.bass, more.back())) == nullptr);
    r.click(button);
    REQUIRE(r.find(r.sendTo(r.bass, more.back())) != nullptr);
    r.drag(r.sendTo(r.bass, more.back()), 0.0f, -80.0f);
    CHECK(r.send(r.bass, more.back()) != nullptr);
    r.ui.overlay->close();
    r.settle();
    CHECK(r.find(r.sendTo(r.bass, more.back())) == nullptr);
}

// ---------------------------------------------------------------------------------------- devices
TEST_CASE("the light of a slot bypasses the device, the rest opens it") {
    Song r;
    std::string shown;
    r.ui.editor().dock = DockTab::mixer;
    const DeviceId eq = r.addDevice(r.bass, "eq");
    const RectF slot = r.where("mixer." + eq.str());
    r.input.click(slot.x + 8.0f, slot.cy());
    r.settle();
    CHECK_FALSE(r.song().findDevice(eq)->enabled);
    CHECK(r.ui.editor().dock == DockTab::mixer);
    r.input.click(slot.x + 8.0f, slot.cy());
    r.settle();
    CHECK(r.song().findDevice(eq)->enabled);
    r.input.click(slot.x + 40.0f, slot.cy());
    r.settle();
    CHECK(r.ui.editor().device == eq);
    CHECK(r.ui.editor().track == r.bass);
    CHECK(r.ui.editor().dock == DockTab::devices);
}

TEST_CASE("a plug-in opens in a window of its own, and the mixer stays") {
    Song r;
    r.ui.editor().dock = DockTab::mixer;
    const DeviceId device = r.addDevice(r.bass, "eq");
    REQUIRE(r.doc().edit(EditInfo("Plug-in"), [&](Project& p) -> Result<void> {
        Device* const d = p.editDevice(device);
        d->type = "plugin";
        d->name = "Serum";
        d->params.clear();
        return {};
    }).ok());
    r.settle();
    DeviceId opened;
    r.ui.window.onPluginWindow = [&](DeviceId id) { opened = id; };
    const RectF slot = r.where("mixer." + device.str());
    r.input.click(slot.x + 40.0f, slot.cy());
    r.settle();
    CHECK(opened == device);
    CHECK(r.ui.editor().device == device);
    CHECK(r.ui.editor().dock == DockTab::mixer);
}

TEST_CASE("devices are dragged to another place and to another strip") {
    Song r;
    const DeviceId eq = r.addDevice(r.bass, "eq"), comp = r.addDevice(r.bass, "compressor");
    const Names before = r.devices(r.bass);
    REQUIRE(before.size() >= 2);
    REQUIRE(before[before.size() - 2] == "eq");
    // Upwards in the same strip
    r.drag("mixer." + comp.str(), 0.0f, -22.0f);
    const Names after = r.devices(r.bass);
    REQUIRE(after.size() == before.size());
    CHECK(after[after.size() - 2] == "compressor");
    CHECK(after.back() == "eq");
    // Across
    const RectF there = r.where("mixer." + r.lead.str());
    const RectF slot = r.where("mixer." + eq.str());
    r.drag("mixer." + eq.str(), there.cx() - slot.cx(), 0.0f);
    CHECK(r.devices(r.lead).back() == "eq");
    CHECK(r.devices(r.bass).back() == "compressor");
    CHECK(r.song().findDevice(eq) != nullptr);               // it is still the same device
}

TEST_CASE("the line shows only places where a device can go") {
    Song r;
    r.addDevice(r.bass, "eq");
    r.addDevice(r.bass, "arp");
    mixer::DeviceSlots slots(r.ui);
    slots.setTrack(r.track(r.bass), nullptr, false);
    const auto& devices = r.track(r.bass).devices;
    REQUIRE(devices.size() == 3);                            // arp, instrument, eq
    REQUIRE(devices.front()->type == "arp");
    const auto* reverb = findDeviceSpec("reverb");
    const auto* arp = findDeviceSpec("arp");
    REQUIRE(reverb != nullptr);
    REQUIRE(arp != nullptr);
    const DragItem effect = deviceDrag(r.ui, *reverb), notes = deviceDrag(r.ui, *arp);
    // An audio effect goes behind the instrument, however high up it is held.
    REQUIRE(slots.gapFor(effect, 0.0f));
    CHECK(slots.gapFor(effect, 0.0f)->index == 2);
    CHECK(slots.gapFor(effect, 0.0f)->before == devices[2]->id);
    CHECK(slots.gapFor(effect, 500.0f)->index == 3);
    CHECK_FALSE(slots.gapFor(effect, 500.0f)->before);
    // A note effect in front of it.
    REQUIRE(slots.gapFor(notes, 500.0f));
    CHECK(slots.gapFor(notes, 500.0f)->index == 1);
    CHECK(slots.gapFor(notes, 0.0f)->index == 0);
}

TEST_CASE("a slot that is empty, or the bar below the last one, opens the search") {
    Song r;
    r.click(r.id(r.bass, "empty_device"));
    CHECK(r.ui.overlay->isOpenFor(r.view(r.id(r.bass, "empty_device"))));
    r.ui.overlay->close();
    r.settle();
    for (const char* type : {"eq", "compressor", "chorus", "delay", "reverb", "limiter", "eq", "eq"}) r.addDevice(r.bass, type);
    CHECK(r.find(r.id(r.bass, "empty_device")) == nullptr);
    REQUIRE(r.find(r.id(r.bass, "more_devices")) != nullptr);
    r.click(r.id(r.bass, "add_device"));
    CHECK(r.ui.overlay->isOpenFor(r.view(r.id(r.bass, "add_device"))));
    r.ui.overlay->close();
    r.settle();
    // The others are in a menu.
    r.click(r.id(r.bass, "more_devices"));
    const auto items = r.menu();
    const auto shown = static_cast<std::size_t>(r.strip(r.bass).layout().slotRows - 1);
    CHECK(items.size() == r.track(r.bass).devices.size() - shown + 2);
    r.ui.overlay->close();
}

// ------------------------------------------------------------------------------ mute, solo, record
TEST_CASE("mute, solo and record act on the strip, or on all selected ones") {
    Song r;
    r.click(r.id(r.bass, "mute"));
    CHECK(r.track(r.bass).mute);
    CHECK_FALSE(r.track(r.lead).mute);
    r.click(r.id(r.bass, "mute"));
    CHECK_FALSE(r.track(r.bass).mute);
    r.pick({r.bass, r.lead});
    r.click(r.id(r.lead, "solo"));
    CHECK(r.track(r.bass).solo);
    CHECK(r.track(r.lead).solo);
    r.click(r.id(r.lead, "arm"));
    CHECK(r.track(r.bass).armed);
    CHECK(r.track(r.lead).armed);
    CHECK(r.ui.editor().selectedTracks().size() == 2);       // the selection stays
    CHECK(r.find(r.id(r.reverb, "arm")) == nullptr);         // returns record nothing
    // A strip outside of the selection acts for itself.
    r.click(r.id(r.reverb, "mute"));
    CHECK(r.track(r.reverb).mute);
    CHECK_FALSE(r.track(r.bass).mute);
}

TEST_CASE("Ctrl and a click leave only this one, and once more none") {
    Song r;
    r.click(r.id(r.lead, "solo"));
    r.click(r.id(r.bass, "solo"), kCtrl);
    CHECK(r.track(r.bass).solo);
    CHECK_FALSE(r.track(r.lead).solo);
    r.click(r.id(r.bass, "solo"), kCtrl);
    CHECK_FALSE(r.song().anySolo());
}

TEST_CASE("M and S of the master tell about all tracks and end all mutes and solos") {
    Song r;
    auto& mute = r.view<mixer::CountPill>("mixer.master.mute");
    auto& solo = r.view<mixer::CountPill>("mixer.master.solo");
    CHECK(mute.count() == 0);
    r.click(r.id(r.bass, "mute"));
    r.click(r.id(r.lead, "mute"));
    r.click(r.id(r.lead, "solo"));
    CHECK(mute.count() == 2);
    CHECK(solo.count() == 1);
    r.click("mixer.master.mute");
    CHECK_FALSE(r.track(r.bass).mute);
    CHECK_FALSE(r.track(r.lead).mute);
    r.click("mixer.master.solo");
    CHECK_FALSE(r.song().anySolo());
    CHECK(mute.count() == 0);
    CHECK(solo.count() == 0);
    // With nothing to end they do nothing.
    const auto revision = r.doc().revision();
    r.click("mixer.master.solo");
    CHECK(r.doc().revision() == revision);
}

// ------------------------------------------------------------------------------------ name, output
TEST_CASE("a double click on the name edits it in place") {
    Song r;
    const std::string name = r.id(r.bass, "name");
    r.click(name, 0, 2);
    REQUIRE(r.find(name + ".entry") != nullptr);
    r.input.type("Sub");
    r.key("enter");
    r.settle();
    CHECK(r.track(r.bass).name == "Sub");
    CHECK(r.find(name + ".entry") == nullptr);
    // Esc keeps the old one, and so does an empty name.
    r.click(name, 0, 2);
    r.input.type("Other");
    r.key("esc");
    r.settle();
    CHECK(r.track(r.bass).name == "Sub");
    r.click(name, 0, 2);
    r.input.type("   ");
    r.key("enter");
    r.settle();
    CHECK(r.track(r.bass).name == "Sub");
    // The master has no name of its own.
    r.click("mixer.master.name", 0, 2);
    CHECK(r.find("mixer.master.name.entry") == nullptr);
}

TEST_CASE("the output is a group or the master") {
    Rig r(1160, 440);
    const TrackId kick = r.add("Kick"), snare = r.add("Snare"), pad = r.add("Pad");
    const TrackId drums = r.group({kick, snare}, "Drums");
    r.click("mixer." + pad.str() + ".output");
    r.choose("Drums");
    CHECK(r.track(pad).parent == drums);
    r.click("mixer." + pad.str() + ".output");
    const auto items = r.menu();
    REQUIRE(Rig::item(items, "Drums") != nullptr);
    CHECK(Rig::item(items, "Drums")->checked);
    CHECK_FALSE(Rig::item(items, "Master")->checked);
    r.choose("Master");
    CHECK_FALSE(r.track(pad).parent);
    // A group cannot go into itself.
    r.click("mixer." + drums.str() + ".output");
    CHECK(Rig::item(r.menu(), "Drums") == nullptr);
    r.ui.overlay->close();
}

// ------------------------------------------------------------------------------------------ meter
TEST_CASE("the highest peak stays until somebody clicks, and Ctrl with a click clears all") {
    Song r;
    r.levels[r.bass] = levelOf(-3.0, -12.0);
    r.levels[r.lead] = levelOf(2.0, -6.0);
    r.run(0.1);
    r.levels.clear();
    r.run(0.1);
    CHECK(r.strip(r.bass).meter().hintText().find("-3.0") != std::string::npos);
    CHECK(r.strip(r.lead).meter().hintText().find("+2.0") != std::string::npos);
    CHECK(r.strip(r.lead).meter().hintText().find("harmless") != std::string::npos);
    r.click(r.id(r.bass, "meter"));
    CHECK(r.strip(r.bass).meter().hintText().find("-inf") != std::string::npos);
    CHECK(r.strip(r.lead).meter().hintText().find("+2.0") != std::string::npos);
    r.levels[r.bass] = levelOf(1.0);
    r.run(0.1);
    r.levels.clear();
    r.click(r.id(r.bass, "meter"), kCtrl);
    CHECK(r.strip(r.lead).meter().hintText().find("-inf") != std::string::npos);
    CHECK(r.strip(r.bass).meter().hintText().find("-inf") != std::string::npos);
}

TEST_CASE("after the last sound the meters let the interface rest") {
    Song r;
    r.levels[r.bass] = levelOf(-3.0, -12.0);
    r.run(0.5);
    CHECK(r.ui.frameRequested);
    r.levels.clear();
    const int frames = r.settle();
    CHECK(frames > 60);                                      // the line at the peak waits and falls
    CHECK(frames < 400);
    CHECK_FALSE(r.frame());
}
