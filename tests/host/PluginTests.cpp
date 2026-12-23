// Real VST3 plug-ins, loaded, played and asked through PluginHost. Their sources are in tests/plugins.
#include "Support.h"

#include <cstdint>
#include <optional>

using namespace bitlody;
using namespace bitlody::testing;
using Catch::Approx;

TEST_CASE("a plug-in that is not installed is reported with a way out") {
    PluginHost host({}, {});
    PluginRef ref;
    ref.format = "VST3";
    ref.name = "Ghost Reverb";
    ref.vendor = "Nobody";
    std::optional<Error> error;
    host.create(ref, 48000, 256, [&](auto r) { if (!r) error = r.error(); });
    REQUIRE(error.has_value());
    CHECK(error->code == "not_found");
    CHECK(error->message.find("Ghost Reverb") != std::string::npos);
    CHECK(error->message.find("Nobody") != std::string::npos);
    CHECK_FALSE(error->hint.empty());
}

#ifdef BITLODY_TEST_SYNTH

TEST_CASE("a synth plays the right note at the right time") {
    Bench bench;
    const auto synth = bench.load("BitlodyTestSynth");
    Audio audio(48000);
    play(*synth, audio, {noteOn(69, 1.0f, 1000), noteOff(69, 40000)});
    CHECK(audio.hertz(48000, 2000) == Approx(440.0).margin(0.05));
    CHECK(audio.peak() == Approx(0.5).margin(0.01));
    CHECK(audio.left == audio.right);
    for (int i = 0; i < 1000; ++i) REQUIRE(audio.left[static_cast<std::size_t>(i)] == 0.0f);
    CHECK(std::abs(audio.left[1010]) > 0.0f);
    CHECK(audio.peak(41000) == 0.0f);
    CHECK(synth->latency() == 0);
    CHECK(synth->tailSeconds() == Approx(0.25));

    SECTION("whatever the size of the blocks") {
        for (const int block : {1, 33, 256, 1000}) {
            synth->reset();
            Audio other(4000), same(4000);
            play(*synth, other, {noteOn(60, 1.0f, 777)}, block);
            synth->reset();
            play(*synth, same, {noteOn(60, 1.0f, 777)}, 256);
            CAPTURE(block);
            CHECK(other.left == same.left);
        }
    }
    SECTION("at another sample rate") {
        synth->prepare(96000, 512);
        Audio fast(48000);
        ProcessInfo info;
        info.sampleRate = 96000;
        play(*synth, fast, {noteOn(69, 1.0f)}, 512, info);
        CHECK(fast.hertz(96000, 2000) == Approx(440.0).margin(0.05));
    }
    SECTION("notes end for real, although this synth ignores the short message for it") {
        Audio held(2000);
        play(*synth, held, {noteOn(60, 1.0f), noteOn(64, 1.0f)});
        REQUIRE(held.peak(1500) > 0.5f);
        Event stop;
        SECTION("all notes off") { stop.type = Event::Type::allNotesOff; }
        SECTION("all sound off") { stop.type = Event::Type::allSoundOff; }
        play(*synth, held, {stop});
        CHECK(held.peak(1000) == 0.0f);
    }
    SECTION("reset silences at once") {
        Audio held(2000);
        play(*synth, held, {noteOn(60, 1.0f)});
        REQUIRE(held.peak(1500) > 0.4f);
        synth->reset();
        play(*synth, held);
        CHECK(held.peak() == 0.0f);
    }
}

TEST_CASE("the parameters of a VST3 plug-in are described, set and read") {
    Bench bench;
    const auto synth = bench.load("BitlodyTestSynth");
    std::vector<std::string> names;
    for (const auto& p : synth->params()) names.push_back(p.name);
    // Neither the meter nor the many hidden ones by which JUCE plug-ins receive MIDI controllers.
    CHECK(names == std::vector<std::string>{"Level", "Wave", "Tune", "Cutoff", "Hold", "Width", "Latency", "Probe", "Action", "Bypass"});
    const auto& wave = synth->params()[static_cast<std::size_t>(find(*synth, "Wave"))];
    CHECK(wave.group == "Tone");
    CHECK(synth->paramSteps(find(*synth, "Wave")) == std::vector<std::string>{"Sine", "Triangle", "Saw", "Square"});
    CHECK(synth->params()[static_cast<std::size_t>(find(*synth, "Hold"))].isToggle());
    CHECK(synth->params()[static_cast<std::size_t>(find(*synth, "Width"))].choices == std::vector<std::string>{"Mono", "Stereo"});
    CHECK(synth->params()[static_cast<std::size_t>(find(*synth, "Tune"))].unit == "st");
    CHECK(synth->params()[static_cast<std::size_t>(find(*synth, "Tune"))].def == Approx(0.5));
    CHECK(synth->paramValue(find(*synth, "Level")) == Approx(0.5));

    // The ids are what songs store. They must not depend on the instance.
    const auto again = bench.load("BitlodyTestSynth");
    for (std::size_t i = 0; i < names.size(); ++i) {
        CHECK(again->params()[i].id == synth->params()[i].id);
        CHECK(synth->paramIndex(synth->params()[i].id) == static_cast<int>(i));
    }

    CHECK(synth->paramText(find(*synth, "Cutoff"), 1.0) == "20.00 kHz");
    CHECK(synth->paramText(find(*synth, "Tune"), 0.75) == "6.00 st");
    CHECK(synth->paramText(find(*synth, "Wave"), 2.0 / 3.0) == "Saw");
    const auto cutoff = synth->paramFromText(find(*synth, "Cutoff"), "800 Hz");
    REQUIRE(cutoff.has_value());
    CHECK(synth->paramText(find(*synth, "Cutoff"), *cutoff) == "800.0 Hz");

    choose(*synth, "Tune", "12");
    choose(*synth, "Wave", "square");
    CHECK(synth->paramValue(find(*synth, "Tune")) == Approx(1.0));
    Audio audio(24000);
    play(*synth, audio, {noteOn(57, 1.0f)});
    CHECK(audio.hertz(48000, 2000) == Approx(440.0).margin(0.5));
    double square = 0.0;
    for (std::size_t i = 12000; i < 24000; ++i) square += audio.left[i] * audio.left[i];
    CHECK(std::sqrt(square / 12000.0) == Approx(0.5).margin(0.01));     // as loud on average as at its peak
}

TEST_CASE("the state of a plug-in survives saving and loading") {
    Bench bench;
    auto synth = bench.load("BitlodyTestSynth");
    set(*synth, "Level", 0.9);
    choose(*synth, "Wave", "Saw");
    choose(*synth, "Latency", "64");
    REQUIRE(playUntil(*synth, [&] { return synth->latency() == 64; }));
    const auto saved = synth->captureState();
    REQUIRE_FALSE(saved.empty());
    synth->reset();
    Audio before(2000);
    play(*synth, before, {noteOn(60, 1.0f)});
    synth.reset();

    const auto other = bench.load("BitlodyTestSynth");
    int edits = 0;
    const auto connection = other->edited.connect([&](int) { ++edits; });
    other->restoreState(saved);
    CHECK(other->paramValue(find(*other, "Level")) == Approx(0.9));
    CHECK(other->paramValue(find(*other, "Wave")) == Approx(2.0 / 3.0));
    REQUIRE(playUntil(*other, [&] { return other->latency() == 64; }));
    other->reset();
    Audio after(2000);
    play(*other, after, {noteOn(60, 1.0f)});
    CHECK(after.left == before.left);
    pump(100);
    CHECK(edits == 0);                      // loading a song is not something the user did
    CHECK(other->captureState() == saved);
    other->restoreState("bm90IGEgcHJlc2V0");
    CHECK(other->paramValue(find(*other, "Level")) == Approx(0.9));
}

TEST_CASE("a plug-in that changes its latency says so") {
    Bench bench;
    const auto synth = bench.load("BitlodyTestSynth");
    int changes = 0;
    const auto connection = synth->latencyChanged.connect([&] { ++changes; });
    choose(*synth, "Latency", "512");
    REQUIRE(playUntil(*synth, [&] { return changes > 0; }));
    CHECK(changes == 1);
    CHECK(synth->latency() == 512);
    synth->reset();
    Audio audio(2000);
    play(*synth, audio, {noteOn(60, 1.0f)});
    for (std::size_t i = 0; i < 512; ++i) REQUIRE(audio.left[i] == 0.0f);
    CHECK(std::abs(audio.left[512]) > 0.0f);
    synth->prepare(44100, 256);
    CHECK(synth->latency() == 512);
}

TEST_CASE("what the user does in the window of a plug-in is reported") {
    Bench bench;
    const auto synth = bench.load("BitlodyTestSynth");
    std::vector<int> edits;
    const auto connection = synth->edited.connect([&](int i) { edits.push_back(i); });
    pump(500);      // nobody has used it before
    const auto action = find(*synth, "Action");
    const auto act = [&](const char* what) {
        choose(*synth, "Action", "None");
        playUntil(*synth, [] { return true; });
        pump(100);
        edits.clear();
        choose(*synth, "Action", what);
        playUntil(*synth, [&] { return !edits.empty(); });
        pump(100);
        edits.erase(std::remove(edits.begin(), edits.end(), action), edits.end());
        return edits;
    };
    CHECK(act("Turn level") == std::vector<int>{find(*synth, "Level")});
    CHECK(synth->paramValue(find(*synth, "Level")) == Approx(0.75));
    CHECK(act("Change state") == std::vector<int>{-1});

    // A preset moves many knobs: each of them, or "everything" once.
    const auto many = act("Load preset");
    CHECK_FALSE(many.empty());
    CHECK(synth->paramValue(find(*synth, "Level")) == 0.0);
    CHECK(synth->paramValue(find(*synth, "Hold")) == 1.0);
}

TEST_CASE("a VST3 plug-in that misbehaves is muted and comes back") {
    Bench bench;
    const auto synth = bench.load("BitlodyTestSynth");
    Audio audio(1024);
    play(*synth, audio, {noteOn(60, 1.0f)});
    REQUIRE(audio.peak() > 0.4f);
    const auto muted = [&] { return synth->visuals.values[0].load(); };
    SECTION("numbers that are none") { choose(*synth, "Action", "Produce NaN"); }
    SECTION("exceptions") { choose(*synth, "Action", "Throw exception"); }
    REQUIRE(playUntil(*synth, [&] { return muted() > 0.0f; }));
    CHECK(muted() == 1.0f);
    for (int i = 0; i < 4; ++i) play(*synth, audio);
    play(*synth, audio, {noteOn(60, 1.0f)});
    CHECK(audio.peak() > 0.4f);
    CHECK(muted() == 1.0f);
}

TEST_CASE("an effect with a sidechain hears the other track") {
    Bench bench;
    const auto gain = bench.load("BitlodyTestGain");
    choose(*gain, "Gain", "-6");
    choose(*gain, "Duck", "100");
    std::vector<float> side(256);
    for (std::size_t i = 0; i < side.size(); ++i) side[i] = static_cast<float>(i) / 256.0f;
    ProcessInfo info;
    info.sidechainL = info.sidechainR = side.data();
    const auto run = [&] {
        Audio audio(256, 0.8f);
        play(*gain, audio, {}, 256, info);
        return audio;
    };
    const float level = 0.8f * std::pow(10.0f, -6.0f / 20.0f);
    CHECK(run().left[128] == Approx(level).margin(0.001));
    gain->setState(Json{{"sidechain", "t2"}}, {});
    run();
    const auto ducked = run();
    CHECK(ducked.left[0] == Approx(level).margin(0.001));
    CHECK(ducked.left[128] == Approx(level * 0.5f).margin(0.001));
    CHECK(ducked.right[192] == Approx(level * 0.25f).margin(0.001));
    gain->setState(Json::object(), {});
    run();
    CHECK(run().left[128] == Approx(level).margin(0.001));
}

TEST_CASE("a VST3 plug-in knows where the song is") {
    Bench bench;
    const auto synth = bench.load("BitlodyTestSynth");
    PluginTimeline timeline;
    timeline.meterNum = 7;
    timeline.meterDen = 8;
    timeline.barStart = 14.0;
    timeline.looping = true;
    timeline.loopStart = 14.0;
    timeline.loopEnd = 21.0;
    ProcessInfo info;
    info.bpm = 90.0;
    info.beat = 15.0;
    info.playing = true;
    const auto ask = [&](const char* what) {
        choose(*synth, "Probe", what);
        Audio audio(256);
        info.beat = 15.0;
        for (int i = 0; i < 2; ++i) {
            synth->setTimeline(timeline);
            play(*synth, audio, {}, 256, info);
            info.beat += 256 * info.bpm / (60.0 * info.sampleRate);
        }
        return static_cast<double>(audio.left[200]) * 1000.0;
    };
    CHECK(ask("Beat") == Approx(15.008).margin(0.001));
    CHECK(ask("Tempo") == Approx(90.0).margin(0.01));
    CHECK(ask("Playing") == Approx(1.0).margin(0.01));
    CHECK(ask("Meter") == Approx(708.0).margin(0.01));
    CHECK(ask("Bar start") == Approx(14.0).margin(0.01));
    CHECK(ask("Loop end") == Approx(21.0).margin(0.01));
    CHECK(ask("Seconds") == Approx(10.0 + 256.0 / 48000.0).margin(0.002));
    CHECK(ask("Offline") == Approx(0.0).margin(0.01));
    synth->setOffline(true);
    synth->prepare(48000, 256);
    info.offline = true;
    CHECK(ask("Offline") == Approx(1.0).margin(0.01));
}

TEST_CASE("process() of a VST3 plug-in does not allocate once it is warm") {
    Bench bench;
    const auto synth = bench.load("BitlodyTestSynth");
    const auto level = find(*synth, "Level");
    std::vector<float> left(256), right(256);
    EventBuffer events;
    ProcessInfo info;
    info.frames = 256;
    info.playing = true;
    const auto block = [&](int i) {
        events.clear();
        events.add(i % 2 == 0 ? noteOn(60, 1.0f, 10, 1) : noteOff(60, 10, 1));
        Event bend;
        bend.type = Event::Type::pitchBend;
        bend.value = 0.1f;
        events.add(bend);
        synth->setParam(level, static_cast<float>(i % 10) / 10.0f);
        synth->process(info, events, left.data(), right.data());
        info.beat += 0.01;
    };
    for (int i = 0; i < 20; ++i) block(i);
    const NoHeapScope guard;
    for (int i = 0; i < 200; ++i) block(i);
    CHECK(guard.count() == 0);
}

TEST_CASE("a running plug-in does not need the host that made it") {
    std::unique_ptr<PluginProcessor> synth;
    {
        Bench bench;
        synth = bench.load("BitlodyTestSynth");
        // This one is asked for, but the host is gone before it is there.
        PluginRef ref;
        ref.name = "BitlodyTestGain";
        ref.format = "VST3";
        bench.host->create(ref, 48000, 256, [](auto) { FAIL_CHECK("called after the end of the host"); });
    }
    pump(50);
    Audio audio(4800);
    play(*synth, audio, {noteOn(69, 1.0f)});
    CHECK(audio.hertz(48000, 1000) == Approx(440.0).margin(1.0));
}

#endif
