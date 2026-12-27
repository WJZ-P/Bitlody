#include "api/EditorState.h"

#include <algorithm>
#include <unordered_set>
#include <utility>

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

Result<NotesByClip> readNotesByClip(const Json& object, const Project& song) {
    NotesByClip out;
    for (auto it = object.begin(); it != object.end(); ++it) {
        const auto clip = ClipId::parse(it.key());
        if (!clip || out.contains(*clip)) return makeError("invalid_params", "Invalid or duplicate clip id " + it.key() + ".");
        const Clip* c = song.findClip(*clip);
        if (!c) return makeError("not_found", "Clip " + it.key() + " does not exist.");
        if (c->type != ClipType::midi) return makeError("wrong_type", "Clip " + it.key() + " is not MIDI.");
        if (it->empty()) return makeError("missing_target", "No notes given for clip " + it.key() + ".");
        std::unordered_set<NoteId> present;
        for (const auto& n : c->midi->notes) present.insert(n.id);
        for (const auto& value : *it) {
            const auto id = NoteId::parse(value.get<std::string>());
            if (!id || !present.contains(*id)) return makeError("not_found", "Clip " + it.key() + " has no note " + value.get<std::string>() + ".");
            out[*clip].push_back(*id);
        }
    }
    return out;
}

Json notesByClipJson(const NotesByClip& selection) {
    Json out = Json::object();
    for (const auto& [id, ids] : selection) {
        auto& list = out[id.str()];
        for (const auto n : ids) list.push_back(n.str());
    }
    return out;
}

void EditorState::setNotesByClip(NotesByClip selection) {
    for (auto& [id, ids] : selection) {
        std::sort(ids.begin(), ids.end());
        ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    }
    notes = selection.contains(clip) ? selection.at(clip) : std::vector<NoteId>{};
    joint_.clear();
    jointClips_.clear();
    if (selection.empty() || (selection.size() == 1 && selection.contains(clip))) return;
    joint_ = std::move(selection);
    jointFocus_ = clip;
    jointClips_ = clips;
}

NotesByClip EditorState::notesByClip() const {
    if (!joint_.empty()) return joint_;
    if (!clip || notes.empty()) return {};
    return {{clip, notes}};
}

void EditorState::notify() {
    // Existing single-clip tools write notes directly. Never carry another clip's selection
    // into an unrelated edit, even when two linked copies have identical note ids.
    if (!joint_.empty() && (clip != jointFocus_ || clips != jointClips_ || (joint_.contains(clip) ? notes != joint_.at(clip) : !notes.empty()))) {
        joint_.clear();
        jointClips_.clear();
    }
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
    if (!joint_.empty()) {
        // A stale group cannot silently become a smaller operation.
        const auto missing = [&](const auto& entry) {
            const auto* c = p.findClip(entry.first);
            if (!c || c->type != ClipType::midi) return true;
            std::unordered_set<NoteId> wanted(entry.second.begin(), entry.second.end());
            for (const auto& n : c->midi->notes) wanted.erase(n.id);
            return !wanted.empty();
        };
        if (!clip || std::any_of(joint_.begin(), joint_.end(), missing)) {
            setNotesByClip({});
            dirty = true;
        }
    } else if (!notes.empty()) {
        std::unordered_set<NoteId> alive;
        if (const Clip* c = p.findClip(clip))
            for (const auto& n : c->midi->notes) alive.insert(n.id);
        if (const auto it = std::remove_if(notes.begin(), notes.end(), [&](NoteId id) { return alive.count(id) == 0; }); it != notes.end()) { notes.erase(it, notes.end()); dirty = true; }
    }
    return dirty;
}

}  // namespace bitlody
