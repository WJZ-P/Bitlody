// The status bar: what it says about the song, the selection and the world outside, and what a click does.
#include "api/Session.h"
#include "core/Edit.h"
#include "ui/Frame.h"
#include "ui/Input.h"
#include "ui/Panels.h"
#include "ui/overlay/OverlayLayer.h"
#include "ui/statusbar/Connections.h"
#include "ui/statusbar/Facts.h"
#include "ui/statusbar/HintText.h"
#include "ui/statusbar/SaveState.h"
#include "ui/statusbar/StatusItem.h"

#include <juce_events/juce_events.h>

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <functional>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

using namespace bitlody;
using namespace bitlody::ui;
using namespace bitlody::ui::statusbar;

namespace {

gfx::Resources& resources() {
    static gfx::Resources r;
    return r;
}

struct TempFolder {
    juce::File file = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("bitlody-status-test-" + juce::Uuid().toString());
    TempFolder() { REQUIRE(file.createDirectory()); }
    ~TempFolder() { file.deleteRecursively(); }
};

struct Rig {
    juce::ScopedJuceInitialiser_GUI init;
    TempFolder settings;
    std::unique_ptr<Session> session = createSession([this] {
        SessionOptions o;
        o.openAudioDevice = false;
        o.startServer = false;
        o.settingsDir = settings.file;
        return o;
    }());
    UiContext ui{*session, resources()};
    View root{ui};
    OverlayLayer overlay{ui, root};
    InputSimulator input{ui, root};
    std::unique_ptr<View> bar;
    FrameMaker frames{ui, root};
    gfx::DrawList list;
    double now = 1.0;
    std::string page;                       // of the settings, as the bar asks for it
    int savedAs = 0;

    explicit Rig(int width = 1400) {
        ui.chinese = false;
        session->settings().set("ui.language", "en");
        ui.window.onSettings = [this](const std::string& p) { page = p; };
        ui.window.onSaveSongAs = [this] { ++savedAs; };
        root.setBounds(0, 0, width, 300);
        root.setVisible(true);
        bar = createStatusBar(ui);
        root.addAndMakeVisible(*bar);
        bar->setBounds(0, 278, width, metrics::statusBar);
        overlay.attach();
        overlay.resize();
        run(3);
    }
    void run(int count = 30) {
        for (int i = 0; i < count; ++i) {
            now += 1.0 / 60.0;
            frames.make(now, root.getWidth(), root.getHeight(), 1.0f, list, true);
        }
    }
    bool waitUntil(const std::function<bool()>& there, int most = 1500) {
        for (int i = 0; i < most && !there(); ++i) {
            juce::MessageManager::getInstance()->runDispatchLoopUntil(5);
            run(1);
        }
        return there();
    }
    StatusItem& item(const std::string& name) {
        auto* v = dynamic_cast<StatusItem*>(input.findById("status." + name));
        INFO(name);
        REQUIRE(v != nullptr);
        return *v;
    }
    void click(const std::string& name, juce::ModifierKeys mods = {}) {
        const auto at = item(name).areaIn(root);
        input.click(at.cx(), at.cy(), mods);
        run(3);
    }
    const Project& song() { return session->document().project(); }
    TrackId add(const char* name) {
        const auto r = session->run("track_add", {{"type", "instrument"}, {"name", name}});
        REQUIRE(r);
        return *TrackId::parse(r->data.at("track").get<std::string>());
    }
    ClipId clip(TrackId track, const char* at, const char* length) {
        REQUIRE(session->run("clip_add", {{"track", track.str()}, {"at", at}, {"length", length}}));
        for (const auto& c : song().findTrack(track)->clips) last = std::max(last.value, c->id.value) == c->id.value ? c->id : last;
        return last;
    }
    ClipId last;
    std::string selection() { return selectionFacts(ui, song(), ui.editor()); }
};

}  // namespace

TEST_CASE("the song in a few words") {
    Rig r;
    CHECK(songFacts(r.ui, r.song()) == "0 tracks · 0 clips · 0:00");
    const auto lead = r.add("Lead");
    REQUIRE(r.session->run("tempo_set", {{"bpm", 120}}));
    r.clip(lead, "1", "4 bars");
    CHECK(songFacts(r.ui, r.song()) == "1 track · 1 clip · 0:08");
    r.ui.chinese = true;
    CHECK(songFacts(r.ui, r.song()) == "1 轨 · 1 片段 · 0:08");
}

TEST_CASE("a hint is here only when the line at the top has no room for it") {
    Rig r;
    HintText hint(r.ui);
    View thing(r.ui);
    thing.hint = "Volume -3.0 dB · Drag to change";
    for (View* v : {static_cast<View*>(&hint), &thing}) r.root.addAndMakeVisible(*v);
    hint.setBounds(300, 100, 600, metrics::statusBar);
    thing.setBounds(300, 20, 50, 50);
    r.run(2);
    CHECK_FALSE(hint.isUp());
    r.input.move(320.0f, 40.0f);
    r.run(2);
    CHECK(hint.isUp());                                      // nobody else shows it
    r.ui.hintCut = false;
    r.run(2);
    CHECK_FALSE(hint.isUp());
    r.ui.hintCut = true;
    r.run(2);
    CHECK(hint.isUp());
    r.input.move(700.0f, 200.0f);
    r.run(2);
    CHECK_FALSE(hint.isUp());
}

TEST_CASE("the selection replaces the song, and the most precise one counts") {
    Rig r;
    const auto lead = r.add("Lead"), bass = r.add("Bass");
    REQUIRE(r.session->run("tempo_set", {{"bpm", 120}}));
    const auto one = r.clip(lead, "1", "4 bars"), two = r.clip(bass, "5", "2 bars");
    auto& e = r.ui.editor();
    e.track = lead;
    e.clips.clear();                                // new clips are selected
    e.clip = {};
    CHECK(r.selection().empty());                   // some track always is selected
    e.tracks = {lead, bass};
    CHECK(r.selection() == "2 tracks selected");
    e.rangeStart = 0;
    e.rangeEnd = kTicksPerBeat * 6;
    CHECK(r.selection() == "Range 1.1.1 – 2.3.1 · 1 bar 2 beats · 3.0 s");
    e.clips = {one, two};
    CHECK(r.selection() == "2 clips selected · 6 bars · 12.0 s");

    std::vector<NoteId> notes;
    REQUIRE(r.ui.edit("Notes", {}, [&](Project& p) {
        REQUIRE(p.editMidi(one, [&](MidiContent& m) {
            for (int i = 0; i < 4; ++i) {
                Note n;
                n.id = p.makeId<NoteId>();
                n.start = i * kTicksPerBeat;
                n.length = kTicksPerBeat;
                n.pitch = static_cast<std::uint8_t>(60 + i * 4);
                m.notes.push_back(n);
                notes.push_back(n.id);
            }
        }));
    }));
    e.clip = one;
    e.notes = {notes[0], notes[1], notes[2]};
    CHECK(r.selection() == "3 notes selected · C4–G#4 · 3 beats");
    e.notes = {notes[3]};
    CHECK(r.selection() == "1 note selected · C5 · 1 beat");
    r.ui.chinese = true;
    CHECK(r.selection() == "已选 1 个音符 · C5 · 1 拍");

    // What is gone is not counted.
    r.ui.chinese = false;
    REQUIRE(r.session->run("clip_remove", {{"clip", one.str()}}));
    e.clips = {one, two};
    e.notes = {notes[3]};
    e.clip = one;
    CHECK(r.selection() == "1 clip selected · 2 bars · 4.0 s");
}

TEST_CASE("a click opens the settings of what was clicked") {
    Rig r;
    r.click("audio");
    CHECK(r.page == "audio");
    r.click("midi");
    CHECK(r.page == "midi");
    r.click("ai");
    CHECK(r.page == "ai");
    r.click("ai", juce::ModifierKeys::rightButtonModifier);
    CHECK(r.ui.overlay->isOpenFor(r.item("ai")));
    r.input.key(juce::KeyPress(juce::KeyPress::escapeKey));
    r.run(20);

    r.click("zoom");
    CHECK(r.ui.overlay->isOpenFor(r.item("zoom")));
    r.input.key(juce::KeyPress(juce::KeyPress::escapeKey));
    r.run(20);
    r.session->settings().set("ui.zoom", 1.25);
    r.run(3);
    CHECK(r.item("zoom").look().text == "125%");
}

TEST_CASE("it says whether the work is safe") {
    Rig r;
    CHECK(r.item("saved").look().text == "New song");
    r.add("Lead");
    r.run(3);
    CHECK(r.item("saved").look().text == "Unsaved");
    r.click("saved");
    CHECK(r.savedAs == 1);                          // it has no file yet, so somebody has to say where

    const auto file = r.settings.file.getChildFile("我的歌.bitlody");
    REQUIRE(r.session->saveSong(file));
    r.run(3);
    CHECK(r.item("saved").look().text == "Saved");
    r.add("Bass");
    r.run(3);
    CHECK(r.item("saved").look().text == "Unsaved");
    r.click("saved");
    CHECK(r.item("saved").look().text == "Saved");
    CHECK(r.savedAs == 1);
}

TEST_CASE("copies of the autosave are noticed, but only those of this song") {
    Rig r;
    r.add("Lead");
    const auto folder = r.settings.file.getChildFile("Autosave");
    REQUIRE(folder.createDirectory());
    const auto write = [&](const char* name, const juce::String& media) {
        Json j = {{"format", "bitlody"}, {"autosave", {{"song", ""}, {"media", media.toStdString()}}}};
        const auto text = prettyJson(j);
        REQUIRE(folder.getChildFile(name).replaceWithData(text.data(), text.size()));
        REQUIRE(folder.getChildFile(name).setLastModificationTime(juce::Time::getCurrentTime() + juce::RelativeTime::seconds(2)));
    };
    write("autosave-11111111.bitlody", "/another/program");
    CHECK_FALSE(findCopy(folder, juce::Time::getCurrentTime(), "/this/song"));
    CHECK(findCopy(folder, juce::Time::getCurrentTime(), "/another/program"));
    r.run(3);
    CHECK(r.item("saved").look().text == "Unsaved");

    write("autosave-22222222.bitlody", r.ui.engine().media().folder().getFullPathName());
    CHECK(r.waitUntil([&] { return r.item("saved").look().text == "Autosaved"; }));
    juce::Thread::sleep(2100);                      // the copy above is dated two seconds ahead
    r.add("Bass");
    r.run(3);
    CHECK(r.item("saved").look().text == "Unsaved");
}

TEST_CASE("sound devices, dropouts and what is missing") {
    Rig r;
    CHECK(r.item("audio").look().text == "Audio is off");           // as these tests run

    AudioFacts a;
    a.driver = "ASIO";
    a.device = "Focusrite USB ASIO";
    a.sampleRate = 48000;
    a.latencyMs = 5.3;
    a.blockSize = 128;
    CHECK(audioLook(r.ui, a, 0).text == "ASIO 48 kHz · 5.3 ms");
    CHECK(audioLook(r.ui, a, 0).mood == StatusItem::Look::Mood::calm);
    a.driver = "Windows Audio (Exclusive Mode)";
    a.sampleRate = 44100;
    CHECK(audioLook(r.ui, a, 0).text == "WASAPI Excl. 44.1 kHz · 5.3 ms");
    CHECK(audioLook(r.ui, a, 2).text == "2 dropouts · WASAPI Excl. 44.1 kHz · 5.3 ms");
    CHECK(audioLook(r.ui, a, 2).mood == StatusItem::Look::Mood::worry);
    a.device = {};
    CHECK(audioLook(r.ui, a, 0).text == "No audio output");
}

TEST_CASE("MIDI keyboards and AIs by name") {
    Rig r;
    CHECK(midiLook(r.ui, {}).text == "No MIDI keyboard");
    CHECK(midiLook(r.ui, {{"Launchkey Mini"}, 0}).text == "Launchkey Mini");
    CHECK(midiLook(r.ui, {{"Launchkey Mini", "nanoKONTROL"}, 0}).text == "2 MIDI devices");
    CHECK(midiLook(r.ui, {{}, 1}).text == "MIDI is off");

    AiFacts a;
    CHECK(aiLook(r.ui, a).text == "MCP is off");
    a.server = AiFacts::Server::running;
    a.port = 8737;
    CHECK(aiLook(r.ui, a).text == "MCP 127.0.0.1:8737");
    a.clients = {"Claude Code"};
    CHECK(aiLook(r.ui, a).text == "Claude Code");
    a.clients = {"Claude Code", "Codex", "Cursor"};
    CHECK(aiLook(r.ui, a).text == "Claude Code +2");
    a.server = AiFacts::Server::failed;
    CHECK(aiLook(r.ui, a).mood == StatusItem::Look::Mood::worry);
}

TEST_CASE("a narrow window says less, and nothing overlaps") {
    Rig r;
    for (const int width : {1400, 1100, 853, 640, 480, 300, 120, 20, 1100}) {
        r.bar->setSize(width, metrics::statusBar);
        r.run(3);
        INFO(width);
        int before = -1000;
        for (const char* name : {"audio", "midi", "ai", "saved", "zoom"}) {
            const auto b = r.item(name).getBounds();
            CHECK(b.getX() >= before);
            before = b.getRight();
        }
        if (width >= 480) CHECK(r.item("audio").getX() > 14 + 100);          // room for the song
    }
    CHECK(r.item("audio").look().text == "Audio is off");
}

TEST_CASE("notes from a keyboard make the light blink, silence costs nothing") {
    Rig r;
    r.input.move(10.0f, 10.0f);
    r.run(60);
    const auto idle = [&](int milliseconds) {
        int asked = 0;
        for (int i = 0; i < milliseconds / 10; ++i) {
            r.ui.frameRequested = false;
            juce::MessageManager::getInstance()->runDispatchLoopUntil(10);
            asked += r.ui.frameRequested ? 1 : 0;
            r.ui.frameRequested = false;
            r.ui.now += 0.01;
            tickTree(r.root, 0.01);
            asked += r.ui.frameRequested ? 1 : 0;
        }
        return asked;
    };
    CHECK(idle(1000) == 0);
    Event note;
    note.type = Event::Type::noteOn;
    note.pitch = 60;
    note.value = 1.0f;
    r.ui.engine().midi().inject(note);
    CHECK(idle(200) > 0);
}

TEST_CASE("a large song does not slow it down", "[speed]") {
    Rig r;
    Project p = Project::createEmpty();
    ClipId big;
    std::vector<NoteId> notes;
    for (int i = 0; i < 100; ++i) {
        edit::NewTrack t;
        t.type = TrackType::instrument;
        Track* const track = p.editTrack(*edit::addTrack(p, t));
        for (int c = 0; c < 20; ++c) {
            Clip clip;
            clip.id = p.makeId<ClipId>();
            clip.type = ClipType::midi;
            clip.start = c * 4 * kTicksPerBeat;
            clip.length = 4 * kTicksPerBeat;
            for (int n = 0; n < 25; ++n) {
                Note note;
                note.id = p.makeId<NoteId>();
                note.start = n * kTicksPerBeat / 8;
                note.length = kTicksPerBeat / 8;
                note.pitch = static_cast<std::uint8_t>(48 + n % 24);
                clip.midi.edit().notes.push_back(note);
            }
            big = clip.id;
            track->clips.push_back(std::move(clip));
        }
    }
    r.session->document().load(p);
    auto& e = r.ui.editor();
    for (const auto& t : r.song().tracks)
        for (const auto& c : t->clips) e.clips.push_back(c->id);
    e.notify();
    // Every frame moves a clip, and all 2,000 are selected.
    double best = 1000.0;
    for (int i = 0; i < 60; ++i) {
        REQUIRE(r.ui.edit("Move", "move", [&](Project& q) { q.editClip(big)->start += kTicks16th; }));
        r.run(1);
        best = std::min(best, r.frames.lastMs());
    }
    std::cout << "status bar, best frame while clips move in a large song: " << best << " ms\n";
#ifdef NDEBUG
    CHECK(best < 1.5);
#else
    CHECK(best < 15.0);
#endif
}
