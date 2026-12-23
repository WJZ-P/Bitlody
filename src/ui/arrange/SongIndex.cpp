#include "ui/arrange/SongIndex.h"

#include <algorithm>

namespace bitlody::ui::arrange {

SongIndex::SongIndex(UiContext& ui) : ui_(ui), editorChanged_(ui.editor().changed.connect([this] { selectionStale_ = true; })) { refresh(); }

bool SongIndex::refresh() {
    if (selectionStale_) {
        selectionStale_ = false;
        const auto& clips = ui_.editor().clips;
        selected_.clear();
        selected_.insert(clips.begin(), clips.end());
    }
    if (song_ != nullptr && song_.get() == &ui_.project()) return false;
    song_ = ui_.doc().snapshot();
    ++version_;
    rebuild();
    return true;
}

void SongIndex::rebuild() {
    const Project& p = *song_;
    tempo_ = TempoMap(p);
    located_ = false;
    tracks_.clear();
    beforeReturns_ = 0;
    end_ = p.contentEnd();
    for (const auto& m : p.markers) end_ = std::max(end_, m.pos + m.length);
    if (p.loop.enabled) end_ = std::max(end_, p.loop.end);
    const std::size_t n = p.tracks.size();
    for (std::size_t i = 0; i < n; ++i) {
        tracks_[p.tracks[i]->id] = static_cast<int>(i);
        if (p.tracks[i]->type != TrackType::fxReturn) beforeReturns_ = static_cast<int>(i) + 1;
    }

    // The rules of the engine, see PlanBuilder. Members of a group follow it, so what is above is known already.
    const bool anySolo = p.anySolo();
    heard_.assign(n, true);
    std::vector<bool> soloed(n, false), muted(n, false);
    for (std::size_t i = 0; i < n; ++i) {
        const Track& t = *p.tracks[i];
        const auto up = tracks_.find(t.parent);
        const bool grouped = up != tracks_.end() && up->second < static_cast<int>(i);
        soloed[i] = t.solo || (grouped && soloed[static_cast<std::size_t>(up->second)]);
        muted[i] = t.mute || (grouped && muted[static_cast<std::size_t>(up->second)]);
        const bool open = !anySolo || soloed[i] || t.type == TrackType::group || t.type == TrackType::fxReturn;
        heard_[i] = open && !muted[i];
    }
}

void SongIndex::locate() const {
    if (located_) return;
    located_ = true;
    clips_.clear();
    links_.clear();
    int row = 0;
    for (const auto& t : song_->tracks) {
        for (const auto& c : t->clips) {
            clips_[c->id] = {&*t, &*c, row};
            if (c->linkGroup != 0) ++links_[c->linkGroup];
        }
        ++row;
    }
}

SongIndex::Place SongIndex::find(ClipId id) const {
    locate();
    const auto it = clips_.find(id);
    return it != clips_.end() ? it->second : Place();
}

const Track* SongIndex::track(TrackId id) const {
    if (!id) return nullptr;
    if (id == song_->master->id) return &*song_->master;
    const auto it = tracks_.find(id);
    return it != tracks_.end() ? &*song_->tracks[static_cast<std::size_t>(it->second)] : nullptr;
}

int SongIndex::indexOf(TrackId id) const {
    const auto it = tracks_.find(id);
    return it != tracks_.end() ? it->second : -1;
}

bool SongIndex::isLinked(const Clip& clip) const {
    if (clip.linkGroup == 0) return false;
    locate();
    const auto it = links_.find(clip.linkGroup);
    return it != links_.end() && it->second > 1;
}

bool SongIndex::isHeard(TrackId id) const {
    const auto it = tracks_.find(id);
    return it == tracks_.end() ? !song_->master->mute : heard_[static_cast<std::size_t>(it->second)];
}

}  // namespace bitlody::ui::arrange
