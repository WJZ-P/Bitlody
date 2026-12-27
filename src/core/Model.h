#pragma once
// The song model. Plain value types; nested parts are Cow nodes (see Cow.h), so a Project can be
// copied in O(number of tracks) and compared cheaply. No behaviour that depends on audio or UI.
#include "core/Cow.h"
#include "core/Json.h"
#include "core/Types.h"

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace bitlody {

// ------------------------------------------------------------------------------------------ MIDI
struct Note {
    NoteId id;
    std::uint8_t pitch = 60;       // 0..127, 60 = C4
    std::uint8_t velocity = 100;   // 1..127
    std::uint8_t chance = 100;     // percent probability that the note plays
    bool muted = false;
    Tick start = 0;                // relative to the start of the clip content
    Tick length = kTicks16th;

    Tick end() const noexcept { return start + length; }
};

// Order in which notes are stored: by start, then pitch, then id.
inline bool noteOrder(const Note& a, const Note& b) noexcept {
    if (a.start != b.start) return a.start < b.start;
    if (a.pitch != b.pitch) return a.pitch < b.pitch;
    return a.id < b.id;
}

// Controller data inside a MIDI clip. `kind` 0..127 is a CC number, then the special kinds below.
struct ControlPoint {
    static constexpr int pitchBend = 128;   // value 0..16383, centre 8192
    static constexpr int pressure = 129;    // channel pressure, value 0..127
    Tick pos = 0;
    int kind = 1;
    int value = 0;
};

struct MidiContent {
    std::vector<Note> notes;             // sorted with noteOrder
    std::vector<ControlPoint> controls;  // sorted by pos
};

// ----------------------------------------------------------------------------------------- Audio
// An audio file known to the project. `file` is relative to the project's media folder when the
// file lives there, otherwise absolute.
struct Media {
    MediaId id;
    std::string name;
    std::string file;
    double sampleRate = 48000.0;
    int channels = 2;
    std::int64_t frames = 0;
    double bpm = 0.0;               // detected or declared tempo of a loop, 0 = unknown

    double seconds() const noexcept { return sampleRate > 0 ? static_cast<double>(frames) / sampleRate : 0.0; }
};

enum class StretchMode {
    off,        // plays at its own speed
    repitch,    // speed follows the song tempo, pitch changes with it (tape style)
    stretch     // length follows the song tempo, pitch is kept
};

// A fixed point of the local time map. Source and playback positions count ticks from the content origin.
struct AudioAnchor {
    Tick at = 0, source = 0;
    bool operator==(const AudioAnchor&) const = default;
};

struct AudioContent {
    MediaId media;
    double offsetSeconds = 0.0;     // file position at the content origin (before Clip::offset)
    double gainDb = 0.0;
    Tick fadeIn = 0;
    Tick fadeOut = 0;
    StretchMode stretch = StretchMode::off;
    double bpm = 0.0;               // tempo of the source, needed by repitch and stretch
    double semitones = 0.0;         // pitch shift, -24..24, fractional allowed
    bool reversed = false;
    std::vector<AudioAnchor> warp;   // increasing in both coordinates, implicit (0,0), fixed last point
    bool operator==(const AudioContent&) const = default;
};

// ----------------------------------------------------------------------------------------- Clips
enum class ClipType { midi, audio };

struct Clip {
    ClipId id;
    ClipType type = ClipType::midi;
    std::string name;
    int color = -1;                 // palette index 0..15, -1 = colour of the track
    bool muted = false;

    Tick start = 0;                 // position in the song
    Tick length = kTicksPerBeat * 4;

    // MIDI clips are a window onto their content: the content tick at the clip start is `offset`.
    // With `loop`, content [0, loopLength) repeats for the length of the clip.
    Tick offset = 0;
    bool loop = false;
    Tick loopLength = 0;
    std::uint32_t linkGroup = 0;    // MIDI clips with the same non-zero group share their content
    Cow<MidiContent> midi;

    AudioContent audio;             // audio clips only

    Tick end() const noexcept { return start + length; }
};

// Calls fn(const Note&, Tick songStart, Tick heardLength) for every note a MIDI clip plays, with
// offset, looping and clip end applied. This is THE definition of what a clip sounds like: the
// engine, the UI and the exporters all use it. Order: loop pass by loop pass, then noteOrder.
template <class Fn>
void visitClipNotes(const Clip& clip, Fn&& fn) {
    const auto& notes = clip.midi->notes;
    if (clip.type != ClipType::midi || notes.empty() || clip.length <= 0) return;

    const bool looping = clip.loop && clip.loopLength > 0;
    const Tick span = looping ? clip.loopLength : clip.offset + clip.length;
    // Content time 0 of pass k sits at song position clip.start - offset + k * span.
    const Tick firstOffset = looping ? floorMod(clip.offset, span) : clip.offset;
    for (Tick base = clip.start - firstOffset; base < clip.end(); base += span) {
        const Tick passEnd = std::min(clip.end(), base + span);
        for (const auto& n : notes) {
            if (n.start >= span) break;
            const Tick s = base + n.start;
            if (s < clip.start) continue;
            if (s >= passEnd) break;
            fn(n, s, std::min(n.length, passEnd - s));
        }
        if (!looping) break;
    }
}

// --------------------------------------------------------------------------------------- Devices
// Identifies an external plug-in well enough to find it again on another machine.
struct PluginRef {
    std::string format;             // "VST3", "AudioUnit", "LV2", "VST"
    std::string identifier;         // stable id from the plug-in catalog
    std::string name;
    std::string vendor;
    std::string version;
    std::string path;               // where it was last found
};

// An instrument, note effect or audio effect in the device chain of a track.
struct Device {
    DeviceId id;
    std::string type;               // built-in type ("chip", "eq"...) or "plugin"
    std::string name;               // shown to the user, may be renamed
    bool enabled = true;            // false = bypassed

    // Built-in: every parameter by id in its plain unit (Hz, dB, ms...).
    // Plug-in: overrides on top of pluginState, normalised 0..1, by parameter id.
    std::map<std::string, double> params;
    Cow<Json> state;                // built-in: extra data such as drawn waves, sample slots, pads
    PluginRef plugin;
    Cow<std::string> pluginState;   // base64 of the plug-in's own state

    bool isPlugin() const noexcept { return type == "plugin"; }
};

// ------------------------------------------------------------------------------------ Automation
struct AutomationPoint {
    Tick pos = 0;
    double value = 0.0;             // same unit as the parameter it drives
    double curve = 0.0;             // shape towards the next point: -1..1, 0 = straight
    bool hold = false;              // keep the value until the next point (step)
};

// What an automation lane or a MIDI mapping controls: a device parameter, or a mixer parameter of
// the track when `device` is empty: "volume" (dB), "pan" (-1..1), "mute" (0/1), "send:<track id>" (dB).
struct ParamRef {
    DeviceId device;
    std::string param;
    friend bool operator==(const ParamRef& a, const ParamRef& b) { return a.device == b.device && a.param == b.param; }
};

struct AutomationLane {
    LaneId id;
    ParamRef target;
    bool enabled = true;
    bool visible = true;
    std::vector<AutomationPoint> points;   // sorted by pos
};

// ---------------------------------------------------------------------------------------- Tracks
enum class TrackType { instrument, audio, group, fxReturn, master };
enum class MonitorMode { automatic, on, off };

struct Send {
    TrackId target;                 // an fxReturn track
    double levelDb = -12.0;
    bool preFader = false;
    bool enabled = true;
};

struct Track {
    TrackId id;
    TrackType type = TrackType::instrument;
    std::string name;
    int color = 0;                  // palette index 0..15
    TrackId parent;                 // group this track sits in; its audio goes there. Empty = master

    bool mute = false;
    bool solo = false;
    double volumeDb = 0.0;          // kSilenceDb..+12
    double pan = 0.0;               // -1 left .. 1 right
    std::vector<Send> sends;

    // Signal order: note effects, one instrument, audio effects.
    std::vector<Cow<Device>> devices;
    std::vector<Cow<Clip>> clips;               // sorted by start
    std::vector<Cow<AutomationLane>> automation;

    // A pre-fader render, used only for playback. The editable MIDI and plug-in states stay intact.
    MediaId frozenMedia;

    // Recording
    bool armed = false;
    MonitorMode monitor = MonitorMode::automatic;
    std::string midiInput;          // device name, empty = all inputs
    int midiChannel = 0;            // 0 = all, 1..16
    int audioInput = 0;             // first input channel
    bool audioStereo = false;

    bool locked = false;            // AIs must not change this track or its contents

    // Appearance
    int height = 0;                 // units in the arrangement, 0 = default
    bool folded = false;            // group: children hidden
};

// ------------------------------------------------------------------------------------------ Song
struct TempoPoint {
    Tick pos = 0;
    double bpm = 120.0;
    bool ramp = false;              // glide linearly to the next point instead of jumping there
};

struct Meter {
    Tick pos = 0;                   // always on a bar line
    int num = 4;
    int den = 4;
};

struct Marker {
    MarkerId id;
    Tick pos = 0;
    Tick length = 0;                // 0 = point marker, otherwise a section
    std::string name;
    int color = 0;
};

struct Key {
    int root = 0;                   // 0 = C .. 11 = B
    std::string scale = "major";    // see Music.h
};

struct LoopRange {
    bool enabled = false;
    Tick start = 0;
    Tick end = kTicksPerBeat * 16;
};

// A knob or fader of a MIDI controller that drives a parameter ("MIDI learn").
struct MidiMapping {
    std::string device;             // input name, empty = any
    int channel = 0;                // 0 = any, 1..16
    int controller = 1;             // CC number 0..127
    TrackId track;                  // owner of the target
    ParamRef target;
    double from = 0.0, to = 1.0;    // normalised range the controller covers; from > to inverts
};

struct Project {
    std::string name = "Untitled";
    std::string author;
    std::string notes;              // free text: lyrics, ideas, instructions for collaborators and AIs

    std::vector<TempoPoint> tempo{TempoPoint{}};   // sorted, first at 0
    std::vector<Meter> meters{Meter{}};            // sorted, first at 0
    Key key;
    double swing = 0.0;             // 0..1, delays every second 16th note at playback
    std::vector<Marker> markers;    // sorted by pos

    std::vector<Cow<Track>> tracks; // in display order, without the master
    Cow<Track> master;
    std::vector<Media> media;
    std::vector<MidiMapping> midiMap;

    // Session state: saved with the song but not part of undo.
    LoopRange loop;
    Cow<Json> viewState;

    // Safe open is local to this document. Never change or serialize the plug-in state to bypass it.
    bool bypassPlugins = false;
    std::uint32_t nextId = 1;

    // Creates a new empty song with a master track.
    static Project createEmpty();

    template <class AnyId>
    AnyId makeId() noexcept { return AnyId(nextId++); }

    // Lookup. The const versions return nullptr when the id is unknown. The edit versions make the
    // object unique first; the pointer is valid until the containing list changes.
    const Track* findTrack(TrackId id) const noexcept;                 // also finds the master
    int trackIndex(TrackId id) const noexcept;                         // -1 = master or unknown
    Track* editTrack(TrackId id);

    const Clip* findClip(ClipId id, const Track** owner = nullptr) const noexcept;
    Clip* editClip(ClipId id, Track** owner = nullptr);

    const Device* findDevice(DeviceId id, const Track** owner = nullptr) const noexcept;
    Device* editDevice(DeviceId id, Track** owner = nullptr);

    const AutomationLane* findLane(LaneId id, const Track** owner = nullptr) const noexcept;
    AutomationLane* editLane(LaneId id, Track** owner = nullptr);

    const Media* findMedia(MediaId id) const noexcept;

    // Edits the content of a MIDI clip through fn(MidiContent&), re-sorts it, gives new notes an id
    // and copies the result to all linked clips. Returns false when the id is not a MIDI clip.
    bool editMidi(ClipId id, const std::function<void(MidiContent&)>& fn);

    // Any solo active on a normal track?
    bool anySolo() const noexcept;
    // End of the last clip (0 for an empty song).
    Tick contentEnd() const noexcept;

    // Restores the invariants listed next to the members (sorting, first tempo point at 0, clamped
    // values, no dangling references). Document calls it after every edit.
    void normalise();
};

using ProjectPtr = std::shared_ptr<const Project>;

// Names used in files and the API.
const char* toString(TrackType) noexcept;     // "instrument" "audio" "group" "return" "master"
const char* toString(ClipType) noexcept;      // "midi" "audio"
const char* toString(StretchMode) noexcept;   // "off" "repitch" "stretch"
const char* toString(MonitorMode) noexcept;   // "auto" "on" "off"
std::optional<TrackType> parseTrackType(std::string_view) noexcept;
std::optional<StretchMode> parseStretchMode(std::string_view) noexcept;
std::optional<MonitorMode> parseMonitorMode(std::string_view) noexcept;

}  // namespace bitlody
