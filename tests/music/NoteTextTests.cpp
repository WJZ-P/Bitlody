#include "music/Drums.h"
#include "music/Generate.h"
#include "music/Harmony.h"
#include "music/NoteText.h"
#include "music/Rhythm.h"

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <cstdint>
#include <random>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using namespace bitlody;
using namespace bitlody::music;

namespace {

constexpr Tick kBar = 4 * kTicksPerBeat, kEighth = kTicksPerBeat / 2;

NotePlace placeIn(int num = 4, int den = 4) {
    NotePlace p;
    p.tempo = TempoMap({{}}, {{0, num, den}});
    p.key = {9, "minor"};
    return p;
}

NotePlace drumsIn(int num = 4, int den = 4) {
    auto p = placeIn(num, den);
    p.drums = true;
    return p;
}

NotePlace atBar(NotePlace p, int bar) {
    p.origin = p.first = p.tempo.barStart(bar - 1);
    return p;
}

NoteText read(const std::string& text, const NotePlace& place = placeIn()) {
    INFO(text);
    auto r = parseNoteText(text, place);
    INFO((r ? std::string() : r.error().message));
    REQUIRE(r);
    REQUIRE(r->notes.size() == r->slack.size());
    REQUIRE(std::is_sorted(r->notes.begin(), r->notes.end(), noteOrder));
    return *r;
}

std::string problems(const std::string& text, const NotePlace& place = placeIn()) {
    INFO(text);
    const auto r = parseNoteText(text, place);
    REQUIRE_FALSE(r);
    CHECK(r.error().code == "invalid_params");
    CHECK_FALSE(r.error().hint.empty());
    return r.error().message;
}

using Plain = std::tuple<Tick, int, Tick, int, int, bool>;          // start, pitch, length, velocity, chance, muted
Plain plain(const Note& n) { return {n.start, n.pitch, n.length, n.velocity, n.chance, n.muted}; }
std::vector<Plain> plain(const std::vector<Note>& notes) {
    std::vector<Plain> out;
    for (const auto& n : notes) out.push_back(plain(n));
    std::sort(out.begin(), out.end());
    return out;
}
Plain note(double beat, int pitch, double beats, int velocity = 100, int chance = 100, bool muted = false) {
    return {static_cast<Tick>(beat * kTicksPerBeat + 0.5), pitch, static_cast<Tick>(beats * kTicksPerBeat + 0.5), velocity, chance, muted};
}
using Notes = std::vector<Plain>;

// Where hits are, in sixteenths.
std::vector<int> steps(const std::vector<Note>& notes, int pitch) {
    std::vector<int> out;
    for (const auto& n : notes)
        if (n.pitch == pitch) out.push_back(static_cast<int>(n.start / kTicks16th));
    return out;
}

MidiContent content(std::vector<Note> notes) {
    MidiContent c;
    c.notes = std::move(notes);
    std::uint32_t id = 0;
    for (auto& n : c.notes) n.id = NoteId{++id};
    return c;
}

Note make(Tick start, int pitch, Tick length, int velocity = 100) {
    Note n;
    n.start = start;
    n.pitch = static_cast<std::uint8_t>(pitch);
    n.length = length;
    n.velocity = static_cast<std::uint8_t>(velocity);
    return n;
}

}  // namespace

// ------------------------------------------------------------------------------------------ reading
TEST_CASE("a line of notes: lengths, rests, ties and chords") {
    CHECK(plain(read("bass/8: A1 A1 A2 A1:2 G1 - C2").notes) == Notes{note(0, 33, 0.5), note(0.5, 33, 0.5), note(1, 45, 0.5), note(1.5, 33, 1), note(2.5, 31, 0.5), note(3.5, 36, 0.5)});
    CHECK(plain(read("lead/4: F#3 Bb5 C-1 G9").notes) == Notes{note(0, 54, 1), note(1, 82, 1), note(2, 0, 1), note(3, 127, 1)});
    CHECK(plain(read("lead/4: C4 _ - D4 | _:2 E4 _").notes) == Notes{note(0, 60, 2), note(3, 62, 3), note(6, 64, 2)});
    CHECK(plain(read("pad/2: A3+C4+E4 G3+B3 | -").notes) == Notes{note(0, 57, 2), note(0, 60, 2), note(0, 64, 2), note(2, 55, 2), note(2, 59, 2)});
    CHECK(plain(read("lead/4: C4:1.5 D4:.5 E4:2").notes) == Notes{note(0, 60, 1.5), note(1.5, 62, 0.5), note(2, 64, 2)});
    // A single rest or tie is a whole bar of it, on any grid.
    CHECK(plain(read("pad/8: C4:8 | _ | - | D4:8").notes) == Notes{note(0, 60, 8), note(12, 62, 4)});
    // Repeated pitches in a chord are one note.
    CHECK(read("pad/1: C4+C4+E4").notes.size() == 2);
    CHECK(read("pad/1: C4,E4,G4").notes.size() == 3);
}

TEST_CASE("groups share the time of their steps") {
    CHECK(plain(read("lead/8: [G4 A4 B4]:2 D5:6").notes) == Notes{note(0, 67, 1.0 / 3), note(1.0 / 3, 69, 1.0 / 3), note(2.0 / 3, 71, 1.0 / 3), note(1, 74, 3)});
    CHECK(plain(read("lead/4: [C4:2 D4] E4 [F4 [G4 A4]] -").notes) ==
          Notes{note(0, 60, 2.0 / 3), note(2.0 / 3, 62, 1.0 / 3), note(1, 64, 1), note(2, 65, 0.5), note(2.5, 67, 0.25), note(2.75, 69, 0.25)});
    // Parts that do not divide evenly still fill the whole.
    const auto seven = read("lead/4: [C4 C4 C4 C4 C4 C4 C4] D4:3").notes;
    REQUIRE(seven.size() == 8);
    for (std::size_t i = 1; i < 8; ++i) CHECK(seven[i].start == seven[i - 1].end());
    CHECK(seven[7].start == kTicksPerBeat);
    // Marks behind a group count for everything in it.
    const auto marked = read("lead/4: [C4 D4!]v40 [E4 F4]p50 -:2").notes;
    CHECK(marked[0].velocity == 40);
    CHECK(marked[1].velocity == 118);
    CHECK(marked[2].chance == 50);
    CHECK(marked[3].chance == 50);
}

TEST_CASE("velocities, chances and muted notes") {
    CHECK(plain(read("lead/4: C4! D4? E4v87 F4p50m").notes) == Notes{note(0, 60, 1, 118), note(1, 62, 1, 64), note(2, 64, 1, 87), note(3, 65, 1, 100, 50, true)});
    // Marks and lengths come in any order, and the last mark of a chord is for all without one.
    CHECK(plain(read("lead/2: C4:1! C4+E4v50+G4v90").notes) == Notes{note(0, 60, 2, 118), note(2, 60, 2, 90), note(2, 64, 2, 50), note(2, 67, 2, 90)});
    CHECK(plain(read("lead/4 v70: C4 D4! E4 -").notes) == Notes{note(0, 60, 1, 70), note(1, 62, 1, 118), note(2, 64, 1, 70)});
    CHECK(plain(read("lead v70: C4 D4 E4 -").notes).front() == note(0, 60, 1, 70));
}

TEST_CASE("bars are those of the song") {
    auto place = atBar(placeIn(), 9);
    CHECK(read("lead/1: C4 | D4", place).notes[1].start == kBar);
    CHECK(read("lead/1@9: C4", place).notes[0].start == 0);
    CHECK(read("lead/1@12: C4", place).notes[0].start == 3 * kBar);
    // A trimmed clip: bar 9 is still where it is in the song.
    place.origin -= kBar / 2;
    CHECK(read("lead/1@9: C4", place).notes[0].start == kBar / 2);
    CHECK(read("lead/1: C4", place).notes[0].start == kBar / 2);

    // Bars of changing length.
    NotePlace mixed = placeIn();
    mixed.tempo = TempoMap({{}}, {{0, 4, 4}, {kBar, 7, 8}, {kBar + 7 * kEighth, 3, 4}});
    CHECK(plain(read("lead/8: C4:8 | D4:7 | E4:6", mixed).notes) == Notes{note(0, 60, 4), note(4, 62, 3.5), note(7.5, 64, 3)});
}

TEST_CASE("repeated bars") {
    CHECK(read("lead/1: C4 | % | D4 | %x3").notes.size() == 6);
    CHECK(steps(read("lead/1: C4 | %x2 | D4").notes, 60) == std::vector<int>{0, 16, 32});
    CHECK(read("lead/2: C4 D4 | %").spans[0].end == 2 * kBar);
    // A tie into the bar is repeated as well.
    CHECK(plain(read("lead/4: C4:4 | _:2 D4:2 | %").notes) == Notes{note(0, 60, 6), note(6, 62, 4), note(10, 62, 2)});
}

TEST_CASE("a voice goes on in the next line of its name") {
    CHECK(plain(read("lead/2: C4 D4\nother/1: A2 | -\nlead/8@2: _:4 E4:4").notes) == Notes{note(0, 45, 4), note(0, 60, 2), note(2, 62, 4), note(6, 64, 2)});
    CHECK(plain(read("lead/1: C4\nlead/1@2: _\nlead/2@3: _ D4").notes) == Notes{note(0, 60, 10), note(10, 62, 2)});
    // What rings on from before the text belongs to the clip, not to the text.
    CHECK(plain(read("lead/2: _ D4").notes) == Notes{note(2, 62, 2)});
    // A gap ends the note.
    CHECK(plain(read("lead/1: C4\nlead/2@3: _ D4").notes) == Notes{note(0, 60, 4), note(10, 62, 2)});
}

TEST_CASE("drum lines have one character per step") {
    const auto beat = read("kick/16: X--- x--- g--- 5-x-\nhat/8: x-x- xxxx\nF#2/4:x-xx");
    CHECK(steps(beat.notes, drum::kick) == std::vector<int>{0, 4, 8, 12, 14});
    CHECK(std::get<3>(plain(beat.notes)[0]) == 118);
    CHECK(steps(beat.notes, drum::hat) == std::vector<int>{0, 0, 4, 8, 8, 10, 12, 12, 14});
    std::vector<int> levels;
    for (const auto& n : beat.notes)
        if (n.pitch == drum::kick) levels.push_back(n.velocity);
    CHECK(levels == std::vector<int>{118, 100, 48, 70, 100});

    // A hit lasts a sixteenth or one step, whichever is shorter, unless the text says otherwise.
    CHECK(plain(read("kick/4: x-x_").notes) == Notes{note(0, 36, 0.25), note(2, 36, 2)});
    CHECK(read("kick/32: x------- -------- -------- --------").notes[0].length == 120);
    CHECK(plain(read("crash/4: x:2 -:2").notes) == Notes{note(0, 49, 2)});
    CHECK(plain(read("crash/1: x | _").notes) == Notes{note(0, 49, 8)});

    // Tokens, groups and signs can be mixed.
    CHECK(plain(read("snare/16: -:4 xv93 --- [xxx]--- x?p50 -:3").notes) ==
          Notes{note(1, 38, 0.25, 93), note(2, 38, 1.0 / 12), note(2 + 1.0 / 12, 38, 1.0 / 12), note(2 + 2.0 / 12, 38, 1.0 / 12), note(3, 38, 0.25, 64, 50)});
    CHECK(plain(read("snare/8: 5m:2 gp20:2 X:2 9:2").notes) ==
          Notes{note(0, 38, 1, 70, 100, true), note(1, 38, 1, 48, 20), note(2, 38, 1, 118), note(3, 38, 1, 126)});

    // Other names, and an open hat on the hat line.
    CHECK(read("BD/4: x---").notes[0].pitch == 36);
    CHECK(read("Hi-Hat/4: xoxO").notes[1].pitch == drum::openHat);
    CHECK(read("Hi-Hat/4: xoxO").notes[3].velocity == 118);
    CHECK(read("\xE5\x86\x9B\xE9\xBC\x93/4: -x-x").notes[0].pitch == 38);
    // A drum name with pitches behind it is a melody.
    CHECK(plain(read("bell/4: C5 E5 G5 -").notes) == Notes{note(0, 72, 1), note(1, 76, 1), note(2, 79, 1)});
    CHECK(read("tom1/4: g5-4").notes.size() == 3);
}

TEST_CASE("chord lines are voiced") {
    const auto text = read("chords/2: Am F | C G/B");
    REQUIRE(text.notes.size() >= 12);
    for (std::size_t i = 0; i < 3; ++i) CHECK((text.notes[i].pitch % 12 == 9 || text.notes[i].pitch % 12 == 0 || text.notes[i].pitch % 12 == 4));
    CHECK(text.notes.back().end() == 2 * kBar);
    REQUIRE(text.remarks.size() == 1);
    CHECK(text.remarks[0].find("chords: Am = ") == 0);
    CHECK(text.remarks[0].find("G/B = B") != std::string::npos);

    // Without a grid the chords of a bar share it. Marks, rests and ties work as in every line.
    const auto shared = read("chords: Am! | F G | C . . Em | N.C. | Dm | _");
    std::vector<std::pair<Tick, Tick>> spans;
    for (const auto& n : shared.notes)
        if (spans.empty() || spans.back().first != n.start) spans.emplace_back(n.start, n.length);
    CHECK(spans == std::vector<std::pair<Tick, Tick>>{{0, kBar}, {kBar, kBar / 2}, {kBar * 3 / 2, kBar / 2}, {2 * kBar, kBar / 4}, {2 * kBar + kBar * 3 / 4, kBar / 4}, {4 * kBar, 2 * kBar}});
    CHECK(shared.notes[0].velocity == 118);

    // Degrees of the key, and a velocity behind a seventh.
    CHECK(read("chords/1: iv7v90").notes[0].velocity == 90);
    CHECK(read("chords/1: iv7v90").notes.size() == 4);
    CHECK(read("Chord line/1: V7/iv").notes.size() == 4);
    // Stacks of notes need no voicing.
    CHECK(plain(read("chords/1: A3+C4+E4").notes) == Notes{note(0, 57, 4), note(0, 60, 4), note(0, 64, 4)});
}

TEST_CASE("single notes at a place") {
    auto place = atBar(placeIn(), 5);
    CHECK(plain(read("@5:2.5 C4:0.5 D4 E4:1", place).notes) == Notes{note(1.5, 60, 0.5), note(2, 62, 0.25), note(2.25, 64, 1)});
    CHECK(plain(read("@6 C4+E4!:4", place).notes) == Notes{note(4, 60, 4, 118), note(4, 64, 4, 118)});
    CHECK(plain(read("+4.75 kick\n+0 snarev90:1", place).notes) == Notes{note(0, 38, 1, 90), note(4.75, 36, 0.25)});
    CHECK(plain(read("@5 C4:2 -:1 D4:20", place).notes) == Notes{note(0, 60, 2), note(3, 62, 20)});
    // Beats are counted in the unit of the meter, like in the position display; lengths are quarter notes.
    CHECK(plain(read("@2:6 C4:0.5", placeIn(6, 8)).notes) == Notes{note(5.5, 60, 0.5)});
    // Exact to the tick.
    CHECK(read("@5:1.001042 C4:0.001", place).notes[0].start == 1);
    CHECK(read("@5:1.001042 C4:0.001", place).notes[0].length == 1);
}

TEST_CASE("a grid that is not given is found") {
    const auto text = read("piano: C4 D4 E4 F4 | G4:2 A4:2");
    CHECK(text.notes[1].start == kTicksPerBeat);
    REQUIRE(text.remarks.size() == 1);
    CHECK(text.remarks[0] == "piano: no grid given, read as /4");
    CHECK(steps(read("kick: x---x---x---x---").notes, 36) == std::vector<int>{0, 4, 8, 12});
    CHECK(read("piano: C4 D4 E4", placeIn(3, 4)).notes[2].start == 2 * kTicksPerBeat);
    CHECK(read("lead: A4 B4 C5 A4 B4 C5 A4 B4 C5 A4 B4 C5").notes[1].start == 320);
    // Lines without a name or grid.
    CHECK(plain(read("C4 D4 E4 F4").notes) == Notes{note(0, 60, 1), note(1, 62, 1), note(2, 64, 1), note(3, 65, 1)});
    CHECK(read("C4:3 D4 | [E4 F4] G4:3").notes.size() == 5);
    CHECK(read("C4+E4+G4:4").notes.size() == 3);
    CHECK(read("- C4 - D4").notes.size() == 2);
}

TEST_CASE("forgiving about form") {
    const auto expected = plain(read("bass/8: A1! A1 A2 A1:2 G1 A1 C2 | %").notes);
    for (const std::string text : {"bass/8: | A1! A1 A2 A1:2 G1 A1 C2 | % |", "bass/8:A1! A1 A2 A1:2 G1 A1 C2|%", "bass/8: A1! A1 A2 A1:2 G1 A1 C2 | %   // the riff\r\n", "```\nbass/8: A1! A1 A2 A1:2 G1 A1 C2 | %\n```",
                                   "# Bass\n\nbass/8:\tA1! A1 A2 A1:2 G1 A1 C2 || %x1", "bass/8\xEF\xBC\x9A""A1\xEF\xBC\x81 A1 A2 A1:2 G1 A1 C2 \xEF\xBD\x9C %", "bass @1 /8: a1! a1, a2, a1:2 g1 a1 c2 | %", "bars: 2\nbass/8: A1! A1 A2 A1:2 G1 A1 C2 | %"})
        CHECK(plain(read(text).notes) == expected);
    CHECK(plain(read("lead/4: C4 . r R:1").notes) == Notes{note(0, 60, 1)});
    CHECK(plain(read("lead/4: C4 \xE2\x80\x93 \xE2\x80\x94 D\xE2\x99\xAF""4").notes) == Notes{note(0, 60, 1), note(3, 63, 1)});
}

TEST_CASE("voices of different length are worth a remark") {
    CHECK(read("a/1: C4 | D4\nb/1: C3").remarks == std::vector<std::string>{"a ends with bar 2, b with bar 1"});
    CHECK(read("a/1: C4 | D4\nb/1: C3\nb/1@2: C3\nkick/4: xxxx").remarks.empty());
}

// ------------------------------------------------------------------------------------------- errors
TEST_CASE("errors say where, what and how to put it right") {
    const std::vector<std::pair<std::string, std::string>> cases = {
        {"hat/16: x-x- x-x- x-x- x-x", "line 1 (hat), bar 1: 15 steps, a 4/4 bar at /16 has 16 (add 1): x-x- x-x- x-x- x-x"},
        {"lead/8: C4:8 | C4:4 D4:4.5", "line 1 (lead), bar 2: 8.5 steps, a 4/4 bar at /8 has 8 (remove 0.5): C4:4 D4:4.5"},
        {"kick/1: x\nlead/8@3: C4 E", "line 2 (lead), bar 3, column 14: \"E\" needs an octave: write E4 (C4 = middle C = 60)"},
        {"lead/8: H4:8", "line 1 (lead), bar 1, column 9: \"H4\" is not a note; write letter, # or b, and octave, e.g. F#4 (or - for a rest)"},
        {"lead/4: Am C4:3", "line 1 (lead), bar 1, column 9: \"Am\" is a chord symbol: put symbols on a \"chords\" line, or write the notes, e.g. A3+C4+E4"},
        {"lead/4: C4 G12 -:2", "line 1 (lead), bar 1, column 12: \"G12\" is out of range; notes go from C-1 to G9"},
        {"lead/4: C4x -:3", "line 1 (lead), bar 1, column 9: \"C4x\" has \"x\" after the note; write a length like :2, or ! ? v87 p50 m"},
        {"lead/4: C4v128 -:3", "line 1 (lead), bar 1, column 9: \"C4v128\" has \"v128\" after the note; write a length like :2, or ! ? v87 p50 m"},
        {"perc/16: x-x- z--- ---- ----", "line 1 (perc), bar 1, column 15: \"z---\" is not a drum step; write x X g 1-9 for a hit and - for nothing"},
        {"bass: C2 C2 | C2 C2 C2", "line 1 (bass): bars have different step counts [2, 3]; add a grid to the header, e.g. bass/16:"},
        {"bass: C2 C2 C2 C2 C2", "line 1 (bass): no grid divides the bar into 5 steps; add a grid to the header, e.g. bass/16:"},
        {"lead/3: C4", "line 1 (lead), column 5: \"/3\" is not a grid; write /4 /8 /16 /32, or /8t /16t for triplets"},
        {"lead/8@0: C4:8", "line 1 (lead), column 7: \"@0\" is not a bar; write for example @9"},
        {"lead/8 v0: C4:8", "line 1 (lead), column 8: \"v0\" is not a velocity; write v1 to v127"},
        {"lead/8 loud: C4:8", "line 1 (lead), column 8: \"loud\" does not belong in front of the colon; write name/grid@bar, e.g. lead/8@3:"},
        {"lead/8: C4:8 | | D4:8", "line 1 (lead), bar 2: empty; write - for a bar of silence"},
        {"lead/8: % | D4:8", "line 1 (lead), bar 1, column 9: \"%\" has no bar before it to repeat"},
        {"lead/8: C4:8 | %x0", "line 1 (lead), bar 2, column 16: \"%x0\" is not a repeat; write % or %x3"},
        {"lead/8: [C4 D4 E4:2", "line 1 (lead), bar 1, column 9: \"[\" is never closed; write for example [G4 A4 B4]:2"},
        {"lead/8: C4 D4] E4:6", "line 1 (lead), bar 1, column 14: \"]\" closes nothing"},
        {"lead/8: [] C4:7", "line 1 (lead), bar 1, column 9: \"[]\" is not a group; write for example [G4 A4 B4]:2"},
        {"lead/8: [[[[[C4]]]]]:8", "line 1 (lead), bar 1, column 13: \"[\" is nested too deeply"},
        {"lead/8: - _:7", "line 1 (lead), bar 1, column 11: \"_:7\" holds a note, but a rest comes before it; write - for silence"},
        {"chords/2: Am7 Hm", "line 1 (chords), bar 1, column 15: \"Hm\" is not a chord; write a symbol such as Am7, F#m7b5 or C/E or a degree such as vi or V7, then its length like :2"},
        {"chords: Am:3 F:2", "line 1 (chords), bar 1: the lengths do not fill a bar of 4 beats: Am:3 F:2"},
        {"play something nice", "line 1, column 1: \"play something nice\" is not a line of notes; start with a name and a colon, e.g. bass/8: A1 A1 A2 A1"},
        {"\n@9:0.5 C4", "line 2, column 1: \"@9:0.5\" is not a place; write @bar:beat, e.g. @9:2.5 (the first beat is 1), or +beats from the start of the clip, e.g. +4.5"},
        {"@9:5 C4", "line 1, column 1: \"@9:5\" is not a place; write @bar:beat, e.g. @9:2.5 (the first beat is 1), or +beats from the start of the clip, e.g. +4.5"},
        {"@9:2", "line 1, column 1: \"@9:2\" is not followed by a note"},
        {"@9 C4 | D4", "line 1, column 7: \"|\" does not belong here; a line that starts with a place has no bars"},
        {"bars: 3\nlead/1: C4 | D4", "the text has 2 bars, not 3 as \"bars:\" says"},
        {"bars: some\nlead/1: C4", "line 1, column 7: \"some\" is not a number of bars"},
        {"[Bass]\nlead/1: C4", "line 1: [Bass] starts another track, but this text belongs to a single clip"},
        {"// nothing yet", "the text contains no notes; write for example: bass/8: A1 A1 A2 A1 G1 A1 C2 C2"},
    };
    for (const auto& [text, message] : cases) CHECK(problems(text) == message);

    CHECK(problems("lead/4: x-x-").find("\"x-x-\" looks like a drum pattern, but \"lead\" is not a drum; name the line kick") != std::string::npos);
    CHECK(problems("lead/8: C4 D4 E4 F4 G4 A4 B4 C5", placeIn(7, 8)) == "line 1 (lead), bar 1: 8 steps, a 7/8 bar at /8 has 7 (remove 1): C4 D4 E4 F4 G4 A4 B4 C5");
    CHECK(problems("lead/1@8: C4", atBar(placeIn(), 9)) == "line 1 (lead), bar 8: there are notes before the clip, which begins at bar 9; name the first bar with @, or leave it out");
    // Columns count characters, not bytes.
    CHECK(problems("\xE6\x97\x8B\xE5\xBE\x8B/4: C4 \xE7\x9A\x84 D4:2").find("line 1 (\xE6\x97\x8B\xE5\xBE\x8B), bar 1, column 10: \"\xE7\x9A\x84\"") == 0);
    // A text that is part of a longer one is numbered on.
    const auto later = parseNoteText("x/1: C4\nx/1: C", placeIn(), 41);
    REQUIRE_FALSE(later);
    CHECK(later.error().message.find("line 42 (x)") == 0);
}

TEST_CASE("all problems are listed at once, but not without end") {
    CHECK(problems("lead/8: C D E F G A B C\nhat/8: xx\nbass/1: C2") ==
          "line 1 (lead), bar 1, column 9: \"C\" needs an octave: write C4 (C4 = middle C = 60)\nline 1 (lead), bar 1, column 11: \"D\" needs an octave: write D4 (C4 = middle C = 60)\n"
          "line 2 (hat), bar 1: 2 steps, a 4/4 bar at /8 has 8 (add 6): xx\nand 6 more");
    std::string many;
    for (int i = 0; i < 20; ++i) many += "a/8: C4\n";
    const auto text = problems(many);
    CHECK(std::count(text.begin(), text.end(), '\n') == 8);
    CHECK(text.substr(text.size() - 11) == "and 12 more");
    // Nothing can make the reader run out of memory.
    CHECK(problems("a/64: C4:64 | %x4096 | %x4096").find("this line is too long") != std::string::npos);
    std::string wide = "a/64: ";
    for (int i = 0; i < 64; ++i) wide += "C4 ";
    CHECK(problems(wide + "| %x4000").find("this line is too long") != std::string::npos);
    CHECK(problems("a/1: C4+D4+E4+F4+G4+A4+B4+C5+D5+E5+F5+G5+A5+B5+C6+D6+E6+F6+G6+A6+B6+C7+D7+E7+F7+G7 | %x4000").find("more than 100000 notes") != std::string::npos);
}

TEST_CASE("texts for several tracks are taken apart") {
    const std::string text = "bars: 2\n[Bass]\nbass/1: C2 | D2\n\n [ Drums ] // the beat\nkick/4: xxxx\n[Empty]";
    const auto parts = splitNoteText(text);
    REQUIRE(parts.size() == 4);
    CHECK(parts[0].name.empty());
    CHECK(parts[0].text == "bars: 2\n");
    CHECK(parts[1].name == "Bass");
    CHECK(parts[1].text == "bass/1: C2 | D2\n\n");
    CHECK(parts[1].firstLine == 3);
    CHECK(parts[2].name == "Drums");
    CHECK(parts[2].firstLine == 6);
    CHECK(parts[3].name == "Empty");
    CHECK(parts[3].text.empty());
    CHECK(splitNoteText("").empty());
    CHECK(splitNoteText("\n  \n").empty());
    CHECK(splitNoteText("// chords: Am | F\n\n[Bass] // t2\nbass/1: A1 | F1").size() == 1);
    // A group is not a track.
    CHECK(splitNoteText("lead/1: [C4 D4]\n[C4 D4] E4:3").size() == 1);
}

// ------------------------------------------------------------------------------------------ writing
namespace {

// Clips of all kinds: on one or two grids or none, chords, overlaps, doubled notes, any meter, anywhere in the song.
struct RandomClip {
    NotePlace place;
    std::vector<Note> notes;
    Tick length = 0;
    int firstBar = 0, bars = 1;
};

RandomClip randomClip(std::mt19937& rng) {
    const auto pick = [&](int n) { return static_cast<int>(rng() % static_cast<unsigned>(n)); };
    static constexpr std::pair<int, int> meters[] = {{4, 4}, {3, 4}, {6, 8}, {7, 8}, {5, 4}, {12, 8}, {2, 2}, {9, 16}, {4, 1}, {5, 32}};
    static constexpr Tick grids[] = {960, 480, 240, 120, 60, 320, 160, 80, 640, 1280, 1920, 3840, 1, 7, 48, 24};
    RandomClip clip;
    auto& place = clip.place;
    const auto [num, den] = meters[pick(10)];
    const Tick bar = barTicks({0, num, den});
    place.tempo = pick(3) == 0 ? TempoMap({{}}, {{0, 4, 4}, {3 * kBar, num, den}, {3 * kBar + 3 * bar, 3, 4}}) : TempoMap({{}}, {{0, num, den}});
    place.key = {pick(12), pick(2) == 0 ? "minor" : "major"};
    place.drums = pick(2) == 0;
    place.first = place.tempo.barStart(pick(5)) + (pick(4) == 0 ? pick(4000) : 0);
    place.origin = std::max<Tick>(0, place.first - (pick(3) == 0 ? pick(8) * 240 : pick(4) == 0 ? pick(3000) : 0));
    clip.firstBar = place.tempo.barIndexAt(place.origin);
    clip.bars = 1 + pick(6);
    clip.length = place.tempo.barStart(clip.firstBar + clip.bars) - place.origin;

    const Tick usual = grids[pick(16)], other = grids[pick(16)];
    const int kind = pick(4);
    for (int i = 1 + pick(40); i > 0; --i) {
        const Tick grid = pick(4) == 0 ? other : usual;
        Tick start = static_cast<Tick>(rng() % static_cast<unsigned>(clip.length));
        const Tick from = place.tempo.barStart(place.tempo.barIndexAt(start + place.origin)) - place.origin;
        start = pick(2) == 0 ? snapTickDown(start, grid) : std::max<Tick>(0, from + snapTickDown(start - from, grid));
        const int levels[] = {100, 100, 100, 118, 64, 48, 14 * (1 + pick(9)), 1 + pick(127)};
        const int pitch = place.drums ? 35 + pick(pick(10) == 0 ? 60 : 12) : pick(20) == 0 ? pick(128) : 40 + pick(40);
        auto n = make(start, pitch, kind == 0 ? grid : kind == 1 ? 240 : (1 + pick(6)) * (pick(3) == 0 ? other : usual), levels[pick(8)]);
        n.chance = static_cast<std::uint8_t>(pick(12) == 0 ? pick(101) : 100);
        n.muted = pick(15) == 0;
        clip.notes.push_back(n);
        if (place.drums || pick(3) > 0) continue;
        for (const int up : {4, 7}) {
            n.pitch = static_cast<std::uint8_t>(std::min(127, pitch + up));
            clip.notes.push_back(n);
        }
    }
    std::sort(clip.notes.begin(), clip.notes.end(), noteOrder);
    return clip;
}

}  // namespace

TEST_CASE("printing and reading give the same notes") {
    std::mt19937 rng(20240601);
    for (int round = 0; round < 1500; ++round) {
        const auto clip = randomClip(rng);
        const auto text = printNotes(clip.notes, 0, clip.length, clip.place);
        const auto back = parseNoteText(text, clip.place);
        INFO("round " << round << "\n" << text << (back ? std::string() : back.error().message));
        REQUIRE(back);
        REQUIRE(plain(back->notes) == plain(clip.notes));
        // The same notes always give the same text.
        REQUIRE(printNotes(back->notes, 0, clip.length, clip.place) == text);
    }
}

TEST_CASE("writing back a readable text changes nothing") {
    std::mt19937 rng(77);
    const auto pick = [&](int n) { return static_cast<int>(rng() % static_cast<unsigned>(n)); };
    for (int round = 0; round < 1500; ++round) {
        auto clip = randomClip(rng);
        // Played by hand: up to 20 ticks early or late, uneven lengths and velocities.
        for (auto& n : clip.notes) {
            n.start = std::clamp<Tick>(n.start + pick(41) - 20, 0, clip.length - 1);
            n.length = std::max<Tick>(1, n.length + pick(61) - 40);
            n.velocity = static_cast<std::uint8_t>(std::clamp(n.velocity + pick(21) - 10, 1, 127));
        }
        std::sort(clip.notes.begin(), clip.notes.end(), noteOrder);
        auto c = content(clip.notes);
        const bool part = pick(3) == 0;
        const int first = clip.firstBar + (part ? pick(clip.bars) : 0), last = part ? first : clip.firstBar + clip.bars - 1;
        const auto text = printNotes(clip.notes, std::max<Tick>(0, clip.place.tempo.barStart(first) - clip.place.origin), clip.place.tempo.barStart(last + 1) - clip.place.origin, clip.place, NoteDetail::readable);
        if (text.empty()) continue;
        const auto parsed = parseNoteText(text, clip.place);
        INFO("round " << round << "\n" << text << (parsed ? std::string() : parsed.error().message));
        REQUIRE(parsed);
        const auto change = applyNoteText(c, *parsed, clip.place, !part && pick(2) == 0 ? NoteTextMode::all : NoteTextMode::bars);
        REQUIRE(change.added + change.changed + change.removed == 0);
        REQUIRE(c.notes.size() == clip.notes.size());
        for (std::size_t i = 0; i < c.notes.size(); ++i) {
            REQUIRE(plain(c.notes[i]) == plain(clip.notes[i]));
            REQUIRE(c.notes[i].id == NoteId{static_cast<std::uint32_t>(i + 1)});
        }
    }
}

TEST_CASE("what the generators play can be written down") {
    const Key key{9, "minor"};
    const auto song = *parseProgression("Am7 | F G | C | E7", key);
    std::vector<std::pair<std::vector<Note>, bool>> clips;
    for (const auto& s : chordStyles()) clips.emplace_back(chordNotes(song, {.style = *findChordStyle(s.id)}), false);
    for (const auto& s : bassStyles()) clips.emplace_back(bassNotes(song, {.style = *findBassStyle(s.id), .key = key}), false);
    for (const auto& s : drumGenres()) clips.emplace_back(drumNotes({.genre = *findDrumGenre(s.id), .density = 0.8}), true);
    for (const auto& [notes, drums] : clips) {
        const auto place = atBar(drums ? drumsIn() : placeIn(), 9);
        const auto exact = printNotes(notes, 0, song.length(), place), readable = printNotes(notes, 0, song.length(), place, NoteDetail::readable);
        INFO(exact << "\n" << readable);
        CHECK(plain(read(exact, place).notes) == plain(notes));
        CHECK(read(readable, place).notes.size() == notes.size());
        CHECK(readable.size() <= exact.size());
        // Short: a few characters per note.
        CHECK(readable.size() < 6 * notes.size() + 60);
    }
}

TEST_CASE("the text is short and clear") {
    const auto same = [](const std::string& text, const NotePlace& place) {
        const auto notes = read(text, place).notes;
        Tick end = 0;
        for (const auto& n : notes) end = std::max(end, n.end());
        CHECK(printNotes(notes, 0, end, place) == text);
        CHECK(printNotes(notes, 0, end, place, NoteDetail::readable) == text);
    };
    same("kick/4: xxxx | %x3\nsnare/4: -X-X | %x3\nhat/8: -x -x -x -x | %x3\n", drumsIn());
    same("kick/16: X--- ---x --x- ---- | %\nsnare/16: ---- X--- --g- X--- | ---- X--g ---- X-xx\n@2 crash!\n", drumsIn());
    same("hat/16: x-x- x-x- x-[xxx]- x-x- | %\nride/4: x[X-6]x[X-6] | %\n", drumsIn());
    same("kick/8: x-- x-x | %\nsnare/8: --- x-- | %\n", drumsIn(6, 8));
    same("C6/8: x- -x x- --\n", drumsIn());
    same("notes/8: A1! A1 A2 A1:2 G1 A1 C2 | % | F1! F1 F2 F1:2 E1 F1 A1 | G1:6 B1:2\n", placeIn());
    same("notes/8@3: C5:3 B4 A4:4 | [G4 A4 B4]:2 D5:6\n", placeIn());
    same("notes/2: A3+C4+E4:2 | F3+A3+C4 G3+B3+D4\n", placeIn());
    same("notes/16 v70: A3 C4 E4 A4! A3 C4 E4 A4 A3 C4 E4 A4 A3 C4 E4 A4\n", placeIn());
    same("notes/4: C5:3 B4 | C5:3 -\n", placeIn());
    same("voice1/4: C5 D5 E5 F5 | G5:2 E5:2\nvoice2/1: C3 | G2\n", placeIn());
    same("@2:2.5 C4:0.5\n@17 C4:4\n", placeIn());
    // Long parts get a new line with the bar number now and then.
    std::string two = "notes/4: ";
    for (int b = 0; b < 12; ++b) two += std::string(b == 0 ? "" : b == 8 ? "\nnotes/4@9: " : " | ") + (b % 2 == 0 ? "C4 D4 E4 F4" : "G4 F4 E4 D4");
    same(two + "\n", placeIn());
}

TEST_CASE("the key decides about flats and sharps") {
    auto place = placeIn();
    const std::vector<Note> notes = {make(0, 61, kBar), make(kBar, 70, kBar)};
    place.key = {2, "major"};
    CHECK(printNotes(notes, 0, 2 * kBar, place) == "notes/1: C#4 | Bb4\n");
    place.key = {5, "minor"};
    CHECK(printNotes(notes, 0, 2 * kBar, place) == "notes/1: Db4 | Bb4\n");
}

TEST_CASE("playing by hand is read as what was meant") {
    // A chord strummed over 50 ticks with uneven velocities and ends, then triplets that are not quite in time.
    std::vector<Note> notes = {make(3, 57, 1850, 92), make(15, 60, 1870, 86), make(29, 64, 1800, 84), make(48, 69, 1900, 80), make(1915, 72, 300, 100), make(2246, 74, 330, 103), make(2551, 76, 310, 97), make(2875, 77, 930, 110)};
    CHECK(printNotes(notes, 0, kBar, placeIn(), NoteDetail::readable) == "notes/4: A3+C4+E4+A4v85:2 [C5 D5 E5] F5\n");
    // A drummer: the flam stays visible.
    notes = {make(5, 36, 100, 112), make(955, 38, 100, 108), make(925, 38, 100, 40), make(1932, 36, 90, 95), make(2170, 36, 90, 93), make(2870, 38, 100, 120)};
    CHECK(printNotes(notes, 0, kBar, drumsIn(), NoteDetail::readable) == "kick/16: X--- ---- xx-- ----\nsnare/4: -x-X\n@1:1.95 snarev40\n");
    // An upbeat to a bar that is not shown keeps its place.
    CHECK(printNotes({make(kBar - 10, 60, 240)}, 0, kBar, placeIn(), NoteDetail::readable) == "@1:4.99 C4:0.25\n");
}

TEST_CASE("a part of a clip shows what rings on from before") {
    const std::vector<Note> notes = {make(0, 60, kBar + kBar / 2), make(kBar + kBar / 2, 62, kBar / 2), make(2 * kBar, 64, kBar)};
    CHECK(printNotes(notes, kBar, 2 * kBar, placeIn()) == "notes/2@2: _ D4\n");
    CHECK(printNotes(notes, kBar + 5, kBar + 6, placeIn()) == "notes/2@2: _ D4\n");      // whole bars
    CHECK(printNotes(notes, 3 * kBar, 4 * kBar, placeIn()).empty());
    CHECK(printNotes(notes, kBar, kBar, placeIn()).empty());
    CHECK(printNotes({}, 0, kBar, placeIn()).empty());
    // Exact means exact: a note that goes on after the last bar cannot be shown on a line.
    CHECK(printNotes({make(kBar / 2, 60, kBar)}, 0, kBar, placeIn()) == "@1:3 C4:4\n");
}

// ----------------------------------------------------------------------------------------- applying
TEST_CASE("a text changes only what it speaks about") {
    const auto place = drumsIn();
    auto beat = content(read("kick/4: xxxx | %\nsnare/4: -x-x | %\nhat/8: x- x- x- x- | %", place).notes);
    for (auto& n : beat.notes) n.start += n.pitch == 38 ? 9 : 0;                            // laid back
    const auto before = beat;

    // Another kick in the second bar: one note more, everything else stays untouched, the late snares, too.
    auto change = applyNoteText(beat, read("kick/8@2: x- x- xx x-", place), place);
    CHECK((change.added == 1 && change.changed == 0 && change.removed == 0 && change.unchanged == 4));
    REQUIRE(beat.notes.size() == before.notes.size() + 1);
    for (const auto& n : before.notes) CHECK(std::any_of(beat.notes.begin(), beat.notes.end(), [&](const Note& o) { return o.id == n.id && plain(o) == plain(n); }));
    CHECK(std::count_if(beat.notes.begin(), beat.notes.end(), [](const Note& n) { return !n.id; }) == 1);
    CHECK(std::is_sorted(beat.notes.begin(), beat.notes.end(), noteOrder));

    // Notes that are left out go, but only from bars and drums that are named.
    beat = before;
    change = applyNoteText(beat, read("snare/4: -x-- | -", place), place);
    CHECK((change.removed == 3 && change.unchanged == 1));
    CHECK(steps(beat.notes, 38) == std::vector<int>{4});
    CHECK(steps(beat.notes, 36).size() == 8);
    // The whole clip, or nothing at all.
    beat = before;
    CHECK(applyNoteText(beat, read("snare/4: -x-- | -", place), place, NoteTextMode::all).removed == static_cast<int>(before.notes.size()) - 1);
    CHECK(beat.notes.size() == 1);
    beat = before;
    change = applyNoteText(beat, read("snare/4: -xx- | -", place), place, NoteTextMode::merge);
    CHECK((change.removed == 0 && change.added == 1 && change.unchanged == 1));
    // Single hits belong to their drum, single notes to their bar.
    beat = before;
    CHECK(applyNoteText(beat, read("@1:3 kick", place), place).removed == 3);
    auto melody = content({make(0, 60, 960), make(960, 62, 960), make(kBar, 64, 960)});
    CHECK(applyNoteText(melody, read("@1:3 C4:1"), placeIn()).removed == 2);
    CHECK(melody.notes.size() == 2);
}

TEST_CASE("changed notes keep their identity and feel") {
    const auto place = placeIn();
    const auto played = [] { return content({make(7, 60, 940, 93), make(965, 64, 470, 104), make(1431, 67, 430, 88), make(1925, 72, 1900, 99)}); };
    auto c = played();
    REQUIRE(printNotes(c.notes, 0, kBar, place, NoteDetail::readable) == "notes/8: C4:2 E4 G4 C5:4\n");

    // Another pitch: same note, same timing, same velocity.
    auto change = applyNoteText(c, read("notes/8: C4:2 F4 G4 C5:4"), place);
    CHECK((change.changed == 1 && change.unchanged == 3 && change.added == 0 && change.removed == 0));
    CHECK(plain(c.notes[1]) == Plain{965, 65, 470, 104, 100, false});
    CHECK(c.notes[1].id == NoteId{2});
    // Louder: only the velocity changes. A velocity close to what is there is not a change.
    c = played();
    change = applyNoteText(c, read("notes/8: C4:2 E4! G4 C5v98:4"), place);
    CHECK(change.changed == 2);
    CHECK(plain(c.notes[1]) == Plain{965, 64, 470, 118, 100, false});
    CHECK(c.notes[3].velocity == 98);
    // Longer, less likely, muted.
    c = played();
    change = applyNoteText(c, read("notes/8: C4:2 E4p50 - C5:2 C6m:2"), place);
    CHECK((change.changed == 2 && change.added == 1 && change.removed == 1 && change.unchanged == 1));
    CHECK(plain(c.notes[1]) == Plain{965, 64, 470, 104, 50, false});
    CHECK(plain(c.notes[2]) == Plain{1925, 72, 960, 99, 100, false});
    CHECK(c.notes[3].muted);
    // Moved: it is a new note.
    c = played();
    change = applyNoteText(c, read("notes/8: C4:2 - E4 G4 C5:3"), place);
    CHECK((change.changed == 2 && change.added == 1 && change.removed == 1 && change.unchanged == 1));
}

TEST_CASE("a note that is held beyond the text keeps its length") {
    auto c = content({make(0, 48, 3 * kBar), make(0, 60, kBar), make(kBar, 62, kBar)});
    CHECK(applyNoteText(c, read("low/1: C3\nhigh/1: C4"), placeIn()).unchanged == 2);
    CHECK(c.notes[0].length == 3 * kBar);
    // As a single note its whole length can be shown.
    CHECK(printNotes(c.notes, 0, kBar, placeIn(), NoteDetail::readable) == "@1 C4:4\n@1 C3:12\n");
    // Once the text goes on and says that it ends, it does.
    applyNoteText(c, read("low/1: C3 | -\nhigh/1: C4 | D4"), placeIn());
    CHECK(c.notes[0].length == kBar);
}

// -------------------------------------------------------------------------------------- for the AI
TEST_CASE("a clip described for the AI") {
    Project project;
    project.key = {9, "minor"};
    Clip clip;
    clip.start = 8 * kBar;
    clip.length = 4 * kBar;
    clip.midi.edit().notes = read("p/1: A3+C4+E4 | F3+A3+C4 | C4+E4+G4 | G3+B3+D4").notes;
    CHECK(describeClip(clip, notePlace(project, clip)) ==
          "// bars 9-12, 4/4, A minor, 12 notes F3-G4, velocity 100\n// chords: Am | F | C | G\nnotes/1: A3+C4+E4 | F3+A3+C4 | C4+E4+G4 | G3+B3+D4\n");
    CHECK(describeClip(clip, notePlace(project, clip), 10, 10) == "// bar 10, 4/4, A minor, 3 notes F3-C4, velocity 100\n// chords: F\n@10 F3+A3+C4:4\n");
    CHECK(describeClip(clip, notePlace(project, clip), 12) == "// bar 12, 4/4, A minor, 3 notes G3-D4, velocity 100\n// chords: G\n@12 G3+B3+D4:4\n");
    CHECK(describeClip(clip, notePlace(project, clip), 20, 30) == "// the clip has no bars there\n");

    // Loops are described once. A melody without clear chords gets no chord names.
    clip.midi.edit().notes = read("b/4: A1 A1v90 G#1 A1").notes;
    clip.midi.edit().notes[1].start += 19;
    clip.loop = true;
    clip.loopLength = kBar;
    CHECK(describeClip(clip, notePlace(project, clip)) ==
          "// bar 9, repeated up to bar 12, 4/4, A minor, 4 notes G#1-A1 (1 outside the scale), velocity 90-100, up to 10 ms off the grid\nnotes/4: A1 A1 G#1 A1\n");
    // A trimmed loop is shown where it begins for the first time.
    clip.offset = kBar / 2;
    CHECK(notePlace(project, clip).origin == 8 * kBar + kBar / 2);
    CHECK(notePlace(project, clip).first == 8 * kBar + kBar / 2);

    // Drums need neither key nor chords, and repeated chords are said once.
    clip.loop = false;
    clip.offset = 0;
    clip.midi.edit().notes = read("kick/4: xxxx | %x3").notes;
    CHECK(describeClip(clip, notePlace(project, clip, true)) == "// bars 9-12, 4/4, 16 notes, velocity 100\nkick/4: xxxx | %x3\n");
    clip.midi.edit().notes = read("p/1: A3+C4+E4 | F3+A3+C4 | A3+C4+E4 | F3+A3+C4").notes;
    CHECK(describeClip(clip, notePlace(project, clip)).find("// chords: Am | F (2 times)\n") != std::string::npos);
    clip.midi.edit().notes.clear();
    CHECK(describeClip(clip, notePlace(project, clip)) == "// bars 9-12, 4/4, A minor, no notes\n");

    // Meters that change on the way.
    project.meters = {{0, 4, 4}, {9 * kBar, 3, 4}};
    clip.midi.edit().notes = read("p/1: A3").notes;
    CHECK(describeClip(clip, notePlace(project, clip)).find("// bars 9-13, 4/4, 3/4 from bar 10, A minor, 1 note A3") == 0);
}

TEST_CASE("the text of a whole clip can be read back, comments and all") {
    Project project;
    project.key = {0, "major"};
    Clip clip;
    clip.start = 3 * kBar;
    clip.length = 4 * kBar;
    clip.midi.edit() = content(chordNotes(*parseProgression("C Am F G", project.key), {.style = ChordStyle::strum}));
    const auto place = notePlace(project, clip);
    CHECK(applyNoteText(clip.midi.edit(), read(describeClip(clip, place), place), place, NoteTextMode::all).unchanged == static_cast<int>(clip.midi->notes.size()));
}

TEST_CASE("the guide explains a notation that works") {
    const std::string guide = noteTextGuide();
    CHECK(guide.size() < 2200);
    const auto example = guide.substr(guide.find("Example:\n") + 9);
    const auto text = read(example);
    CHECK(text.end == 4 * kBar);
    CHECK(text.remarks.empty());
    CHECK(steps(read(example.substr(0, example.find('\n'))).notes, drum::kick).size() == 20);
    // Every example inside the explanation, too.
    CHECK(read("chords/2: Am7 F/C | C G").end == 2 * kBar);
    CHECK(read("@9:2.5 C4:0.5").notes[0].start == 8 * kBar + 1440);
}
