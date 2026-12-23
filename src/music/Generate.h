#pragma once
// Note generators: chords, bass lines, drums and melodies. Everything is deterministic: the same options always give
// the same notes, and another seed gives another take.
//
//     const Key key{9, "minor"};
//     const auto song = music::parseProgression("i VI III VII", key);
//     if (!song) return song.error();
//     const auto keys = music::chordNotes(*song, {.style = music::ChordStyle::broken});
//     const auto bass = music::bassNotes(*song, {.style = music::BassStyle::offbeat, .key = key});
//     const auto drums = music::drumNotes({.genre = music::DrumGenre::house, .bars = 4});
//
// The lists are sorted, start at 0 and end where the progression or the last bar ends, so they loop. Notes carry no
// id yet. Nothing is swung or shifted off the grid: that is the job of Project::swing and edit::humanizeNotes().
#include "music/Drums.h"
#include "music/Harmony.h"

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace bitlody::music {

// How a style appears in menus and to the AI.
struct StyleInfo {
    const char* id;                     // "arp_up"
    const char* name;
    const char* nameZh;
    const char* help;                   // one sentence
    const char* helpZh;
};

// ----------------------------------------------------------------------------------------- chords
enum class ChordStyle { block, pad, strum, broken, arpUp, arpDown, arpUpDown, arpRandom, stabs, offbeat, eighths, comp };

const std::vector<StyleInfo>& chordStyles();                                    // in the order of the enum
std::optional<ChordStyle> findChordStyle(std::string_view id) noexcept;

struct ChordOptions {
    ChordStyle style = ChordStyle::block;
    VoicingOptions voicing;
    double rate = 0.0;                  // beats per step for broken, arpeggios and eighths; 0 = as usual for the style
    double gate = 0.0;                  // sounding part of each step or hit, up to 1; 0 = as usual for the style
    int octaves = 1;                    // 1 to 4, how far arpeggios climb
    bool leftHand = false;              // adds the root, held in the octave from C2
    int velocity = 96;                  // of the accents
    std::uint32_t seed = 1;             // picks the rhythm of stabs and comp and the order of the random arpeggio
};
std::vector<Note> chordNotes(const Progression& progression, const ChordOptions& options = {});

// ------------------------------------------------------------------------------------------- bass
enum class BassStyle { roots, eighths, octaves, offbeat, rolling, syncopated, walking, arpeggio };

const std::vector<StyleInfo>& bassStyles();
std::optional<BassStyle> findBassStyle(std::string_view id) noexcept;

struct BassOptions {
    BassStyle style = BassStyle::roots;
    int low = 28;                       // roots lie in the octave from here (E1); figures reach up to an octave higher
    double rate = 0.0;                  // beats per step for eighths, octaves and arpeggio; 0 = as usual for the style
    double gate = 0.0;                  // as above
    int velocity = 104;
    Key key;                            // walking lines step through its scale; every other style plays chord notes only
    std::uint32_t seed = 1;             // picks the figure of syncopated and the way of walking
};
std::vector<Note> bassNotes(const Progression& progression, const BassOptions& options = {});

// ------------------------------------------------------------------------------------------ drums
enum class DrumGenre {
    house, techno, trance, disco, dnb, breakbeat, ukGarage, jerseyClub, trap, hipHop, lofi, reggaeton,
    pop, kpop, ballad, rock, metal, funk, synthwave, chiptune, bossa, jazz
};

struct DrumGenreInfo : StyleInfo {
    double bpm;                         // a usual tempo
    double swing;                       // a suggestion for Project::swing
};
const std::vector<DrumGenreInfo>& drumGenres();                                 // in the order of the enum
std::optional<DrumGenre> findDrumGenre(std::string_view id) noexcept;

struct DrumOptions {
    DrumGenre genre = DrumGenre::house;
    int bars = 4;                       // 1 to 256
    Meter meter;
    double density = 0.5;               // 0 = only kick and backbeat, 1 = every part of the groove
    double variation = 0.3;             // 0 = all bars alike, 1 = something changes in every bar after the first
    int fillEvery = 4;                  // every n-th bar and the last one lead on with a fill; 0 = never
    int velocity = 100;                 // of a normal hit
    std::uint32_t seed = 1;
};
std::vector<Note> drumNotes(const DrumOptions& options = {});

// Rhythms from euclid(), one lane per sound. Lanes of different length shift against each other.
struct EuclidLane {
    int pitch = drum::kick;
    int hits = 4, steps = 16, rotation = 0;
    int velocity = 100;
};
std::vector<Note> euclidNotes(const std::vector<EuclidLane>& lanes, Tick length, Tick step = kTicks16th);

// --------------------------------------------------------------------------------------- melodies
// These work on existing notes. Notes that start together move together. Changed notes keep their id, new ones have none.

struct MotifOptions {
    Key key;
    enum class Keep { rhythm, contour } keep = Keep::rhythm;    // what stays; the other half of the melody changes
    double amount = 0.5;                // 0..1, how many of the notes change
    int low = 0, high = 127;            // new pitches stay in this range
    std::uint32_t seed = 1;
};
// A variation of a motif that lasts `length`. With Keep::rhythm notes move by a step or two of the scale, the first
// and the last stay; with Keep::contour the pitches stay and neighbouring notes trade some of their time.
std::vector<Note> varyMotif(const std::vector<Note>& motif, Tick length, const MotifOptions& options);

// The call followed by an answer of the same length: the same rhythm, first a step of the scale away, then turning
// home to the root of the key.
std::vector<Note> callAndResponse(const std::vector<Note>& call, Tick length, const MotifOptions& options);

// Moves notes that clash to the nearest chord note: all that fall on a pulse or last a beat, and passing notes that
// belong to neither chord nor scale. The progression repeats when the melody is longer.
std::vector<Note> fitToChords(const std::vector<Note>& melody, const Progression& progression, const Key& key);

// A second voice: -2 = a third below, 2 = a third above, 5 = a sixth above, 7 = an octave above, counted in steps of
// the scale. With a progression, held notes avoid clashing with the chord. Returns only the new voice.
std::vector<Note> harmonise(const std::vector<Note>& melody, int steps, const Key& key, const Progression* progression = nullptr);

}  // namespace bitlody::music
