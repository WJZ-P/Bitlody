#pragma once
// Answers questions about the song that would otherwise mean a walk through all tracks and clips: where a clip is,
// whether it is selected or linked, whether a track is heard. Follows the document; call refresh() before a
// frame is made and before input is handled. That costs nothing while nothing has changed.
#include "api/EditorState.h"
#include "core/Document.h"
#include "core/TempoMap.h"
#include "ui/UiContext.h"

#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace bitlody::ui::arrange {

class SongIndex {
public:
    // Pointers stay valid until the next refresh().
    struct Place {
        const Track* track = nullptr;
        const Clip* clip = nullptr;
        int row = -1;                               // of the track in Project::tracks
        explicit operator bool() const noexcept { return clip != nullptr; }
    };

    explicit SongIndex(UiContext& ui);

    bool refresh();                                 // true: the song has changed since the last call
    std::uint64_t version() const noexcept { return version_; }      // another number after every change

    const Project& song() const noexcept { return *song_; }
    const ProjectPtr& snapshot() const noexcept { return song_; }
    const TempoMap& tempo() const noexcept { return tempo_; }
    Tick end() const noexcept { return end_; }      // of the last clip, marker or loop

    Place find(ClipId id) const;
    const Track* track(TrackId id) const;           // also the master
    int indexOf(TrackId id) const;                  // in Project::tracks, -1: the master or unknown
    bool isLinked(const Clip& clip) const;          // another clip shares its notes
    bool isSelected(ClipId id) const { return selected_.count(id) > 0; }
    bool isHeard(TrackId id) const;                 // neither muted nor silenced by the solo of another track. Groups and returns stay open then
    int lastBeforeReturns() const noexcept { return beforeReturns_; }        // where a new track goes: index behind the last one that is not a return

private:
    void rebuild();
    void locate() const;                            // fills clips_ when somebody asks
    UiContext& ui_;
    ProjectPtr song_;
    TempoMap tempo_;
    std::uint64_t version_ = 0;
    Tick end_ = 0;
    int beforeReturns_ = 0;
    std::unordered_map<TrackId, int> tracks_;
    std::vector<bool> heard_;
    mutable bool located_ = false;
    mutable std::unordered_map<ClipId, Place> clips_;
    mutable std::unordered_map<std::uint32_t, int> links_;                   // link group -> number of clips
    std::unordered_set<ClipId> selected_;
    Connection editorChanged_;
    bool selectionStale_ = true;
};

}  // namespace bitlody::ui::arrange
