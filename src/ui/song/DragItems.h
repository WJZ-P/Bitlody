#pragma once
// What can be dragged from one panel to another or into the window, and what dropping it does. Panels use
// this for both sides, so that a preset does the same on a track header, a mixer strip and the device chain.
//
//   kind       data
//   "device"   {"device": "chip", "preset": "Square Lead", "role": "instrument"}     parameters of device_add; plug-ins by identifier
//   "chain"    {"devices": ["d7"]}                                                   devices of the song on their way to another place
//   "file"     {"path": "C:/a.wav", "paths": ["C:/a.wav", ...]}                      audio, MIDI and .bitlody files, also from outside
//   "media"    {"media": "f4"}                                                       an audio file that is in the song already
//
// In canDrop(): `return canDropOnTrack(ui, item, track_);`, in drop(): `dropOnTrack(ui, item, track_);`.
//
// Audio files are copied into the folder of the song in the background, so their clip or track appears a
// moment after the drop, and is selected then. Tests run the message loop until it is there.
#include "devices/Device.h"
#include "ui/Overlay.h"
#include "ui/UiContext.h"

#include <functional>
#include <string>
#include <vector>

namespace bitlody { struct PluginInfo; }

namespace bitlody::ui {

// ---- The source side
DragItem deviceDrag(const UiContext& ui, const DeviceSpec& spec, const std::string& preset = {});
DragItem pluginDrag(const UiContext& ui, const PluginInfo& plugin);
DragItem chainDrag(UiContext& ui, const std::vector<DeviceId>& devices);
DragItem fileDrag(const UiContext& ui, const std::vector<juce::File>& files);
DragItem mediaDrag(UiContext& ui, MediaId media);

// ---- What it is
enum class DragContent { other, instrument, noteEffect, audioEffect, chain, audio, midi, song };
DragContent contentOf(const DragItem& item);

// ---- On a track header, a mixer strip or the device chain. An instrument replaces the old one, effects go in
// front of `before` or to the end, a sample becomes a sampler on an instrument track and a clip at the playhead
// on an audio track.
bool canDropOnTrack(UiContext& ui, const DragItem& item, TrackId track);
bool dropOnTrack(UiContext& ui, const DragItem& item, TrackId track, DeviceId before = {});

// ---- On the timeline. Audio files become clips, one behind the other; everything else is as for the header.
bool canDropOnTimeline(UiContext& ui, const DragItem& item, TrackId track);
bool dropOnTimeline(UiContext& ui, const DragItem& item, TrackId track, Tick at);

// ---- Between tracks (in front of `before`) or below the last one: a new track, or one for every file.
bool canDropAsNewTrack(UiContext& ui, const DragItem& item);
bool dropAsNewTrack(UiContext& ui, const DragItem& item, TrackId before, Tick at);

// Length on the timeline of the audio that is being dragged, for the preview. 0 when it is not known (yet).
Tick previewLength(UiContext& ui, const DragItem& item, Tick at);

// "9:3.5" as commands read it.
std::string barBeat(const Project& project, Tick at);

}  // namespace bitlody::ui
