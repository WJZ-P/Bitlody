#pragma once
// Editing operations: what the arrangement, the piano roll, the mixer, the device chain and the AI
// commands do to a song, as plain functions on a Project or on the notes of one clip.
//
//     doc.edit({"Move clip"}, [&](Project& p) { return edit::moveClips(p, {{clip, track, start}}); });
//
// Rules shared by all functions:
//  - A function does all of its work, or returns an Error and leaves the project as it was. Errors
//    name the offending id or value and say what is possible instead.
//  - Unknown ids, objects of the wrong type and impossible requests are errors. Amounts that overshoot
//    (a level above +12 dB, a drag beyond the start of the song) are limited, because gestures
//    overshoot all the time. Functions that move a selection return how far it really went.
//  - The result satisfies the invariants of the model: Project::normalise() finds nothing to do.
//  - Session state (loop range, arming, monitoring, folding, heights) is never touched, because undo
//    does not restore it.
//  - Track::locked is not checked. It is a rule for AIs, and only the caller knows who is asking.
//
// Positions are ticks. A song position counts from the start of the song, a content position from the
// start of the content of a MIDI clip.
#include "core/Model.h"
#include "core/Result.h"
#include "core/TempoMap.h"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace bitlody::edit {

inline constexpr Tick kMaxPosition = kTicksPerBeat * 1'000'000;   // no song is longer than a million beats
inline constexpr Tick kShortest = kTicksPerBeat / 32;             // dragging an edge never makes a clip or note shorter (1/128)

enum class Edge { start, end };

// ---------------------------------------------------------------------------------------- Lookup
// Like Project::findTrack() and friends, but with an Error that lists what exists. requireTrack() also
// finds the master.
Result<const Track*> requireTrack(const Project& project, TrackId id);
Result<const Clip*> requireClip(const Project& project, ClipId id, const Track** owner = nullptr);
Result<const Device*> requireDevice(const Project& project, DeviceId id, const Track** owner = nullptr);
Result<const AutomationLane*> requireLane(const Project& project, LaneId id, const Track** owner = nullptr);
Result<const Media*> requireMedia(const Project& project, MediaId id);

// Numbers for messages, always with a decimal point.
std::string numberText(double value, int decimals);     // -3, 1 -> "-3.0"
std::string beatsText(Tick ticks);                      // 5760 -> "6", 5840 -> "6.083"

// ---------------------------------------------------------------------------------------- Tracks
// Project::tracks is kept in display order: the members of a group follow their group directly, and
// the fx returns come last. An `index` is a place in that list as it was before the call; -1 and
// anything beyond the list mean "last".

// "Instrument 3" "Audio 1" "Group 2" "Return 1", or "乐器 3" "音频 1" "编组 2" "返回 1"; not used by another track.
std::string defaultTrackName(const Project& project, TrackType type, bool chinese = false);
// The first of the colours 0..14 that no track uses, or the one used least. 15 belongs to the master.
int nextTrackColor(const Project& project);

struct NewTrack {
    TrackType type = TrackType::instrument;   // anything but master
    std::string name;                         // empty: defaultTrackName()
    int index = -1;                           // in front of the track that is there now
    TrackId parent;                           // group to put it in
    int color = -1;                           // 0..15, -1 = nextTrackColor()
};
Result<TrackId> addTrack(Project& project, const NewTrack& options);

// Removes tracks and everything that refers to them: sends, send automation, side-chain inputs, MIDI
// mappings. The members of a removed group go with it, or move up to where the group was.
enum class GroupMembers { remove, keep };
Result<void> removeTracks(Project& project, const std::vector<TrackId>& ids, GroupMembers members = GroupMembers::remove);

// Moves tracks in front of the track at `index` and into the group `parent` (empty: out of any group).
// Groups take their members along. The moved tracks keep their order; returns stay behind the others.
Result<void> moveTracks(Project& project, const std::vector<TrackId>& ids, int index, TrackId parent = {});

// Deep copies, placed behind the originals. Everything inside gets new ids; automation, sends and the
// "sidechain" entry of device states point to the copies when their target was copied too. MIDI mappings
// go on controlling the originals. Clips that were linked with each other are linked in the copy, but no
// longer with the original. Returns the copies in display order, without the members of copied groups.
Result<std::vector<TrackId>> duplicateTracks(Project& project, const std::vector<TrackId>& ids);

// Puts tracks into a new group at the place of the first one. removeTracks(..., keep) undoes it.
Result<TrackId> groupTracks(Project& project, const std::vector<TrackId>& ids, std::string name = {});

// Adds a send, or changes the one that goes to the same return. Feedback loops between returns are errors.
Result<void> setSend(Project& project, TrackId track, const Send& send);
Result<void> removeSend(Project& project, TrackId track, TrackId target);   // and its automation
bool canSendTo(const Project& project, TrackId track, TrackId target);      // would setSend() accept it? For menus

// ----------------------------------------------------------------------------------------- Clips
// Clips on one track never overlap. What was placed, moved or resized last wins: clips below it are
// removed, trimmed or split. makeRoom() is that rule, and everything here goes through it.
//
// Dragging: because of the rule a clip cuts whatever it is dropped on. During a drag apply the whole
// distance to the song as it was at mouse-down (p = *atMouseDown; moveClips(p, ...)). Adding small steps
// to the current state would cut every clip on the way.
//
// Audio: AudioContent::offsetSeconds is the source position heard at the clip start, for reversed clips
// too, which play backwards from there. Unstretched audio runs at its own speed; when such a clip gets
// under another tempo its length in ticks is recalculated, so that it keeps its duration.

// Clears [start, end) of a track. Clips in `keep` are left alone.
Result<void> makeRoom(Project& project, TrackId track, Tick start, Tick end, const std::vector<ClipId>& keep = {});

// The part of a clip between two song positions, with its content in place. Same ids: give the result
// to placeClip() for a clip of its own. Positions outside of the clip are limited to it.
Clip clipWindow(const TempoMap& tempo, const Clip& clip, Tick start, Tick end);

// Puts a ready-made clip (recording, clipboard, generator) on a track at clip.start. The clip and its notes
// get new ids, and it is not linked to other clips; copyClips() makes linked ones.
Result<ClipId> placeClip(Project& project, TrackId track, Clip clip);

Result<ClipId> addMidiClip(Project& project, TrackId track, Tick start, Tick length, std::string name = {});

struct NewAudioClip {
    MediaId media;
    Tick start = 0;
    Tick length = 0;                          // 0 = up to the end of the file, see naturalLength()
    double offsetSeconds = 0.0;
    std::optional<StretchMode> stretch;       // empty: stretch when the tempo of the file is known, otherwise off
    double bpm = 0.0;                         // tempo of the file, 0 = Media::bpm
    double gainDb = 0.0;
    std::string name;                         // empty: name of the file
};
Result<ClipId> addAudioClip(Project& project, TrackId track, const NewAudioClip& options);

// Ticks from `start` until an audio clip with these settings has played its file to the end.
Tick naturalLength(const TempoMap& tempo, const Media& media, const AudioContent& audio, Tick start);

struct ClipTarget {
    ClipId clip;
    TrackId track;                            // empty: the track it is on
    Tick start = 0;                           // limited to >= 0
};
// Targets that move a selection as a whole: by `ticks`, limited so that no clip starts before 0, and by
// `rows` places in Project::tracks. Error when a track there cannot hold the clip.
Result<std::vector<ClipTarget>> shiftedTargets(const Project& project, const std::vector<ClipId>& clips, Tick ticks, int rows = 0);

Result<void> moveClips(Project& project, const std::vector<ClipTarget>& targets);
// Linked copies share their notes with the original (Clip::linkGroup); audio clips are always independent.
// Returns the copies in the order of the targets.
Result<std::vector<ClipId>> copyClips(Project& project, const std::vector<ClipTarget>& targets, bool linked = false);
Result<void> removeClips(Project& project, const std::vector<ClipId>& ids);

// Cuts a clip in two at a song position. The left part keeps the id, the right one is returned. Both
// remain windows onto the whole content, so an edge can be pulled out again; linked clips stay linked.
Result<ClipId> splitClip(Project& project, ClipId id, Tick at);

// Moves one edge to a song position; the content stays where it is in the song. The start cannot be
// pulled out further than the content or the file begins (looped clips have no such limit). Returns
// where the edge went.
Result<Tick> resizeClip(Project& project, ClipId id, Edge edge, Tick position);

// Repeats the first `length` ticks of a clip. Without a length: the loop the clip had
// before, or else exactly what it shows now (notes outside of that are dropped, unless it is linked).
Result<void> setClipLoop(Project& project, ClipId id, bool loop, Tick length = 0);

// Tape-style local retiming. Points are in ticks within the content (one pass for a loop).
// The start and end are held in place automatically. An empty list restores the original timing.
Result<void> setAudioWarp(Project& project, ClipId id, std::vector<AudioAnchor> points);

// A dry render of adjacent audio takes, without track or master processing. Overlap stays in
// this temporary project only. Install its WAV as a single edit after checking the snapshot.
struct AudioJoin {
    ProjectPtr dry;
    TrackId track;
    Tick start = 0, end = 0, cut = 0;
    bool muted = false;
};
Result<AudioJoin> planAudioJoin(const Project& p, const std::vector<ClipId>& clips, double crossfadeMs, bool keepCut);
Result<std::vector<ClipId>> installAudioJoin(Project& p, const AudioJoin& plan, Media recording);

// Replaces MIDI clips of one track by a single clip that sounds the same: loops written out, hidden notes
// gone, notes of muted clips muted, controllers as in playedControls(). The first clip keeps its id. Also
// flattens the loop of a single clip.
Result<ClipId> joinClips(Project& project, const std::vector<ClipId>& ids);

// New ids for a clip copied from another one. Its notes get new ids too, unless both are linked: then they
// are the same notes.
void renewIds(Project& project, Clip& copy);

Result<void> makeUnique(Project& project, const std::vector<ClipId>& ids);  // ends the link to other clips
bool isLinked(const Project& project, const Clip& clip) noexcept;           // does another clip share the notes?

struct ClipChanges {                          // only what is set is changed
    std::optional<std::string> name;
    std::optional<int> color;                 // 0..15, -1 = colour of the track
    std::optional<bool> muted;
    // Audio clips only. A change of speed keeps the part of the file that is heard and adapts the length,
    // at most up to the next clip.
    std::optional<double> gainDb;             // -96..24
    std::optional<double> semitones;          // -24..24
    std::optional<Tick> fadeIn, fadeOut;      // together at most the length of the clip
    std::optional<StretchMode> stretch;       // repitch and stretch need a tempo: `bpm` or Media::bpm
    std::optional<double> bpm;                // 10..999
    std::optional<bool> reversed;             // plays the same part of the file backwards
};
Result<void> setClips(Project& project, const std::vector<ClipId>& ids, const ClipChanges& changes);

// The counterpart of visitClipNotes() for controller data: what MIDI clips of one track, in the order of their
// starts, send in song positions. This is how the engine plays them: a clip, and each pass of its loop, begins
// with the values in force there in its content, or else with neutral ones, so that nothing of other clips or of
// the last pass remains; pedals come up at its end. Values that change nothing are left out, except for
// parameter messages.
std::vector<ControlPoint> playedControls(const std::vector<const Clip*>& clips);

// ----------------------------------------------------------------------------------------- Notes
// Operations on the content of one MIDI clip. editNotes() gives a copy of the content to a function and
// stores the result when it worked; new notes get their ids there and linked clips follow:
//
//     edit::editNotes(p, clip, [&](MidiContent& m) { return edit::transposeNotes(m, selected, 12); });
//
// `which` lists the notes to work on. An EMPTY LIST MEANS ALL NOTES, also for removeNotes(): check for an
// empty selection before calling. Positions are content positions.
//
// A selection moves as a whole: when one of its notes would leave 0..127 or start before 0, the movement
// of all notes is shortened by the same amount, so that intervals and rhythm survive. The functions
// return the movement that was applied.
using NoteIds = std::vector<NoteId>;

Result<MidiContent> midiContent(const Project& project, ClipId clip);
Result<void> setMidiContent(Project& project, ClipId clip, MidiContent content);

template <class Fn>
auto editNotes(Project& project, ClipId clip, Fn&& fn) -> std::invoke_result_t<Fn, MidiContent&> {
    auto content = midiContent(project, clip);
    if (!content) return content.error();
    auto result = std::forward<Fn>(fn)(*content);
    if (result)
        if (auto stored = setMidiContent(project, clip, std::move(*content)); !stored) return stored.error();
    return result;
}

// Notes without an id get one from editNotes(). To know the ids beforehand use Project::makeId<NoteId>().
Result<void> addNotes(MidiContent& content, const std::vector<Note>& notes);
Result<void> removeNotes(MidiContent& content, const NoteIds& which);

struct NoteShift {
    Tick ticks = 0;
    int semitones = 0;
};
Result<NoteShift> moveNotes(MidiContent& content, const NoteIds& which, NoteShift by);
Result<void> resizeNotes(MidiContent& content, const NoteIds& which, Edge edge, Tick ticks);  // each note by the same amount, down to kShortest
Result<void> setNoteLength(MidiContent& content, const NoteIds& which, Tick length);

Result<void> setVelocity(MidiContent& content, const NoteIds& which, int velocity);           // 1..127, as all velocities below
Result<void> scaleVelocity(MidiContent& content, const NoteIds& which, double factor, int offset = 0);
Result<void> rampVelocity(MidiContent& content, const NoteIds& which, int from, int to);      // from the first to the last note start
Result<void> setChance(MidiContent& content, const NoteIds& which, int percent);              // 0..100
Result<void> setMuted(MidiContent& content, const NoteIds& which, bool muted);

struct Quantize {
    Tick grid = kTicks16th;                   // straight grid
    bool triplets = false;                    // three steps in the time of two
    double strength = 1.0;                    // 0..1, part of the way to the grid
    double swing = 0.0;                       // 0..1, delay of every second step: 1 = half a step, 0.67 = triplet feel
    bool start = true;                        // alone: notes move and keep their length
    bool end = false;
    Tick origin = 0;                          // a content position on the grid; clip.offset - clip.start follows the bars of the song
};
Result<void> quantizeNotes(MidiContent& content, const NoteIds& which, const Quantize& options);

struct Humanize {
    Tick timing = 10;                         // largest shift of a note start, in both directions
    int velocity = 8;                         // largest change of velocity
    double length = 0.0;                      // largest change of length as a part of the length, 0..1
    std::uint32_t seed = 1;                   // same seed, same result, on every platform
};
Result<void> humanizeNotes(MidiContent& content, const NoteIds& which, const Humanize& options);

Result<int> transposeNotes(MidiContent& content, const NoteIds& which, int semitones);
Result<int> transposeInScale(MidiContent& content, const NoteIds& which, int steps, const Key& key);   // notes outside the scale are snapped first
Result<void> snapNotesToScale(MidiContent& content, const NoteIds& which, const Key& key);

// Notes that start less than a 1/64 after each other count as one chord for legato and strum.
Result<void> legatoNotes(MidiContent& content, const NoteIds& which, Tick gap = 0);           // up to the next chord, minus the gap
Result<void> strumNotes(MidiContent& content, const NoteIds& which, Tick step);               // delay from string to string, > 0 upwards, < 0 downwards; ends stay

// Factor 2 = half the speed. The anchor stays in place; default: the content start for all notes
// (controller data is stretched too), the first note for a selection.
Result<void> stretchNotes(MidiContent& content, const NoteIds& which, double factor, std::optional<Tick> anchor = {});
Result<void> reverseNotes(MidiContent& content, const NoteIds& which);                        // in time, within the span of the notes
Result<void> invertNotes(MidiContent& content, const NoteIds& which);                         // highest becomes lowest
Result<void> chopNotes(MidiContent& content, const NoteIds& which, int parts);                // equal parts, the first keeps the id
Result<void> glueNotes(MidiContent& content, const NoteIds& which, Tick maxGap = 0);          // joins notes of one pitch that touch, overlap or are at most maxGap apart
Result<void> removeOverlaps(MidiContent& content, const NoteIds& which);                      // on one pitch: the later note ends the earlier one, doubles go
Result<void> cropNotes(MidiContent& content, const NoteIds& which, Tick start, Tick end);     // cuts away what lies outside [start, end); for all notes controller data too, where the values in force at the start stay

// Controller data, see ControlPoint for the kinds.
int neutralValue(int kind) noexcept;                                                          // while nothing was sent: 100 for volume, 64 for pan, 8192 for bends ...
bool isPedal(int kind) noexcept;                                                              // 64..69
bool isParameterMessage(int kind) noexcept;                                                   // 6, 38, 96..101: several of these set one registered parameter, so their order matters
// The values in force at a position, in the order in which they come: the last one of each kind up to there, and
// all parameter messages.
std::vector<ControlPoint> controlsInForce(const std::vector<ControlPoint>& controls, Tick pos);
// Replaces the values of one kind in [start, end).
Result<void> replaceControls(MidiContent& content, int kind, Tick start, Tick end, const std::vector<ControlPoint>& points);

// --------------------------------------------------------------------------------------- Devices
// Chains keep the order note effects -> one instrument -> audio effects. Core does not know the devices,
// so the caller tells what a device is: from DeviceSpec::kind for built-in ones, from the catalog for plug-ins.
enum class DeviceRole { noteEffect, instrument, audioEffect };
using RoleOf = std::function<DeviceRole(const Device&)>;

// Adds a device with a new id in front of the device at `index`, or last among its role. Only instrument
// tracks take note effects and instruments. A new instrument replaces the old one and its automation.
Result<DeviceId> addDevice(Project& project, TrackId track, Device device, const RoleOf& roleOf, int index = -1);
Result<void> removeDevice(Project& project, DeviceId id);                   // and its automation
// Also to another track (empty: the same one); its automation and MIDI mappings go along.
Result<void> moveDevice(Project& project, DeviceId id, const RoleOf& roleOf, TrackId track, int index);
// Copies without automation, right behind the original or to another track.
Result<DeviceId> duplicateDevice(Project& project, DeviceId id, const RoleOf& roleOf, TrackId track = {}, int index = -1);
// Built-in devices: plain units. Plug-ins: 0..1. Ids and ranges are up to the caller, who knows the ParamSpecs.
Result<void> setDeviceParams(Project& project, DeviceId id, const std::map<std::string, double>& values);

// ------------------------------------------------------------------------------------ Automation
// Point values are in the plain unit of the parameter, but curves are straight lines in 0..1 (see
// Automation.h). Functions that have to cut a curve need the conversion: ParamSpec::toNormal and
// fromNormal. Without functions the values count as normalised, which is right for plug-ins.
struct ValueScale {
    std::function<double(double)> toNormal, fromNormal;
};
// Finds the conversion for any lane; `device` is null for volume, pan, mute and sends.
using ScaleOf = std::function<ValueScale(const Device* device, const std::string& param)>;

// Points are addressed by their index in AutomationLane::points. Two points may share a position: the
// value jumps there from the first to the second.
Result<LaneId> ensureLane(Project& project, TrackId track, const ParamRef& target);           // finds or creates
Result<void> removeLane(Project& project, LaneId id);
Result<int> addPoint(Project& project, LaneId id, const AutomationPoint& point);              // replaces points at the same position; returns the index
Result<int> addPointOnCurve(Project& project, LaneId id, Tick pos, const ValueScale& scale = {});   // without changing the curve
// Moves a selection as a whole, within the song and 0..1. Points that it covers afterwards, but did not
// before, are removed. Returns the new indices of the moved points.
Result<std::vector<int>> movePoints(Project& project, LaneId id, const std::vector<int>& points, Tick ticks, double normal, const ValueScale& scale = {});
Result<void> removePoints(Project& project, LaneId id, const std::vector<int>& points);
// Replaces [start, end]. The curve outside stays as it was; where the lane has no points before or after
// the range, the new values simply continue. An empty list removes the points in the range.
Result<void> replacePoints(Project& project, LaneId id, Tick start, Tick end, std::vector<AutomationPoint> points, const ValueScale& scale = {});

// The curve between two positions as a list of its own, for copying: the first point is at `start`, the
// last at `end`, and in between it has the same shape.
std::vector<AutomationPoint> curvePart(const std::vector<AutomationPoint>& points, Tick start, Tick end, const ValueScale& scale = {});

// Fewer points for the same curve, for drawn and recorded automation: it never differs by more than
// `tolerance` (0..1). simplifyPoints() returns how many points were removed.
std::vector<AutomationPoint> simplified(const std::vector<AutomationPoint>& points, double tolerance, const ValueScale& scale = {});
Result<int> simplifyPoints(Project& project, LaneId id, double tolerance, const ValueScale& scale = {});

// ------------------------------------------------------------------------------------------ Song
Result<void> setTempo(Project& project, Tick pos, double bpm, bool ramp = false);             // adds or changes the point at pos; 10..999
Result<void> moveTempo(Project& project, Tick from, Tick to);
Result<void> removeTempo(Project& project, Tick pos);
Result<Tick> setMeter(Project& project, Tick pos, int num, int den);                          // at the start of the bar around pos, which is returned
Result<void> removeMeter(Project& project, Tick pos);

Result<MarkerId> addMarker(Project& project, Tick pos, std::string name, Tick length = 0, int color = -1);   // length > 0: a section; -1 = next unused colour
struct MarkerChanges {
    std::optional<Tick> pos, length;
    std::optional<std::string> name;
    std::optional<int> color;
};
Result<void> setMarker(Project& project, MarkerId id, const MarkerChanges& changes);
Result<void> removeMarkers(Project& project, const std::vector<MarkerId>& ids);

// For code that changes Project::tempo itself: gives unstretched audio clips the length that keeps their
// duration, at most up to the next clip. `before` is the tempo map from before the change.
void keepAudioDurations(Project& project, const TempoMap& before);

// These three move everything behind the place at all tracks: clips (split where needed), automation,
// markers, tempo and meters. The tempo, meter and automation of each part of the song stay as they were;
// inserted time continues what was before it. Meter changes sit on bar lines, so when the length is not a
// whole number of bars, later ones go to the nearest bar line.
Result<void> insertTime(Project& project, Tick at, Tick length, const ScaleOf& scaleOf = {});
Result<void> deleteTime(Project& project, Tick start, Tick end, const ScaleOf& scaleOf = {});
// Repeats [start, end) `times` times directly behind it. Linked clips stay linked, others are copied.
Result<void> duplicateTime(Project& project, Tick start, Tick end, int times = 1, const ScaleOf& scaleOf = {});

// ---------------------------------------------------------------------------------------- Repair
// The functions above keep these rules themselves. This is for code that changes tracks and chains in
// other ways, such as merging.

// Puts Project::tracks into display order (see Tracks), otherwise keeping the order.
void restoreTrackOrder(Project& project);
// Removes what refers to tracks, devices and sends that are gone: sends, automation lanes, side-chain
// inputs and MIDI mappings.
void dropDanglingReferences(Project& project);
// Puts the devices of every track into the order of their roles, otherwise keeping their order. Of several
// instruments on one track the newest stays. Call this after mergeProjects(), which knows no roles.
void restoreChains(Project& project, const RoleOf& roleOf);

}  // namespace bitlody::edit
