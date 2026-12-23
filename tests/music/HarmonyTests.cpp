#include <catch_amalgamated.hpp>

#include "music/Harmony.h"
#include "music/Rhythm.h"

#include <algorithm>
#include <cstdlib>
#include <string>

using namespace bitlody;
using namespace bitlody::music;

namespace {

const Key kC{0, "major"}, kAminor{9, "minor"}, kCminor{0, "minor"}, kF{5, "major"};

// The progression as printed, or the error.
std::string read(std::string_view text, const Key& key = kC, const Meter& meter = {}) {
    const auto p = parseProgression(text, key, meter);
    return p ? printProgression(*p) : "error: " + p.error().message;
}

Progression progression(std::string_view text, const Key& key = kC, const Meter& meter = {}) {
    auto p = parseProgression(text, key, meter);
    REQUIRE(p.ok());
    return *p;
}

Note note(int pitch, double start, double length, int velocity = 100) {
    Note n;
    n.pitch = static_cast<std::uint8_t>(pitch);
    n.velocity = static_cast<std::uint8_t>(velocity);
    n.start = beatsToTicks(start);
    n.length = beatsToTicks(length);
    return n;
}

int movement(const std::vector<int>& a, const std::vector<int>& b) {
    int sum = 0;
    for (std::size_t i = 0; i < std::min(a.size(), b.size()); ++i) sum += std::abs(a[i] - b[i]);
    return sum;
}

bool contains(const std::string& text, std::string_view part) { return text.find(part) != std::string::npos; }

}  // namespace

// ------------------------------------------------------------------------------------------- reading
TEST_CASE("chord symbols: one bar each unless bar lines say otherwise") {
    CHECK(read("Am F C G") == "Am | F | C | G");
    CHECK(read("Am | F G | C | G7") == "Am | F G | C | G7");
    CHECK(read("| Am | F |") == "Am | F");
    CHECK(read("Am, F -> C - G") == "Am | F | C | G");
    CHECK(read("Am-F-C-G") == "Am | F | C | G");
    CHECK(read("Am – F → C、G") == "Am | F | C | G");
    CHECK(read("C-7 F") == "C-7 | F");                         // here the dash means minor
    CHECK(read("Am\nF\r\nC") == "Am | F | C");

    const auto p = progression("Am | F G | C");
    REQUIRE(p.chords.size() == 4);
    CHECK(p.length() == 3 * 3840);
    CHECK(p.chords[2].start == 3840 + 1920);
    CHECK(p.chords[2].length == 1920);
    CHECK(p.at(3840 + 1920)->chord.name == "G");
    CHECK(p.at(3839)->chord.name == "Am");
    CHECK(p.at(-1) == nullptr);
    CHECK(p.at(3 * 3840) == nullptr);
}

TEST_CASE("chords inside a bar: equal parts, whole beats, dots and lengths") {
    CHECK(read("Am . . F | C") == "Am:3 F:1 | C");
    CHECK(read("Am F G | C") == "Am:2 F:1 G:1 | C");            // three chords in four beats
    CHECK(read("Am F G | C", kC, {0, 3, 4}) == "Am F G | C");
    CHECK(read("Am:3 G:1 | F") == "Am:3 G:1 | F");
    CHECK(read("Am:3 G | F") == "Am:3 G:1 | F");                // the rest of the bar
    CHECK(read("Am:1.5 G:2.5 | F") == "Am:1.5 G:2.5 | F");
    CHECK(read("Am:2 F:2 C:4") == "Am F | C");
    CHECK(read("Am | . F") == "Am | . F");                      // Am lasts a bar and a half
    CHECK(progression("Am | . F").chords.size() == 2);
    CHECK(progression("Am | . F").chords[0].length == 5760);
    CHECK(read("Am | % | F G | %") == "Am | Am | F G | F G");
    CHECK(read("Am | . F | %") == "Am | . F | Am F");           // the repeated bar strikes its chord again
    CHECK(read("Am F | . | %") == "Am F | . | F");
    CHECK(read("Am % F %") == "Am | Am | F | F");
    CHECK(read("Am N.C. | F") == "Am N.C. | F");
    CHECK(progression("N.C.").chords[0].silent());
    CHECK(read("Am | F", kC, {0, 7, 8}) == "Am | F");
    CHECK(progression("Am | F", kC, {0, 7, 8}).chords[1].start == 3360);
}

TEST_CASE("degrees follow the key") {
    CHECK(read("vi IV I V7") == "Am | F | C | G7");
    CHECK(read("vi–IV–I–V") == "Am | F | C | G");
    CHECK(read("I-V-vi-IV") == "C | G | Am | F");
    CHECK(read("6 4 1 5") == "Am | F | C | G");
    CHECK(read("6415") == "Am | F | C | G");
    CHECK(read("ii7 V7 Imaj7") == "Dm7 | G7 | Cmaj7");
    CHECK(read("vii° vii7 viiø7") == "B° | Bm7b5 | Bø7");
    CHECK(read("bVII bVI #iv°") == "Bb | Ab | F#°");
    CHECK(read("i VI III VII", kCminor) == "Cm | Ab | Eb | Bb");
    CHECK(read("i bVI bIII bVII", kCminor) == "Cm | Ab | Eb | Bb");   // b counts from the major scale
    CHECK(read("i iv V7 vii°", kCminor) == "Cm | Fm | G7 | B°");      // the leading tone
    CHECK(read("ii ii7", kCminor) == "Ddim | Dm7b5");
    CHECK(read("1 6 3 7 2", kCminor) == "Cm | Ab | Eb | Bb | Ddim");
    CHECK(read("ii V I", kF) == "Gm | C | F");
    CHECK(read("IV", kF) == "Bb");                                    // not A#
}

TEST_CASE("secondary dominants and chords over another bass") {
    CHECK(read("V7/ii ii V7/V V") == "A7 | Dm | D7 | G");
    CHECK(read("vii°/V") == "F#°");
    CHECK(read("I/3 IV/V I6/9") == "C/E | F/G | C6/9");
    CHECK(read("i VI/3 V7/iv", kCminor) == "Cm | Ab/Eb | C7");
    CHECK(progression("I/3").chords[0].chord.bass == 4);
    CHECK(read("C/E F/G") == "C/E | F/G");
}

TEST_CASE("mistakes are named with their place") {
    CHECK(contains(read(""), "empty"));
    CHECK(contains(read("  |  "), "empty"));
    CHECK(read("Am Xm F") == "error: \"Xm\" (column 4) is not a chord.");
    CHECK(read("和 Am") == "error: \"和\" (column 1) is not a chord.");
    CHECK(read("Am 和") == "error: \"和\" (column 4) is not a chord.");
    CHECK(contains(read("I IIII"), "\"IIII\" (column 3)"));
    CHECK(contains(read("Am | | F"), "Bar 2 is empty"));
    CHECK(contains(read("% Am"), "no bar before %"));
    CHECK(contains(read("Am | % F"), "Bar 2: % stands for a whole bar"));
    CHECK(contains(read(". | Am"), "no chord before ."));
    CHECK(contains(read("Am:x F"), "\"Am:x\" (column 1) has no valid length"));
    CHECK(contains(read("Am:0 F"), "no valid length"));
    CHECK(contains(read("Am:3 | F"), "Bar 1: the lengths add up to 3 beats, a bar has 4."));
    CHECK(contains(read("Am:3 G:2 | F"), "add up to 5 beats"));
    CHECK(contains(read("Am:4 G | F"), "add up to 4 beats"));
    CHECK(contains(read("C D E F G A B C D E F G A B C D E F | C"), "too many chords"));
    // All of them at once, but not endlessly.
    CHECK(read("X Y A") == "error: \"X\" (column 1) is not a chord. \"Y\" (column 3) is not a chord.");
    std::string many, chords;
    for (int i = 0; i < 40; ++i) many += "X ";
    CHECK(contains(read(many), "And 35 more."));
    for (int i = 0; i < 1500; ++i) chords += "C ";
    CHECK(contains(read(chords), "more than 1000 chords"));
    CHECK_FALSE(parseProgression("Q", kC).error().hint.empty());
}

TEST_CASE("a printed progression reads back the same") {
    for (const char* text : {"Am F C G", "Am | F G | C . . G7 | F", "Am F G | C", "Am:2 F:1.5 C:0.5 | G", "Am:4 F:2", "Am:6 F:2 | G", "Am:6 F:1.5", "Am:12", "C/E | F#m7b5 B7b9 | Em(add9) N.C.", "C:0.333 D:3.667 | E"})
        for (const Meter& meter : {Meter{0, 4, 4}, Meter{0, 3, 4}, Meter{0, 7, 8}}) {
            const auto first = parseProgression(text, kC, meter);
            if (!first) continue;
            INFO(text << " in " << meter.num << "/" << meter.den << ": " << printProgression(*first));
            const auto again = parseProgression(printProgression(*first), kC, meter);
            REQUIRE(again.ok());
            REQUIRE(again->chords.size() == first->chords.size());
            for (std::size_t i = 0; i < first->chords.size(); ++i) {
                CHECK(again->chords[i].start == first->chords[i].start);
                CHECK(again->chords[i].length == first->chords[i].length);
                CHECK(again->chords[i].chord.name == first->chords[i].chord.name);
                CHECK(again->chords[i].chord.intervals == first->chords[i].chord.intervals);
            }
        }
    CHECK(printProgression({}).empty());
}

// ------------------------------------------------------------------------------------------ spelling
TEST_CASE("notes are spelled as the key demands") {
    CHECK(spellPitch(70, kF) == "Bb4");
    CHECK(spellPitch(61, {2, "minor"}) == "C#4");               // the leading tone of D minor
    CHECK(spellPitch(66, {7, "major"}) == "F#4");
    CHECK(spellPitch(68, kAminor) == "G#4");
    CHECK(spellPitch(63, kCminor) == "Eb4");
    CHECK(spellPitch(66, kCminor) == "F#4");
    CHECK(spellPitch(60, kC) == "C4");
    CHECK(spellPitch(0, kC) == "C-1");
    CHECK(spellPitchClass(3, {4, "major"}) == "D#");
    CHECK(spellPitchClass(8, {3, "minor"}) == "Ab");
    CHECK(spellPitchClass(10, {2, "dorian"}) == "Bb");
    CHECK(spellPitchClass(3, kAminor) == "D#");                 // leads to the fifth
    CHECK(spellPitchClass(10, kAminor) == "Bb");
    CHECK(spellPitchClass(6, {4, "dorian"}) == "F#");           // the same notes as D major
    // Every note of the key itself has a letter of its own in the usual keys.
    for (const char* scale : {"major", "minor", "dorian", "mixolydian", "lydian"})
        for (int root = 0; root < 12; ++root) {
            const Key key{root, scale};
            std::string letters;
            for (const int d : scaleDegrees(key)) letters += spellPitchClass(root + d, key).front();
            std::sort(letters.begin(), letters.end());
            INFO(root << " " << scale << " " << letters);
            const bool full = std::unique(letters.begin(), letters.end()) == letters.end();
            // Keys with six accidentals need E# or Cb, which the names of the app do not have.
            int parent = static_cast<int>(floorMod(root - (std::string(scale) == "major" ? 0 : std::string(scale) == "minor" ? 9 : std::string(scale) == "dorian" ? 2 : std::string(scale) == "mixolydian" ? 7 : 5), 12));
            if (parent != 6) CHECK(full);
        }
}

TEST_CASE("scales with other than seven notes stand for major or minor") {
    CHECK(scaleDegrees({0, "minor_pentatonic"}) == scaleDegrees({0, "minor"}));
    CHECK(scaleDegrees({0, "blues"}) == scaleDegrees({0, "minor"}));
    CHECK(scaleDegrees({0, "major_pentatonic"}) == scaleDegrees({0, "major"}));
    CHECK(scaleDegrees({0, "chromatic"}) == scaleDegrees({0, "major"}));
    CHECK(scaleDegrees({0, "no such scale"}) == scaleDegrees({0, "major"}));
    CHECK(scaleDegrees({0, "harmonic_minor"})[6] == 11);
}

// ------------------------------------------------------------------------------------------- voicing
TEST_CASE("voicings hold the notes of the chord, stay in range and move little") {
    const char* const songs[] = {"vi IV I V", "I V vi IV", "i VI III VII", "ii7 V7 Imaj7 vi7", "I iii IV iv", "I bVII IV I", "vi7 ii7 V7 Imaj7 IVmaj7 vii7 V7/vi vi7",
                                 "Imaj9 | IVmaj7 V9 | iii7 vi9 | ii7 V13", "I5 IV5 V5", "I . . V7/IV | IV iv | I/5 V7 | I"};
    for (const auto* song : songs)
        for (int root = 0; root < 12; ++root)
            for (const int voices : {0, 3, 4, 5}) {
                const auto p = progression(song, {root, "major"});
                const VoicingOptions options{.voices = voices};
                const auto v = voiceChords(p, options);
                REQUIRE(v.size() == p.chords.size());
                double total = 0.0;
                for (std::size_t i = 0; i < v.size(); ++i) {
                    const auto& chord = p.chords[i].chord;
                    INFO(song << " root " << root << " voices " << voices << " chord " << chord.name);
                    REQUIRE(v[i].size() >= 3);
                    if (voices > 0) REQUIRE(static_cast<int>(v[i].size()) <= voices + 1);
                    CHECK(std::is_sorted(v[i].begin(), v[i].end()));
                    CHECK(std::adjacent_find(v[i].begin(), v[i].end()) == v[i].end());
                    CHECK(v[i].front() >= options.low);
                    CHECK(v[i].back() <= options.high);
                    for (const int pitch : v[i]) {
                        const int interval = static_cast<int>(floorMod(pitch - chord.root, 12));
                        const bool member = pitch % 12 == chord.bass || std::any_of(chord.intervals.begin(), chord.intervals.end(), [&](int x) { return x % 12 == interval; });
                        CHECK(member);
                    }
                    // The third says whether the chord is major or minor.
                    if (chord.intervals.size() > 2) {
                        const int third = (chord.root + chord.intervals[chord.intervals[1] == 2 && chord.intervals.size() > 3 ? 2 : 1]) % 12;
                        CHECK(std::any_of(v[i].begin(), v[i].end(), [&](int x) { return x % 12 == third; }));
                    }
                    const auto& next = v[(i + 1) % v.size()];           // the way back to the start counts as well
                    if (v[i].size() != next.size()) continue;
                    const int moved = movement(v[i], next);
                    total += moved;
                    CHECK(moved <= 5 * static_cast<int>(next.size()));
                    for (std::size_t k = 0; k < next.size(); ++k) CHECK(std::abs(v[i][k] - next[k]) <= 9);
                }
                // On average a voice moves by less than a minor third (power chords have nowhere near to go).
                if (p.chords.front().chord.intervals.size() > 2) CHECK(total / static_cast<double>(v.size()) < 2.6 * static_cast<double>(v.front().size()));
            }
}

TEST_CASE("smooth voicings move less than root positions") {
    for (const char* song : {"vi IV I V", "I V vi IV", "i VI III VII"}) {
        const auto p = progression(song);
        const auto smooth = voiceChords(p), plain = voiceChords(p, {.smooth = false});
        int a = 0, b = 0;
        for (std::size_t i = 0; i < smooth.size(); ++i) {
            a += movement(smooth[i], smooth[(i + 1) % smooth.size()]);
            b += movement(plain[i], plain[(i + 1) % plain.size()]);
        }
        CHECK(a * 2 < b);
    }
}

TEST_CASE("a well-known voice leading is found") {
    // C - G/B - Am - F/A: two common tones where possible, otherwise single steps.
    const auto v = voiceChords(progression("C G Am F"));
    CHECK(v[0] == std::vector<int>{60, 64, 67});
    CHECK(v[1] == std::vector<int>{59, 62, 67});
    CHECK(v[2] == std::vector<int>{60, 64, 69});
    CHECK(v[3] == std::vector<int>{60, 65, 69});
}

TEST_CASE("root positions, slash basses, open voicings and narrow ranges") {
    const auto plain = voiceChords(progression("Am F C/E"), {.smooth = false});
    CHECK(plain[0] == std::vector<int>{57, 60, 64});
    CHECK(plain[1] == std::vector<int>{53, 57, 60});
    CHECK(plain[2].front() == 52);                              // E below the chord

    for (const bool smooth : {true, false})
        for (const auto& v : voiceChords(progression("C/E F/G Am7/G D/F#"), {.smooth = smooth})) CHECK(v.size() >= 3);
    const auto slash = progression("C/E F/G Am7/G D/F#");
    const auto voiced = voiceChords(slash);
    for (std::size_t i = 0; i < voiced.size(); ++i) CHECK(voiced[i].front() % 12 == slash.chords[i].chord.bass);

    for (const auto& v : voiceChords(progression("vi IV I V"), {.open = true})) CHECK(v.back() - v.front() >= 12);
    for (const auto& v : voiceChords(progression("vi IV I V"))) CHECK(v.back() - v.front() <= 12);

    // An impossible range is widened to an octave instead of failing.
    for (const auto& v : voiceChords(progression("Am7 D9 G13 Cmaj7#11"), {.low = 60, .high = 62})) {
        CHECK(v.size() >= 3);
        CHECK(v.front() >= 48);
        CHECK(v.back() <= 84);
    }
    for (const auto& options : {VoicingOptions{.low = -50, .high = -20}, VoicingOptions{.low = 200, .high = 300}, VoicingOptions{.low = 90, .high = 20, .voices = 99}})
        for (const auto& v : voiceChords(progression("Am F"), options)) {
            CHECK(v.size() >= 3);
            CHECK(v.front() >= 0);
            CHECK(v.back() <= 127);
        }
}

TEST_CASE("low voicings leave room between the lowest notes") {
    for (const auto& v : voiceChords(progression("vi IV I V ii7 V7"), {.low = 36, .high = 60, .voices = 4}))
        for (std::size_t i = 0; i + 1 < v.size(); ++i)
            if (v[i] < 46) CHECK(v[i + 1] - v[i] >= 5);
}

TEST_CASE("silent chords have no voicing and nothing breaks without chords") {
    const auto v = voiceChords(progression("Am N.C. F"));
    CHECK(v[0].size() == 3);
    CHECK(v[1].empty());
    CHECK(v[2].size() == 3);
    CHECK(voiceChords({}).empty());
    CHECK(voiceChords(progression("N.C."))[0].empty());
}

TEST_CASE("the bass note lies in the octave from the lowest pitch") {
    CHECK(bassPitch(*parseChord("E"), 28) == 28);
    CHECK(bassPitch(*parseChord("D#"), 28) == 39);
    CHECK(bassPitch(*parseChord("C/G"), 28) == 31);
}

// --------------------------------------------------------------------------------------- recognition
TEST_CASE("chords are recognised in block chords, arpeggios and melodies with passing notes") {
    const std::vector<Note> block{note(57, 0, 4), note(60, 0, 4), note(64, 0, 4)};
    CHECK(recogniseChord(block, 0, 3840, kC)->name == "Am");
    std::vector<Note> inverted{note(52, 0, 4), note(60, 0, 4), note(67, 0, 4)};
    CHECK(recogniseChord(inverted, 0, 3840, kC)->name == "C/E");
    const std::vector<Note> broken{note(53, 0, .5), note(60, .5, .5), note(57, 1, .5), note(60, 1.5, .5)};
    CHECK(recogniseChord(broken, 0, 1920, kC)->name == "F");
    const std::vector<Note> passing{note(48, 0, 4), note(64, 0, 1), note(65, 1, .5), note(67, 1.5, 1.5), note(69, 3, .5), note(67, 3.5, .5)};
    CHECK(recogniseChord(passing, 0, 3840, kC)->name == "C");
    const std::vector<Note> seventh{note(43, 0, 2), note(59, 0, 2), note(62, 0, 2), note(65, 0, 2)};
    CHECK(recogniseChord(seventh, 0, 1920, kC)->name == "G7");
    const std::vector<Note> power{note(40, 0, 2), note(47, 0, 2)};
    CHECK(recogniseChord(power, 0, 1920, kC)->name == "E5");
    CHECK(recogniseChord({note(58, 0, 1), note(62, 0, 1), note(65, 0, 1)}, 0, 960, kF)->name == "Bb");

    CHECK_FALSE(recogniseChord({}, 0, 3840, kC).has_value());
    CHECK_FALSE(recogniseChord({note(60, 0, 4)}, 0, 3840, kC).has_value());                                   // a single note is no chord
    CHECK_FALSE(recogniseChord({note(60, 0, 1), note(61, 0, 1), note(62, 0, 1), note(63, 0, 1)}, 0, 960, kC).has_value());
    auto muted = block;
    for (auto& n : muted) n.muted = true;
    CHECK_FALSE(recogniseChord(muted, 0, 3840, kC).has_value());
}

TEST_CASE("a progression is recognised from its own voicings") {
    for (const char* song : {"Am | F | C | G", "Dm7 | G7 | Cmaj7 | Am7", "Am F | C G | F | E7", "C | N.C. | F | Bb"}) {
        const auto p = progression(song);
        const auto voicings = voiceChords(p);
        std::vector<Note> notes;
        for (std::size_t i = 0; i < voicings.size(); ++i) {
            const auto& c = p.chords[i];
            if (!c.silent()) notes.push_back(note(bassPitch(c.chord, 36), ticksToBeats(c.start), ticksToBeats(c.length)));
            for (const int pitch : voicings[i]) notes.push_back(note(pitch, ticksToBeats(c.start), ticksToBeats(c.length)));
        }
        CHECK(printProgression(recogniseProgression(notes, p.length(), kC)) == song);
    }
}
