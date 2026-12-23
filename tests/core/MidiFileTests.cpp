#include "core/Document.h"
#include "core/Edit.h"
#include "core/MidiFile.h"
#include "core/ProjectJson.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <random>
#include <string>
#include <vector>

using namespace bitlody;
using namespace bitlody::edit;

// See EditTests.cpp.
namespace bitlody::testing {
Project sampleSong();
std::string problemsIn(const Project& project);
Result<void> randomEdit(Project& project, std::mt19937& random);
}  // namespace bitlody::testing

using namespace bitlody::testing;

namespace {

Tick beats(double b) { return beatsToTicks(b); }

template <class T>
T must(Result<T> r) {
    if (!r) FAIL(r.error().code << ": " << r.error().message << " / " << r.error().hint);
    return std::move(*r);
}
void must(Result<void> r) {
    if (!r) FAIL(r.error().code << ": " << r.error().message << " / " << r.error().hint);
}

std::string json(const Project& p) {
    Json j = projectToJson(p);
    j.erase("nextId");
    return j.dump();
}

// ------------------------------------------------------------------------------- files made by hand
std::string bytes(std::initializer_list<int> list) {
    std::string s;
    for (const int b : list) s += static_cast<char>(b);
    return s;
}

std::string big(std::uint32_t value, int size) {
    std::string s;
    for (int i = size - 1; i >= 0; --i) s += static_cast<char>((value >> (8 * i)) & 255u);
    return s;
}

// A track event by event: the delay in ticks of the file, then the bytes of the event.
struct Raw {
    std::string data;

    Raw& delay(std::uint32_t ticks) {
        for (int shift = 21; shift > 0; shift -= 7)
            if ((ticks >> shift) != 0) data += static_cast<char>(((ticks >> shift) & 127u) | 128u);
        data += static_cast<char>(ticks & 127u);
        return *this;
    }
    Raw& at(std::uint32_t ticks, std::initializer_list<int> event) {
        delay(ticks).data += bytes(event);
        return *this;
    }
    Raw& meta(std::uint32_t ticks, int type, const std::string& content) {
        delay(ticks).data += bytes({0xFF, type, static_cast<int>(content.size())}) + content;
        return *this;
    }
    Raw& name(const std::string& text) { return meta(0, 0x03, text); }
    // A note of a channel (1..16) right after what came before.
    Raw& note(int channel, int pitch, std::uint32_t length, int velocity = 100) { return at(0, {0x8F + channel, pitch, velocity}).at(length, {0x7F + channel, pitch, 0}); }
    std::string end(std::uint32_t ticks = 0) const { return Raw(*this).at(ticks, {0xFF, 0x2F, 0x00}).data; }
};

std::string chunk(const std::string& type, const std::string& data) { return type + big(static_cast<std::uint32_t>(data.size()), 4) + data; }

std::string midi(int format, int division, const std::vector<std::string>& tracks) {
    std::string s = chunk("MThd", big(static_cast<std::uint32_t>(format), 2) + big(static_cast<std::uint32_t>(tracks.size()), 2) + big(static_cast<std::uint32_t>(division), 2));
    for (const auto& t : tracks) s += chunk("MTrk", t);
    return s;
}

// ------------------------------------------------------------------------------------ readable values
// "pitch@start+length" in beats.
std::string text(const std::vector<Note>& notes) {
    std::string s;
    for (const auto& n : notes) s += (s.empty() ? "" : " ") + std::to_string(n.pitch) + "@" + beatsText(n.start) + "+" + beatsText(n.length);
    return s;
}
// "kind=value@position"
std::string text(const std::vector<ControlPoint>& controls) {
    std::string s;
    for (const auto& c : controls) s += (s.empty() ? "" : " ") + std::to_string(c.kind) + "=" + std::to_string(c.value) + "@" + beatsText(c.pos);
    return s;
}
std::string text(const std::vector<TempoPoint>& tempo) {
    std::string s;
    for (const auto& t : tempo) s += (s.empty() ? "" : " ") + numberText(t.bpm, 3) + "@" + beatsText(t.pos);
    return s;
}
std::string text(const std::vector<Meter>& meters) {
    std::string s;
    for (const auto& m : meters) s += (s.empty() ? "" : " ") + std::to_string(m.num) + "/" + std::to_string(m.den) + "@" + beatsText(m.pos);
    return s;
}
std::string text(const std::vector<AutomationPoint>& points) {
    std::string s;
    for (const auto& a : points) s += (s.empty() ? "" : " ") + numberText(a.value, 2) + "@" + beatsText(a.pos) + (a.hold ? "" : "~");
    return s;
}
std::string joined(const std::vector<std::string>& lines) {
    std::string s;
    for (const auto& l : lines) s += l + "\n";
    return s;
}

Note note(int pitch, double start, double length, int velocity = 100) {
    Note n;
    n.pitch = static_cast<std::uint8_t>(pitch);
    n.velocity = static_cast<std::uint8_t>(velocity);
    n.start = beats(start);
    n.length = beats(length);
    return n;
}

// Everything about a file as text, to compare two of them.
std::string text(const MidiFile& f) {
    std::string s = f.name + " | " + text(f.tempo) + " | " + text(f.meters) + " | " + (f.key ? std::to_string(f.key->root) + f.key->scale : "") + "\n";
    for (const auto& m : f.markers) s += m.name + "@" + beatsText(m.pos) + "\n";
    for (const auto& p : f.parts) {
        s += p.name + " | " + std::to_string(p.channel) + " | " + std::to_string(p.program) + (p.drums ? " drums | " : " | ") + std::to_string(p.bendRange) + " | ";
        for (const auto& n : p.notes) s += std::to_string(n.pitch) + "." + std::to_string(n.velocity) + "@" + std::to_string(n.start) + "+" + std::to_string(n.length) + " ";
        s += "| " + text(p.controls) + "\n";
    }
    return s;
}

// The clip that addMidiFile() made on a track.
const Clip& clipOn(const Project& p, TrackId id) {
    const Track* t = p.findTrack(id);
    REQUIRE(t);
    REQUIRE(t->clips.size() == 1);
    return *t->clips.front();
}

}  // namespace

// ------------------------------------------------------------------------------------------ reading
TEST_CASE("midi file: format 0") {
    Raw t;
    t.name("My Song").meta(0, 0x51, bytes({0x07, 0xA1, 0x20})).meta(0, 0x58, bytes({3, 2, 24, 8})).meta(0, 0x59, bytes({0xFF, 1})).meta(0, 0x06, "Intro");
    t.at(0, {0xC0, 33}).at(0, {0xC9, 8});
    t.at(0, {0x90, 36, 100}).at(0, {0x99, 42, 127});
    t.at(480, {0x90, 36, 0}).at(0, {38, 80});                   // velocity 0 ends a note; then without a status byte
    t.at(0, {0x89, 42, 64});
    t.at(240, {0x80, 38, 64});
    t.at(720, {0xF0, 3, 1, 2, 0xF7});                           // system exclusive data is skipped
    t.meta(0, 0x51, bytes({0x07, 0x0A, 0xE2}));                 // 130 BPM
    t.meta(0, 0x06, "Verse");
    const MidiFile f = must(midiFileFromBytes(midi(0, 480, {t.end()})));

    CHECK(f.name == "My Song");
    CHECK(text(f.tempo) == "120.000@0 130.000@3");
    CHECK(text(f.meters) == "3/4@0");
    REQUIRE(f.key);
    CHECK(f.key->root == 2);
    CHECK(f.key->scale == "minor");
    REQUIRE(f.markers.size() == 2);
    CHECK(f.markers[1].name == "Verse");
    CHECK(f.markers[1].pos == beats(3));
    REQUIRE(f.parts.size() == 2);
    CHECK(f.parts[0].channel == 1);
    CHECK(f.parts[0].program == 33);
    CHECK_FALSE(f.parts[0].drums);
    CHECK(f.parts[0].name.empty());                             // the name of the track is the title of the song
    CHECK(text(f.parts[0].notes) == "36@0+1 38@1+0.5");
    CHECK(f.parts[0].notes[1].velocity == 80);
    CHECK(f.parts[1].channel == 10);
    CHECK(f.parts[1].program == 8);
    CHECK(f.parts[1].drums);
    CHECK(text(f.parts[1].notes) == "42@0+1");
    CHECK(f.warnings.empty());
}

TEST_CASE("midi file: format 1 and names") {
    const std::string file = midi(1, 96, {
        Raw().name("Title").meta(0, 0x51, bytes({0x09, 0x27, 0xC0})).end(),
        Raw().name("Lead").note(1, 60, 96).note(1, 64, 48).end(),
        Raw().name("Both hands").note(2, 60, 96).note(3, 40, 96).end(),
        Raw().meta(0, 0x04, "Contrabass").note(4, 30, 24).end(),
        Raw().name("Nothing in here").end(),
    });
    const MidiFile f = must(midiFileFromBytes(file));
    CHECK(f.name == "Title");
    CHECK(text(f.tempo) == "100.000@0");
    CHECK(f.meters.empty());
    CHECK_FALSE(f.key);
    REQUIRE(f.parts.size() == 4);
    CHECK(f.parts[0].name == "Lead");
    CHECK(text(f.parts[0].notes) == "60@0+1 64@1+0.5");
    CHECK(f.parts[1].name.empty());                             // two parts cannot both have the name of the track
    CHECK(f.parts[1].channel == 2);
    CHECK(f.parts[2].channel == 3);
    CHECK(text(f.parts[2].notes) == "40@1+1");
    CHECK(f.parts[3].name == "Contrabass");
    CHECK(f.parts[3].program == -1);

    // A single track with a single part has a name of its own.
    const MidiFile clip = must(midiFileFromBytes(midi(0, 96, {Raw().name("Riff").note(1, 60, 96).end()})));
    CHECK(clip.parts.at(0).name == "Riff");
    CHECK(clip.name.empty());
}

TEST_CASE("midi file: texts are always valid UTF-8") {
    const auto name = [](const std::string& raw) { return must(midiFileFromBytes(midi(1, 96, {Raw().name(raw).end()}))).name; };
    CHECK(name("钢琴 Piano") == "钢琴 Piano");
    CHECK(name("Fl\xF6te") == "Flöte");
    CHECK(name("Don\x92t \x80") == "Don’t €");
    CHECK(name("  Bass\r\n\t") == "Bass");
    CHECK(name(std::string("a\0b", 3)) == "a b");
    CHECK(name("\xC0\xAF") == "À¯");                             // too long for its value, so it is no UTF-8
    CHECK(name("\xED\xA0\x80") == "í\u00A0€");                    // half of a surrogate pair
    CHECK(name("\x81\xE9") == "?é");
}

TEST_CASE("midi file: resolutions") {
    // Positions are converted one by one and do not drift.
    Raw t;
    for (int i = 0; i < 70; ++i) t.note(1, 60, 1);
    const MidiFile f = must(midiFileFromBytes(midi(0, 7, {t.end()})));
    REQUIRE(f.parts.at(0).notes.size() == 70);
    CHECK(f.parts[0].notes[7].start == beats(1));
    CHECK(f.parts[0].notes[69].start == 9463);                  // 69 * 960 / 7 = 9462.9
    CHECK(f.parts[0].notes[69].end() == beats(10));

    const MidiFile fine = must(midiFileFromBytes(midi(0, 32767, {Raw().at(32767, {0x90, 60, 1}).at(32767, {0x80, 60, 0}).end()})));
    CHECK(text(fine.parts.at(0).notes) == "60@1+1");
}

TEST_CASE("midi file: ends of notes") {
    SECTION("the same pitch twice: first in, first out") {
        const MidiFile f = must(midiFileFromBytes(midi(0, 96, {Raw().at(0, {0x90, 60, 10}).at(96, {60, 20}).at(96, {60, 0}).at(96, {60, 0}).end()})));
        CHECK(text(f.parts.at(0).notes) == "60@0+2 60@1+2");
        CHECK(f.parts[0].notes[0].velocity == 10);
    }
    SECTION("without an end") {
        const MidiFile f = must(midiFileFromBytes(midi(0, 96, {Raw().at(0, {0x90, 60, 100}).at(96, {0x90, 62, 100}).end(192)})));
        CHECK(text(f.parts.at(0).notes) == "60@0+3 62@1+2");
        CHECK(joined(f.warnings) == "2 notes have no end in the file. They last until the end of the track now.\n");
    }
    SECTION("without a length") {
        const MidiFile f = must(midiFileFromBytes(midi(0, 96, {Raw().note(10, 36, 0).at(96, {0x99, 36, 100}).end()})));
        CHECK(f.parts.at(0).notes[0].length == kShortest);
        CHECK(f.parts.at(0).notes[1].length == kShortest);
    }
    SECTION("an end without a note") {
        const MidiFile f = must(midiFileFromBytes(midi(0, 96, {Raw().at(0, {0x80, 60, 0}).note(1, 62, 96).at(0, {0x80, 62, 0}).end()})));
        CHECK(text(f.parts.at(0).notes) == "62@0+1");
        CHECK(f.warnings.empty());
    }
    SECTION("all notes off") {
        const MidiFile f = must(midiFileFromBytes(midi(0, 96, {Raw().at(0, {0x90, 60, 100}).at(0, {64, 100}).at(96, {0xB0, 123, 0}).at(96, {0x80, 60, 0}).end()})));
        CHECK(text(f.parts.at(0).notes) == "60@0+1 64@0+1");
        CHECK(f.parts[0].controls.empty());
    }
}

TEST_CASE("midi file: controllers") {
    Raw t;
    t.at(0, {0xB0, 0, 1}).at(0, {32, 2}).at(0, {7, 90}).at(0, {64, 127}).at(0, {0xE0, 0x7F, 0x7F}).at(0, {0xD0, 55}).at(0, {0x90, 60, 100});
    t.at(48, {0xA0, 60, 77}).at(48, {0xB0, 1, 30});
    t.at(48, {0xB0, 121, 0});                                   // resets what is played, but not the volume
    t.at(48, {0x80, 60, 0});
    const MidiFile f = must(midiFileFromBytes(midi(0, 96, {t.end()})));
    CHECK(text(f.parts.at(0).controls) == "7=90@0 64=127@0 128=16383@0 129=55@0 1=30@1 1=0@1.5 64=0@1.5 128=8192@1.5 129=0@1.5");
    CHECK(joined(f.warnings) == "The pressure of single keys (polyphonic aftertouch) was left out.\n");
    CHECK(f.parts[0].bendRange == 2);

    Raw range;
    range.at(0, {0xB0, 101, 0}).at(0, {100, 0}).at(0, {6, 12}).at(0, {101, 127}).at(0, {100, 127}).at(0, {6, 40}).note(1, 60, 96);
    CHECK(must(midiFileFromBytes(midi(0, 96, {range.end()}))).parts.at(0).bendRange == 12);
    Raw other;                                                  // a parameter of the maker, not the range
    other.at(0, {0xB0, 101, 0}).at(0, {100, 0}).at(0, {99, 1}).at(0, {98, 8}).at(0, {6, 40}).note(1, 60, 96);
    CHECK(must(midiFileFromBytes(midi(0, 96, {other.end()}))).parts.at(0).bendRange == 2);
}

TEST_CASE("midi file: which program a note has") {
    SECTION("changes on the way") {
        const MidiFile f = must(midiFileFromBytes(midi(1, 96, {Raw().name("Ch 1").note(1, 50, 96).at(0, {0xC0, 5}).note(1, 60, 96).at(0, {0xC0, 9}).note(1, 70, 96).at(0, {0xC0, 5}).note(1, 61, 96).end()})));
        REQUIRE(f.parts.size() == 3);
        CHECK(f.parts[0].program == -1);
        CHECK(text(f.parts[0].notes) == "50@0+1");
        CHECK(f.parts[1].program == 5);
        CHECK(text(f.parts[1].notes) == "60@1+1 61@3+1");
        CHECK(f.parts[2].program == 9);
        CHECK(f.parts[0].name.empty());
    }
    SECTION("all tracks on one channel") {
        const MidiFile f = must(midiFileFromBytes(midi(1, 96, {
            Raw().name("A").at(0, {0xC0, 1}).at(0, {0xB0, 7, 50}).note(1, 60, 96).end(),
            Raw().name("B").at(0, {0xC0, 2}).at(0, {0xB0, 7, 60}).at(0, {0xE0, 0, 0}).note(1, 62, 96).end(),
            Raw().name("C").note(1, 64, 96).end(),
        })));
        REQUIRE(f.parts.size() == 3);
        CHECK(f.parts[0].program == 1);
        CHECK(text(f.parts[0].controls) == "7=50@0");           // and not the bend of the other instrument
        CHECK(f.parts[1].program == 2);
        CHECK(text(f.parts[1].controls) == "7=60@0 128=0@0");
        CHECK(f.parts[2].program == 2);                         // it says nothing itself, so the channel counts
        CHECK(f.parts[2].controls.empty());
    }
    SECTION("a track that sets up the others") {
        const MidiFile f = must(midiFileFromBytes(midi(1, 96, {
            Raw().name("Setup").at(0, {0xC0, 40}).at(0, {0xC1, 41}).at(0, {0xB0, 7, 50}).at(0, {0xB1, 7, 60}).at(96, {0xB0, 7, 55}).end(),
            Raw().name("A").at(48, {0xB0, 7, 80}).note(1, 60, 96).end(),
            Raw().name("B").note(2, 62, 96).end(),
        })));
        REQUIRE(f.parts.size() == 2);
        CHECK(f.parts[0].program == 40);
        CHECK(text(f.parts[0].controls) == "7=50@0 7=80@0.5 7=55@1");
        CHECK(f.parts[1].program == 41);
        CHECK(text(f.parts[1].controls) == "7=60@0");
        CHECK(f.name == "Setup");
    }
    SECTION("more than sixteen channels") {
        const MidiFile f = must(midiFileFromBytes(midi(1, 96, {
            Raw().meta(0, 0x21, bytes({0})).at(0, {0xC0, 1}).note(1, 60, 96).end(),
            Raw().meta(0, 0x21, bytes({1})).note(1, 62, 96).note(10, 36, 96).end(),
        })));
        REQUIRE(f.parts.size() == 3);
        CHECK(f.parts[1].channel == 17);
        CHECK(f.parts[1].program == -1);
        CHECK(f.parts[2].channel == 26);
        CHECK(f.parts[2].drums);
    }
}

TEST_CASE("midi file: tempo and meters") {
    Raw t;
    t.meta(96, 0x51, bytes({0x07, 0xA1, 0x20})).meta(0, 0x51, bytes({0x09, 0x27, 0xC0}));       // the second one counts
    t.meta(96, 0x51, bytes({0x09, 0x27, 0xC0})).meta(0, 0x51, bytes({0, 0, 0}));                // nothing new, impossible
    t.meta(96, 0x51, bytes({0, 0, 1}));                                                         // faster than possible
    t.meta(120, 0x58, bytes({6, 3, 24, 8})).meta(0, 0x58, bytes({4, 9, 24, 8})).meta(0, 0x58, bytes({0, 2, 24, 8}));
    t.meta(0, 0x59, bytes({9, 0})).meta(0, 0x59, bytes({3, 0})).meta(10, 0x59, bytes({0, 0}));
    const MidiFile f = must(midiFileFromBytes(midi(1, 96, {t.end()})));
    CHECK(text(f.tempo) == "120.000@0 100.000@1 999.000@3");
    CHECK(text(f.meters) == "4/4@0 6/8@4");                     // moved to the nearest bar line
    REQUIRE(f.key);
    CHECK(f.key->root == 9);                                    // three sharps: A major
    CHECK(f.key->scale == "major");
}

TEST_CASE("midi file: files that cannot be used") {
    const auto error = [](const std::string& file) {
        const auto r = midiFileFromBytes(file);
        REQUIRE_FALSE(r);
        return r.error().code + ": " + r.error().message;
    };
    const std::string track = Raw().note(1, 60, 96).end();
    CHECK(error("") == "bad_file: This is not a MIDI file: it does not begin with \"MThd\".");
    CHECK(error("RIFF....WAVE") == "bad_file: This is not a MIDI file: it does not begin with \"MThd\".");
    CHECK(error("MThd") == "bad_file: The header of this MIDI file is damaged.");
    CHECK(error(midi(1, 0, {track})) == "bad_file: The header of this MIDI file is damaged.");
    CHECK(error(midi(1, 96, {})) == "bad_file: There are no tracks in this MIDI file.");
    CHECK(error(midi(1, 0xE728, {track})) == "unsupported_format: This MIDI file counts time in film frames (SMPTE, 25 per second) instead of beats, so its notes cannot be placed in bars.");
    CHECK(error(midi(2, 96, {track})) == "unsupported_format: This MIDI file has format 2, a collection of separate patterns.");
    CHECK(error(midi(7, 96, {track})) == "unsupported_format: This MIDI file has format 7.");
}

TEST_CASE("midi file: damaged and unusual files are read as far as possible") {
    const std::string good = Raw().name("Good").note(1, 60, 96).end();
    const auto notes = [](const MidiFile& f) { std::string s; for (const auto& p : f.parts) s += text(p.notes) + ";"; return s; };

    SECTION("the end is missing") {
        const std::string whole = midi(1, 96, {good, Raw().note(1, 62, 96).note(1, 64, 96).end()});
        const MidiFile f = must(midiFileFromBytes(whole.substr(0, whole.size() - 7)));
        CHECK(notes(f) == "60@0+1;62@0+1 64@1+0.031;");
        CHECK(joined(f.warnings) == "The file ends in the middle of track 2, at beat 1.\n1 note has no end in the file. It lasts until the end of the track now.\n");
    }
    SECTION("nonsense in the middle") {
        const MidiFile f = must(midiFileFromBytes(midi(1, 96, {Raw().note(1, 60, 96).at(96, {0x90, 200, 100}).note(1, 62, 96).end(), good})));
        CHECK(notes(f) == "60@0+1;60@0+1;");
        CHECK(joined(f.warnings) == "Track 1 is damaged after beat 1, the rest of it was left out.\n");
        CHECK(joined(must(midiFileFromBytes(midi(1, 96, {Raw().at(0, {60, 100}).end(), good}))).warnings) == "Track 1 is damaged after beat 0, the rest of it was left out.\n");      // no status byte yet
        CHECK(joined(must(midiFileFromBytes(midi(1, 96, {Raw().at(0, {0xF4}).end(), good}))).warnings) == "Track 1 is damaged after beat 0, the rest of it was left out.\n");
        CHECK(joined(must(midiFileFromBytes(midi(1, 96, {bytes({0xFF, 0xFF, 0xFF, 0xFF, 0x7F, 0x90, 60, 100}), good}))).warnings) == "Track 1 is damaged after beat 0, the rest of it was left out.\n");
    }
    SECTION("other chunks, a longer header, bytes around the file") {
        const std::string header = chunk("MThd", big(1, 2) + big(1, 2) + big(96, 2) + "more");
        CHECK(notes(must(midiFileFromBytes(header + chunk("XFIH", "abc") + chunk("MTrk", good)))) == "60@0+1;");
        const std::string file = midi(0, 96, {good});
        CHECK(notes(must(midiFileFromBytes("RIFF" + big(0, 4) + "RMIDdata" + big(0, 4) + file + "LIST" + big(0xFFFFFFFF, 4) + "abc"))) == "60@0+1;");
        CHECK(must(midiFileFromBytes(file + "\r\n")).warnings.empty());
    }
    SECTION("without the mark at the end of the track") {
        const MidiFile f = must(midiFileFromBytes(midi(1, 96, {Raw().note(1, 60, 96).data, good})));
        CHECK(notes(f) == "60@0+1;60@0+1;");
        CHECK(f.warnings.empty());
    }
    SECTION("what comes after the end of the track") {
        CHECK(notes(must(midiFileFromBytes(midi(1, 96, {good + Raw().note(1, 70, 96).end()})))) == "60@0+1;");
    }
    SECTION("endless") {
        Raw t;
        for (int i = 0; i < 100; ++i) t.at(0x0FFFFFFF, {0x90, 60, 100});
        const MidiFile f = must(midiFileFromBytes(midi(1, 1, {t.end(), good})));
        CHECK(f.parts.size() == 1);
        CHECK(joined(f.warnings) == "Track 1 goes on after beat 1000000, what comes there was left out.\n");
    }
}

namespace {

// What every file that was read must be like.
void checkSound(const MidiFile& f) {
    const auto inOrder = [](const auto& list) { return std::is_sorted(list.begin(), list.end(), [](const auto& a, const auto& b) { return a.pos < b.pos; }); };
    REQUIRE((f.tempo.empty() || f.tempo.front().pos == 0));
    REQUIRE((f.meters.empty() || f.meters.front().pos == 0));
    REQUIRE(inOrder(f.tempo));
    REQUIRE(inOrder(f.meters));
    REQUIRE(inOrder(f.markers));
    for (const auto& p : f.parts) {
        REQUIRE_FALSE(p.notes.empty());
        REQUIRE(std::is_sorted(p.notes.begin(), p.notes.end(), noteOrder));
        REQUIRE(inOrder(p.controls));
        REQUIRE(p.channel >= 1);
        REQUIRE((p.program >= -1 && p.program < 128));
        for (const auto& n : p.notes) REQUIRE((n.start >= 0 && n.length > 0 && n.pitch < 128 && n.velocity > 0 && n.velocity < 128 && n.end() <= kMaxPosition + kShortest));
        for (const auto& c : p.controls) REQUIRE((c.pos >= 0 && c.kind >= 0 && c.kind <= ControlPoint::pressure && c.value >= 0 && c.value < 16384));
    }
}

}  // namespace

TEST_CASE("midi file: random damage never does harm") {
    const auto seed = GENERATE(range(1u, 21u));
    INFO("seed " << seed);
    std::mt19937 random(seed);
    Raw t;
    t.name("Song").meta(0, 0x51, bytes({7, 0xA1, 0x20})).meta(0, 0x58, bytes({4, 2, 24, 8})).meta(0, 0x06, "Mark").at(0, {0xC0, 4}).at(0, {0xB0, 7, 99});
    for (int i = 0; i < 12; ++i) t.note(1 + i % 3, 60 + i, 100).at(3, {0xE1, i, 64});
    const std::string whole = midi(1, 96, {t.end(), t.end(), t.end()});
    for (int round = 0; round < 300; ++round) {
        std::string file = whole;
        for (int i = static_cast<int>(random() % 6); i >= 0 && !file.empty(); --i) {
            const std::size_t at = random() % file.size();
            switch (random() % 4) {
                case 0: file[at] = static_cast<char>(random()); break;
                case 1: file.erase(at, 1 + random() % 20); break;
                case 2: file.insert(at, 1 + random() % 5, static_cast<char>(random())); break;
                default: file.resize(at + 1); break;
            }
        }
        const auto r = midiFileFromBytes(file);
        if (!r) {
            REQUIRE_FALSE(r.error().message.empty());
            continue;
        }
        checkSound(*r);
        for (const auto& w : r->warnings) REQUIRE_NOTHROW(Json(w).dump());       // valid UTF-8
        Project p = Project::createEmpty();
        if (const auto tracks = addMidiFile(p, *r)) {
            REQUIRE(tracks->size() == r->parts.size());
            REQUIRE(problemsIn(p) == "");
            REQUIRE_NOTHROW(projectToJson(p).dump());
        }
        const auto again = midiFileFromBytes(midiFileToBytes(*r));
        REQUIRE(again);
        REQUIRE(again->parts.size() == r->parts.size());
        REQUIRE(again->warnings.empty());
    }
}

// ------------------------------------------------------------------------------------ into a song
TEST_CASE("midi file: added to a song") {
    const std::string bytesOfFile = midi(1, 96, {
        Raw().name("Song").meta(0, 0x51, bytes({0x09, 0x27, 0xC0})).meta(0, 0x58, bytes({3, 2, 24, 8})).meta(0, 0x59, bytes({1, 0})).meta(288, 0x06, "Verse").end(),
        Raw().name("Lead").at(0, {0xC0, 80}).at(0, {0xB0, 7, 127}).at(0, {10, 0}).at(0, {64, 127}).at(0, {1, 20}).at(0, {91, 0}).at(400, {0xB0, 1, 30}).note(1, 60, 96).at(0, {0xB0, 1, 40}).note(1, 62, 96).at(600, {0xB0, 1, 50}).end(),
        Raw().name("Lead").at(0, {0xC1, 81}).note(2, 48, 96).end(),
        Raw().at(0, {0xC2, 32}).note(3, 36, 288).end(),
        Raw().note(10, 38, 12).end(),
        Raw().note(5, 70, 12).end(),
    });
    const MidiFile f = must(midiFileFromBytes(bytesOfFile));
    MidiImport options;
    std::string asked;
    options.devices = [&](const MidiPart& part) {
        asked += std::to_string(part.program) + (part.drums ? " drums, " : ", ");
        Device synth, filter;
        synth.type = part.drums ? "drums" : "synth";
        filter.type = "filter";
        return std::vector<Device>{synth, filter};
    };
    Project p = Project::createEmpty();
    const auto tracks = must(addMidiFile(p, f, options));
    REQUIRE(tracks.size() == 5);
    CHECK(problemsIn(p) == "");
    CHECK(asked == "80, 81, 32, -1 drums, -1, ");
    CHECK(text(p.tempo) == "100.000@0");
    CHECK(text(p.meters) == "3/4@0");
    CHECK(p.key.root == 7);
    REQUIRE(p.markers.size() == 1);
    CHECK(p.markers[0].pos == beats(3));

    std::string names;
    for (const TrackId id : tracks) names += p.findTrack(id)->name + ", ";
    CHECK(names == "Lead, Lead 2, Acoustic Bass, Drums, Instrument 5, ");
    const Track& lead = *p.findTrack(tracks[0]);
    CHECK(lead.type == TrackType::instrument);
    REQUIRE(lead.devices.size() == 2);
    CHECK(lead.devices[0]->type == "synth");
    CHECK(lead.devices[1]->type == "filter");
    CHECK(p.findTrack(tracks[3])->devices[0]->type == "drums");
    CHECK(lead.volumeDb == Catch::Approx(4.15).margin(0.01));
    CHECK(lead.pan == -1.0);
    CHECK(lead.automation.empty());

    // The clip lies between bar lines. It begins with the controllers that are in force there.
    const Clip& clip = clipOn(p, tracks[0]);
    CHECK(clip.name == "Lead");
    CHECK(clip.start == beats(3));
    CHECK(clip.length == beats(6));
    CHECK(text(clip.midi->notes) == "60@1.167+1 62@2.167+1");
    CHECK(text(clip.midi->controls) == "64=127@0 1=20@0 1=30@1.167 1=40@2.167");
    CHECK(clip.midi->notes[0].id);
    CHECK(clipOn(p, tracks[2]).length == beats(3));             // up to a bar line, not one bar more

    // The project is whole: it can be saved and undone.
    CHECK(projectFromJson(projectToJson(p)));
}

TEST_CASE("midi file: added at another place") {
    MidiFile f;
    f.tempo = {{0, 90.0}, {beats(4), 95.0}};
    f.meters = {{0, 3, 4}};
    f.key = Key{5, "minor"};
    f.markers.push_back({{}, beats(2), 0, "In the file"});
    MidiPart part;
    part.notes = {note(60, 0, 1), note(62, 4, 1)};
    f.parts = {part};

    Project song = sampleSong();
    song.tempo = {{0, 120.0}, {beats(4), 130.0}, {beats(100), 140.0}};
    song.meters = {{0, 4, 4}};
    song.key = {0, "major"};
    MidiImport options;
    options.at = beats(8);
    options.index = 1;
    options.parent = song.tracks[0]->id;                        // the group at the top

    Project p = song;
    const auto tracks = must(addMidiFile(p, f, options));
    CHECK(problemsIn(p) == "");
    CHECK(text(p.tempo) == "120.000@0 130.000@4 90.000@8 95.000@12");
    CHECK(text(p.meters) == "4/4@0 3/4@8");
    CHECK(p.key.root == 5);
    CHECK(p.markers.size() == song.markers.size() + 1);
    CHECK(p.trackIndex(tracks.at(0)) == 1);
    CHECK(p.findTrack(tracks[0])->parent == song.tracks[0]->id);
    CHECK(clipOn(p, tracks[0]).start == beats(8));
    CHECK(clipOn(p, tracks[0]).length == beats(6));

    // Only the notes.
    options.settings = options.markers = false;
    options.at = beats(9.5);
    p = song;
    const auto notes = must(addMidiFile(p, f, options));
    CHECK(text(p.tempo) == text(song.tempo));
    CHECK(text(p.meters) == text(song.meters));
    CHECK(p.key.root == 0);
    CHECK(p.markers.size() == song.markers.size());
    CHECK(clipOn(p, notes.at(0)).start == beats(9.5));          // the bars of the file count
    CHECK(clipOn(p, notes.at(0)).length == beats(6));
    CHECK(clipOn(p, notes.at(0)).name == "Instrument 3");

    // A file that says nothing about tempo and meter leaves them alone.
    f.tempo.clear();
    f.meters.clear();
    f.key.reset();
    options.settings = true;
    p = song;
    must(addMidiFile(p, f, options));
    CHECK(text(p.tempo) == text(song.tempo));
    CHECK(text(p.meters) == text(song.meters));
    CHECK(p.key.root == 0);

    // Several tracks at an index keep their order.
    f.parts = {part, part, part};
    f.parts[0].name = "A";
    f.parts[1].name = "B";
    f.parts[2].name = "A";
    p = song;
    const auto three = must(addMidiFile(p, f, options));
    CHECK(p.tracks[1]->name == "A");
    CHECK(p.tracks[2]->name == "B");
    CHECK(p.tracks[3]->name == "A 2");
    CHECK(three == std::vector<TrackId>{p.tracks[1]->id, p.tracks[2]->id, p.tracks[3]->id});

    const std::string before = json(p);
    options.at = -1;
    CHECK(addMidiFile(p, f, options).error().code == "out_of_range");
    options.at = kMaxPosition;
    f.markers.clear();
    f.parts[0].notes = {note(60, 4, 1)};
    CHECK_FALSE(addMidiFile(p, f, options));
    CHECK(json(p) == before);
}

TEST_CASE("midi file: volume and pan that change become automation") {
    MidiFile f;
    MidiPart part;
    part.notes = {note(60, 4, 8)};
    part.controls = {{0, 7, 50}, {beats(2), 7, 100}, {beats(5), 7, 80}, {beats(6), 7, 80}, {beats(7), 7, 0}, {beats(7), 7, 10}, {beats(12), 7, 127}, {beats(20), 7, 1}, {beats(20), 10, 127}};
    f.parts = {part};
    Project p = Project::createEmpty();
    MidiImport options;
    options.at = beats(4);
    const TrackId id = must(addMidiFile(p, f, options)).at(0);
    const Track& t = *p.findTrack(id);
    CHECK(t.volumeDb == 0.0);
    CHECK(t.pan == 0.0);                                        // what comes after the last note is not heard
    REQUIRE(t.automation.size() == 1);
    CHECK(t.automation[0]->target == ParamRef{{}, "volume"});
    CHECK(text(t.automation[0]->points) == "0.00@8 -3.88@9 -40.00@11");
    CHECK(clipOn(p, id).midi->controls.empty());
    CHECK(problemsIn(p) == "");
}

TEST_CASE("midi file: General MIDI names") {
    CHECK(gmName(0) == "Acoustic Grand Piano");
    CHECK(gmName(127) == "Gunshot");
    CHECK(gmName(32, false, true) == "原声贝斯");
    CHECK(gmName(73) == "Flute");
    CHECK(gmName(112) == "Tinkle Bell");
    CHECK(gmName(0, true) == "Drums");
    CHECK(gmName(-1, true, true) == "鼓");
    CHECK(gmName(-1).empty());
    CHECK(gmName(128).empty());
    std::map<std::string, int> uses;
    for (int i = 0; i < 128; ++i)
        for (const bool chinese : {false, true}) {
            CHECK_FALSE(gmName(i, false, chinese).empty());
            CHECK(++uses[gmName(i, false, chinese)] == 1);
        }
}

// ------------------------------------------------------------------------------------ out of a song
namespace {

struct Song {
    Project p = Project::createEmpty();
    TrackId a, b;
    Song() {
        a = must(addTrack(p, {TrackType::instrument, "A"}));
        b = must(addTrack(p, {TrackType::instrument, "B"}));
    }
    ClipId clip(TrackId track, double start, double length, std::vector<Note> notes, std::vector<ControlPoint> controls = {}) {
        const ClipId id = must(addMidiClip(p, track, beats(start), beats(length)));
        MidiContent content;
        content.notes = std::move(notes);
        content.controls = std::move(controls);
        must(setMidiContent(p, id, content));
        return id;
    }
    std::string notes(const MidiExport& options = {}) const {
        std::string s;
        for (const auto& part : must(midiFileFromProject(p, options)).parts) s += part.name + ": " + text(part.notes) + "; ";
        return s;
    }
};

}  // namespace

TEST_CASE("midi file: a song as it is heard") {
    Song s;
    const ClipId loop = s.clip(s.a, 2, 5, {note(60, 0, 1), note(62, 1, 4), note(64, 2, 1)});
    must(setClipLoop(s.p, loop, true, beats(2)));
    s.p.editClip(loop)->offset = beats(1);
    s.clip(s.b, 0, 2, {note(40, 0, 1), note(41, 1, 9)});
    CHECK(s.notes() == "A: 62@2+1 60@3+1 62@4+1 60@5+1 62@6+1; B: 40@0+1 41@1+1; ");

    SECTION("what is muted is left out") {
        const ClipId other = s.clip(s.b, 4, 1, {note(50, 0, 1)});
        s.p.editMidi(s.p.findTrack(s.b)->clips[0]->id, [](MidiContent& m) { m.notes[0].muted = true; m.notes[1].chance = 50; });
        CHECK(s.notes() == "A: 62@2+1 60@3+1 62@4+1 60@5+1 62@6+1; B: 41@1+1 50@4+1; ");
        s.p.editClip(other)->muted = true;
        CHECK(s.notes() == "A: 62@2+1 60@3+1 62@4+1 60@5+1 62@6+1; B: 41@1+1; ");
        const TrackId group = must(groupTracks(s.p, {s.a}));
        s.p.editTrack(group)->mute = true;
        CHECK(s.notes() == "B: 41@1+1; ");
        MidiExport options;                                     // unless they are asked for
        options.tracks = {group};
        CHECK(s.notes(options) == "A: 62@2+1 60@3+1 62@4+1 60@5+1 62@6+1; ");
        options.tracks = {s.b, s.a, s.b};
        CHECK(s.notes(options) == "A: 62@2+1 60@3+1 62@4+1 60@5+1 62@6+1; B: 41@1+1; ");
    }
    SECTION("tracks that have no notes") {
        const TrackId audio = must(addTrack(s.p, {TrackType::audio, "Vox"}));
        MidiExport options;
        options.tracks = {audio};
        CHECK(midiFileFromProject(s.p, options).error().message == audio.str() + " \"Vox\" has no notes.");
        options.tracks = {TrackId(999)};
        CHECK(midiFileFromProject(s.p, options).error().code == "not_found");
        const TrackId empty = must(addTrack(s.p, {TrackType::instrument, "Empty"}));
        options.tracks = {empty};
        CHECK(must(midiFileFromProject(s.p, options)).parts.empty());
    }
    SECTION("swing") {
        s.p.editTrack(s.a)->mute = true;
        s.clip(s.b, 0, 2, {note(40, 0, 0.25), note(41, 0.25, 0.25), note(42, 0.5, 0.25), note(43, 0.75, 0.5)});
        s.p.swing = 2.0 / 3.0;                                  // a triplet feel
        CHECK(s.notes() == "B: 40@0+0.333 41@0.333+0.167 42@0.5+0.333 43@0.833+0.5; ");
        MidiExport straight;
        straight.swing = false;
        CHECK(s.notes(straight) == "B: 40@0+0.25 41@0.25+0.25 42@0.5+0.25 43@0.75+0.5; ");
    }
}

TEST_CASE("midi file: controllers of a song as they are heard") {
    Song s;
    const auto controls = [&] { return text(must(midiFileFromProject(s.p)).parts.at(0).controls); };
    const ClipId loop = s.clip(s.a, 0, 4, {note(60, 0, 1)}, {{0, 1, 10}, {beats(1), 1, 20}, {beats(1), 64, 127}});
    must(setClipLoop(s.p, loop, true, beats(2)));
    CHECK(controls() == "1=10@0 1=20@1 64=127@1 64=0@2 1=10@2 1=20@3 64=127@3 64=0@4");

    // The next clip starts from neutral; a pedal that is held there goes on without a break.
    s.clip(s.a, 4, 4, {note(60, 0, 1)}, {{0, 64, 127}, {beats(2), 128, 0}});
    CHECK(controls() == "1=10@0 1=20@1 64=127@1 64=0@2 1=10@2 1=20@3 64=127@3 1=0@4 128=0@6 64=0@8");

    // A clip that begins later in its content has the values from before.
    must(removeClips(s.p, {loop}));
    s.p.editClip(s.p.findTrack(s.a)->clips[0]->id)->offset = beats(3);
    CHECK(must(midiFileFromProject(s.p)).parts.empty());        // no note is left
    s.p.editMidi(s.p.findTrack(s.a)->clips[0]->id, [](MidiContent& m) { m.notes[0].start = beats(4); });
    CHECK(controls() == "64=127@4 128=0@4 64=0@8");

    // The mixer, unless the clip has something to say about it.
    s.p.editTrack(s.a)->volumeDb = -6.0;
    s.p.editTrack(s.a)->pan = 1.0;
    CHECK(controls() == "7=71@0 10=127@0 64=127@4 128=0@4 64=0@8");
    s.p.editMidi(s.p.findTrack(s.a)->clips[0]->id, [](MidiContent& m) { m.controls = {{0, 7, 90}}; });
    CHECK(controls() == "10=127@0 7=90@4");
    s.p.editTrack(s.a)->volumeDb = kSilenceDb;
    s.p.editTrack(s.a)->pan = -1.0;
    s.p.editMidi(s.p.findTrack(s.a)->clips[0]->id, [](MidiContent& m) { m.controls.clear(); });
    CHECK(controls() == "7=0@0 10=1@0");
}

TEST_CASE("midi file: registered parameters stay complete on the way through a song") {
    Raw t;                                                      // sets the range of the bend, then chooses no parameter
    t.at(0, {0xB0, 101, 0}).at(0, {100, 0}).at(0, {6, 12}).at(0, {101, 127}).at(0, {100, 127}).at(0, {1, 5}).at(0, {1, 6});
    t.at(480, {0x90, 60, 100}).at(96, {60, 0});                 // in the second bar
    Song s;
    const TrackId track = must(addMidiFile(s.p, must(midiFileFromBytes(midi(0, 96, {t.end()}))))).at(0);
    const ClipId clip = s.p.findTrack(track)->clips.at(0)->id;
    CHECK(s.p.findClip(clip)->start == beats(4));
    const std::string range = "101=0@0 100=0@0 6=12@0 101=127@0 100=127@0";
    CHECK(text(s.p.findClip(clip)->midi->controls) == range + " 1=6@0");
    CHECK(must(midiFileFromBytes(midiFileToBytes(must(midiFileFromProject(s.p))))).parts.at(0).bendRange == 12);

    // Where a clip does not say anything about them, nothing is sent: zeros would be a range of 0.
    must(removeClips(s.p, {clip}));
    s.clip(track, 0, 4, {note(60, 0, 1)}, {{beats(2), 101, 0}, {beats(2), 100, 0}, {beats(2), 6, 12}});
    s.clip(track, 4, 4, {note(60, 0, 1)});
    CHECK(text(must(midiFileFromProject(s.p)).parts.at(0).controls) == "101=0@2 100=0@2 6=12@2");
}

TEST_CASE("midi file: channels") {
    Project p = Project::createEmpty();
    for (int i = 0; i < 32; ++i) {
        const TrackId t = must(addTrack(p, {TrackType::instrument, "T" + std::to_string(i)}));
        must(editNotes(p, must(addMidiClip(p, t, 0, beats(4))), [&](MidiContent& m) { return addNotes(m, {note(i, 0, 1)}); }));
    }
    MidiExport options;
    options.sound = [](const Track& t, MidiPart& part) {
        part.drums = t.name == "T2" || t.name == "T20";
        part.program = t.name == "T1" ? 12 : -1;
        if (t.name == "T3") part.bendRange = 12;
    };
    const MidiFile f = must(midiFileFromProject(p, options));
    std::string channels;
    for (const auto& part : f.parts) channels += std::to_string(part.channel) + " ";
    CHECK(channels == "1 2 10 3 4 5 6 7 8 9 11 12 13 14 15 16 17 18 19 20 10 21 22 23 24 25 27 28 29 30 31 32 ");

    // Everything arrives, also over the second port.
    const MidiFile again = must(midiFileFromBytes(midiFileToBytes(f)));
    REQUIRE(again.parts.size() == 32);
    for (std::size_t i = 0; i < 32; ++i) {
        CHECK(again.parts[i].channel == f.parts[i].channel);
        CHECK(again.parts[i].program == f.parts[i].program);
        CHECK(again.parts[i].drums == f.parts[i].drums);
        CHECK(again.parts[i].bendRange == f.parts[i].bendRange);
        CHECK(again.parts[i].name == f.parts[i].name);
        CHECK(text(again.parts[i].notes) == text(f.parts[i].notes));
    }
}

// ------------------------------------------------------------------------------------------ writing
TEST_CASE("midi file: bytes") {
    MidiFile f;
    f.name = "Hi";
    f.tempo = {{0, 120.0}};
    f.meters = {{0, 6, 8}};
    f.key = Key{2, "minor"};
    MidiPart part;
    part.name = "P";
    part.channel = 2;
    part.program = 5;
    part.notes = {note(60, 0, 1, 90), note(62, 1, 200)};
    part.controls = {{0, 64, 127}, {beats(1), 128, 8192 + 128}, {beats(1), 129, 7}};
    f.parts = {part};
    const std::string expected = bytes({'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 1, 0, 2, 3, 0xC0})
        + chunk("MTrk", bytes({0, 0xFF, 3, 2, 'H', 'i', 0, 0xFF, 0x51, 3, 0x07, 0xA1, 0x20, 0, 0xFF, 0x58, 4, 6, 3, 12, 8, 0, 0xFF, 0x59, 2, 0xFF, 1, 0, 0xFF, 0x2F, 0}))
        + chunk("MTrk", bytes({0, 0xFF, 3, 1, 'P', 0, 0xC1, 5, 0, 0xB1, 64, 127, 0, 0x91, 60, 90, 0x87, 0x40, 0x81, 60, 64, 0, 0xE1, 0, 65, 0, 0xD1, 7, 0, 0x91, 62, 100, 0x8B, 0xDC, 0x00, 0x81, 62, 64, 0, 0xFF, 0x2F, 0}));
    CHECK((midiFileToBytes(f) == expected));
    CHECK(text(must(midiFileFromBytes(expected))) == text(f));
}

TEST_CASE("midi file: what MIDI cannot say") {
    MidiFile f;
    SECTION("the same pitch twice at once") {
        MidiPart part;
        part.notes = {note(60, 0, 4), note(60, 1, 1), note(60, 1, 2), note(64, 0, 4)};
        std::sort(part.notes.begin(), part.notes.end(), noteOrder);
        f.parts = {part};
        CHECK(text(must(midiFileFromBytes(midiFileToBytes(f))).parts.at(0).notes) == "60@0+1 64@0+4 60@1+2");
    }
    SECTION("glides") {
        Project p = Project::createEmpty();
        p.tempo = {{0, 60.0, true}, {beats(8), 180.0}, {beats(9), 90.0, true}, {beats(9.1), 100.0}};
        const MidiFile g = must(midiFileFromBytes(midiFileToBytes(must(midiFileFromProject(p)))));
        const TempoMap wanted(p), got(g.tempo, g.meters);
        for (const double b : {0.0, 1.0, 4.0, 7.75, 8.0, 9.0, 9.1, 50.0}) {
            INFO("beat " << b);
            CHECK(got.ticksToSeconds(static_cast<double>(beats(b))) == Catch::Approx(wanted.ticksToSeconds(static_cast<double>(beats(b)))).margin(1e-5));
        }
        CHECK(g.tempo.size() == 32 + 3);
        p.tempo = {{0, 60.0, true}, {kMaxPosition, 180.0}};     // the longest one still gives a small file
        CHECK(midiFileToBytes(must(midiFileFromProject(p))).size() < 60000);
    }
    SECTION("long silence") {
        MidiPart part;
        part.notes = {note(60, 900000, 1)};
        f.parts = {part};
        CHECK(text(must(midiFileFromBytes(midiFileToBytes(f))).parts.at(0).notes) == "60@900000+1");
    }
    SECTION("other scales") {
        for (const auto& [root, scale, readRoot, readScale] : {std::tuple(2, "dorian", 2, "minor"), std::tuple(6, "major", 6, "major"), std::tuple(10, "mixolydian", 10, "major"), std::tuple(3, "minor", 3, "minor")}) {
            f.key = Key{root, scale};
            const MidiFile g = must(midiFileFromBytes(midiFileToBytes(f)));
            REQUIRE(g.key);
            CHECK(g.key->root == readRoot);
            CHECK(g.key->scale == readScale);
        }
    }
    SECTION("values out of range") {
        MidiPart part;
        part.channel = 0;
        part.program = 400;
        Note n = note(60, 0, 1);
        n.pitch = 200;
        n.velocity = 0;
        n.length = 0;
        part.notes = {n};
        part.controls = {{-5, 1, 900}, {0, 128, 99999}, {0, 129, -4}};
        f.tempo = {{0, 0.0}};
        f.parts = {part};
        const MidiFile g = must(midiFileFromBytes(midiFileToBytes(f)));
        CHECK(g.warnings.empty());
        CHECK(text(g.parts.at(0).notes) == "127@0+0.001");
        CHECK(g.parts[0].notes[0].velocity == 1);
        CHECK(text(g.parts[0].controls) == "1=127@0 128=16383@0 129=0@0");
    }
}

TEST_CASE("midi file: random songs survive the way through a file") {
    const auto seed = GENERATE(range(1u, 41u));
    INFO("seed " << seed);
    std::mt19937 random(seed);
    Project p = sampleSong();
    for (int i = 0; i < static_cast<int>(seed); ++i) static_cast<void>(randomEdit(p, random));

    const MidiFile f = must(midiFileFromProject(p));
    const std::string file = midiFileToBytes(f);
    const MidiFile again = must(midiFileFromBytes(file));
    CHECK(again.warnings.empty());
    REQUIRE(again.parts.size() == f.parts.size());

    // The notes are the ones that are heard, apart from those of the same pitch at the same time.
    std::size_t next = 0;
    MidiExport straight;
    straight.swing = false;
    const MidiFile written = must(midiFileFromProject(p, straight));
    for (const auto& t : p.tracks) {
        std::vector<Note> heard;
        for (const auto& c : t->clips)
            if (!c->muted)
                visitClipNotes(*c, [&](const Note& n, Tick at, Tick length) {
                    if (n.muted || n.chance == 0) return;
                    heard.push_back(n);
                    heard.back().start = at;
                    heard.back().length = length;
                });
        std::sort(heard.begin(), heard.end(), noteOrder);
        bool muted = false;
        for (const Track* g = &*t; g; g = g->parent ? p.findTrack(g->parent) : nullptr) muted = muted || g->mute;
        if (heard.empty() || muted) continue;
        REQUIRE(next < written.parts.size());
        CHECK(written.parts[next].name == t->name);
        CHECK(text(written.parts[next].notes) == text(heard));
        ++next;
    }
    CHECK(next == written.parts.size());

    // Reading and writing are each other's opposite, once two notes of one pitch are no longer on top of each other.
    CHECK(text(must(midiFileFromBytes(midiFileToBytes(again)))) == text(again));

    // Another reader finds the same notes at the same places.
    juce::MemoryInputStream in(file.data(), file.size(), false);
    juce::MidiFile other;
    int format = -1;
    REQUIRE(other.readFrom(in, true, &format));
    CHECK(format == 1);
    CHECK(other.getTimeFormat() == 960);
    REQUIRE(other.getNumTracks() == static_cast<int>(again.parts.size()) + 1);
    for (std::size_t i = 0; i < again.parts.size(); ++i) {
        std::vector<Note> notes;
        for (const auto* e : *other.getTrack(static_cast<int>(i) + 1)) {
            if (!e->message.isNoteOn()) continue;
            REQUIRE(e->noteOffObject);
            Note n;
            n.pitch = static_cast<std::uint8_t>(e->message.getNoteNumber());
            n.velocity = e->message.getVelocity();
            n.start = std::llround(e->message.getTimeStamp());
            n.length = std::llround(e->noteOffObject->message.getTimeStamp()) - n.start;
            notes.push_back(n);
        }
        std::sort(notes.begin(), notes.end(), noteOrder);
        CHECK(text(notes) == text(again.parts[i].notes));
    }

    // And back into an empty song.
    Project copy = Project::createEmpty();
    MidiImport options;
    const auto tracks = must(addMidiFile(copy, again, options));
    CHECK(problemsIn(copy) == "");
    CHECK(tracks.size() == again.parts.size());
    const MidiFile third = must(midiFileFromProject(copy));
    REQUIRE(third.parts.size() == again.parts.size());
    for (std::size_t i = 0; i < third.parts.size(); ++i) CHECK(text(third.parts[i].notes) == text(again.parts[i].notes));
}
