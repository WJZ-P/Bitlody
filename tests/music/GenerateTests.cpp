#include <catch_amalgamated.hpp>

#include "music/Generate.h"
#include "music/Rhythm.h"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <set>
#include <string>

using namespace bitlody;
using namespace bitlody::music;

namespace {

const Key kAminor{9, "minor"}, kC{0, "major"};
const Meter kFour{0, 4, 4}, kThree{0, 3, 4}, kSix{0, 6, 8}, kSeven{0, 7, 8}, kFive{0, 5, 4}, kTwelve{0, 12, 8};

Progression song(std::string_view text, const Key& key = kAminor, const Meter& meter = {}) {
    auto p = parseProgression(text, key, meter);
    REQUIRE(p.ok());
    return *p;
}

Note note(int pitch, double start, double length, std::uint32_t id = 0) {
    Note n;
    n.id = NoteId(id);
    n.pitch = static_cast<std::uint8_t>(pitch);
    n.start = beatsToTicks(start);
    n.length = beatsToTicks(length);
    return n;
}

using Shape = std::vector<std::tuple<int, int, Tick, Tick>>;
Shape shape(const std::vector<Note>& notes, Tick from = 0, Tick to = std::numeric_limits<Tick>::max()) {
    Shape out;
    for (const auto& n : notes)
        if (n.start >= from && n.start < to) out.emplace_back(n.pitch, n.velocity, n.start - from, n.length);
    return out;
}

bool isTone(const Chord& c, int pitch) {
    return pitch % 12 == c.bass || std::any_of(c.intervals.begin(), c.intervals.end(), [&](int i) { return floorMod(pitch - c.root, 12) == i % 12; });
}

// What every generated list promises: sorted, inside the length, no overlaps on one pitch, sensible velocities.
void checkTidy(const std::vector<Note>& notes, Tick length) {
    REQUIRE_FALSE(notes.empty());
    CHECK(std::is_sorted(notes.begin(), notes.end(), noteOrder));
    std::map<int, Tick> busy;
    bool inside = true, apart = true, audible = true, anonymous = true;
    for (const auto& n : notes) {
        inside = inside && n.start >= 0 && n.length > 0 && n.end() <= length;
        apart = apart && n.start >= busy[n.pitch];
        busy[n.pitch] = n.end();
        audible = audible && n.velocity >= 20 && n.velocity <= 127;
        anonymous = anonymous && !n.id;
    }
    CHECK(inside);
    CHECK(apart);
    CHECK(audible);
    CHECK(anonymous);
}

std::set<Tick> starts(const std::vector<Note>& notes, int pitch, Tick from = 0, Tick to = std::numeric_limits<Tick>::max()) {
    std::set<Tick> out;
    for (const auto& n : notes)
        if (n.pitch == pitch && n.start >= from && n.start < to) out.insert(n.start - from);
    return out;
}

}  // namespace

// ------------------------------------------------------------------------------------------- chords
TEST_CASE("every chord style plays chord notes only, in every meter") {
    for (const auto& style : chordStyles())
        for (const Meter& meter : {kFour, kThree, kSix, kSeven, kFive, kTwelve})
            for (const std::uint32_t seed : {1u, 2u, 3u}) {
                INFO(style.id << " " << meter.num << "/" << meter.den << " seed " << seed);
                const auto p = song("i VI | iv . V7 | VII N.C. | i", kAminor, meter);
                const auto notes = chordNotes(p, {.style = *findChordStyle(style.id), .leftHand = seed == 3, .seed = seed});
                checkTidy(notes, p.length());
                bool harmonic = true, inRange = true;
                std::set<const ChordSpan*> heard;
                for (const auto& n : notes) {
                    const auto* chord = p.at(n.start);
                    heard.insert(chord);
                    harmonic = harmonic && chord != nullptr && !chord->silent() && isTone(chord->chord, n.pitch);
                    inRange = inRange && n.pitch >= 36 && n.pitch <= 76;
                }
                CHECK(harmonic);
                CHECK(inRange);
                CHECK(heard.size() == 6);                       // all but the silent one
            }
}

TEST_CASE("chords change on time and patterns repeat with the bar") {
    for (const auto& style : chordStyles()) {
        INFO(style.id);
        const auto kind = *findChordStyle(style.id);
        const auto p = song("Am | Am | F G | Am");
        const auto notes = chordNotes(p, {.style = kind, .voicing = {.loop = false}});
        if (kind != ChordStyle::offbeat)
            for (const auto& c : p.chords) CHECK(std::any_of(notes.begin(), notes.end(), [&](const Note& n) { return n.start == c.start; }) == !(kind == ChordStyle::pad && c.start == 3840));
        if (kind == ChordStyle::arpRandom || kind == ChordStyle::pad) continue;
        CHECK(shape(notes, 0, 3840) == shape(notes, 3840, 7680));           // the same chord gives the same bar
    }
}

TEST_CASE("arpeggios run in their direction") {
    const auto p = song("Am");
    const auto pitches = [&](ChordStyle style, int octaves = 1) {
        std::vector<int> out;
        for (const auto& n : chordNotes(p, {.style = style, .octaves = octaves})) out.push_back(n.pitch);
        return out;
    };
    const auto v = voiceChords(p)[0];
    REQUIRE(v.size() == 3);
    const auto up = pitches(ChordStyle::arpUp), down = pitches(ChordStyle::arpDown), both = pitches(ChordStyle::arpUpDown), wide = pitches(ChordStyle::arpUp, 2), random = pitches(ChordStyle::arpRandom);
    REQUIRE(up.size() == 16);
    CHECK(std::vector<int>(up.begin(), up.begin() + 4) == std::vector<int>{v[0], v[1], v[2], v[0]});
    CHECK(std::vector<int>(down.begin(), down.begin() + 4) == std::vector<int>{v[2], v[1], v[0], v[2]});
    CHECK(std::vector<int>(both.begin(), both.begin() + 5) == std::vector<int>{v[0], v[1], v[2], v[1], v[0]});
    CHECK(std::vector<int>(wide.begin(), wide.begin() + 7) == std::vector<int>{v[0], v[1], v[2], v[0] + 12, v[1] + 12, v[2] + 12, v[0]});
    CHECK(std::adjacent_find(random.begin(), random.end()) == random.end());
    CHECK(std::set<int>(random.begin(), random.end()).size() == 3);
}

TEST_CASE("rate, gate, octaves and seeds have the effect they promise") {
    const auto p = song("Am F");
    const auto slow = chordNotes(p, {.style = ChordStyle::arpUp, .rate = 0.5, .gate = 0.5});
    CHECK(slow.size() == 16);
    for (const auto& n : slow) CHECK(n.length == 240);
    const auto triplets = chordNotes(p, {.style = ChordStyle::arpUp, .rate = 1.0 / 3.0});
    CHECK(triplets.size() == 24);
    CHECK(triplets[1].start == 320);
    // Extreme values neither hang nor escape the range.
    for (const double rate : {-1.0, 1.0e-9, 1.0e9})
        for (const auto& n : chordNotes(p, {.style = ChordStyle::arpUp, .rate = rate, .gate = 50.0, .octaves = 99, .velocity = 5000})) CHECK(n.end() <= p.length());

    CHECK(shape(chordNotes(p, {.style = ChordStyle::arpRandom, .seed = 5})) == shape(chordNotes(p, {.style = ChordStyle::arpRandom, .seed = 5})));
    CHECK(shape(chordNotes(p, {.style = ChordStyle::arpRandom, .seed = 5})) != shape(chordNotes(p, {.style = ChordStyle::arpRandom, .seed = 6})));
    for (const auto style : {ChordStyle::stabs, ChordStyle::comp})
        CHECK(shape(chordNotes(p, {.style = style, .seed = 1})) != shape(chordNotes(p, {.style = style, .seed = 2})));
}

TEST_CASE("a pad holds the notes that two chords share") {
    const auto p = song("Am F C");
    const auto notes = chordNotes(p, {.style = ChordStyle::pad, .voicing = {.loop = false}});
    // C4 belongs to all three chords and is played once.
    const auto c = std::find_if(notes.begin(), notes.end(), [](const Note& n) { return n.pitch == 60; });
    REQUIRE(c != notes.end());
    CHECK(c->start == 0);
    CHECK(c->length == p.length());
    CHECK(starts(notes, 60).size() == 1);
}

TEST_CASE("strumming runs through the strings and up strokes are lighter") {
    const auto notes = chordNotes(song("Am"), {.style = ChordStyle::strum});
    std::vector<Note> down, up;
    for (const auto& n : notes) (n.start < 100 ? down : n.start >= 1440 && n.start < 1540 ? up : down).push_back(n);
    std::erase_if(down, [](const Note& n) { return n.start >= 100; });
    REQUIRE(down.size() == 5);
    REQUIRE(up.size() == 3);
    for (std::size_t i = 1; i < down.size(); ++i) CHECK(down[i].pitch > down[i - 1].pitch);     // low strings first
    for (std::size_t i = 1; i < up.size(); ++i) CHECK(up[i].pitch < up[i - 1].pitch);           // high strings first
    CHECK(up.front().velocity < down.back().velocity - 10);
    CHECK(down.back().start - down.front().start < 100);
}

TEST_CASE("offbeat chords leave the beats free") {
    for (const auto& n : chordNotes(song("Am F"), {.style = ChordStyle::offbeat})) CHECK(n.start % 960 == 480);
    std::set<Tick> hits;
    for (const auto& n : chordNotes(song("Am", kAminor, kSix), {.style = ChordStyle::offbeat})) hits.insert(n.start);
    CHECK(hits == std::set<Tick>{480, 960, 1920, 2400});
}

TEST_CASE("without chords there are no notes") {
    CHECK(chordNotes({}).empty());
    CHECK(bassNotes({}).empty());
    CHECK(chordNotes(song("N.C. N.C.")).empty());
    CHECK(bassNotes(song("N.C. N.C."), {.style = BassStyle::walking}).empty());
}

// --------------------------------------------------------------------------------------------- bass
TEST_CASE("bass styles stay in range and land on the chord") {
    for (const auto& style : bassStyles())
        for (const Meter& meter : {kFour, kThree, kSix, kSeven, kFive})
            for (const std::uint32_t seed : {1u, 2u, 3u, 4u}) {
                INFO(style.id << " " << meter.num << "/" << meter.den << " seed " << seed);
                const auto kind = *findBassStyle(style.id);
                const auto p = song("i VI | iv/3 . V7 | VII | III+", kAminor, meter);
                const auto notes = bassNotes(p, {.style = kind, .key = kAminor, .seed = seed});
                checkTidy(notes, p.length());
                bool harmonic = true, inRange = true;
                for (const auto& n : notes) {
                    harmonic = harmonic && (kind == BassStyle::walking || isTone(p.at(n.start)->chord, n.pitch));
                    inRange = inRange && n.pitch >= 28 && n.pitch < 28 + 24;
                }
                CHECK(harmonic);
                CHECK(inRange);
                // One note at a time.
                for (std::size_t i = 0; i + 1 < notes.size(); ++i) CHECK(notes[i].end() <= notes[i + 1].start);
                // Where a chord begins, its bass note sounds (or, off the beat, soon after).
                for (const auto& c : p.chords) {
                    const auto first = std::find_if(notes.begin(), notes.end(), [&](const Note& n) { return n.start >= c.start; });
                    REQUIRE(first != notes.end());
                    CHECK(first->pitch % 12 == (c.chord.bass >= 0 ? c.chord.bass : c.chord.root));
                    if (kind != BassStyle::offbeat && kind != BassStyle::rolling) CHECK(first->start == c.start);
                }
            }
}

TEST_CASE("the walking bass walks: small steps, no repeats, a lead into every change") {
    for (const char* text : {"Am7 | D7 | Gmaj7 | Cmaj7", "ii7 V7 | Imaj7 | vi7 | ii7 V7", "i . | iv | V7 | i"})
        for (std::uint32_t seed = 1; seed <= 12; ++seed) {
            INFO(text << " seed " << seed);
            const auto p = song(text, kC);
            const auto notes = bassNotes(p, {.style = BassStyle::walking, .key = kC, .seed = seed});
            CHECK(static_cast<Tick>(notes.size()) * 960 == p.length());                         // one per beat
            for (std::size_t i = 0; i < notes.size(); ++i) {
                const auto& next = notes[(i + 1) % notes.size()];                               // the loop closes as well
                const int step = std::abs(next.pitch - notes[i].pitch);
                CHECK(step != 0);
                CHECK(step <= 12);
                const auto* here = p.at(notes[i].start);
                const bool last = notes[i].end() == here->end();
                if (!isTone(here->chord, notes[i].pitch) && !inScale(notes[i].pitch, kC.root, kC.scale)) {
                    CHECK(last);                                                                // chromatic notes only lead on
                    CHECK(step == 1);
                }
            }
        }
    // Different seeds, different ways.
    const auto p = song("Am7 | D7 | Gmaj7 | Cmaj7", kC);
    std::set<Shape> ways;
    for (std::uint32_t seed = 1; seed <= 8; ++seed) ways.insert(shape(bassNotes(p, {.style = BassStyle::walking, .key = kC, .seed = seed})));
    CHECK(ways.size() >= 4);
}

TEST_CASE("offbeat and rolling bass lines keep clear of the kick") {
    for (const auto style : {BassStyle::offbeat, BassStyle::rolling})
        for (const auto& n : bassNotes(song("Am F C G"), {.style = style})) {
            CHECK(n.start % 960 != 0);
            CHECK((n.end() - 1) / 960 == n.start / 960);                                        // and ends before the next one
        }
}

// -------------------------------------------------------------------------------------------- drums
TEST_CASE("every genre grooves in every meter and at every density") {
    for (const auto& genre : drumGenres())
        for (const Meter& meter : {kFour, kThree, kSix, kSeven, kFive, kTwelve, Meter{0, 2, 4}, Meter{0, 7, 4}, Meter{0, 9, 8}, Meter{0, 3, 8}, Meter{0, 2, 2}, Meter{0, 7, 16}, Meter{0, 1, 4}, Meter{0, 5, 32}})
            for (const double density : {0.0, 0.3, 0.6, 1.0})
                for (const double variation : {0.0, 1.0}) {
                    INFO(genre.id << " " << meter.num << "/" << meter.den << " density " << density << " variation " << variation);
                    const auto notes = drumNotes({.genre = *findDrumGenre(genre.id), .bars = 4, .meter = meter, .density = density, .variation = variation, .seed = 7});
                    const Tick bar = barTicks(meter);
                    checkTidy(notes, 4 * bar);
                    bool known = true;
                    for (const auto& n : notes) known = known && findDrum(n.pitch) != nullptr;
                    CHECK(known);
                    for (int b = 0; b < 4; ++b) CHECK(std::any_of(notes.begin(), notes.end(), [&](const Note& n) { return n.start == b * bar; }));   // every bar starts with a hit
                }
}

TEST_CASE("the backbeat is where the genre wants it") {
    const auto drums = [](DrumGenre genre, const Meter& meter = {}) { return drumNotes({.genre = genre, .bars = 1, .meter = meter, .density = 0.0, .fillEvery = 0}); };
    const auto four = std::set<Tick>{0, 960, 1920, 2880};
    for (const auto genre : {DrumGenre::house, DrumGenre::techno, DrumGenre::trance, DrumGenre::disco}) CHECK(starts(drums(genre), drum::kick) == four);
    CHECK(starts(drums(DrumGenre::house), drum::clap) == std::set<Tick>{960, 2880});
    for (const auto genre : {DrumGenre::rock, DrumGenre::pop, DrumGenre::funk, DrumGenre::hipHop, DrumGenre::dnb, DrumGenre::synthwave, DrumGenre::chiptune, DrumGenre::kpop, DrumGenre::lofi})
        CHECK(starts(drums(genre), drum::snare) == std::set<Tick>{960, 2880});
    CHECK(starts(drums(DrumGenre::trap), drum::snare) == std::set<Tick>{1920});                 // half time
    CHECK(starts(drums(DrumGenre::trap, kThree), drum::snare) == std::set<Tick>{1920});
    CHECK(starts(drums(DrumGenre::reggaeton), drum::snare) == std::set<Tick>{720, 1440, 2640, 3360});
    CHECK(starts(drums(DrumGenre::rock, kThree), drum::snare) == std::set<Tick>{960, 1920});    // waltz: boom chack chack
    CHECK(starts(drums(DrumGenre::rock, kSix), drum::snare) == std::set<Tick>{1440});           // the second pulse of 6/8
    CHECK(starts(drums(DrumGenre::rock, kTwelve), drum::snare) == std::set<Tick>{1440, 4320});
    // The bossa clave over two bars: 3 + 3 + 4 + 3 + 3 eighths.
    CHECK(starts(drumNotes({.genre = DrumGenre::bossa, .bars = 2, .density = 0.0, .fillEvery = 0}), drum::rim) == std::set<Tick>{0, 1440, 2880, 4800, 6240});
}

TEST_CASE("density adds parts, from the bare beat to the full kit") {
    for (const auto& genre : drumGenres()) {
        std::size_t before = 0;
        INFO(genre.id);
        for (const double density : {0.0, 0.25, 0.5, 0.75, 1.0}) {
            const auto n = drumNotes({.genre = *findDrumGenre(genre.id), .bars = 2, .density = density, .variation = 0.0, .fillEvery = 0}).size();
            CHECK(n >= before);
            before = n;
        }
        const auto bare = drumNotes({.genre = *findDrumGenre(genre.id), .bars = 2, .density = 0.0, .variation = 0.0, .fillEvery = 0}).size();
        CHECK(before >= bare * 3 / 2);
    }
}

TEST_CASE("without variation and fills the bars are alike, with them they differ") {
    for (const auto& genre : drumGenres()) {
        INFO(genre.id);
        const auto kind = *findDrumGenre(genre.id);
        const auto plain = drumNotes({.genre = kind, .bars = 8, .variation = 0.0, .fillEvery = 0});
        for (int b = 2; b < 8; b += 2) CHECK(shape(plain, b * 3840, (b + 2) * 3840) == shape(plain, 0, 7680));      // patterns last one or two bars

        const auto varied = drumNotes({.genre = kind, .bars = 8, .variation = 1.0, .fillEvery = 0});
        for (int b = 1; b < 8; ++b) CHECK(shape(varied, b * 3840, (b + 1) * 3840) != shape(plain, b * 3840, (b + 1) * 3840));
        CHECK(shape(varied, 0, 3840) == shape(plain, 0, 3840));                                                   // the first bar states the groove
    }
}

TEST_CASE("variation never touches the kick on one or the backbeat") {
    for (std::uint32_t seed = 1; seed <= 20; ++seed) {
        const auto notes = drumNotes({.genre = DrumGenre::rock, .bars = 8, .density = 0.6, .variation = 1.0, .fillEvery = 0, .seed = seed});
        for (int b = 0; b < 8; ++b) {
            CHECK(starts(notes, drum::kick, b * 3840, (b + 1) * 3840).count(0) == 1);
            const auto snares = starts(notes, drum::snare, b * 3840, (b + 1) * 3840);
            CHECK(snares.count(960) == 1);
            CHECK(snares.count(2880) == 1);
        }
    }
}

TEST_CASE("fills close every fourth bar and a crash opens the next") {
    const auto with = drumNotes({.genre = DrumGenre::rock, .bars = 8, .variation = 0.0, .fillEvery = 4});
    const auto without = drumNotes({.genre = DrumGenre::rock, .bars = 8, .variation = 0.0, .fillEvery = 0});
    for (const int b : {1, 2, 5, 6}) CHECK(shape(with, b * 3840, (b + 1) * 3840) == shape(without, b * 3840, (b + 1) * 3840));
    for (const int b : {3, 7}) {
        CHECK(shape(with, b * 3840, b * 3840 + 1920) == shape(without, b * 3840, b * 3840 + 1920));
        CHECK(shape(with, b * 3840 + 1920, (b + 1) * 3840) != shape(without, b * 3840 + 1920, (b + 1) * 3840));
    }
    CHECK(starts(with, drum::crash) == std::set<Tick>{0, 4 * 3840});        // the first one answers the fill at the end of the loop
    CHECK(starts(without, drum::crash).empty());
    // The last bar leads back even when it is not a fourth one; a single bar has no fill.
    CHECK(starts(drumNotes({.genre = DrumGenre::rock, .bars = 6, .variation = 0.0}), drum::crash) == std::set<Tick>{0, 4 * 3840});
    CHECK(shape(drumNotes({.genre = DrumGenre::rock, .bars = 1, .variation = 0.0})) == shape(without, 0, 3840));
}

TEST_CASE("chiptune drums sound one at a time") {
    for (std::uint32_t seed = 1; seed <= 10; ++seed)
        for (const double density : {0.3, 0.6, 1.0}) {
            const auto notes = drumNotes({.genre = DrumGenre::chiptune, .bars = 8, .density = density, .variation = 1.0, .seed = seed});
            for (std::size_t i = 0; i + 1 < notes.size(); ++i) CHECK(notes[i].end() <= notes[i + 1].start);
        }
}

TEST_CASE("drums have dynamics: ghosts are quiet, accents are loud, velocity scales all") {
    const auto notes = drumNotes({.genre = DrumGenre::funk, .bars = 1, .density = 0.6, .fillEvery = 0});
    int ghost = 127, accent = 0;
    for (const auto& n : notes)
        if (n.pitch == drum::snare) {
            ghost = std::min<int>(ghost, n.velocity);
            accent = std::max<int>(accent, n.velocity);
        }
    CHECK(ghost < 60);
    CHECK(accent > 110);
    const auto soft = drumNotes({.genre = DrumGenre::funk, .bars = 1, .density = 0.6, .fillEvery = 0, .velocity = 50});
    REQUIRE(soft.size() == notes.size());
    for (std::size_t i = 0; i < soft.size(); ++i) CHECK(std::abs(2 * soft[i].velocity - notes[i].velocity) <= 1);
}

TEST_CASE("the same seed gives the same drums") {
    const DrumOptions options{.genre = DrumGenre::kpop, .bars = 8, .variation = 0.8, .seed = 42};
    CHECK(shape(drumNotes(options)) == shape(drumNotes(options)));
    auto other = options;
    other.seed = 43;
    CHECK(shape(drumNotes(options)) != shape(drumNotes(other)));
    CHECK(drumNotes({.bars = -3}).size() > 0);
    CHECK(drumNotes({.bars = 100000}).back().end() <= 256 * 3840);
}

TEST_CASE("styles are found by id and described in both languages") {
    std::set<std::string> ids;
    const auto check = [&](const StyleInfo& s) {
        INFO(s.id);
        CHECK(ids.insert(s.id).second);
        CHECK(std::string(s.name).size() > 1);
        CHECK(std::string(s.nameZh).size() > 1);
        CHECK(std::string(s.help).back() == '.');
        CHECK(std::string(s.helpZh).size() > 10);
    };
    for (const auto& s : drumGenres()) {
        check(s);
        CHECK(s.bpm >= 60);
        CHECK(s.bpm <= 180);
        CHECK(s.swing >= 0.0);
        CHECK(s.swing < 1.0);
    }
    CHECK(ids.size() == 22);
    CHECK(findDrumGenre("jazz") == DrumGenre::jazz);
    CHECK(findDrumGenre("hiphop") == DrumGenre::hipHop);
    CHECK(findDrumGenre("trap") == DrumGenre::trap);
    CHECK_FALSE(findDrumGenre("polka").has_value());
    ids.clear();
    for (const auto& s : chordStyles()) check(s);
    CHECK(findChordStyle("comp") == ChordStyle::comp);
    CHECK(findChordStyle("arp_updown") == ChordStyle::arpUpDown);
    ids.clear();
    for (const auto& s : bassStyles()) check(s);
    CHECK(findBassStyle("arpeggio") == BassStyle::arpeggio);
    CHECK(findBassStyle("walking") == BassStyle::walking);
    CHECK_FALSE(findBassStyle("").has_value());
}

TEST_CASE("Euclidean lanes run side by side and wrap at their own length") {
    const auto notes = euclidNotes({{.pitch = 36, .hits = 3, .steps = 8}, {.pitch = 42, .hits = 2, .steps = 3, .velocity = 60}}, 3840);
    CHECK(starts(notes, 36) == std::set<Tick>{0, 720, 1440, 1920, 2640, 3360});
    CHECK(starts(notes, 42).size() == 11);                                  // steps 0 1 3 4 6 7 9 10 12 13 15
    checkTidy(notes, 3840);
    CHECK(euclidNotes({}, 3840).empty());
    CHECK(euclidNotes({{.hits = 4, .steps = 0}}, 0).empty());
    CHECK(euclidNotes({{.hits = 1, .steps = 1}}, 960, 0).size() == 960);     // a step of nothing counts as one tick
}

// ----------------------------------------------------------------------------------------- melodies
namespace {

const std::vector<Note> kMotif{note(67, 0, .5, 1), note(69, .5, .5, 2), note(67, 1, .5, 3), note(64, 1.5, 1, 4), note(62, 2.5, .5, 5), note(64, 3, 1, 6)};

std::vector<Tick> rhythm(const std::vector<Note>& notes) {
    std::vector<Tick> out;
    for (const auto& n : notes) out.push_back(n.start);
    return out;
}
std::vector<int> contour(const std::vector<Note>& notes) {
    std::vector<int> out;
    for (const auto& n : notes) out.push_back(n.pitch);
    return out;
}

}  // namespace

TEST_CASE("a motif varies in pitch while the rhythm stays, or the other way round") {
    using Keep = MotifOptions::Keep;
    for (std::uint32_t seed = 1; seed <= 30; ++seed) {
        const auto pitches = varyMotif(kMotif, 3840, {.key = kC, .amount = 1.0, .low = 58, .high = 76, .seed = seed});
        REQUIRE(pitches.size() == kMotif.size());
        CHECK(rhythm(pitches) == rhythm(kMotif));
        CHECK(pitches.front().pitch == kMotif.front().pitch);
        CHECK(pitches.back().pitch == kMotif.back().pitch);
        for (std::size_t i = 1; i + 1 < pitches.size(); ++i) {
            CHECK(pitches[i].pitch != kMotif[i].pitch);
            CHECK(std::abs(pitches[i].pitch - kMotif[i].pitch) <= 4);       // two steps of the scale
            CHECK(inScale(pitches[i].pitch, kC.root, kC.scale));
            CHECK(std::abs(pitches[i].pitch - pitches[i - 1].pitch) <= 7);
            CHECK(pitches[i].id == kMotif[i].id);
        }

        const auto times = varyMotif(kMotif, 3840, {.key = kC, .keep = Keep::contour, .amount = 0.5, .seed = seed});
        CHECK(contour(times) == contour(kMotif));
        CHECK(rhythm(times) != rhythm(kMotif));
        CHECK(times.front().start == 0);
        for (std::size_t i = 0; i < times.size(); ++i) {
            CHECK(times[i].start % 240 == 0);
            CHECK(times[i].end() <= (i + 1 < times.size() ? times[i + 1].start : 3840));    // still one note at a time
            CHECK(times[i].length >= 240);
        }
    }
}

TEST_CASE("the amount of variation, seeds and small motifs") {
    CHECK(shape(varyMotif(kMotif, 3840, {.key = kC, .amount = 0.0})) == shape(kMotif));
    CHECK(shape(varyMotif(kMotif, 3840, {.key = kC, .keep = MotifOptions::Keep::contour, .amount = 0.0})) == shape(kMotif));
    std::set<Shape> takes;
    for (std::uint32_t seed = 1; seed <= 10; ++seed) takes.insert(shape(varyMotif(kMotif, 3840, {.key = kC, .amount = 1.0, .seed = seed})));
    CHECK(takes.size() >= 8);
    CHECK(shape(varyMotif(kMotif, 3840, {.key = kC, .seed = 3})) == shape(varyMotif(kMotif, 3840, {.key = kC, .seed = 3})));

    CHECK(varyMotif({}, 3840, {}).empty());
    CHECK(varyMotif({note(60, 0, 1)}, 3840, {.key = kC, .amount = 1.0}).size() == 1);
    CHECK(varyMotif({note(60, 0, 1), note(62, 1, 1)}, 3840, {.key = kC, .amount = 1.0})[1].pitch != 62);    // of two notes the second may move
    CHECK(varyMotif({note(60, 0, 1), note(62, 5, 1)}, 3840, {.key = kC}).size() == 1);                      // what lies outside is cut
    // In a pentatonic key the new notes are pentatonic too.
    const Key pentatonic{0, "major_pentatonic"};
    for (const auto& n : varyMotif(kMotif, 3840, {.key = pentatonic, .amount = 1.0})) CHECK(inScale(n.pitch, 0, pentatonic.scale));
    // No room to move: the notes stay as they are.
    CHECK(contour(varyMotif(kMotif, 3840, {.key = kC, .amount = 1.0, .low = 100, .high = 101})) == contour(kMotif));
}

TEST_CASE("chords in a motif move as one") {
    const std::vector<Note> chords{note(60, 0, 1), note(64, 0, 1), note(62, 1, 1), note(65, 1, 1), note(64, 2, 1), note(67, 2, 1)};
    const auto varied = varyMotif(chords, 3840, {.key = kC, .amount = 1.0});
    REQUIRE(varied.size() == 6);
    for (std::size_t i = 0; i < 6; i += 2) {
        CHECK(varied[i].start == varied[i + 1].start);
        CHECK(varied[i + 1].pitch - varied[i].pitch >= 3);                  // still thirds
        CHECK(varied[i + 1].pitch - varied[i].pitch <= 4);
    }
}

TEST_CASE("the response answers in the rhythm of the call and comes home") {
    for (const Key& key : {kC, kAminor, Key{7, "mixolydian"}, Key{0, "major_pentatonic"}})
        for (std::uint32_t seed = 1; seed <= 12; ++seed) {
            const auto both = callAndResponse(kMotif, 3840, {.key = key, .amount = 0.3, .low = 55, .high = 79, .seed = seed});
            REQUIRE(both.size() == 2 * kMotif.size());
            CHECK(shape(both, 0, 3840) == shape(kMotif));
            const std::vector<Note> answer(both.begin() + 6, both.end());
            for (std::size_t i = 0; i < answer.size(); ++i) {
                CHECK(answer[i].start == kMotif[i].start + 3840);
                CHECK(inScale(answer[i].pitch, key.root, key.scale));
                CHECK(answer[i].pitch >= 55);
                CHECK(answer[i].pitch <= 79);
                CHECK_FALSE(answer[i].id);
            }
            CHECK(floorMod(answer.back().pitch - key.root, 12) == 0);       // ends on the root
            CHECK(answer.back().end() <= 7680);
            CHECK(contour(answer) != contour(kMotif));
        }
    CHECK(callAndResponse({}, 3840, {}).empty());
    CHECK(callAndResponse({note(62, 0, 1)}, 3840, {.key = kC}).back().pitch == 60);
}

TEST_CASE("a melody is fitted to its chords") {
    const auto p = song("Am F | G C", kC);
    const std::vector<Note> melody{note(67, 0, .5, 1), note(66, .5, .5, 2), note(65, 1, 1, 3), note(67, 2, .25, 4), note(68, 2.25, .5, 5), note(64, 3.75, 1, 6), note(60, 5, 1, 7), note(71, 6.5, .5, 8)};
    const auto fitted = fitToChords(melody, p, kC);
    REQUIRE(fitted.size() == melody.size());
    for (std::size_t i = 0; i < fitted.size(); ++i) {
        const auto& n = fitted[i];
        INFO("note " << i);
        CHECK(n.id == melody[i].id);
        CHECK(n.start == melody[i].start);
        const auto& chord = p.at(n.start + std::min<Tick>(n.length, 960) / 2)->chord;
        CHECK((isTone(chord, n.pitch) || inScale(n.pitch, 0, "major")));
        if (n.start % 960 == 0 || n.length >= 960) CHECK(isTone(chord, n.pitch));
        CHECK(std::abs(n.pitch - melody[i].pitch) <= 3);
    }
    CHECK(fitted[5].pitch != 64);                                           // starts before the bar line but belongs to G
    CHECK(fitted[7].pitch == 71);                                           // a passing note of the scale stays

    // Chord notes and melodies without chords are left alone; the progression repeats.
    CHECK(shape(fitToChords(melody, {}, kC)) == shape(melody));
    const std::vector<Note> later{note(65, 8, 1)};
    CHECK(fitToChords(later, p, kC)[0].pitch == 64);                        // Am again
    // Two notes that meet on one pitch become one.
    CHECK(fitToChords({note(65, 0, 1), note(64, 0, 1)}, song("Am", kC), kC).size() == 1);
}

TEST_CASE("second voices run in thirds and sixths inside the key") {
    const auto below = harmonise(kMotif, -2, kC);
    REQUIRE(below.size() == kMotif.size());
    CHECK(contour(below) == std::vector<int>{64, 65, 64, 60, 59, 60});
    CHECK(contour(harmonise(kMotif, 5, kC)) == std::vector<int>{76, 77, 76, 72, 71, 72});
    CHECK(contour(harmonise(kMotif, 7, kC)) == std::vector<int>{79, 81, 79, 76, 74, 76});
    CHECK(contour(harmonise(kMotif, 0, kC)) == contour(kMotif));
    for (std::size_t i = 0; i < below.size(); ++i) {
        CHECK(below[i].start == kMotif[i].start);
        CHECK(below[i].length == kMotif[i].length);
        CHECK(below[i].velocity < kMotif[i].velocity);
        CHECK_FALSE(below[i].id);
    }
    // A chromatic note still gets a third.
    const auto chromatic = harmonise({note(66, 0, 1), note(61, 1, 1)}, -2, kC);
    for (std::size_t i = 0; i < 2; ++i) {
        const int interval = (i == 0 ? 66 : 61) - chromatic[i].pitch;
        CHECK(interval >= 3);
        CHECK(interval <= 5);
        CHECK(inScale(chromatic[i].pitch, 0, "major"));
    }
    // Against a chord, held notes prefer a chord note: over C the third below G is E, below C it would be A, so G.
    const auto p = song("C", kC);
    CHECK(contour(harmonise({note(67, 0, 1), note(72, 1, 1)}, -2, kC, &p)) == std::vector<int>{64, 67});
    // At the ends of the keyboard the voice changes the octave instead of leaving it.
    CHECK(harmonise({note(1, 0, 1)}, -2, kC)[0].pitch <= 127);
    CHECK(harmonise({note(127, 0, 1)}, 5, kC)[0].pitch <= 127);
    CHECK(harmonise({}, -2, kC).empty());
}
