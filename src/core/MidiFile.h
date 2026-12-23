#pragma once
// Standard MIDI Files (.mid). Reading and writing go through plain data, so that each step can be used alone:
//
//     auto file = midiFileFromBytes(bytes);                    // what is in a file
//     auto tracks = addMidiFile(project, *file, options);      // as instrument tracks with one clip each
//
//     auto file = midiFileFromProject(project, options);       // the song as it is heard
//     std::string bytes = midiFileToBytes(*file);              // format 1
//
// All positions are ticks from the start of the file in the resolution of Bitlody (960 per beat).
#include "core/Model.h"
#include "core/Result.h"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace bitlody {

// The notes of one instrument. A MIDI file sorts its notes by track and channel; when a channel changes
// its program on the way, each program is a part of its own.
struct MidiPart {
    std::string name;                       // of its track in the file, empty when that track has several parts
    int channel = 1;                        // 1..16, on the second port 17..32 and so on
    int program = -1;                       // General MIDI sound 0..127, 0 = grand piano, for drums the kit; -1 = none given
    bool drums = false;                     // channel 10: every key is another percussion instrument
    int bendRange = 2;                      // semitones of a full pitch bend
    std::vector<Note> notes;                // without ids, sorted with noteOrder
    std::vector<ControlPoint> controls;     // everything that is sent on the channel, sorted by pos
};

struct MidiFile {
    std::string name;                       // title of the song, often empty
    std::vector<TempoPoint> tempo;          // the first at 0; empty when the file has none, which means 120 BPM
    std::vector<Meter> meters;              // in the same way, for 4/4
    std::optional<Key> key;                 // the first key signature
    std::vector<Marker> markers;            // without ids and colours
    std::vector<MidiPart> parts;            // in the order of the file
    std::vector<std::string> warnings;      // one sentence for each thing that was damaged or left out
};

// The General MIDI name of a sound: "Acoustic Bass" or "原声贝斯", "Drums" or "鼓". Empty for program -1.
std::string gmName(int program, bool drums = false, bool chinese = false);

// Reads format 0 and 1. Damaged tracks are read up to the damage, which gives a warning. Errors: "bad_file"
// when it is no MIDI file, "unsupported_format" for time in film frames (SMPTE) and for format 2.
Result<MidiFile> midiFileFromBytes(std::string_view bytes);

struct MidiImport {
    Tick at = 0;                            // song position of the start of the file
    int index = -1;                         // place of the new tracks and the group for them, see edit::NewTrack
    TrackId parent;
    bool settings = true;                   // take over what the file has of tempo and meters, from `at` on, and of the key
    bool markers = true;
    bool chinese = false;                   // language of the names of parts that have none
    // Chooses the devices of a new track, in signal order, from MidiPart::program and MidiPart::drums.
    // Their ids are given afterwards. Without a function the tracks have no devices.
    std::function<std::vector<Device>(const MidiPart&)> devices;
};
// Adds one instrument track for every part. Its clip goes from the bar line before the first note to the bar
// line after the last one. Channel volume and pan become the fader and the pan knob of the track, and
// automation if they change while the part plays. Returns the new tracks.
Result<std::vector<TrackId>> addMidiFile(Project& project, const MidiFile& file, const MidiImport& options = {});

struct MidiExport {
    std::vector<TrackId> tracks;            // instrument tracks and groups; empty = all that are not muted
    bool swing = true;                      // shift the notes like playback does (Project::swing); false = as written
    // Says how a track should sound elsewhere: sets `program`, `drums` and `bendRange` of its part. Without a
    // function no programs are written.
    std::function<void(const Track&, MidiPart&)> sound;
};
// The notes and controllers of the clips with loops and offsets applied, and the static volume and pan of the
// tracks. Muted clips and muted notes are left out, so are automation and audio. Tracks without notes give no part.
Result<MidiFile> midiFileFromProject(const Project& project, const MidiExport& options = {});

// Tempo glides are written as small steps of the same duration. MIDI cannot hold two notes of the same pitch
// at once: the later one ends the earlier one.
std::string midiFileToBytes(const MidiFile& file);

}  // namespace bitlody
