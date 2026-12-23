// Recording notes, controllers and audio: everything lands in the song where the player heard it.
#include "EngineRig.h"
#include "FakeAudio.h"

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <tuple>
#include <vector>

using namespace bitlody;
using namespace bitlody::testing;
using Catch::Matchers::WithinAbs;

namespace {

constexpr int kBeat = 24000;        // frames at 120 bpm

int framesOf(double beats) { return static_cast<int>(std::llround(beats * kBeat)); }

// Presses and releases keys at exact places. Times are beats since playback was started.
struct Player {
    explicit Player(EngineRig& r) : rig(r) {}
    void waitUntil(double beat) {
        const int target = framesOf(beat);
        if (target > at) rig.run(target - at);
        at = target;
    }
    void send(Event::Type type, int number, float value = 0.0f) {
        Event e;
        e.type = type;
        e.pitch = static_cast<std::uint8_t>(number);
        e.value = value;
        rig.engine.midi().inject(e);
    }
    void play(double from, double to, int pitch, int velocity = 100) {
        waitUntil(from);
        send(Event::Type::noteOn, pitch, static_cast<float>(velocity) / 127.0f);
        waitUntil(to);
        send(Event::Type::noteOff, pitch);
    }
    EngineRig& rig;
    int at = 0;
};

using Heard = std::tuple<double, int, double>;      // beat, pitch, length in beats

std::vector<Heard> notesOf(const Project& p, TrackId track) {
    std::vector<Heard> out;
    for (const auto& c : p.findTrack(track)->clips)
        visitClipNotes(*c, [&](const Note& n, Tick start, Tick length) { out.push_back({ticksToBeats(start), n.pitch, ticksToBeats(length)}); });
    std::sort(out.begin(), out.end());
    return out;
}

Project songWithSynth(TrackId& track, bool armed = true) {
    Project p = emptySong();
    track = addPart(p, "hold", {});
    p.editTrack(track)->name = "Keys";
    p.editTrack(track)->armed = armed;
    return p;
}

// An engine with the fake device open.
struct DeviceRig : EngineRig {
    explicit DeviceRig(Project p, Engine::Options options = {}) : EngineRig(std::move(p), std::move(options)) {
        auto type = std::make_unique<FakeDriver>();
        driver = type.get();
        engine.audioDevices().addAudioDeviceType(std::move(type));
        open(48000.0);
    }
    void open(double rate) {
        auto setup = engine.audioDevices().getAudioDeviceSetup();
        setup.outputDeviceName = "Speakers";
        setup.bufferSize = 256;
        setup.sampleRate = rate;
        REQUIRE(engine.audioDevices().setAudioDeviceSetup(setup, true).isEmpty());
        run(1);                                         // the engine looks around: armed tracks need inputs
    }
    FakeDriver* driver = nullptr;
};

}  // namespace

TEST_CASE("Notes are recorded into a new clip") {
    TrackId t;
    EngineRig rig(songWithSynth(t));
    rig.engine.record();
    CHECK(rig.engine.transport().recording);
    CHECK(rig.engine.transport().playing);
    Player player(rig);
    player.play(1.0, 1.5, 60, 90);
    player.play(5.25, 5.75, 64);
    player.waitUntil(6.0);
    CHECK(notesOf(rig.document.project(), t).size() == 2);      // they appear while recording goes on
    rig.engine.stop();
    CHECK_FALSE(rig.engine.transport().recording);
    CHECK_THAT(rig.beat(), WithinAbs(6.0, 1.0e-6));
    const Track& track = *rig.document.project().findTrack(t);
    REQUIRE(track.clips.size() == 1);
    CHECK(track.clips[0]->name == "Keys");
    CHECK(track.clips[0]->start == 0);
    CHECK(track.clips[0]->length == beatsToTicks(8));           // whole bars
    CHECK(notesOf(rig.document.project(), t) == std::vector<Heard>{{1.0, 60, 0.5}, {5.25, 64, 0.5}});
    CHECK(track.clips[0]->midi->notes[0].velocity == 90);
    CHECK(rig.document.history().size() == 1);
    CHECK(rig.document.history()[0].label == "Record \"Keys\"");
    CHECK(rig.problems.empty());

    // The next recording is another undo step.
    rig.engine.setPosition(0);
    rig.engine.record();
    Player second(rig);
    second.play(2.0, 2.5, 67);
    rig.engine.stop();
    CHECK(rig.document.history().size() == 2);
    CHECK(rig.document.project().findTrack(t)->clips.size() == 1);
    CHECK(notesOf(rig.document.project(), t).size() == 3);
    rig.document.undo();
    CHECK(notesOf(rig.document.project(), t).size() == 2);
    rig.document.undo();
    CHECK(rig.document.project().findTrack(t)->clips.empty());
}

TEST_CASE("What is recorded sounds as it was played") {
    TrackId t;
    EngineRig rig(songWithSynth(t));
    rig.engine.record();
    Player player(rig);
    player.waitUntil(0.7);
    player.send(Event::Type::noteOn, 60, 1.0f);
    player.waitUntil(1.3);
    player.send(Event::Type::noteOn, 64, 1.0f);
    player.waitUntil(2.1);
    player.send(Event::Type::noteOff, 60);
    player.waitUntil(2.9);
    player.send(Event::Type::noteOff, 64);
    player.waitUntil(3.5);
    rig.engine.stop();
    rig.run(500);
    rig.engine.playFrom(0);
    const auto out = rig.run(framesOf(3.5)).l;
    for (const auto& [beat, level] : std::vector<std::pair<double, float>>{{0.69, 0.0f}, {0.71, 0.125f}, {1.29, 0.125f}, {1.31, 0.25f}, {2.09, 0.25f}, {2.11, 0.125f}, {2.89, 0.125f}, {2.91, 0.0f}}) {
        INFO(beat);
        CHECK(out[static_cast<std::size_t>(framesOf(beat))] == level);
    }
}

TEST_CASE("Playing late because the song is heard late is taken into account") {
    TrackId t;
    Project p = songWithSynth(t);
    addDevice(p, t, "latent", {{"frames", 9600}});
    EngineRig rig(p);
    rig.engine.record();
    Player player(rig);
    player.play(1.0 + 0.4, 1.5 + 0.4, 60);              // 9600 frames are 0.4 beats: the player hears beat 1 now
    rig.engine.stop();
    CHECK(notesOf(rig.document.project(), t) == std::vector<Heard>{{1.0, 60, 0.5}});
}

TEST_CASE("Notes are added to the clip under them") {
    TrackId t;
    Project p = songWithSynth(t);
    const auto clip = addMidiClip(p, t, 4, 4, {note(0, 1, 48)});
    const auto other = addMidiClip(p, t, 10, 2, {note(0, 1, 50)});
    EngineRig rig(p);
    rig.engine.record();
    Player player(rig);
    player.play(5.0, 5.5, 60);                          // inside of the first clip
    player.play(8.5, 9.0, 61);                          // in the gap
    player.play(10.5, 11.0, 62);                        // inside of the second one
    player.waitUntil(12.0);
    rig.engine.stop();
    const Track& track = *rig.document.project().findTrack(t);
    REQUIRE(track.clips.size() == 3);
    CHECK(track.clips[0]->id == clip);
    CHECK(track.clips[0]->midi->notes.size() == 2);
    CHECK(track.clips[1]->start == beatsToTicks(8));    // from the bar line to the next clip
    CHECK(track.clips[1]->length == beatsToTicks(2));
    CHECK(track.clips[2]->id == other);
    CHECK(track.clips[2]->midi->notes.size() == 2);
    CHECK(notesOf(rig.document.project(), t) == std::vector<Heard>{{4.0, 48, 1.0}, {5.0, 60, 0.5}, {8.5, 61, 0.5}, {10.0, 50, 1.0}, {10.5, 62, 0.5}});
}

TEST_CASE("Recording into a clip that repeats") {
    TrackId t;
    Project p = songWithSynth(t);
    const auto id = addMidiClip(p, t, 0, 16, {note(0, 0.5, 48)});
    p.editClip(id)->loop = true;
    p.editClip(id)->loopLength = beatsToTicks(4);
    EngineRig rig(p);
    rig.engine.record();
    Player player(rig);
    player.play(9.0, 9.5, 60);                          // the third repetition: heard in all of them
    rig.engine.stop();
    const auto notes = notesOf(rig.document.project(), t);
    CHECK(std::count(notes.begin(), notes.end(), Heard{1.0, 60, 0.5}) == 1);
    CHECK(std::count(notes.begin(), notes.end(), Heard{13.0, 60, 0.5}) == 1);
    CHECK(rig.document.project().findTrack(t)->clips.size() == 1);
}

TEST_CASE("Keys that are down at the end are released there") {
    TrackId t;
    EngineRig rig(songWithSynth(t));
    rig.engine.record();
    Player player(rig);
    player.waitUntil(1.0);
    player.send(Event::Type::noteOn, 60, 1.0f);
    player.waitUntil(3.0);
    rig.engine.stop();
    CHECK(notesOf(rig.document.project(), t) == std::vector<Heard>{{1.0, 60, 2.0}});
    // Moving elsewhere ends a recording as well, and playback goes on.
    rig.engine.record();
    player.at = framesOf(3.0);
    player.waitUntil(5.0);
    player.send(Event::Type::noteOn, 62, 1.0f);
    player.waitUntil(6.0);
    rig.engine.setPosition(0);
    CHECK_FALSE(rig.engine.transport().recording);
    CHECK(rig.engine.transport().playing);
    CHECK(notesOf(rig.document.project(), t) == std::vector<Heard>{{1.0, 60, 2.0}, {5.0, 62, 1.0}});
}

TEST_CASE("Every pass of a loop adds to the same clip") {
    TrackId t;
    Project p = songWithSynth(t);
    p.loop = {true, beatsToTicks(4), beatsToTicks(8)};
    EngineRig rig(p);
    rig.engine.setPosition(beatsToTicks(4));
    rig.engine.record();
    Player player(rig);
    player.play(0.0, 0.5, 36);
    player.play(2.0, 2.5, 38);
    player.play(4.0 + 1.0, 4.0 + 1.5, 42);
    player.play(8.0 + 3.0, 8.0 + 4.25, 50);             // held over the loop end: ends there
    player.play(12.0 + 2.98, 12.0 + 3.0, 51);
    player.play(16.0 - 0.02, 16.5, 52);                 // a touch early for the first beat
    rig.engine.stop();
    const Track& track = *rig.document.project().findTrack(t);
    REQUIRE(track.clips.size() == 1);
    CHECK(track.clips[0]->start == beatsToTicks(4));
    CHECK(track.clips[0]->length == beatsToTicks(4));   // exactly the loop
    const auto notes = notesOf(rig.document.project(), t);
    REQUIRE(notes.size() == 6);
    CHECK(notes[0] == Heard{4.0, 36, 0.5});
    CHECK(notes[1] == Heard{4.0, 52, 0.5});
    CHECK(notes[2] == Heard{5.0, 42, 0.5});
    CHECK(notes[3] == Heard{6.0, 38, 0.5});
    CHECK(std::get<1>(notes[4]) == 51);
    CHECK(notes[5] == Heard{7.0, 50, 1.0});
    CHECK(rig.document.history().size() == 1);
}

TEST_CASE("Counting in") {
    TrackId t;
    EngineRig rig(songWithSynth(t));
    auto settings = rig.engine.settings();
    settings.countInBars = 1;
    settings.metronomeDb = 0.0;
    rig.engine.setSettings(settings);
    rig.engine.setPosition(beatsToTicks(8));
    rig.engine.record();
    CHECK(rig.engine.transport().countIn == 4);
    CHECK_FALSE(rig.engine.transport().playing);
    CHECK(rig.engine.transport().recording);
    Player player(rig);
    player.waitUntil(1.5);
    CHECK(rig.engine.transport().countIn == 3);
    player.play(2.0, 2.5, 40);                          // trying the sound: not recorded
    player.waitUntil(3.9);
    CHECK(rig.engine.transport().countIn == 1);
    CHECK_THAT(rig.beat(), WithinAbs(8.0, 1.0e-6));
    player.play(3.95, 4.5, 60);                         // a little early: meant to be on the first beat
    CHECK(rig.engine.transport().countIn == 0);
    CHECK(rig.engine.transport().playing);
    CHECK_THAT(rig.beat(), WithinAbs(8.5, 1.0e-6));
    player.play(5.0, 6.0, 62);
    rig.engine.stop();
    const auto notes = notesOf(rig.document.project(), t);
    REQUIRE(notes.size() == 2);
    CHECK(std::get<0>(notes[0]) == 8.0);
    CHECK_THAT(std::get<2>(notes[0]), WithinAbs(0.55, 0.001));      // keeps its length
    CHECK(notes[1] == Heard{9.0, 62, 1.0});

    // The clicks: four of them, also with the metronome switched off.
    rig.engine.setPosition(0);
    rig.engine.record();
    const auto out = rig.run(framesOf(4.0)).l;
    for (int beat = 0; beat < 4; ++beat) {
        float peak = 0.0f;
        for (int i = 0; i < 400; ++i) peak = std::max(peak, std::abs(out[static_cast<std::size_t>(beat * kBeat + i)]));
        CHECK_THAT(peak, WithinAbs(beat == 0 ? 1.0 : 0.65, 1.0e-6));
    }
    // Stopping while it counts leaves everything as it was.
    rig.engine.stop();
    const auto revision = rig.document.revision();
    rig.engine.record();
    rig.run(kBeat);
    rig.engine.stop();
    CHECK(rig.engine.transport().countIn == 0);
    CHECK_FALSE(rig.engine.transport().recording);
    CHECK(rig.document.revision() == revision);
    CHECK_THAT(rig.beat(), WithinAbs(0.0, 1.0e-6));
}

TEST_CASE("Swing is taken out of recorded notes because playback adds it again") {
    TrackId t;
    Project p = songWithSynth(t);
    p.swing = 2.0 / 3.0;
    EngineRig rig(p);
    rig.engine.record();
    Player player(rig);
    player.play(0.0, 0.2, 60);
    player.play(1.0 / 3.0, 0.45, 61);                   // where the swung 16th is heard
    player.play(0.5, 0.75, 62);
    rig.engine.stop();
    const auto notes = notesOf(rig.document.project(), t);
    REQUIRE(notes.size() == 3);
    CHECK(std::get<0>(notes[1]) == 0.25);
    CHECK(std::get<0>(notes[2]) == 0.5);
}

TEST_CASE("Wheels and pedals are recorded as curves") {
    TrackId t;
    Project p = songWithSynth(t);
    const auto id = addMidiClip(p, t, 0, 8, {note(0, 1, 48)});
    p.editMidi(id, [](MidiContent& m) { m.controls = {{0, 1, 100}, {beatsToTicks(3), 1, 90}, {beatsToTicks(2), 7, 80}}; });
    EngineRig rig(p);
    rig.engine.record();
    Player player(rig);
    for (int i = 0; i <= 64; ++i) {                     // the modulation wheel goes up during beat 1..2
        player.waitUntil(1.0 + i / 64.0);
        player.send(Event::Type::control, 1, static_cast<float>(i) / 64.0f);
    }
    player.waitUntil(2.5);
    player.send(Event::Type::pitchBend, 0, 1.0f);
    player.waitUntil(3.0);
    player.send(Event::Type::pitchBend, 0, 0.0f);
    player.waitUntil(4.0);
    rig.engine.stop();
    const auto& controls = rig.document.project().findClip(id)->midi->controls;
    std::vector<std::pair<double, int>> wheel, bend;
    for (const auto& c : controls) {
        if (c.kind == 1) wheel.push_back({ticksToBeats(c.pos), c.value});
        if (c.kind == ControlPoint::pitchBend) bend.push_back({ticksToBeats(c.pos), c.value});
    }
    CHECK(std::is_sorted(controls.begin(), controls.end(), [](const auto& a, const auto& b) { return a.pos < b.pos; }));
    CHECK(wheel.front() == std::pair<double, int>{0.0, 100});           // before and after the movement as it was
    CHECK(wheel.back() == std::pair<double, int>{3.0, 90});
    CHECK(wheel.size() > 40);
    CHECK(wheel.size() < 70);
    CHECK(std::is_sorted(wheel.begin() + 1, wheel.end() - 1, [](const auto& a, const auto& b) { return a.second < b.second; }));
    CHECK(wheel[wheel.size() - 2] == std::pair<double, int>{2.0, 127});
    CHECK(bend == std::vector<std::pair<double, int>>{{2.5, 16383}, {3.0, 8192}});
    CHECK(rig.document.history().size() == 1);
}

TEST_CASE("What is recorded when nothing is armed") {
    TrackId t;
    EngineRig rig(songWithSynth(t, false));
    rig.engine.setKeyboardFocus(t);
    rig.engine.record();                                // the track that is being played
    CHECK(rig.engine.transport().recording);
    Player player(rig);
    player.play(1.0, 2.0, 60);
    rig.engine.stop();
    CHECK(notesOf(rig.document.project(), t).size() == 1);
    rig.engine.setKeyboardFocus({});
    rig.engine.record();                                // nothing: it just plays
    CHECK_FALSE(rig.engine.transport().recording);
    CHECK(rig.engine.transport().playing);
    rig.engine.stop();
    CHECK(rig.document.history().size() == 1);
}

TEST_CASE("Recording can begin and end while the song plays") {
    TrackId t;
    EngineRig rig(songWithSynth(t));
    rig.engine.play();
    Player player(rig);
    player.play(1.0, 1.5, 59);                          // not yet
    player.waitUntil(5.0);
    rig.engine.record();
    CHECK(rig.engine.transport().recording);
    player.play(6.0, 6.5, 60);
    rig.engine.record();                                // once is enough
    player.play(7.0, 7.5, 61);
    rig.engine.stop();
    CHECK(notesOf(rig.document.project(), t) == std::vector<Heard>{{6.0, 60, 0.5}, {7.0, 61, 0.5}});
    CHECK(rig.document.project().findTrack(t)->clips[0]->start == beatsToTicks(4));
}

TEST_CASE("Only the chosen keyboard channel is recorded, on every armed track") {
    TrackId a;
    Project p = songWithSynth(a);
    const auto b = addPart(p, "hold", {});
    p.editTrack(b)->armed = true;
    p.editTrack(b)->midiChannel = 3;
    EngineRig rig(p);
    rig.engine.record();
    CHECK(rig.engine.transport().recording);
    Player player(rig);
    player.play(1.0, 1.5, 60);
    player.waitUntil(2.0);
    Event e;
    e.type = Event::Type::noteOn;
    e.channel = 2;
    e.pitch = 65;
    e.value = 1.0f;
    rig.engine.midi().inject(e);
    player.waitUntil(2.5);
    e.type = Event::Type::noteOff;
    rig.engine.midi().inject(e);
    player.waitUntil(3.0);
    rig.engine.stop();
    CHECK(notesOf(rig.document.project(), a) == std::vector<Heard>{{1.0, 60, 0.5}, {2.0, 65, 0.5}});
    CHECK(notesOf(rig.document.project(), b) == std::vector<Heard>{{2.0, 65, 0.5}});
    CHECK(rig.document.history().back().label == "Record 2 tracks");
}

TEST_CASE("The song can be edited or replaced during a recording") {
    TrackId t;
    EngineRig rig(songWithSynth(t));
    rig.engine.record();
    Player player(rig);
    player.play(1.0, 1.5, 60);
    player.waitUntil(1.6);
    rig.document.undo();                                // the first note is taken back, and recording goes on
    CHECK(rig.engine.transport().recording);
    player.play(2.0, 2.5, 61);
    player.waitUntil(2.6);
    CHECK(notesOf(rig.document.project(), t) == std::vector<Heard>{{2.0, 61, 0.5}});
    rig.edit([&](Project& q) { q.tracks.clear(); });    // the track is gone
    player.play(3.0, 3.5, 62);
    player.waitUntil(4.0);
    rig.engine.stop();
    CHECK(rig.document.project().tracks.empty());
    CHECK(rig.problems.empty());

    rig.document.load(songWithSynth(t));
    rig.engine.record();
    Player other(rig);
    other.play(1.0, 1.5, 60);
    rig.document.load(emptySong());
    CHECK_FALSE(rig.engine.transport().recording);
    CHECK_FALSE(rig.engine.transport().playing);
    rig.run(1000);
    CHECK(rig.document.project().tracks.empty());
}

// ------------------------------------------------------------------------------------------ audio
TEST_CASE("Recorded audio lies exactly under the sound that the player heard") {
    // What the speakers play comes back through the microphone. The recording must play at the same moment as
    // the original, whatever the latencies are.
    for (const int graphLatency : {0, 700}) {
        const TempFolder folder;
        Project p = emptySong();
        const auto source = addPart(p, "impulse", {note(1, 0.5), note(2.5, 0.5), note(6, 0.5)});
        if (graphLatency > 0) addDevice(p, source, "latent", {{"frames", static_cast<double>(graphLatency)}});
        const auto voice = addTrack(p, TrackType::audio, "Vocals");
        p.editTrack(voice)->armed = true;
        p.editTrack(voice)->audioStereo = true;
        p.editTrack(voice)->volumeDb = kSilenceDb;      // no feedback through the monitoring
        DeviceRig rig(p);
        rig.engine.media().setFolder(folder / "Media", false);
        rig.driver->loopback = true;
        rig.driver->outputLatency = 400;
        rig.driver->inputLatency = 333;
        rig.open(44100.0);
        rig.open(48000.0);                              // the new latencies are read when the device starts
        REQUIRE(rig.driver->current->inputs.countNumberOfSetBits() == 2);
        rig.engine.record();
        CHECK(rig.engine.transport().recording);
        rig.driver->run(framesOf(8.0));
        rig.engine.stop();
        CHECK(rig.problems.empty());

        const Track& track = *rig.document.project().findTrack(voice);
        REQUIRE(track.clips.size() == 1);
        const Clip& clip = *track.clips[0];
        CHECK(clip.type == ClipType::audio);
        CHECK(clip.start == 0);
        CHECK(clip.name == "Vocals");
        CHECK_THAT(clip.audio.offsetSeconds, WithinAbs((graphLatency + 733) / 48000.0, 1.0e-9));
        const Media* media = rig.document.project().findMedia(clip.audio.media);
        REQUIRE(media);
        CHECK(media->channels == 2);
        CHECK(media->bpm == 120.0);
        CHECK(rig.engine.media().fileOf(*media).getParentDirectory() == folder / "Media");
        CHECK(rig.engine.media().peaks(*media) != nullptr);     // at once
        CHECK(rig.document.history().size() == 1);
        CHECK(rig.document.history()[0].label == "Record \"Vocals\"");

        // Only the recording, and only the original.
        rig.driver->loopback = false;
        rig.edit([&](Project& q) {
            q.editTrack(voice)->volumeDb = 0.0;
            q.editTrack(source)->mute = true;
        });
        rig.run(1);                                     // waits until the file has been read
        rig.driver->run(5000);
        rig.engine.playFrom(0);
        const auto copy = hits(rig.driver->run(framesOf(7.0)).l, 0.5f);
        rig.engine.stop();
        rig.edit([&](Project& q) {
            q.editTrack(voice)->mute = true;
            q.editTrack(source)->mute = false;
        });
        rig.driver->run(5000);
        rig.engine.playFrom(0);
        const auto original = hits(rig.driver->run(framesOf(7.0)).l, 0.5f);
        CHECK(original == std::vector<int>{kBeat + graphLatency, 60000 + graphLatency, 6 * kBeat + graphLatency});
        CHECK(copy == original);
    }
}

TEST_CASE("Of a loop the last complete pass is kept") {
    const TempFolder folder;
    Project p = emptySong();
    addPart(p, "impulse", {note(5, 0.5)});
    const auto voice = addTrack(p, TrackType::audio, "Guitar");
    p.editTrack(voice)->armed = true;
    p.editTrack(voice)->volumeDb = kSilenceDb;
    p.loop = {true, beatsToTicks(4), beatsToTicks(8)};
    DeviceRig rig(p);
    rig.engine.media().setFolder(folder / "Media", false);
    rig.driver->loopback = true;
    rig.engine.setPosition(beatsToTicks(4));
    rig.engine.record();
    rig.driver->run(framesOf(9.0));                     // two and a quarter passes
    rig.engine.stop();
    const Track& track = *rig.document.project().findTrack(voice);
    REQUIRE(track.clips.size() == 1);
    const Clip& clip = *track.clips[0];
    CHECK(clip.start == beatsToTicks(4));
    CHECK(clip.length == beatsToTicks(4));
    CHECK_THAT(clip.audio.offsetSeconds, WithinAbs((framesOf(4.0) + 512) / 48000.0, 1.0e-9));
    const auto audio = rig.engine.media().load(*rig.document.project().findMedia(clip.audio.media));
    REQUIRE(audio);
    CHECK(audio->numChannels() == 1);
    CHECK(audio->channel(0)[framesOf(5.0) + 512] == 1.0f);      // the hit of the second pass
    // Recorded again: the name counts on, and the new take replaces the old one.
    rig.engine.setPosition(beatsToTicks(4));
    rig.engine.record();
    rig.driver->run(framesOf(4.5));
    rig.engine.stop();
    CHECK(rig.document.project().media.size() == 2);
    CHECK(rig.document.project().media[1].name == "Guitar 2");
    CHECK(rig.document.project().findTrack(voice)->clips.size() == 1);
    CHECK(rig.document.project().findTrack(voice)->clips[0]->audio.media == rig.document.project().media[1].id);
}

TEST_CASE("A recording that never began leaves nothing behind") {
    const TempFolder folder;
    Project p = emptySong();
    const auto voice = addTrack(p, TrackType::audio, "Vocals");
    p.editTrack(voice)->armed = true;
    DeviceRig rig(p);
    rig.engine.media().setFolder(folder / "Media", false);
    auto settings = rig.engine.settings();
    settings.countInBars = 1;
    rig.engine.setSettings(settings);
    rig.engine.record();
    CHECK((folder / "Media").getNumberOfChildFiles(juce::File::findFiles) == 1);
    rig.driver->run(kBeat);
    rig.engine.stop();
    CHECK((folder / "Media").getNumberOfChildFiles(juce::File::findFiles) == 0);
    CHECK_FALSE(rig.document.canUndo());
    CHECK(rig.problems.empty());
}

TEST_CASE("Audio tracks that cannot be recorded say so") {
    const TempFolder folder;
    Project p = emptySong();
    const auto voice = addTrack(p, TrackType::audio, "Vocals");
    p.editTrack(voice)->armed = true;
    p.editTrack(voice)->audioInput = 5;
    DeviceRig rig(p);
    rig.engine.media().setFolder(folder / "Media", false);
    rig.engine.record();
    CHECK_FALSE(rig.engine.transport().recording);
    REQUIRE(rig.problems.size() == 1);
    CHECK(rig.problems[0].find("Vocals") != std::string::npos);
    CHECK(rig.problems[0].find("input 6") != std::string::npos);
    rig.engine.stop();
    // Without any input.
    EngineRig bare(p);
    bare.engine.record();
    REQUIRE(bare.problems.size() == 1);
    CHECK(bare.problems[0].find("no audio input") != std::string::npos);
    // The folder is not writable.
    REQUIRE((folder / "blocked").replaceWithText("x"));
    rig.session([&](Project& q) { q.editTrack(voice)->audioInput = 0; });
    rig.engine.media().setFolder(folder / "blocked", false);
    rig.engine.record();
    CHECK_FALSE(rig.engine.transport().recording);
    CHECK(rig.problems.back().find("no file can be created") != std::string::npos);
}

TEST_CASE("A device that restarts with another sample rate ends the recording properly") {
    const TempFolder folder;
    Project p = emptySong();
    addPart(p, "impulse", {note(1, 0.5)});
    const auto voice = addTrack(p, TrackType::audio, "Vocals");
    p.editTrack(voice)->armed = true;
    p.editTrack(voice)->volumeDb = kSilenceDb;
    DeviceRig rig(p);
    rig.engine.media().setFolder(folder / "Media", false);
    rig.driver->loopback = true;
    rig.engine.record();
    rig.driver->run(framesOf(2.0));
    rig.open(96000.0);
    CHECK_FALSE(rig.engine.transport().recording);
    CHECK(rig.engine.transport().playing);              // the song goes on
    REQUIRE(rig.document.project().media.size() == 1);
    CHECK(rig.document.project().media[0].sampleRate == 48000.0);
    CHECK(rig.document.project().findTrack(voice)->clips.size() == 1);
    CHECK(rig.problems.empty());
}

TEST_CASE("Audio inputs are heard on armed tracks") {
    Project p = emptySong();
    const auto voice = addTrack(p, TrackType::audio, "Vocals");
    DeviceRig rig(p);
    const auto heard = [&] {
        rig.driver->run(1000);
        // Something comes in: constant levels, left and right different.
        rig.driver->cable.assign(2000, {0.25f, 0.5f});
        rig.driver->loopback = true;
        const auto out = rig.driver->tick();
        rig.driver->loopback = false;
        return std::pair<float, float>{out.l.back(), out.r.back()};
    };
    CHECK(rig.driver->current->inputs.isZero());        // not even open
    CHECK(heard() == std::pair<float, float>{0.0f, 0.0f});
    rig.session([&](Project& q) { q.editTrack(voice)->armed = true; });
    CHECK(rig.driver->current->inputs.countNumberOfSetBits() == 2);
    CHECK_THAT(heard().first, WithinAbs(0.25, 0.01));   // the first input on both sides
    CHECK_THAT(heard().second, WithinAbs(0.25, 0.01));
    rig.session([&](Project& q) { q.editTrack(voice)->audioStereo = true; });
    CHECK_THAT(heard().second, WithinAbs(0.5, 0.01));
    rig.engine.play();                                  // now the track is heard
    CHECK(heard() == std::pair<float, float>{0.0f, 0.0f});
    rig.session([&](Project& q) { q.editTrack(voice)->monitor = MonitorMode::on; });
    CHECK_THAT(heard().second, WithinAbs(0.5, 0.01));
    rig.session([&](Project& q) { q.editTrack(voice)->monitor = MonitorMode::off; });
    rig.engine.stop();
    CHECK(heard() == std::pair<float, float>{0.0f, 0.0f});
}
