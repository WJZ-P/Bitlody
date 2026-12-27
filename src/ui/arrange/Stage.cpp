#include "ui/arrange/Stage.h"

#include "ui/SongWatch.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::ui::arrange {

void Stage::refresh() {
    const bool changed = index.refresh();
    const Project* const proposed = ui.watch->proposed();
    if (changed || proposed != proposed_ || rowsOf_ == nullptr) {
        rowsOf_ = index.snapshot();
        proposed_ = proposed;
        rows.update(index, proposed);
        if (pointsOf) {
            const AutomationLane* lane = index.song().findLane(pointsOf);
            const int count = lane != nullptr ? static_cast<int>(lane->points.size()) : 0;
            points.erase(std::remove_if(points.begin(), points.end(), [&](int i) { return i >= count; }), points.end());
            if (points.empty()) pointsOf = {};
        }
    }
    axis.still = ui.reducedMotion;
    // The playhead counts as well, so that one can look at it behind the end of the song.
    axis.setContent(std::max(static_cast<double>(index.end()), ui.engine().transport().tick));
    grid.update(ui.editor(), axis.perTick());
}

bool Stage::isBelowTracks(float y) const noexcept {
    const Row* row = rowAt(y);
    if (row == nullptr) return y + scrollY() >= 0.0f;
    if (row->kind == Row::Kind::proposed) return false;
    const Track* t = index.track(row->track);
    return t == nullptr || t->type == TrackType::fxReturn || t->type == TrackType::master;
}

Tick Stage::snapped(double tick, juce::ModifierKeys mods, Grid::Round round) const noexcept {
    const Tick t = std::max<Tick>(0, static_cast<Tick>(std::llround(tick)));
    return snaps(mods) ? grid.snap(index.tempo(), t, round) : t;
}

// ---------------------------------------------------------------------------------------- selection
void Stage::selectClips(std::vector<ClipId> clips, ClipId current) {
    EditorState& e = ui.editor();
    dropPoints();
    e.rangeStart = e.rangeEnd = 0;
    if (!current && std::find(clips.begin(), clips.end(), e.clip) != clips.end()) current = e.clip;
    if (!current && !clips.empty()) current = clips.back();
    e.clips = std::move(clips);
    index.refresh();
    if (const auto place = index.find(current)) {
        if (e.clip != current) e.notes.clear();
        e.clip = current;
        if (!e.isSelected(place.track->id)) {
            e.track = place.track->id;
            e.tracks.clear();
        } else {
            e.track = place.track->id;
        }
        // An editor that is open shows the clip; a mixer or device chain stays.
        if (place.clip->type == ClipType::audio && (e.dock == DockTab::pianoRoll || e.dock == DockTab::stepGrid)) e.dock = DockTab::audioClip;
        else if (place.clip->type == ClipType::midi && e.dock == DockTab::audioClip) e.dock = DockTab::pianoRoll;
    }
    e.notify();
}

void Stage::selectOnly(ClipId clip) { selectClips({clip}, clip); }

void Stage::toggle(ClipId clip) {
    auto clips = ui.editor().clips;
    const auto at = std::find(clips.begin(), clips.end(), clip);
    if (at != clips.end()) {
        clips.erase(at);
        selectClips(std::move(clips));
        return;
    }
    clips.push_back(clip);
    selectClips(std::move(clips), clip);
}

void Stage::clearSelection() {
    EditorState& e = ui.editor();
    dropPoints();
    e.clips.clear();
    e.rangeStart = e.rangeEnd = 0;
    e.notify();
}

std::vector<ClipId> Stage::selectedClips() const {
    struct Found { int row; Tick start; ClipId id; };
    std::vector<Found> found;
    for (const ClipId id : ui.session.editor().clips)
        if (const auto place = index.find(id)) found.push_back({place.row, place.clip->start, id});
    std::sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return a.row != b.row ? a.row < b.row : a.start < b.start; });
    std::vector<ClipId> ids;
    for (const Found& f : found) ids.push_back(f.id);
    return ids;
}

ClipId Stage::firstOfSeveralMidi() const {
    ClipId first;
    for (const ClipId id : ui.editor().clips) {
        const auto place = index.find(id);
        if (!place || place.clip->type != ClipType::midi) continue;
        if (first && first != id) return first;
        first = id;
    }
    return {};
}

// ------------------------------------------------------------------------------------------ undo
void Stage::keepStepOpen(std::string key) {
    openStep_ = std::move(key);
    openFor_ = 0.8;
    ui.requestFrame();
}

void Stage::tick(double dt) {
    if (openFor_ <= 0.0) return;
    openFor_ -= dt;
    ui.requestFrame();
    if (openFor_ > 0.0) return;
    // Only if it is still the last one: by now somebody may be in the middle of something else.
    const auto& history = ui.doc().history();
    if (!history.empty() && history.back().mergeKey == openStep_) ui.doc().endGesture();
}

std::string Stage::length(Tick from, Tick to) const {
    const TempoMap& t = index.tempo();
    const Tick bar = t.barLengthAt(from), beat = kTicksPerBeat * 4 / t.meterAt(from).den, ticks = to - from;
    const auto count = [&](double n, const char* one, const char* many, const char* zh) {
        const bool whole = std::abs(n - std::round(n)) < 1.0e-6;
        const std::string number = whole ? std::to_string(static_cast<long long>(std::llround(n))) : juce::String(n, 2).toStdString();
        return number + " " + ui.tr(whole && std::llround(n) == 1 ? one : many, zh);
    };
    if (ticks >= bar) return count(static_cast<double>(ticks) / static_cast<double>(bar), "bar", "bars", "小节");
    return count(static_cast<double>(ticks) / static_cast<double>(beat), "beat", "beats", "拍");
}

}  // namespace bitlody::ui::arrange
