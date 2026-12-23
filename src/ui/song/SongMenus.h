#pragma once
// Menus and looks of the things a song consists of, so that a track has the same icon and the same context
// menu in the arrangement, the mixer and the device chain. Everything runs commands.
#include "core/Model.h"
#include "ui/Overlay.h"
#include "ui/UiContext.h"

#include <functional>
#include <string>
#include <vector>

namespace bitlody { struct DeviceStatus; }

namespace bitlody::ui {

// ---- Looks
std::string trackIcon(const Track& track);                          // by its instrument, else by its type
std::string trackKind(const UiContext& ui, const Track& track);     // "Chip Synth", "Audio track", "Group" in the language of the interface
std::string deviceIcon(const Device& device);
std::string deviceKind(const UiContext& ui, const Device& device);  // name of the type: "Chip Synth", "Serum · VST3"
std::string deviceTrouble(const UiContext& ui, const DeviceStatus& status);         // why it does not run: "not installed"; empty when it does
const std::string& deviceName(const UiContext& ui, const Device& device);       // the one it was given; types and presets in the language of the interface

// ---- Items
// Runs a command. Title and shortcut come from the registry; `text` replaces the title.
MenuItem commandItem(UiContext& ui, const std::string& command, Json params = Json::object(), std::string icon = {}, std::string text = {});
MenuItem item(std::string text, std::string icon, std::function<void()> action);
MenuItem submenu(std::string text, std::string icon, std::vector<MenuItem> items);
// The 16 track colours as swatches.
MenuItem colorItem(UiContext& ui, int current, std::function<void(int color)> choose);

// ---- Whole context menus. Put items of your own before or behind them.
// For a track that is selected together with others the menu acts on all of them.
std::vector<MenuItem> trackMenu(UiContext& ui, TrackId track);
std::vector<MenuItem> addTrackMenu(UiContext& ui);
std::vector<MenuItem> clipMenu(UiContext& ui, ClipId clip);
std::vector<MenuItem> deviceMenu(UiContext& ui, DeviceId device);

// Asks for a new name and applies it.
void renameTrack(UiContext& ui, TrackId track);
void renameClip(UiContext& ui, ClipId clip);
void renameDevice(UiContext& ui, DeviceId device);

// ---- Selecting, with the usual keys: Ctrl/Cmd adds or removes one, Shift takes everything between
void selectTrack(UiContext& ui, TrackId track, juce::ModifierKeys mods = {});

}  // namespace bitlody::ui
