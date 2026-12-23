// What a clip means as a pattern of steps, and the changes that the grid makes to it. Nothing here needs a window.
#include "core/Edit.h"
#include "devices/Device.h"
#include "devices/chip/ChipInstruments.h"
#include "music/Rhythm.h"
#include "ui/stepgrid/StepPattern.h"
#include "ui/stepgrid/StepRows.h"

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

using namespace bitlody;
using namespace bitlody::ui::stepgrid;

namespace {

constexpr Tick kStep = kTicks16th, kBar = 4 * kTicksPerBeat;

// A song with one instrument and one clip of a bar.
struct Song {
    Project p = Project::createEmpty();
    TrackId track;
    ClipId id;

    explicit Song(const char* instrument = "drums", Tick length = kBar) {
        track = *edit::addTrack(p, edit::NewTrack{});
        const DeviceSpec* spec = findDeviceSpec(instrument);
        REQUIRE(spec != nullptr);
        REQUIRE(edit::addDevice(p, track, makeDevice(*spec), [](const Device&) { return edit::DeviceRole::instrument; }));
        id = *edit::addMidiClip(p, track, 0, length);
    }
    const Clip& clip() const { return *p.findClip(id); }
    Clip& change() { return *p.editClip(id); }
    StepLayout layout(Tick step = kStep) const { return layoutOf(clip(), step); }
    const std::vector<Note>& notes() const { return clip().midi->notes; }

    void add(int pitch, Tick start, Tick length = kStep, int velocity = 100) {
        REQUIRE(edit::editNotes(p, id, [&](MidiContent& m) -> Result<void> {
            Note n;
            n.pitch = static_cast<std::uint8_t>(pitch);
            n.velocity = static_cast<std::uint8_t>(velocity);
            n.start = start;
            n.length = length;
            m.notes.push_back(n);
            return {};
        }));
    }
    template <class Fn>
    void edit(Fn&& fn) { REQUIRE(edit::editNotes(p, id, [&](MidiContent& m) { return fn(m); })); }

    StepRows rows(RowOptions options = {}) const { return readRows(p, *p.findTrack(track), clip(), options); }
    StepTable table(Tick step = kStep) const {
        StepTable t;
        const StepRows r = rows();
        t.build(clip(), layout(step), r.rowOfPitch, r.count());
        return t;
    }
    std::string row(int pitch, Tick step = kStep) const {
        const StepLayout l = layout(step);
        std::string out(static_cast<std::size_t>(l.columns()), '-');
        for (const auto& n : notes())
            if (n.pitch == pitch && l.columnOf(n.start) >= 0) out[static_cast<std::size_t>(l.columnOf(n.start))] = 'x';
        return out;
    }
};

std::string text(const std::vector<bool>& hits) {
    std::string out;
    for (const bool h : hits) out += h ? 'x' : '-';
    return out;
}

}  // namespace

TEST_CASE("the first step is where a clip begins to play its content") {
    Clip c;
    c.length = kBar;
    CHECK(layoutOf(c, kStep) == StepLayout{0, kBar, kStep});
    CHECK(layoutOf(c, kStep).columns() == 16);
    c.offset = 2 * kStep;                                       // cut off at the front
    CHECK(layoutOf(c, kStep) == StepLayout{2 * kStep, kBar, kStep});
    c.loop = true;
    c.loopLength = 8 * kStep;                                   // a loop is the whole pattern, wherever it starts
    CHECK(layoutOf(c, kStep) == StepLayout{0, 8 * kStep, kStep});
    CHECK(*contentAt(c, 0.0) == 2.0 * kStep);
    CHECK(*contentAt(c, 7.0 * kStep) == 1.0 * kStep);
    CHECK_FALSE(contentAt(c, static_cast<double>(kBar)));
    CHECK_FALSE(contentAt(c, -1.0));

    c.loop = false;
    c.offset = 0;
    c.length = kBar + 10;                                       // the rest of a step is one as well
    CHECK(layoutOf(c, kStep).columns() == 17);
    c.length = 0;
    CHECK(layoutOf(c, kStep).columns() == 0);
}

TEST_CASE("a note that comes a little early belongs to the step it is meant for") {
    const StepLayout l{0, kBar, kStep};
    CHECK(l.columnOf(0) == 0);
    CHECK(l.columnOf(kStep - 1) == 1);
    CHECK(l.columnOf(kStep - kStep / 8 + 1) == 1);
    CHECK(l.columnOf(kStep - kStep / 8) == 0);              // the last of eight repeats
    CHECK(l.columnOf(kStep + kStep / 2) == 1);
    CHECK(l.columnOf(kBar - 1) == 15);                          // there is no next one any more
    CHECK(l.columnOf(kBar) == -1);
    CHECK(l.columnOf(-1) == -1);
}

TEST_CASE("steps are as long as the notes ask for") {
    Song s;
    CHECK(bestStepSize(s.clip()).id == std::string("16"));      // nothing there: what everybody expects
    for (int i = 0; i < 16; ++i) s.add(36, i * kStep + (i % 3) * 8);
    CHECK(bestStepSize(s.clip()).id == std::string("16"));      // played by hand, a little beside the lines

    Song triplets;
    for (int i = 0; i < 12; ++i) triplets.add(36, i * kTicksPerBeat / 3);
    CHECK(bestStepSize(triplets.clip()).id == std::string("16t"));
    Song fast;
    for (int i = 0; i < 32; ++i) fast.add(42, i * kTicksPerBeat / 8);
    CHECK(bestStepSize(fast.clip()).id == std::string("32"));

    CHECK(stepSize("8t").ticks == 320);
    CHECK(stepSize("nonsense").id == std::string("16"));
    CHECK(stepSizes().size() == 6);
}

TEST_CASE("a step is lit once, and ends a longer note before it") {
    Song s;
    s.add(36, 0, 4 * kStep);
    s.edit([&](MidiContent& m) { return steps::put(m, s.layout(), 36, 2, {90}); });
    REQUIRE(s.notes().size() == 2);
    CHECK(s.notes()[0].length == 2 * kStep);
    CHECK(s.notes()[1].start == 2 * kStep);
    CHECK(s.notes()[1].length == kStep);
    CHECK(s.notes()[1].velocity == 90);
    s.edit([&](MidiContent& m) { return steps::put(m, s.layout(), 36, 2, {50}); });
    CHECK(s.notes().size() == 2);
    CHECK(s.notes()[1].velocity == 90);
    s.edit([&](MidiContent& m) { return steps::put(m, s.layout(), 36, 16, {50}); });      // outside
    s.edit([&](MidiContent& m) { return steps::put(m, s.layout(), 36, -1, {50}); });
    CHECK(s.notes().size() == 2);
    s.edit([&](MidiContent& m) { return steps::clear(m, s.layout(), 36, 2); });
    CHECK(s.row(36) == "x---------------");
}

TEST_CASE("a step holds all notes that begin in it") {
    Song s;
    s.add(36, 0, kStep, 100);
    s.add(36, 120, 60, 50);                                     // not in the middle by chance: an even repeat
    s.add(36, 2 * kStep + 40);
    s.add(38, 3 * kStep - 10);
    const StepRows rows = s.rows();
    const StepTable t = s.table();
    const Step* twice = t.find(rows.find(36), 0);
    REQUIRE(twice != nullptr);
    CHECK(twice->hits == 2);
    CHECK(twice->even);
    CHECK(twice->velocity == 100);
    int seen = 0;
    t.visitNotes(*twice, s.layout(), [&](const Note& n) { seen += n.velocity; });
    CHECK(seen == 150);
    const Step* late = t.find(rows.find(36), 2);
    REQUIRE(late != nullptr);
    CHECK(late->start == 2 * kStep + 40);
    CHECK(t.find(rows.find(38), 3) != nullptr);                 // early
    CHECK(t.find(rows.find(38), 2) == nullptr);
    CHECK(t.find(99, 0) == nullptr);

    s.add(36, 70, 20, 80);                                      // three, and not even any more
    const StepTable now = s.table();
    CHECK_FALSE(now.find(rows.find(36), 0)->even);
}

TEST_CASE("repeats divide a step, and one hit is the same note as before") {
    Song s;
    s.add(38, 4 * kStep, kStep, 77);
    const NoteId id = s.notes()[0].id;
    const auto repeat = [&](int count) { s.edit([&](MidiContent& m) { return steps::set(m, s.layout(), 38, 4, steps::Value::repeats, count); }); };
    repeat(3);
    REQUIRE(s.notes().size() == 3);
    CHECK(s.notes()[1].start == 4 * kStep + 80);
    CHECK(s.notes()[2].start == 4 * kStep + 160);
    CHECK(s.notes()[2].length == 80);
    CHECK(s.notes()[2].velocity == 77);
    CHECK(s.notes()[0].id == id);
    CHECK(s.notes()[1].id != s.notes()[2].id);
    const StepTable table = s.table();
    const Step* step = table.find(s.rows().find(38), 4);
    REQUIRE(step != nullptr);
    CHECK(step->hits == 3);
    CHECK(step->even);
    repeat(1);
    REQUIRE(s.notes().size() == 1);
    CHECK(s.notes()[0].id == id);
    CHECK(s.notes()[0].length == kStep);
    repeat(99);
    CHECK(s.notes().size() == static_cast<std::size_t>(steps::kMostRepeats));

    // Every count is recognised as even again, whatever the length of the step.
    for (const auto& size : stepSizes())
        for (int count = 2; count <= steps::kMostRepeats; ++count) {
            Song one;
            one.add(36, 0, size.ticks);
            one.edit([&](MidiContent& m) { return steps::set(m, one.layout(size.ticks), 36, 0, steps::Value::repeats, count); });
            const StepTable t = one.table(size.ticks);
            const Step* found = t.find(one.rows().find(36), 0);
            INFO(size.name << " x" << count);
            REQUIRE(found != nullptr);
            CHECK(found->hits == count);
            CHECK(found->even);
        }
}

TEST_CASE("velocity and chance go to all notes of a step") {
    Song s;
    s.add(36, 0);
    s.edit([&](MidiContent& m) { return steps::set(m, s.layout(), 36, 0, steps::Value::repeats, 2); });
    s.edit([&](MidiContent& m) { return steps::set(m, s.layout(), 36, 0, steps::Value::chance, 40); });
    s.edit([&](MidiContent& m) { return steps::set(m, s.layout(), 36, 0, steps::Value::velocity, 300); });
    REQUIRE(s.notes().size() == 2);
    for (const auto& n : s.notes()) {
        CHECK(n.chance == 40);
        CHECK(n.velocity == 127);
    }
    CHECK(steps::limited(steps::Value::velocity, 0) == 1);      // 0 would be a note off
    CHECK(steps::limited(steps::Value::chance, -3) == 0);
    CHECK(steps::standard(steps::Value::repeats) == 1);
}

TEST_CASE("rows can be filled, moved, cleared and copied") {
    Song s;
    s.add(42, 3 * kStep);
    s.edit([&](MidiContent& m) { return steps::fillRow(m, s.layout(), 42, 4, {}); });
    CHECK(s.row(42) == "x---x---x---x---");
    s.edit([&](MidiContent& m) { return steps::rotate(m, s.layout(), 42, -1); });
    CHECK(s.row(42) == "---x---x---x---x");
    s.edit([&](MidiContent& m) { return steps::rotate(m, s.layout(), 42, 3); });
    CHECK(s.row(42) == "--x---x---x---x-");
    const auto copied = steps::copyRow(*s.clip().midi, s.layout(), 42);
    s.edit([&](MidiContent& m) { return steps::pasteRow(m, s.layout(), 46, copied); });
    CHECK(s.row(46) == s.row(42));
    s.edit([&](MidiContent& m) { return steps::clearRow(m, s.layout(), 42); });
    CHECK(s.row(42) == "----------------");
    CHECK(s.row(46) == "--x---x---x---x-");

    // A humanised note keeps its distance to the line when it moves around.
    Song late;
    late.add(36, 15 * kStep + 25);
    late.edit([&](MidiContent& m) { return steps::rotate(m, late.layout(), -1, 1); });
    CHECK(late.notes()[0].start == 25);
}

TEST_CASE("what a clip does not play is left alone") {
    Song s("drums", 2 * kBar);
    for (int i = 0; i < 32; ++i) s.add(36, i * kStep);
    REQUIRE(edit::resizeClip(s.p, s.id, edit::Edge::end, kBar));
    s.edit([&](MidiContent& m) { return steps::clearRow(m, s.layout(), 36); });
    CHECK(s.notes().size() == 16);
    CHECK(s.notes()[0].start == kBar);
}

TEST_CASE("Euclidean figures are dealt out evenly") {
    CHECK(text(steps::figureOf({3, 8, 0})) == "x--x--x-");
    CHECK(text(steps::figureOf({5, 8, 0})) == "x-xx-xx-");
    CHECK(text(steps::figureOf({4, 16, 0})) == "x---x---x---x---");
    CHECK(text(steps::figureOf({3, 8, 1})) == "--x--x-x");
    CHECK(text(steps::figureOf({0, 4, 0})) == "----");
    CHECK(text(steps::figureOf({9, 4, 0})) == "xxxx");
    CHECK(steps::figureOf({2, 0, 0}).empty());
    // The command that AIs use has to give the same ones.
    for (int length = 1; length <= 32; ++length)
        for (int hits = 0; hits <= length; ++hits)
            for (const int turn : {0, 1, 5}) {
                INFO(hits << " in " << length << ", turned by " << turn);
                CHECK(text(steps::figureOf({hits, length, turn})) == text(music::euclid(hits, length, turn)));
            }

    Song s;
    s.edit([&](MidiContent& m) { return steps::euclid(m, s.layout(), 37, {3, 8, 0}, {80}); });
    CHECK(s.row(37) == "x--x--x-x--x--x-");
    CHECK(s.notes()[0].velocity == 80);
}

TEST_CASE("chance can be repeated: the same seed gives the same steps") {
    const auto hits = [](double density, std::uint32_t seed) {
        Song s("drums", 4 * kBar);
        s.edit([&](MidiContent& m) { return steps::randomise(m, s.layout(), 42, density, seed, {100}); });
        return s.row(42);
    };
    CHECK(hits(0.4, 7) == hits(0.4, 7));
    CHECK(hits(0.4, 7) != hits(0.4, 8));
    const auto count = [](const std::string& row) { return std::count(row.begin(), row.end(), 'x'); };
    std::int64_t few = 0, many = 0;
    for (std::uint32_t seed = 1; seed < 30; ++seed) {
        few += count(hits(0.2, seed));
        many += count(hits(0.65, seed));
    }
    CHECK(few > 0);
    CHECK(many > 2 * few);

    Song s;
    s.edit([&](MidiContent& m) { return steps::fillRow(m, s.layout(), 42, 1, {120}); });
    s.edit([&](MidiContent& m) { return steps::randomiseVelocity(m, s.layout(), 42, 24, 3); });
    int lowest = 127, highest = 0;
    for (const auto& n : s.notes()) {
        lowest = std::min<int>(lowest, n.velocity);
        highest = std::max<int>(highest, n.velocity);
    }
    CHECK(lowest >= 96);
    CHECK(lowest < 116);
    CHECK(highest <= 127);
}

TEST_CASE("a pattern gets longer and shorter without losing steps") {
    Song s;
    for (int i = 0; i < 16; i += 4) s.add(36, i * kStep);
    REQUIRE(steps::setLength(s.p, s.id, kBar / 2));
    CHECK(s.row(36) == "x---x---");
    REQUIRE(steps::setLength(s.p, s.id, kBar));
    CHECK(s.row(36) == "x---x---x---x---");
    REQUIRE(steps::doubleLength(s.p, s.id));
    CHECK(s.row(36) == "x---x---x---x---x---x---x---x---");
    CHECK(s.clip().length == 2 * kBar);

    // A looped clip: the loop is the pattern, and the clip only grows when it has to.
    Song looped;
    looped.add(36, 0);
    REQUIRE(edit::resizeClip(looped.p, looped.id, edit::Edge::end, 4 * kBar));
    REQUIRE(edit::setClipLoop(looped.p, looped.id, true, kBar));
    REQUIRE(steps::setLength(looped.p, looped.id, 2 * kBar));
    CHECK(looped.clip().length == 4 * kBar);
    CHECK(looped.clip().loopLength == 2 * kBar);
    REQUIRE(steps::setLength(looped.p, looped.id, 8 * kBar));
    CHECK(looped.clip().length == 8 * kBar);
    CHECK_FALSE(steps::setLength(looped.p, ClipId{9999}, kBar));
}

TEST_CASE("doubling replaces what was hidden behind the end") {
    Song s("drums", 2 * kBar);
    s.add(36, 0);
    s.add(38, kBar + 4 * kStep);                                // will be hidden
    REQUIRE(edit::resizeClip(s.p, s.id, edit::Edge::end, kBar));
    REQUIRE(steps::doubleLength(s.p, s.id));
    CHECK(s.row(36) == "x---------------x---------------");
    CHECK(s.row(38) == "--------------------------------");
}

// ---------------------------------------------------------------------------------------------- rows
TEST_CASE("a drum machine shows all of its pads, and the notes that no pad plays") {
    Song s;
    s.add(36, 0);
    s.add(77, 0);
    const StepRows rows = s.rows();
    CHECK(rows.kind == StepRows::Kind::drumMachine);
    REQUIRE(rows.count() == kDrumPads + 1);
    CHECK(rows[0].pitch == drumPads()[0].note);
    CHECK(rows[0].name == drumPads()[0].name);
    CHECK(rows[rows.count() - 1].pitch == 77);
    CHECK(rows[rows.count() - 1].pad == -1);
    CHECK(rows.find(36) == 0);
    CHECK(rows.find(20) == StepTable::kNoRow);
    CHECK(rows.find(-1) == StepTable::kNoRow);

    RowOptions chinese;
    chinese.chinese = true;
    CHECK(s.rows(chinese)[0].name == drumPads()[0].nameZh);
    RowOptions used;
    used.usedOnly = true;
    CHECK(s.rows(used).count() == 2);
    // Under the pointer nothing goes away when its last step does.
    const StepRows before = s.rows(used);
    s.edit([&](MidiContent& m) { return steps::clearRow(m, s.layout(), 36); });
    used.before = &before;
    CHECK(s.rows(used).count() == 2);
    // A proposal of an AI needs a row for everything in it.
    RowOptions proposed;
    proposed.also = {81, 200, -4};
    CHECK(s.rows(proposed).find(81) >= 0);
}

TEST_CASE("pads keep their own settings beside each other") {
    Song s;
    const DeviceId drums = s.p.findTrack(s.track)->devices[0]->id;
    setPad(s.p, drums, 0, "name", "Boom");
    setPad(s.p, drums, 0, "level", -6.0);
    setPad(s.p, drums, 1, "pan", 0.5);
    setPad(s.p, drums, 99, "pan", 0.5);                         // no such pad
    setPad(s.p, DeviceId{12345}, 0, "pan", 0.5);                // no such device
    const auto pads = drumPadSettings(*s.p.findDevice(drums)->state);
    CHECK(pads[0].name == "Boom");
    CHECK(pads[0].level == -6.0);
    CHECK(pads[1].pan == 0.5);
    CHECK(s.rows()[0].name == "Boom");

    // Written by its note in a file by somebody else: still the same pad.
    Json state = {{"pads", {{"36", {{"level", -3.0}}}}}};
    s.p.editDevice(drums)->state = Cow<Json>(state);
    setPad(s.p, drums, 0, "pan", -0.25);
    const auto again = drumPadSettings(*s.p.findDevice(drums)->state);
    CHECK(again[0].level == -3.0);
    CHECK(again[0].pan == -0.25);
}

TEST_CASE("melodic clips show their notes and the scale around them") {
    Song s("chip");
    s.p.key = {0, "major"};
    CHECK(s.rows().count() > 6);                                // empty: something to begin with
    s.add(60, 0);
    s.add(66, kStep);                                           // not in C major
    const StepRows rows = s.rows();
    CHECK(rows.kind == StepRows::Kind::melodic);
    CHECK(rows.find(60) >= 0);
    CHECK(rows.find(66) >= 0);                                  // what sounds is shown in any case
    CHECK(rows.find(61) == StepTable::kNoRow);
    CHECK(rows.find(62) >= 0);
    CHECK(rows.find(60) > rows.find(66));                       // high notes above
    CHECK(rows[rows.find(60)].root);
    CHECK(rows[rows.find(66)].black);
    RowOptions used;
    used.usedOnly = true;
    CHECK(s.rows(used).count() == 2);

    // The list does not grow around every new note.
    RowOptions sticky;
    sticky.before = &rows;
    s.add(67, 2 * kStep);
    CHECK(s.rows(sticky).count() == rows.count());

    // At both ends of what MIDI knows.
    Song extreme("chip");
    extreme.add(0, 0);
    extreme.add(127, 0);
    CHECK(extreme.rows().find(0) >= 0);
    CHECK(extreme.rows().find(127) >= 0);
}

TEST_CASE("the slices of a sampler are rows like pads") {
    Song s("sampler");
    CHECK(s.rows().kind == StepRows::Kind::melodic);
    const DeviceId sampler = s.p.findTrack(s.track)->devices[0]->id;
    Json state = {{"slices", {0.0, 0.25, 0.5, 0.75}}};
    s.p.editDevice(sampler)->state = Cow<Json>(state);
    const StepRows rows = s.rows();
    CHECK(rows.kind == StepRows::Kind::kit);
    CHECK(rows.count() == 4);
    CHECK(rows[0].pitch == 36);
    CHECK_FALSE(rows[0].name.empty());
}
