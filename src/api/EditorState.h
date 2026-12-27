#pragma once
// What the user is looking at and has selected. Shared by the views and the API, so an AI can answer
// "make this darker" and can point the user to something. Not part of the song, not undoable.
#include "core/Model.h"
#include "core/NoteSelection.h"
#include "core/Signal.h"

#include <algorithm>
#include <string>
#include <vector>

namespace bitlody {

// Panels of the main window, by the names used in the API.
enum class DockTab { none, pianoRoll, stepGrid, mixer, devices, audioClip };
const char* toString(DockTab) noexcept;     // "none" "piano_roll" "step_grid" "mixer" "devices" "audio_clip"
std::optional<DockTab> parseDockTab(std::string_view) noexcept;

enum class Tool { select, draw, erase, split, mute };
const char* toString(Tool) noexcept;        // "select" "draw" "erase" "split" "mute"
std::optional<Tool> parseTool(std::string_view) noexcept;

// Shared wire format for ui_select, ui_state and notes_edit_selection: {"c2":["n7","n8"]}.
Result<NotesByClip> readNotesByClip(const Json& object, const Project& song);
Json notesByClipJson(const NotesByClip& selection);

struct EditorState {
    // Selection. `track` was clicked last: its devices are shown, and keyboards play it. `clip` is the clip
    // shown in the piano roll, step grid or audio editor.
    TrackId track;
    std::vector<TrackId> tracks;            // when several are selected; use selectedTracks() to read
    ClipId clip;
    DeviceId device;
    std::vector<ClipId> clips;              // selected in the arrangement
    std::vector<NoteId> notes;              // only the writing clip's portion, also used by the step grid
    Tick rangeStart = 0, rangeEnd = 0;      // time selection in the arrangement; empty when equal

    // Editing
    Tick grid = kTicks16th;                 // snap grid; 0 = adaptive to the zoom
    bool snap = true;
    bool triplets = false;
    int lastVelocity = 100;                 // for newly drawn notes
    Tick lastLength = kTicks16th;
    Tool arrangeTool = Tool::select;
    Tool rollTool = Tool::draw;
    bool auditionNotes = true;              // hear notes while drawing and moving them
    bool ghostNotes = true;                 // show the notes of other tracks faintly in the piano roll
    bool scaleSnap = false;                 // notes only on the scale of the song
    bool typingKeyboard = false;            // computer keys play notes
    int typingOctave = 4;

    // Layout
    DockTab dock = DockTab::pianoRoll;
    bool browserOpen = true;
    bool aiPanelOpen = true;
    bool followPlayhead = true;

    // View positions, written by the views, read by the API ("what is visible").
    double arrangeStartBeat = 0, arrangeEndBeat = 32;

    Signal<> changed;                       // call notify() after changing anything above
    void notify();

    // All selected tracks, the last clicked one included. Setting only `track` selects just that one.
    std::vector<TrackId> selectedTracks() const;
    bool isSelected(TrackId id) const noexcept { return id && (id == track || std::find(tracks.begin(), tracks.end(), id) != tracks.end()); }

    bool isSelected(ClipId id) const noexcept { return std::find(clips.begin(), clips.end(), id) != clips.end(); }
    bool isSelected(NoteId id) const noexcept { return std::find(notes.begin(), notes.end(), id) != notes.end(); }

    void setNotesByClip(NotesByClip selection);
    NotesByClip notesByClip() const;
    const NotesByClip& jointSelection() const noexcept { return joint_; } // empty for an ordinary single-clip selection

    // Drops references to objects that no longer exist. Returns true when something changed.
    bool prune(const Project& project);

private:
    NotesByClip joint_;
    ClipId jointFocus_;
    std::vector<ClipId> jointClips_;
};

}  // namespace bitlody
