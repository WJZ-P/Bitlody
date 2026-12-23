#include "api/Session.h"

#include <juce_events/juce_events.h>

#include <catch_amalgamated.hpp>

#include <atomic>

using namespace bitlody;
using Catch::Approx;

namespace {

// A song with one track, and a controller to turn.
struct Rig {
    juce::ScopedJuceInitialiser_GUI init;
    Session session{[] { SessionOptions o; o.openAudioDevice = false; o.startServer = false; return o; }()};
    Document& doc = session.document();
    MidiMapper& mapper = session.midiMapper();
    TrackId track;
    std::atomic<int> reachedInstruments{0};

    Rig() {
        track = *doc.editWith<TrackId>({"Add"}, [](Project& p) -> Result<TrackId> {
            Track t;
            t.id = p.makeId<TrackId>();
            t.volumeDb = 0.0;
            p.tracks.emplace_back(t);
            return t.id;
        });
        session.engine().midi().setSink([this](const LiveMidi& m) { if (m.event.type == Event::Type::control) ++reachedInstruments; });
    }
    ~Rig() { session.engine().midi().setSink({}); }

    void turn(int controller, double value, int channel = 0) {
        Event e;
        e.type = Event::Type::control;
        e.pitch = static_cast<std::uint8_t>(controller);
        e.channel = static_cast<std::uint8_t>(channel);
        e.value = static_cast<float>(value);
        session.engine().midi().inject(e);
    }
    void pump(int ms = 20) { juce::MessageManager::getInstance()->runDispatchLoopUntil(ms); }
    const Track& strip() { return *doc.project().findTrack(track); }
    MidiMapper::Target target(const char* param) { return {track, {{}, param}}; }
};

}  // namespace

TEST_CASE("the next controller that moves gets the parameter") {
    Rig r;
    int notified = 0;
    const auto c = r.mapper.changed.connect([&] { ++notified; });
    r.mapper.learn(r.target("pan"));
    CHECK(r.mapper.learning() == r.target("pan"));
    r.turn(74, 0.5, 2);
    r.pump();
    CHECK_FALSE(r.mapper.learning());
    CHECK(notified >= 2);
    REQUIRE(r.doc.project().midiMap.size() == 1);
    CHECK(r.doc.project().midiMap[0].controller == 74);
    CHECK(r.doc.project().midiMap[0].channel == 3);
    CHECK(r.mapper.find(r.target("pan")) != nullptr);
    CHECK(r.reachedInstruments == 0);           // the movement was meant for learning

    REQUIRE(r.doc.undo());                      // a mapping is an edit like any other
    CHECK(r.doc.project().midiMap.empty());
    r.turn(74, 0.9, 2);
    r.pump();
    CHECK(r.strip().pan == 0.0);
    CHECK(r.reachedInstruments == 1);           // no longer mapped: instruments get it again
}

TEST_CASE("a knob takes over when it passes the value, without a jump") {
    Rig r;
    REQUIRE(r.mapper.map({"", 0, 10, r.track, {{}, "pan"}, 0.0, 1.0}));
    // The song has pan = 0, the middle; the hardware stands far left.
    r.turn(10, 0.1);
    r.pump();
    CHECK(r.strip().pan == 0.0);
    REQUIRE(r.mapper.waitingAt(r.target("pan")));
    CHECK(*r.mapper.waitingAt(r.target("pan")) == Approx(0.1));
    r.turn(10, 0.6);                            // passes the middle
    r.pump();
    CHECK(r.strip().pan == Approx(0.2));
    CHECK_FALSE(r.mapper.waitingAt(r.target("pan")));
    r.turn(10, 1.0);
    r.pump();
    CHECK(r.strip().pan == Approx(1.0));

    // Somebody else moves the parameter: the hardware has to come and get it again.
    REQUIRE(r.doc.edit({"Pan"}, [&](Project& p) -> Result<void> { p.editTrack(r.track)->pan = -1.0; return {}; }));
    r.turn(10, 0.95);
    r.pump();
    CHECK(r.strip().pan == -1.0);

    r.session.settings().set("midi.takeover", "jump");
    r.turn(10, 0.75);
    r.pump();
    CHECK(r.strip().pan == Approx(0.5));
}

TEST_CASE("one movement is one undo step") {
    Rig r;
    REQUIRE(r.mapper.map({"", 0, 7, r.track, {{}, "pan"}, 0.0, 1.0}));
    const auto steps = r.doc.history().size();
    for (int i = 0; i <= 20; ++i) {
        r.turn(7, 0.5 + i * 0.01);
        r.pump(2);
    }
    CHECK(r.strip().pan == Approx(0.4));
    CHECK(r.doc.history().size() == steps + 1);
    r.pump(900);                                // the hand rests
    r.turn(7, 0.8);
    r.pump();
    CHECK(r.doc.history().size() == steps + 2);
    REQUIRE(r.doc.undo());
    CHECK(r.strip().pan == Approx(0.4));
    REQUIRE(r.doc.undo());
    CHECK(r.strip().pan == 0.0);
}

TEST_CASE("pads switch with every hit, even when they are let go at once") {
    Rig r;
    REQUIRE(r.mapper.map({"", 0, 20, r.track, {{}, "mute"}, 0.0, 1.0}));
    r.turn(20, 1.0);
    r.turn(20, 0.0);                            // both before the message loop runs
    r.pump();
    CHECK(r.strip().mute);
    r.turn(20, 1.0);
    r.pump();
    CHECK_FALSE(r.strip().mute);
    r.turn(20, 0.0);
    r.pump();
    CHECK_FALSE(r.strip().mute);
}

TEST_CASE("mappings replace each other, can be inverted and follow what is deleted") {
    Rig r;
    REQUIRE(r.mapper.map({"", 1, 30, r.track, {{}, "pan"}, 0.0, 1.0}));
    REQUIRE(r.mapper.map({"", 1, 31, r.track, {{}, "pan"}, 1.0, 0.0}));      // another knob for the same thing
    REQUIRE(r.doc.project().midiMap.size() == 1);
    REQUIRE(r.mapper.map({"", 1, 31, r.track, {{}, "volume"}, 1.0, 0.0}));   // another thing for the same knob
    REQUIRE(r.doc.project().midiMap.size() == 1);
    CHECK(r.doc.project().midiMap[0].target.param == "volume");
    CHECK_FALSE(r.mapper.map({"", 1, 32, r.track, {{}, "nothing"}, 0.0, 1.0}));

    r.session.settings().set("midi.takeover", "jump");
    r.turn(31, 1.0);                            // inverted: fully up means silent
    r.pump();
    CHECK(r.strip().volumeDb <= kSilenceDb);

    REQUIRE(r.mapper.unmap(r.target("volume")));
    CHECK(r.doc.project().midiMap.empty());
    CHECK_FALSE(r.mapper.unmap(r.target("volume")));

    REQUIRE(r.mapper.map({"", 1, 31, r.track, {{}, "volume"}, 0.0, 1.0}));
    REQUIRE(r.doc.edit({"Remove"}, [](Project& p) -> Result<void> { p.tracks.clear(); return {}; }));
    CHECK(r.doc.project().midiMap.empty());
    r.turn(31, 0.3);
    r.pump();                                   // nothing to do, and nothing breaks
}
