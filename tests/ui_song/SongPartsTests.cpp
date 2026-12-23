// The parts that all panels share: controls bound to parameters of the song, context menus, drops.
#include "api/Session.h"
#include "devices/Device.h"
#include "ui/Input.h"
#include "ui/overlay/OverlayLayer.h"
#include "ui/overlay/Shortcuts.h"
#include "ui/song/DevicePicker.h"
#include "ui/song/DragItems.h"
#include "ui/song/SongMenus.h"
#include "ui/song/SongParam.h"

#include <juce_events/juce_events.h>

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <cmath>
#include <functional>

using namespace bitlody;
using namespace bitlody::ui;
using Catch::Approx;

namespace {

gfx::Resources& resources() {
    static gfx::Resources r;
    return r;
}

// A window with one knob, and a song with three tracks made by commands.
struct Rig {
    juce::ScopedJuceInitialiser_GUI init;
    std::unique_ptr<Session> session = createSession([] { SessionOptions o; o.openAudioDevice = false; o.startServer = false; return o; }());
    UiContext ui{*session, resources()};
    View root{ui};
    OverlayLayer overlay{ui, root};
    InputSimulator input{ui, root};
    TrackId lead = add("Lead"), bass = add("Bass"), pad = add("Pad");

    Rig() {
        ui.chinese = false;
        root.setBounds(0, 0, 800, 600);
        root.setVisible(true);
        overlay.attach();
        overlay.resize();
    }
    TrackId add(const char* name) {
        const auto r = session->run("track_add", {{"name", name}});
        REQUIRE(r);
        return *TrackId::parse(r->data.at("track").get<std::string>());
    }
    const Track& track(TrackId id) { return *session->document().project().findTrack(id); }
    Document& doc() { return session->document(); }
    // For what arrives from other threads.
    bool waitUntil(const std::function<bool()>& there) {
        for (int i = 0; i < 500 && !there(); ++i) juce::MessageManager::getInstance()->runDispatchLoopUntil(10);
        return there();
    }
    void frames(int count = 30) {
        for (int i = 0; i < count; ++i) {
            ui.now += 1.0 / 60.0;
            tickTree(root, 1.0 / 60.0);
        }
    }
};

const MenuItem* find(const std::vector<MenuItem>& items, const std::string& text) {
    for (const auto& i : items) {
        if (i.text.find(text) != std::string::npos) return &i;
        if (const auto* inside = find(i.submenu, text)) return inside;
    }
    return nullptr;
}

}  // namespace

TEST_CASE("a knob turns a parameter of the song, one gesture is one undo step") {
    Rig r;
    Slider pan(r.ui, *mixerParam("pan"));
    r.root.addAndMakeVisible(pan);
    pan.setBounds(100, 100, 120, 20);
    SongParam bound(pan, r.lead, {{}, "pan"});
    const auto steps = r.doc().history().size();

    r.input.press(160, 110);
    for (int x = 160; x <= 200; x += 4) r.input.drag(static_cast<float>(x), 110);
    r.input.release(200, 110);
    CHECK(r.track(r.lead).pan > 0.3);
    CHECK(r.doc().history().size() == steps + 1);
    REQUIRE(r.doc().undo());
    CHECK(r.track(r.lead).pan == 0.0);
    CHECK(bound.update());
    CHECK(pan.value() == 0.0);

    // Changed from somewhere else: the control follows.
    REQUIRE(r.session->run("track_set", {{"track", r.lead.str()}, {"pan", "50L"}}));
    CHECK(bound.update());
    CHECK(pan.value() == Approx(-0.5));

    REQUIRE(r.session->run("track_remove", {{"track", r.lead.str()}}));
    CHECK_FALSE(bound.update());
}

TEST_CASE("selected tracks move together and keep their distance") {
    Rig r;
    REQUIRE(r.session->run("track_set", {{"track", r.bass.str()}, {"volume", "-10dB"}}));
    REQUIRE(r.session->run("track_set", {{"track", r.pad.str()}, {"volume", "-3dB"}}));
    Fader fader(r.ui, *mixerParam("volume"));
    r.root.addAndMakeVisible(fader);
    fader.setBounds(100, 100, 40, 200);
    SongParam volume(fader, r.lead, {{}, "volume"});
    selectTrack(r.ui, r.lead);
    selectTrack(r.ui, r.bass, juce::ModifierKeys::commandModifier);
    volume.partners = [&] { return r.session->editor().selectedTracks(); };

    fader.change(-6.0);
    r.frames(60);
    CHECK(r.track(r.lead).volumeDb == Approx(-6.0));
    CHECK(r.track(r.bass).volumeDb == Approx(-16.0));
    CHECK(r.track(r.pad).volumeDb == Approx(-3.0));        // not selected
}

TEST_CASE("moving an automated parameter switches the automation off") {
    Rig r;
    Json points = Json::array();
    points.push_back({{"at", "1:1"}, {"value", "50L"}});
    points.push_back({{"at", "5:1"}, {"value", "50R"}});
    REQUIRE(r.session->run("automation_points", {{"track", r.lead.str()}, {"param", "pan"}, {"points", points}}));
    REQUIRE(r.track(r.lead).automation.size() == 1);
    Slider pan(r.ui, *mixerParam("pan"));
    r.root.addAndMakeVisible(pan);
    pan.setBounds(100, 100, 120, 20);
    SongParam bound(pan, r.lead, {{}, "pan"});
    pan.change(0.25);
    r.frames(60);
    CHECK_FALSE(r.track(r.lead).automation[0]->enabled);
    CHECK(r.track(r.lead).pan == Approx(0.25));
    REQUIRE(r.doc().undo());                               // both come back together
    CHECK(r.track(r.lead).automation[0]->enabled);
}

TEST_CASE("the menu of a parameter offers automation and MIDI learn") {
    Rig r;
    Slider pan(r.ui, *mixerParam("pan"));
    r.root.addAndMakeVisible(pan);
    SongParam bound(pan, r.lead, {{}, "pan"});
    std::vector<MenuItem> items;
    pan.onMenuItems(items);
    REQUIRE(find(items, "Automate"));
    REQUIRE(find(items, "MIDI learn"));
    CHECK_FALSE(find(items, "Remove MIDI mapping"));
    find(items, "Automate")->action();
    REQUIRE(r.track(r.lead).automation.size() == 1);
    CHECK(r.track(r.lead).automation[0]->target.param == "pan");

    find(items, "MIDI learn")->action();
    CHECK(r.session->midiMapper().learning() == bound.target());
    Event e;
    e.type = Event::Type::control;
    e.pitch = 21;
    r.session->engine().midi().inject(e);
    juce::MessageManager::getInstance()->runDispatchLoopUntil(20);
    items.clear();
    pan.onMenuItems(items);
    REQUIRE(find(items, "Remove MIDI mapping (CC 21)"));
    find(items, "Remove MIDI mapping")->action();
    CHECK(r.doc().project().midiMap.empty());
}

TEST_CASE("tracks are selected like files") {
    Rig r;
    auto& e = r.session->editor();
    selectTrack(r.ui, r.lead);
    CHECK(e.selectedTracks() == std::vector<TrackId>{r.lead});
    selectTrack(r.ui, r.pad, juce::ModifierKeys::shiftModifier);
    CHECK(e.selectedTracks() == std::vector<TrackId>{r.lead, r.bass, r.pad});
    selectTrack(r.ui, r.bass, juce::ModifierKeys::commandModifier);
    CHECK_FALSE(e.isSelected(r.bass));
    selectTrack(r.ui, r.bass);
    CHECK(e.selectedTracks() == std::vector<TrackId>{r.bass});
}

TEST_CASE("context menus act on the whole selection") {
    Rig r;
    selectTrack(r.ui, r.lead);
    selectTrack(r.ui, r.bass, juce::ModifierKeys::commandModifier);
    auto menu = trackMenu(r.ui, r.lead);
    REQUIRE(find(menu, "Mute"));
    find(menu, "Mute")->action();
    CHECK(r.track(r.lead).mute);
    CHECK(r.track(r.bass).mute);
    CHECK_FALSE(r.track(r.pad).mute);
    menu = trackMenu(r.ui, r.pad);                         // not part of the selection: only this one
    find(menu, "Violet")->action();
    CHECK(r.track(r.pad).color == 9);
    CHECK(r.track(r.lead).color != 9);
    for (const auto& i : menu) CHECK((i.separator || i.enabled));     // every command behind it exists

    REQUIRE(r.session->run("clip_add", {{"track", r.pad.str()}, {"at", "1"}, {"length", "4 bars"}}));
    const ClipId clip = r.track(r.pad).clips[0]->id;
    const auto clips = clipMenu(r.ui, clip);
    for (const auto& i : clips)
        if (!i.separator && i.text != "Cut" && i.text != "Copy") CHECK(i.enabled);
    find(clips, "Loop")->action();
    CHECK(r.doc().project().findClip(clip)->loop);
    find(clips, "Delete")->action();
    CHECK(r.track(r.pad).clips.empty());
}

TEST_CASE("a device goes by its own name, or by that of its type or preset in the language of the interface") {
    Rig r;
    const auto add = [&](const char* type) {
        const auto done = r.session->run("device_add", {{"track", r.lead.str()}, {"device", type}});
        REQUIRE(done);
        return *DeviceId::parse(done->data.at("device").get<std::string>());
    };
    const auto name = [&](DeviceId id) { return deviceName(r.ui, *r.doc().project().findDevice(id)); };
    const DeviceId eq = add("eq");
    const DeviceSpec& spec = *findDeviceSpec("eq");
    CHECK(name(eq) == spec.name);
    r.ui.chinese = true;
    CHECK(name(eq) == spec.nameZh);
    REQUIRE_FALSE(spec.presets.empty());
    REQUIRE(r.session->run("preset_apply", {{"device", eq.str()}, {"preset", spec.presets.front().name}}));
    CHECK(name(eq) == spec.presets.front().nameZh);
    r.ui.chinese = false;
    CHECK(name(eq) == spec.presets.front().name);
    REQUIRE(r.session->run("device_set", {{"device", eq.str()}, {"name", "My sound"}}));
    r.ui.chinese = true;
    CHECK(name(eq) == "My sound");
}

TEST_CASE("menus show a key only where it does the same") {
    Rig r;
    const auto key = [&](const char* id) { return shortcuts(r.ui).text(id); };
    const auto adding = addTrackMenu(r.ui);
    CHECK(adding.front().shortcut == key("track.add"));
    CHECK(std::count_if(adding.begin(), adding.end(), [](const MenuItem& m) { return !m.shortcut.empty(); }) == 1);
    const auto menu = trackMenu(r.ui, r.lead);
    REQUIRE(find(menu, "Mute") != nullptr);
    CHECK(find(menu, "Mute")->shortcut == key("track.mute"));
    CHECK(find(menu, "Lead") == nullptr);
    CHECK(commandItem(r.ui, "track_move", {{"track", r.lead.str()}, {"by", -1}}).shortcut == key("track.move_up"));
    CHECK(commandItem(r.ui, "track_move", {{"track", r.lead.str()}, {"by", 2}}).shortcut.empty());
}

TEST_CASE("devices are dropped on tracks") {
    Rig r;
    const auto effect = deviceDrag(r.ui, *findDeviceSpec("eq"));
    const auto instrument = deviceDrag(r.ui, *findDeviceSpec("drums"));
    CHECK(contentOf(effect) == DragContent::audioEffect);
    CHECK(contentOf(instrument) == DragContent::instrument);
    const TrackId master = r.doc().project().master->id;
    CHECK(canDropOnTrack(r.ui, effect, master));
    CHECK_FALSE(canDropOnTrack(r.ui, instrument, master));

    REQUIRE(dropOnTrack(r.ui, effect, r.bass));
    REQUIRE(r.track(r.bass).devices.size() == 2);
    REQUIRE(dropOnTrack(r.ui, instrument, r.bass));        // replaces the instrument, the effect stays
    REQUIRE(r.track(r.bass).devices.size() == 2);
    CHECK(r.track(r.bass).devices[0]->type == "drums");

    const DeviceId eq = r.track(r.bass).devices[1]->id;
    const auto chain = chainDrag(r.ui, {eq});
    CHECK(canDropOnTrack(r.ui, chain, master));
    REQUIRE(dropOnTrack(r.ui, chain, r.lead));
    CHECK(r.track(r.bass).devices.size() == 1);
    CHECK(r.track(r.lead).devices.back()->id == eq);

    const auto tracks = r.doc().project().tracks.size();
    REQUIRE(dropAsNewTrack(r.ui, instrument, r.lead, 0));
    CHECK(r.doc().project().tracks.size() == tracks + 1);
    CHECK(r.doc().project().tracks[0]->devices[0]->type == "drums");
}

TEST_CASE("audio files are dropped on the timeline and between tracks") {
    Rig r;
    const juce::File folder(juce::String::fromUTF8(BITLODY_SOURCE_DIR "/tests/data/Media"));
    auto files = folder.findChildFiles(juce::File::findFiles, false, "*.wav");
    REQUIRE(files.size() >= 1);
    const auto item = fileDrag(r.ui, {files[0]});
    CHECK(contentOf(item) == DragContent::audio);
    CHECK_FALSE(canDropOnTimeline(r.ui, item, r.lead));    // notes there
    CHECK(canDropOnTrack(r.ui, item, r.lead));             // but it can become its sampler
    REQUIRE(dropAsNewTrack(r.ui, item, {}, kTicksPerBeat * 8));
    REQUIRE(r.waitUntil([&] { return r.doc().project().tracks.size() == 4; }));
    const Track& t = *r.doc().project().tracks.back();
    CHECK(t.type == TrackType::audio);
    REQUIRE(t.clips.size() == 1);
    CHECK(t.clips[0]->start == kTicksPerBeat * 8);
    CHECK(r.doc().project().media.size() == 1);

    // The same file once more, from the list of files of the song: nothing is copied again.
    const auto again = mediaDrag(r.ui, r.doc().project().media[0].id);
    REQUIRE(dropOnTimeline(r.ui, again, t.id, kTicksPerBeat * 64));
    CHECK(r.doc().project().media.size() == 1);
    CHECK(r.doc().project().tracks.back()->clips.size() == 2);

    const auto steps = r.doc().history().size();
    REQUIRE(dropOnTrack(r.ui, item, r.lead));
    REQUIRE(r.waitUntil([&] { return !r.track(r.lead).devices.empty() && r.track(r.lead).devices[0]->type == "sampler"; }));
    CHECK(r.doc().history().size() == steps + 1);
}

TEST_CASE("a file that cannot be read changes nothing, and a drop outlives its window") {
    const juce::File broken = juce::File::createTempFile(".wav");
    broken.replaceWithText("this is no audio");
    {
        Rig r;
        const auto item = fileDrag(r.ui, {broken});
        const auto steps = r.doc().history().size();
        REQUIRE(dropAsNewTrack(r.ui, item, {}, 0));
        juce::MessageManager::getInstance()->runDispatchLoopUntil(200);
        CHECK(r.doc().history().size() == steps);
        CHECK(r.doc().project().tracks.size() == 3);
    }
    {
        Rig r;
        REQUIRE(dropAsNewTrack(r.ui, fileDrag(r.ui, {broken}), {}, 0));    // gone before the answer arrives
    }
    juce::ScopedJuceInitialiser_GUI init;
    juce::MessageManager::getInstance()->runDispatchLoopUntil(50);
    broken.deleteFile();
}

TEST_CASE("positions are written the way commands read them") {
    Project p = Project::createEmpty();
    CHECK(barBeat(p, 0) == "1:1.0");
    CHECK(barBeat(p, kTicksPerBeat * 4 * 8 + kTicksPerBeat * 5 / 2) == "9:3.5");
    p.meters = {{0, 6, 8}};
    CHECK(barBeat(p, kTicksPerBeat * 3 + kTicksPerBeat / 2) == "2:2.0");
}

TEST_CASE("the device picker finds things while typing and hands over what was chosen") {
    Rig r;
    std::optional<PickedDevice> picked;
    View owner(r.ui);
    r.root.addAndMakeVisible(owner);
    owner.setBounds(50, 50, 20, 20);
    showDevicePicker(r.ui, owner, owner.area(), {DeviceKind::audioEffect}, [&](const PickedDevice& d) { picked = d; });
    r.frames(20);
    r.input.type("reverb");
    r.frames(5);
    r.input.key(juce::KeyPress(juce::KeyPress::returnKey));
    r.frames(20);
    REQUIRE(picked);
    CHECK(picked->device == "reverb");
    CHECK(picked->preset.empty());
    CHECK(r.session->run("device_add", picked->params(r.lead)));

    picked.reset();
    showDevicePicker(r.ui, owner, owner.area(), {DeviceKind::instrument}, [&](const PickedDevice& d) { picked = d; });
    r.frames(20);
    r.input.type("guji");                                  // pinyin of 鼓机
    r.frames(5);
    r.input.key(juce::KeyPress(juce::KeyPress::returnKey));
    r.frames(20);
    REQUIRE(picked);
    CHECK(picked->device == "drums");
}
