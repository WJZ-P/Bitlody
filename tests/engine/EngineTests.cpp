// The engine as the rest of the program uses it: transport, live edits, devices, live input, meters.
#include "EngineRig.h"

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace bitlody;
using namespace bitlody::testing;
using Catch::Matchers::WithinAbs;

namespace {

constexpr int kBeat = 24000;        // frames at 120 bpm

bool constant(const std::vector<float>& x, float value) {
    return std::all_of(x.begin(), x.end(), [&](float v) { return v == value; });
}

// The loudest sample around each beat, for finding clicks of the metronome.
float peakBetween(const std::vector<float>& x, int from, int to) {
    float peak = 0.0f;
    for (int i = from; i < to; ++i) peak = std::max(peak, std::abs(x[static_cast<std::size_t>(i)]));
    return peak;
}

Event keyDown(int pitch, float velocity = 1.0f, int channel = 0) {
    Event e;
    e.type = Event::Type::noteOn;
    e.pitch = static_cast<std::uint8_t>(pitch);
    e.channel = static_cast<std::uint8_t>(channel);
    e.value = velocity;
    return e;
}
Event keyUp(int pitch, int channel = 0) {
    Event e = keyDown(pitch, 0.0f, channel);
    e.type = Event::Type::noteOff;
    return e;
}

}  // namespace

TEST_CASE("A new engine works without any audio device") {
    EngineRig rig;
    CHECK_FALSE(rig.engine.transport().playing);
    CHECK(rig.engine.transport().tick == 0.0);
    CHECK(rig.engine.audioError().empty());
    CHECK(rig.engine.inputError().empty());
    CHECK(rig.engine.sampleRate() == 48000.0);
    CHECK(rig.engine.blockSize() == 256);
    CHECK(rig.engine.latencyMs() == 0.0);
    CHECK(rig.engine.dropouts() == 0);
    CHECK(constant(rig.run(1000).l, 0.0f));
    rig.engine.play();
    CHECK(rig.engine.transport().playing);          // at once, not only with the next block
    CHECK(constant(rig.run(kBeat).l, 0.0f));
    CHECK_THAT(rig.beat(), WithinAbs(1.0, 1.0e-6));
    CHECK_THAT(rig.engine.transport().seconds, WithinAbs(0.5, 1.0e-9));
}

TEST_CASE("Play, stop and return") {
    Project p = emptySong();
    addPart(p, "hold", {note(0, 64)});
    EngineRig rig(p);
    rig.engine.play();
    CHECK(constant(rig.run(kBeat).l, 0.125f));
    rig.engine.stop();
    CHECK_FALSE(rig.engine.transport().playing);
    CHECK_THAT(rig.beat(), WithinAbs(1.0, 1.0e-6));
    CHECK(rig.run(2000).l.back() == 0.0f);
    CHECK_THAT(rig.beat(), WithinAbs(1.0, 1.0e-6));

    rig.engine.play();                              // goes on from there; the note began earlier and stays silent
    CHECK(constant(rig.run(kBeat).l, 0.0f));
    rig.engine.play();                              // changes nothing
    rig.run(kBeat);
    CHECK_THAT(rig.beat(), WithinAbs(3.0, 1.0e-6));
    rig.engine.stopAndReturn();
    CHECK_THAT(rig.beat(), WithinAbs(1.0, 1.0e-6));

    rig.engine.playFrom(0);
    CHECK(constant(rig.run(500).l, 0.125f));
    rig.engine.setPosition(beatsToTicks(8));        // playback goes on there
    CHECK(rig.engine.transport().playing);
    CHECK_THAT(rig.beat(), WithinAbs(8.0, 1.0e-6));
    CHECK(rig.run(kBeat).l.back() == 0.0f);
    CHECK_THAT(rig.beat(), WithinAbs(9.0, 1.0e-6));
    rig.engine.stopAndReturn();
    CHECK_THAT(rig.beat(), WithinAbs(8.0, 1.0e-6));
    rig.engine.setPosition(-5);
    CHECK(rig.engine.transport().tick == 0.0);
}

TEST_CASE("The position is that of the sound which is heard") {
    Project p = emptySong();
    const auto t = addPart(p, "impulse", {note(2, 0.5)});
    addDevice(p, t, "latent", {{"frames", 6000}});
    EngineRig rig(p);
    CHECK_THAT(rig.engine.latencyMs(), WithinAbs(125.0, 1.0e-9));
    rig.engine.play();
    rig.run(3000);
    CHECK(rig.engine.transport().tick == 0.0);      // nothing has come out yet
    rig.run(3000);
    CHECK_THAT(rig.beat(), WithinAbs(0.0, 1.0e-6));
    const auto out = rig.run(2 * kBeat + 1);
    CHECK(hits(out.l) == std::vector<int>{2 * kBeat});
    CHECK_THAT(rig.beat(), WithinAbs(2.0, 1.0e-4));
}

TEST_CASE("The loop is followed by the position, and can be changed while playing") {
    Project p = emptySong();
    addPart(p, "impulse", {note(0, 0.5), note(4, 0.5), note(6, 0.5)});
    p.loop = {true, 0, beatsToTicks(4)};
    EngineRig rig(p);
    rig.engine.play();
    CHECK(hits(rig.run(10 * kBeat).l) == std::vector<int>{0, 4 * kBeat, 8 * kBeat});
    CHECK_THAT(rig.beat(), WithinAbs(2.0, 1.0e-6));
    rig.session([](Project& q) { q.loop = {true, 0, beatsToTicks(6)}; });
    CHECK(hits(rig.run(6 * kBeat).l) == std::vector<int>{2 * kBeat, 4 * kBeat});
    CHECK_THAT(rig.beat(), WithinAbs(2.0, 1.0e-6));
    rig.session([](Project& q) { q.loop.enabled = false; });
    CHECK(hits(rig.run(6 * kBeat).l) == std::vector<int>{2 * kBeat, 4 * kBeat});
    CHECK_THAT(rig.beat(), WithinAbs(8.0, 1.0e-6));
}

TEST_CASE("Edits do not interrupt what is playing") {
    Project p = emptySong();
    const auto a = addPart(p, "hold", {note(0, 64)}), b = addPart(p, "hold", {note(0, 64, 72)});
    EngineRig rig(p);
    rig.engine.play();
    CHECK(constant(rig.run(1000).l, 0.25f));
    // Another track gets notes, a device and a new neighbour; the tempo of the first one's sound never changes.
    rig.edit([&](Project& q) {
        q.editMidi(q.findTrack(b)->clips[0]->id, [](MidiContent& m) { m.notes.push_back(note(32, 1, 40)); });
        addDevice(q, b, "gain", {{"gain", 0.0}});
        addPart(q, "hold", {});
    });
    CHECK(constant(rig.run(5000).l, 0.25f));
    // Its own notes change as well: the one that sounds has been kept.
    rig.edit([&](Project& q) { q.editMidi(q.findTrack(a)->clips[0]->id, [](MidiContent& m) { m.notes.push_back(note(40, 1, 41)); }); });
    CHECK(constant(rig.run(5000).l, 0.25f));
    // A note that is taken away stops at once, and comes back with undo when it begins again.
    rig.edit([&](Project& q) { q.editMidi(q.findTrack(a)->clips[0]->id, [](MidiContent& m) { m.notes.clear(); }); });
    CHECK(constant(rig.run(5000).l, 0.125f));
    rig.document.undo();
    rig.engine.setPosition(0);
    CHECK(rig.run(3000).l.back() == 0.25f);
    CHECK(rig.problems.empty());
}

TEST_CASE("A tempo change while playing keeps the musical position") {
    Project p = emptySong();
    addPart(p, "impulse", {note(0, 0.5), note(4, 0.5)});
    EngineRig rig(p);
    rig.engine.play();
    rig.run(2 * kBeat);
    rig.edit([](Project& q) { q.tempo = {{0, 60.0, false}}; });
    CHECK_THAT(rig.beat(), WithinAbs(2.0, 1.0e-4));
    CHECK(hits(rig.run(5 * kBeat).l) == std::vector<int>{4 * kBeat});
    // The same while standing still: only the time changes.
    rig.engine.stop();
    const double beat = rig.beat();
    rig.edit([](Project& q) { q.tempo = {{0, 120.0, false}}; });
    CHECK_THAT(rig.beat(), WithinAbs(beat, 1.0e-9));
    CHECK_THAT(rig.engine.transport().seconds, WithinAbs(beat / 2.0, 1.0e-9));
    CHECK(rig.engine.transport().bpm == 120.0);
}

TEST_CASE("Another song starts from silence") {
    Project p = emptySong();
    addPart(p, "hold", {note(0, 64)});
    EngineRig rig(p);
    rig.engine.play();
    rig.run(5000);
    Project next = emptySong(90.0);
    const auto t = addPart(next, "impulse", {note(0, 1)});      // the same ids as in the song before
    rig.document.load(next);
    CHECK_FALSE(rig.engine.transport().playing);
    CHECK(rig.engine.transport().tick == 0.0);
    CHECK(rig.engine.transport().bpm == 90.0);
    const auto old = hits(rig.run(3000).l);         // the end of the old one is faded out quickly, so that it does not click
    CHECK((!old.empty() && old.back() < 300));
    CHECK(rig.engine.noteCounter(t) == 0);
    rig.engine.play();
    CHECK(hits(rig.run(3000).l) == std::vector<int>{0});
}

TEST_CASE("Meters, scope and note counters show what sounds") {
    Project p = emptySong();
    const auto a = addPart(p, "hold", {note(0, 1), note(1, 1), note(2, 1)});
    p.editTrack(a)->pan = -1.0;
    EngineRig rig(p);
    rig.engine.play();
    rig.run(2 * kBeat + 100);
    CHECK(rig.engine.noteCounter(a) == 3);
    const auto meter = rig.engine.meter(a), master = rig.engine.masterMeter();
    CHECK_THAT(meter.peakL, WithinAbs(0.125 * std::sqrt(2.0), 1.0e-4));
    CHECK(meter.peakR == 0.0f);
    CHECK_THAT(meter.rmsL, WithinAbs(0.125 * std::sqrt(2.0), 5.0e-3));
    CHECK_THAT(master.peakL, WithinAbs(0.125 * std::sqrt(2.0), 1.0e-4));
    CHECK(rig.engine.masterScope().written() >= static_cast<std::uint64_t>(2 * kBeat));
    std::vector<float> picture(500);
    rig.engine.masterScope().read(picture.data(), 500);
    CHECK_THAT(picture.back(), WithinAbs(0.125 * std::sqrt(0.5), 1.0e-5));
    rig.engine.stop();
    rig.run(48000);                                 // the peak falls by 24 dB per second
    CHECK_THAT(rig.engine.meter(a).peakL, WithinAbs(0.125 * std::sqrt(2.0) * std::pow(10.0, -24.0 / 20.0), 2.0e-3));
    CHECK(rig.engine.meter(TrackId(999)).peakL == 0.0f);
    CHECK(rig.engine.noteCounter(TrackId(999)) == 0);
}

TEST_CASE("Devices of the song can be asked about") {
    Project p = emptySong();
    const auto t = addPart(p, "hold", {note(0, 64)});
    const auto gain = addDevice(p, t, "gain", {{"gain", -6.0}});
    Device unknown;
    unknown.id = p.makeId<DeviceId>();
    unknown.type = "theremin";
    unknown.name = "Theremin";
    p.editTrack(t)->devices.emplace_back(unknown);
    EngineRig rig(p);
    CHECK(rig.engine.deviceStatus(gain).state == DeviceState::ready);
    REQUIRE(rig.engine.deviceParams(gain).size() == 1);
    CHECK(rig.engine.deviceParams(gain)[0].id == "gain");
    CHECK(rig.engine.paramValue(gain, "gain") == -6.0);
    CHECK(rig.engine.paramText(gain, "gain", -3.0) == "-3.0 dB");
    CHECK(rig.engine.paramText(gain, "nonsense", 1.0).empty());
    CHECK(rig.engine.paramValue(gain, "nonsense") == 0.0);
    CHECK(rig.engine.visuals(gain) != nullptr);
    CHECK(rig.engine.plugin(gain) == nullptr);
    CHECK(rig.engine.deviceStatus(unknown.id).state == DeviceState::missing);
    CHECK(rig.engine.deviceStatus(unknown.id).message.find("theremin") != std::string::npos);
    CHECK(rig.engine.deviceParams(unknown.id).empty());
    CHECK(rig.engine.visuals(unknown.id) == nullptr);
    CHECK(rig.engine.deviceStatus(DeviceId(999)).state == DeviceState::missing);
    // The song plays without the missing one.
    rig.engine.play();
    CHECK_THAT(rig.run(1000).l.back(), WithinAbs(0.125 * std::pow(10.0, -0.3), 1.0e-6));

    // The value that is shown is the automated one while a lane drives it.
    rig.edit([&](Project& q) {
        AutomationLane lane;
        lane.id = q.makeId<LaneId>();
        lane.target = {gain, "gain"};
        lane.points = {{0, -20.0}};
        q.editTrack(t)->automation.emplace_back(lane);
    });
    rig.run(1000);
    CHECK_THAT(rig.engine.paramValue(gain, "gain"), WithinAbs(-20.0, 1.0e-4));
    rig.edit([&](Project& q) { q.editTrack(t)->automation[0].edit().enabled = false; });
    CHECK(rig.engine.paramValue(gain, "gain") == -6.0);
    CHECK_THAT(rig.run(1000).l.back(), WithinAbs(0.125 * std::pow(10.0, -0.3), 1.0e-6));
}

TEST_CASE("Samples of devices are loaded in the background") {
    TempFolder folder;
    AudioData sample = AudioData::silence(1, 100, 48000.0);
    std::fill(sample.channels[0].begin(), sample.channels[0].end(), 0.5f);
    REQUIRE(writeAudioFile(sample, folder / "half.wav", "wav32"));

    Project p = emptySong();
    Media media;
    media.id = p.makeId<MediaId>();
    media.name = "half";
    media.file = (folder / "half.wav").getFullPathName().toStdString();
    const auto t = addPart(p, "hold", {note(0, 0.01)});
    const auto device = addDevice(p, t, "stateful", {}, {{"sample", media.id.str()}});
    EngineRig rig(p);
    std::vector<DeviceId> changed;
    const auto connection = rig.engine.deviceChanged.connect([&](DeviceId d) { changed.push_back(d); });
    CHECK(rig.engine.deviceStatus(device).state == DeviceState::loading);
    CHECK(constant(rig.run(500).l, 0.0f));
    CHECK(rig.engine.deviceStatus(device).state == DeviceState::missing);
    CHECK(rig.engine.deviceStatus(device).message == "sample not found");
    CHECK(changed == std::vector<DeviceId>{device});

    // The file is added to the song: the device notices by itself.
    rig.edit([&](Project& q) { q.media.push_back(media); });
    rig.engine.play();
    CHECK(rig.run(2000).l.back() == 0.5f);
    CHECK(rig.engine.deviceStatus(device).state == DeviceState::ready);
    CHECK(changed.size() == 2);

    // Another state, and back. The device keeps playing the old one until the new one is there.
    rig.edit([&](Project& q) { q.editDevice(device)->state = Cow<Json>(Json{{"level", 0.25}}); });
    CHECK(rig.run(2000).l.back() == 0.25f);
    rig.document.undo();
    CHECK(rig.run(2000).l.back() == 0.5f);
}

TEST_CASE("Removed devices come back with undo") {
    Project p = emptySong();
    const auto t = addPart(p, "hold", {note(0, 64)});
    const auto gain = addDevice(p, t, "gain", {{"gain", -20.0}});
    EngineRig rig(p);
    rig.engine.play();
    rig.run(3000);
    rig.edit([&](Project& q) { q.editTrack(t)->devices.pop_back(); });
    CHECK(rig.run(3000).l.back() == 0.125f);
    CHECK(rig.engine.deviceStatus(gain).state == DeviceState::missing);
    rig.document.undo();
    CHECK_THAT(rig.run(3000).l.back(), WithinAbs(0.0125, 1.0e-6));
    CHECK(rig.engine.deviceStatus(gain).state == DeviceState::ready);
    // Another device moves in front of it, and the instrument stays the same all the time.
    CHECK(rig.engine.noteCounter(t) == 1);
}

TEST_CASE("Keys play the focused track and armed tracks") {
    Project p = emptySong();
    const auto a = addPart(p, "hold", {}), b = addPart(p, "hold", {}), c = addPart(p, "hold", {});
    p.editTrack(b)->armed = true;
    p.editTrack(c)->armed = true;
    p.editTrack(c)->midiChannel = 5;
    p.editTrack(b)->pan = -1.0;
    EngineRig rig(p);
    rig.engine.setKeyboardFocus(a);
    CHECK(rig.engine.keyboardFocus() == a);
    rig.engine.midi().inject(keyDown(60));
    auto out = rig.run(500);                        // a in the middle, b on the left, not c
    CHECK(out.r.back() == 0.125f);
    CHECK_THAT(out.l.back(), WithinAbs(0.125 + 0.125 * std::sqrt(2.0), 1.0e-6));
    rig.engine.midi().inject(keyUp(60));
    CHECK(rig.run(500).l.back() == 0.0f);
    rig.engine.midi().inject(keyDown(60, 1.0f, 4));
    rig.run(500);
    CHECK(rig.engine.noteCounter(c) == 1);
    rig.engine.midi().inject(keyUp(60, 4));
    rig.run(500);

    // The keyboard is not followed: only armed tracks play.
    auto settings = rig.engine.settings();
    settings.followComputerKeyboard = false;
    rig.engine.setSettings(settings);
    rig.engine.midi().inject(keyDown(62));
    CHECK(rig.run(500).r.back() == 0.0f);
    CHECK(rig.engine.noteCounter(a) == 2);
    CHECK(rig.engine.noteCounter(b) == 3);
    // The track is disarmed while the key is down: its release still arrives.
    rig.session([&](Project& q) { q.editTrack(b)->armed = false; });
    rig.engine.midi().inject(keyUp(62));
    CHECK(rig.run(500).l.back() == 0.0f);
}

TEST_CASE("Notes can be tried out on any track") {
    Project p = emptySong();
    const auto a = addPart(p, "hold", {}), b = addPart(p, "hold", {});
    EngineRig rig(p);
    rig.engine.setKeyboardFocus(b);
    rig.engine.auditionNote(a, 60, 100, true);
    rig.engine.auditionNote(a, 64, 100, true);
    CHECK(rig.run(500).l.back() == 0.25f);
    CHECK(rig.engine.noteCounter(b) == 0);
    rig.engine.auditionNote(a, 60, 0, false);
    CHECK(rig.run(500).l.back() == 0.125f);
    rig.engine.auditionNotesOff();
    CHECK(rig.run(500).l.back() == 0.0f);
    rig.engine.auditionNote(a, 128, 100, true);     // no such key, no such track
    rig.engine.auditionNote(TrackId(999), 60, 100, true);
    rig.engine.auditionNote({}, 60, 100, true);
    CHECK(rig.run(500).l.back() == 0.0f);
}

TEST_CASE("Panic silences everything") {
    Project p = emptySong();
    const auto a = addPart(p, "hold", {note(0, 64)});
    EngineRig rig(p);
    rig.engine.setKeyboardFocus(a);
    rig.engine.midi().inject(keyDown(70));
    rig.engine.play();
    CHECK(rig.run(1000).l.back() == 0.25f);
    rig.engine.panic();
    CHECK(rig.run(1000).l.back() == 0.0f);
    CHECK(rig.engine.transport().playing);          // the song goes on with its next note
}

TEST_CASE("The metronome clicks on the beats of the meter") {
    Project p = emptySong();
    p.meters = {{0, 3, 4}, {beatsToTicks(3), 7, 8}};
    EngineRig rig(p);
    rig.engine.setSettings([&] { auto s = rig.engine.settings(); s.metronome = true; s.metronomeDb = 0.0; return s; }());
    rig.engine.play();
    const auto out = rig.run(7 * kBeat);
    // Three quarters, then seven eighths from beat 3, then the next bar at beat 6.5.
    const std::vector<std::pair<double, bool>> clicks = {{0, true}, {1, false}, {2, false}, {3, true}, {3.5, false}, {4, false}, {4.5, false}, {5, false}, {5.5, false}, {6, false}, {6.5, true}};
    for (std::size_t i = 0; i < clicks.size(); ++i) {
        const int at = static_cast<int>(clicks[i].first * kBeat);
        CHECK(peakBetween(out.l, std::max(0, at - 1500), at) < 0.01f);      // the one before has died away
        const float peak = peakBetween(out.l, at, at + 400);
        CHECK_THAT(peak, WithinAbs(clicks[i].second ? 1.0 : 0.65, 1.0e-6));
    }
    CHECK(out.l == out.r);
    CHECK(rig.engine.masterMeter().peakL == 0.0f);  // it is not part of the song
    // Off again, and quieter.
    rig.engine.setSettings([&] { auto s = rig.engine.settings(); s.metronome = false; return s; }());
    rig.engine.playFrom(0);
    CHECK(peakBetween(rig.run(kBeat).l, 0, kBeat) == 0.0f);
}

TEST_CASE("Clicks and notes stay together when the song has latency") {
    Project p = emptySong();
    addDevice(p, addPart(p, "impulse", {}), "latent", {{"frames", 5000}});
    EngineRig rig(p);
    rig.engine.setSettings([&] { auto s = rig.engine.settings(); s.metronome = true; return s; }());
    rig.engine.play();
    const auto out = rig.run(6000);
    CHECK(peakBetween(out.l, 0, 5000) == 0.0f);
    CHECK(peakBetween(out.l, 5000, 5400) > 0.1f);
}

TEST_CASE("Settings are limited to what makes sense") {
    EngineRig rig;
    EngineSettings s;
    s.metronomeDb = std::nan("");
    s.countInBars = 100;
    s.workerThreads = -7;
    rig.engine.setSettings(s);
    CHECK(rig.engine.settings().metronomeDb == -9.0);
    CHECK(rig.engine.settings().countInBars == 8);
    CHECK(rig.engine.settings().workerThreads == -1);
}

TEST_CASE("Starting inside long notes can be switched on") {
    Project p = emptySong();
    addPart(p, "hold", {note(0, 64)});
    EngineRig rig(p);
    rig.engine.playFrom(beatsToTicks(4));
    CHECK(rig.run(1000).l.back() == 0.0f);
    rig.engine.stop();
    rig.engine.setSettings([&] { auto s = rig.engine.settings(); s.chaseNotes = true; return s; }());
    rig.engine.playFrom(beatsToTicks(4));
    CHECK(rig.run(1000).l.back() == 0.125f);
}

TEST_CASE("Files can be heard outside of the song") {
    TempFolder folder;
    AudioData tone = AudioData::silence(2, 4800, 48000.0);
    for (int i = 0; i < 4800; ++i) {
        tone.channels[0][static_cast<std::size_t>(i)] = 0.5f;
        tone.channels[1][static_cast<std::size_t>(i)] = -0.25f;
    }
    REQUIRE(writeAudioFile(tone, folder / "tone.wav", "wav32"));
    EngineRig rig;
    CHECK_FALSE(rig.engine.isPreviewing());
    rig.engine.previewFile(folder / "tone.wav", 0.0);
    CHECK(rig.engine.isPreviewing());
    auto out = rig.run(6000);
    CHECK(out.l[2000] == 0.5f);
    CHECK(out.r[2000] == -0.25f);
    CHECK(static_cast<int>(hits(out.l).size()) == 4800);
    CHECK_FALSE(rig.engine.isPreviewing());

    rig.engine.previewFile(folder / "tone.wav", -6.0);
    CHECK_THAT(rig.run(1000).l[500], WithinAbs(0.5 * std::pow(10.0, -0.3), 1.0e-6));
    rig.engine.stopPreview();
    CHECK_FALSE(rig.engine.isPreviewing());
    CHECK(rig.run(1000).l.back() == 0.0f);          // after a short fade
    rig.engine.previewFile(folder / "missing.wav");
    rig.run(500);
    CHECK_FALSE(rig.engine.isPreviewing());
}
