#include "api/EditorState.h"

#include <unordered_set>

namespace bitlody {

namespace {
constexpr std::pair<DockTab, const char*> kTabs[] = {{DockTab::none, "none"}, {DockTab::pianoRoll, "piano_roll"}, {DockTab::stepGrid, "step_grid"},
                                                     {DockTab::mixer, "mixer"}, {DockTab::devices, "devices"}, {DockTab::audioClip, "audio_clip"}};
}

const char* toString(DockTab t) noexcept {
    for (const auto& [tab, name] : kTabs)
        if (tab == t) return name;
    return "none";
}

std::optional<DockTab> parseDockTab(std::string_view s) noexcept {
    for (const auto& [tab, name] : kTabs)
        if (s == name) return tab;
    return std::nullopt;
}

namespace {
constexpr std::pair<Tool, const char*> kTools[] = {{Tool::select, "select"}, {Tool::draw, "draw"}, {Tool::erase, "erase"}, {Tool::split, "split"}, {Tool::mute, "mute"}};
}

const char* toString(Tool t) noexcept {
    for (const auto& [tool, name] : kTools)
        if (tool == t) return name;
    return "select";
}

std::optional<Tool> parseTool(std::string_view s) noexcept {
    for (const auto& [tool, name] : kTools)
        if (s == name) return tool;
    return std::nullopt;
}

void EditorState::notify() {
    if (std::find(tracks.begin(), tracks.end(), track) == tracks.end()) tracks.clear();
    changed();
}

std::vector<TrackId> EditorState::selectedTracks() const {
    if (!track) return {};
    return std::find(tracks.begin(), tracks.end(), track) != tracks.end() ? tracks : std::vector<TrackId>{track};
}

bool EditorState::prune(const Project& p) {
    bool dirty = false;
    if (const auto it = std::remove_if(tracks.begin(), tracks.end(), [&](TrackId id) { return p.findTrack(id) == nullptr; }); it != tracks.end()) { tracks.erase(it, tracks.end()); dirty = true; }
    if (track && !p.findTrack(track)) { track = tracks.empty() ? TrackId{} : tracks.back(); dirty = true; }
    if (device && !p.findDevice(device)) { device = {}; dirty = true; }
    const auto gone = [&](ClipId id) { return p.findClip(id) == nullptr; };
    if (clip && gone(clip)) { clip = {}; dirty = true; }
    if (const auto it = std::remove_if(clips.begin(), clips.end(), gone); it != clips.end()) { clips.erase(it, clips.end()); dirty = true; }
    if (!notes.empty()) {
        std::unordered_set<NoteId> alive;
        if (const Clip* c = p.findClip(clip))
            for (const auto& n : c->midi->notes) alive.insert(n.id);
        if (const auto it = std::remove_if(notes.begin(), notes.end(), [&](NoteId id) { return alive.count(id) == 0; }); it != notes.end()) { notes.erase(it, notes.end()); dirty = true; }
    }
    return dirty;
}

}  // namespace bitlody
