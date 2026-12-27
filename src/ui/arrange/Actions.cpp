// What keys, menus and the command palette do in the arrangement. Whatever changes the song goes through commands or
// core/Edit.h.
#include "core/Edit.h"
#include "engine/Engine.h"
#include "ui/arrange/ArrangementView.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace bitlody::ui::arrange {

namespace {

Json idsOf(const std::vector<ClipId>& clips) {
    Json list = Json::array();
    for (const ClipId id : clips) list.push_back(id.str());
    return list;
}
Json idsOf(const std::vector<TrackId>& tracks) {
    Json list = Json::array();
    for (const TrackId id : tracks) list.push_back(id.str());
    return list;
}

}  // namespace

std::function<void()> ArrangementView::actionFor(const std::string& id) {
    stage_.refresh();
    const auto begins = [&](const char* prefix) { return id.rfind(prefix, 0) == 0; };
    if (begins("edit.")) return editActionFor(id.substr(5));
    if (begins("view.") || begins("grid.") || begins("tool.") || id == "transport.follow") return viewActionFor(id);
    return trackActionFor(id);
}

// ------------------------------------------------------------------------------------------- editing
std::function<void()> ArrangementView::editActionFor(const std::string& what) {
    const EditorState& e = ui.editor();
    const bool clips = !stage_.selectedClips().empty(), points = hasPoints(), marker = area_ == Area::ruler && ruler_.selected();
    const auto run = [this](std::string command, Json params) { return [this, command = std::move(command), params = std::move(params)] { ui.run(command, params); }; };
    const Json what_ = {{"what", "clips"}};

    if (what == "copy" || what == "cut") {
        const bool cut = what == "cut";
        if (points) return [this, cut] { copyPoints(cut); };
        if (!clips) return {};
        return [this, cut, what_] {
            if (ui.run(cut ? "edit_cut" : "edit_copy", what_)) pastesPoints_ = false;
        };
    }
    if (what == "paste") {
        if (pastesPoints_) return [this] { pastePoints(); };
        return run("edit_paste", what_);
    }
    if (what == "paste_in_place") return run("edit_paste", {{"what", "clips"}, {"in_place", true}});
    if (what == "duplicate" || what == "duplicate_linked") {
        if (!clips) return {};
        return [this, linked = what == "duplicate_linked"] {
            if (!ui.run("edit_duplicate", {{"what", "clips"}, {"linked", linked}})) return;
            stage_.refresh();
            const auto made = stage_.selectedClips();
            if (!made.empty()) revealClip(made.back());
        };
    }
    if (what == "delete") {
        if (marker) return [this] {
            const std::string section = ruler_.selected().str();
            ruler_.forgetMarker();
            ui.run("marker_remove", {{"section", section}});
        };
        if (points) return [this] { removePoints(); };
        if (clips || e.rangeEnd > e.rangeStart) return run("edit_delete", what_);
        return {};
    }
    if (what == "select_all") {
        if (points) return [this] {
            if (const AutomationLane* lane = ui.project().findLane(stage_.pointsOf)) {
                stage_.points.resize(lane->points.size());
                for (std::size_t i = 0; i < lane->points.size(); ++i) stage_.points[i] = static_cast<int>(i);
                requestFrame();
            }
        };
        return run("edit_select_all", what_);
    }
    if (what == "select_none") return [this] {
        ruler_.forgetMarker();
        stage_.clearSelection();
    };
    if (what == "rename") {
        if (marker || (area_ == Area::timeline && clips) || ui.project().findTrack(e.track) != nullptr) return [this] { renameSelected(); };
        return {};
    }
    if (what == "split") {
        if (clips || !clipsAtPlayhead().empty()) return [this] { splitAtPlayhead(); };
        return {};
    }
    if (what == "join") {
        const auto ids = stage_.selectedClips();
        if (ids.empty()) return {};
        const auto first = stage_.index.find(ids.front());
        if (first.clip->type == ClipType::audio && ids.size() >= 2)
            return run("audio_join", {{"clip", idsOf(ids)}});
        if (first.clip->type != ClipType::midi || (ids.size() == 1 && !first.clip->loop)) return {};
        return run("clip_join", {{"clip", idsOf(ids)}});
    }
    if (what == "mute") {
        if (clips) return [this] { muteClips(); };
        return {};
    }
    if (what == "quantize") {
        std::vector<ClipId> midi;
        for (const ClipId id : stage_.selectedClips())
            if (stage_.index.find(id).clip->type == ClipType::midi) midi.push_back(id);
        if (midi.empty()) return {};
        return [this, midi] {
            // An adaptive grid says how fine the picture is, not how the notes should be.
            const std::string step = stage_.grid.isAdaptive() ? std::string("1/16") : Grid::nameOf(ui.editor().grid, false) + (ui.editor().triplets ? "t" : "");
            ui.run("notes_quantize", {{"clip", idsOf(midi)}, {"grid", step}});
        };
    }
    if (what.rfind("nudge_", 0) == 0) {
        if (!clips) return {};
        const bool fine = what.size() > 5 && what.compare(what.size() - 5, 5, "_fine") == 0;
        return [this, fine, direction = what.rfind("nudge_left", 0) == 0 ? -1 : 1] { nudgeClips(direction, fine); };
    }
    return {};
}

void ArrangementView::renameSelected() {
    const auto clips = stage_.selectedClips();
    if (area_ == Area::ruler && ruler_.selected()) ruler_.rename(ruler_.selected());
    else if (area_ == Area::timeline && !clips.empty()) renameClip(ui, stage_.index.isSelected(ui.editor().clip) ? ui.editor().clip : clips.front());
    else headers_.rename(ui.editor().track);
}

std::vector<ClipId> ArrangementView::clipsAtPlayhead() const {
    std::vector<ClipId> found;
    const Tick at = static_cast<Tick>(std::llround(ui.engine().transport().tick));
    for (const TrackId id : ui.session.editor().selectedTracks())
        if (const Track* t = stage_.index.track(id))
            for (const auto& c : t->clips)
                if (c->start < at && c->end() > at) found.push_back(c->id);
    return found;
}

void ArrangementView::splitAtPlayhead() {
    // The selected clips that the playhead crosses, or else the ones on the selected tracks.
    const Tick at = static_cast<Tick>(std::llround(ui.engine().transport().tick));
    std::vector<ClipId> ids;
    for (const ClipId id : stage_.selectedClips())
        if (const auto place = stage_.index.find(id); place && place.clip->start < at && place.clip->end() > at) ids.push_back(id);
    if (ids.empty()) ids = clipsAtPlayhead();
    if (ids.empty()) {
        if (ui.overlay != nullptr) ui.overlay->toast(ui.tr("The playhead is not inside of a selected clip", "播放头不在选中的片段里"));
        return;
    }
    cutClips(stage_, std::move(ids), at);
}

void ArrangementView::muteClips() {
    const auto ids = stage_.selectedClips();
    const bool allMuted = std::all_of(ids.begin(), ids.end(), [&](ClipId id) { return stage_.index.find(id).clip->muted; });
    ui.run("clip_set", {{"clip", idsOf(ids)}, {"mute", !allMuted}});
}

void ArrangementView::nudgeClips(int direction, bool fine) {
    const auto ids = stage_.selectedClips();
    if (ids.empty()) return;
    const Tick step = stage_.grid.stepAt(stage_.index.tempo(), stage_.index.find(ids.front()).clip->start), by = std::max<Tick>(1, fine ? step / 10 : step);
    // Pressing the key several times is one step for undo, and one movement: on its way over another clip a clip must
    // not cut it, so everything is worked out from the beginning again.
    const std::string key = "arrange.nudge:" + ids.front().str() + "+" + std::to_string(ids.size());
    const ProjectPtr now = ui.doc().snapshot();
    if (!stage_.isStepOpen(key) || nudge_.result != now || nudge_.clips != ids) nudge_ = {ids, now, nullptr, 0};
    const auto targets = edit::shiftedTargets(*nudge_.start, ids, nudge_.ticks + direction * by);
    if (!targets) return;
    nudge_.ticks = targets->front().start - nudge_.start->findClip(targets->front().clip)->start;
    (void) ui.doc().edit(EditInfo(ids.size() == 1 ? ui.tr("Move clip", "移动片段") : ui.tr("Move clips", "移动多个片段"), Actor::user(), key), [&](Project& p) -> Result<void> {
        Project next = *nudge_.start;
        carrySessionState(p, next);
        if (auto r = edit::moveClips(next, *targets); !r) return r;
        p = std::move(next);
        return {};
    });
    nudge_.result = ui.doc().snapshot();
    stage_.keepStepOpen(key);
    stage_.refresh();
    revealClip(direction < 0 ? ids.front() : ids.back());
}

// ------------------------------------------------------------------------------------------- points
void ArrangementView::copyPoints(bool cut) {
    const Track* owner = nullptr;
    const AutomationLane* lane = ui.project().findLane(stage_.pointsOf, &owner);
    if (lane == nullptr || owner == nullptr) return;
    const LaneInfo& info = stage_.lanes.of(stage_.index, *owner, *lane);
    points_.clear();
    auto chosen = stage_.points;
    std::sort(chosen.begin(), chosen.end());
    for (const int i : chosen) {
        if (i < 0 || i >= static_cast<int>(lane->points.size())) continue;
        const AutomationPoint& p = lane->points[static_cast<std::size_t>(i)];
        points_.push_back({p.pos, info.normal(p.value), p.curve, p.hold});
    }
    if (points_.empty()) return;
    const Tick first = points_.front().at;
    for (CopiedPoint& p : points_) p.at -= first;
    pastesPoints_ = true;
    if (cut) removePoints();
}

void ArrangementView::pastePoints() {
    // Into the lane that was used last, or the first one that the selected track shows.
    const Track* owner = nullptr;
    const AutomationLane* lane = stage_.pointsOf ? ui.project().findLane(stage_.pointsOf, &owner) : nullptr;
    if (lane == nullptr) {
        owner = ui.project().findTrack(ui.editor().track);
        if (owner != nullptr)
            for (const auto& l : owner->automation)
                if (l->visible && lane == nullptr) lane = &*l;
    }
    if (lane == nullptr || points_.empty()) {
        if (ui.overlay != nullptr) ui.overlay->toast(ui.tr("Show an automation lane first, then paste", "先显示一条自动化行，再粘贴"));
        return;
    }
    const LaneInfo info = stage_.lanes.of(stage_.index, *owner, *lane);
    const Tick at = static_cast<Tick>(std::llround(ui.engine().transport().tick));
    std::vector<AutomationPoint> points;
    for (const CopiedPoint& p : points_) points.push_back({at + p.at, info.value(p.normal), p.curve, p.hold});
    const LaneId id = lane->id;
    const Tick end = points.back().pos;
    if (!ui.doc().edit({ui.tr("Paste automation", "粘贴自动化")}, [&](Project& p) { return edit::replacePoints(p, id, at, end, points, info.scale()); })) return;
    stage_.refresh();
    stage_.pointsOf = id;
    stage_.points.clear();
    if (const AutomationLane* now = ui.project().findLane(id))
        for (std::size_t i = 0; i < now->points.size(); ++i)
            if (now->points[i].pos >= at && now->points[i].pos <= end) stage_.points.push_back(static_cast<int>(i));
    requestFrame();
}

void ArrangementView::removePoints() {
    const LaneId lane = stage_.pointsOf;
    const auto points = stage_.points;
    stage_.dropPoints();
    (void) ui.doc().edit({points.size() == 1 ? ui.tr("Delete automation point", "删除自动化点") : ui.tr("Delete automation points", "删除多个自动化点")}, [&](Project& p) { return edit::removePoints(p, lane, points); });
}

void ArrangementView::nudgePoints(double normal) {
    const Track* owner = nullptr;
    const AutomationLane* lane = ui.project().findLane(stage_.pointsOf, &owner);
    if (lane == nullptr || owner == nullptr) return;
    const LaneInfo info = stage_.lanes.of(stage_.index, *owner, *lane);
    const LaneId id = lane->id;
    std::vector<int> moved;
    const std::string key = "arrange.points:" + id.str() + "+" + std::to_string(stage_.points.front()) + "+" + std::to_string(stage_.points.size());
    if (ui.doc().edit(EditInfo(ui.tr("Change automation points", "修改自动化点"), Actor::user(), key), [&](Project& p) -> Result<void> {
            const auto r = edit::movePoints(p, id, stage_.points, 0, normal, info.scale());
            if (!r) return r.error();
            moved = *r;
            return {};
        })) stage_.points = moved;
    stage_.keepStepOpen(key);
}

// --------------------------------------------------------------------------------- tools, grid, view
std::function<void()> ArrangementView::viewActionFor(const std::string& id) {
    EditorState* const e = &ui.editor();
    const auto set = [e](auto change) { return [e, change] { change(*e); e->notify(); }; };

    if (id == "transport.follow") return [this, e] {
        // While it plays and the user has looked elsewhere, this brings the view back instead of switching off.
        const bool returns = e->followPlayhead && stage_.followPaused && ui.engine().transport().playing;
        if (!returns) e->followPlayhead = !e->followPlayhead;
        stage_.followPaused = false;
        e->notify();
    };
    if (id == "tool.select") return set([](EditorState& s) { s.arrangeTool = Tool::select; });
    if (id == "tool.split") return set([](EditorState& s) { s.arrangeTool = Tool::split; });
    if (id == "tool.erase") return set([](EditorState& s) { s.arrangeTool = Tool::erase; });
    if (id == "tool.mute") return set([](EditorState& s) { s.arrangeTool = Tool::mute; });
    if (id == "tool.draw") return set([](EditorState& s) { s.arrangeTool = Tool::draw; });
    if (id == "tool.toggle") return set([](EditorState& s) { s.arrangeTool = s.arrangeTool == Tool::draw ? Tool::select : Tool::draw; });

    if (id == "grid.snap") return set([](EditorState& s) { s.snap = !s.snap; });
    if (id == "grid.adaptive") return set([](EditorState& s) { s.grid = 0; });
    if (id == "grid.triplets") return set([](EditorState& s) { s.triplets = !s.triplets; });
    if (id.rfind("grid.", 0) == 0) {
        const int part = juce::String(id.substr(5)).getIntValue();          // "grid.16": a sixteenth
        if (part < 1 || part > 64) return {};
        return set([part](EditorState& s) { s.grid = kTicksPerBeat * 4 / part; });
    }

    if (id == "view.zoom_in") return [this] { zoomInPlace(1.5); };
    if (id == "view.zoom_out") return [this] { zoomInPlace(1.0 / 1.5); };
    if (id == "view.zoom_in_vertical") return [this] { zoomRows(1.25f, timeline_.area().h / 2.0f); };
    if (id == "view.zoom_out_vertical") return [this] { zoomRows(1.0f / 1.25f, timeline_.area().h / 2.0f); };
    if (id == "view.zoom_selection") return canZoomToSelection() ? std::function<void()>([this] { zoomToSelection(); }) : nullptr;
    if (id == "view.zoom_all") return [this] { showAll(); };
    if (id == "view.arrangement") return [this] { takeFocus(); };
    return {};
}

// ------------------------------------------------------------------------------------ tracks and clips
std::function<void()> ArrangementView::trackActionFor(const std::string& id) {
    const EditorState& e = ui.editor();
    const Track* current = ui.project().findTrack(e.track);
    if (id == "track.previous") return [this] { stepTrack(-1); };
    if (id == "track.next") return [this] { stepTrack(1); };
    if (id == "clip.previous") return [this] { stepClip(-1, false); };
    if (id == "clip.next") return [this] { stepClip(1, false); };
    if (id == "select.extend_left") return [this] { stepClip(-1, true); };
    if (id == "select.extend_right") return [this] { stepClip(1, true); };
    if (id == "menu.context") return [this] { openContextMenu(); };
    if (id == "track.automation" && !ui.project().tracks.empty()) return [this] { toggleAutomation(); };
    if (id == "clip.open") {
        // Select All can leave the editor without a current clip or track.
        const ClipId clip = stage_.index.find(e.clip) && (e.clips.empty() || stage_.index.isSelected(e.clip)) ? e.clip : stage_.firstOfSeveralMidi();
        if (clip) return [this, clip] { openClip(clip, true); };
        return {};
    }
    if (current == nullptr) return {};
    if (id == "track.lower") return [this] { changeHeights(1.0f / 1.25f); };
    if (id == "track.higher") return [this] { changeHeights(1.25f); };
    if (id == "track.fold" && (current->type == TrackType::group || current->parent)) return [this] { toggleFold(); };
    return selectedTracksActionFor(id, *current);
}

// Without a target the commands take the track that was clicked last; here all selected ones are meant.
std::function<void()> ArrangementView::selectedTracksActionFor(const std::string& id, const Track& current) {
    const auto run = [&](const char* command, Json params, auto takes) -> std::function<void()> {
        std::vector<TrackId> tracks;
        for (const TrackId k : ui.editor().selectedTracks())
            if (const Track* t = ui.project().findTrack(k); t != nullptr && t->type != TrackType::master && takes(*t)) tracks.push_back(k);
        if (tracks.size() < 2) return {};
        params["track"] = idsOf(tracks);
        return [this, command = std::string(command), params] { ui.run(command, params); };
    };
    const auto all = [](const Track&) { return true; };
    if (id == "track.mute") return run("track_mute", {{"on", !current.mute}}, all);
    if (id == "track.solo") return run("track_solo", {{"on", !current.solo}}, all);
    if (id == "track.arm") return run("track_arm", {{"on", !current.armed}}, [](const Track& t) { return t.type == TrackType::instrument || t.type == TrackType::audio; });
    if (id == "track.remove") return run("track_remove", Json::object(), all);
    if (id == "track.group") return run("track_group", Json::object(), [](const Track& t) { return t.type != TrackType::fxReturn; });
    if (id == "track.ungroup") return run("track_ungroup", Json::object(), [](const Track& t) { return t.type == TrackType::group; });
    if (id == "track.move_up") return run("track_move", {{"by", -1}}, all);
    if (id == "track.move_down") return run("track_move", {{"by", 1}}, all);
    return {};
}

void ArrangementView::openClip(ClipId clip, bool closes) {
    const auto place = stage_.index.find(clip);
    if (!place) return;
    EditorState& e = ui.editor();
    const bool midi = place.clip->type == ClipType::midi;
    const DockTab tab = !midi ? DockTab::audioClip : stage_.firstOfSeveralMidi() ? DockTab::pianoRoll : lastEditor_;
    const bool isOpen = e.dock == tab && e.clip == clip;
    if (e.clip != clip) e.notes.clear();
    e.clip = clip;
    e.track = place.track->id;
    if (closes && isOpen) ui.run("ui_show", {{"panel", toString(tab)}, {"visible", false}});
    else ui.run("ui_show", {{"panel", toString(tab)}});
}

void ArrangementView::stepTrack(int direction) {
    std::vector<TrackId> shown;
    for (const Row& r : stage_.rows.all())
        if (r.isTrack()) shown.push_back(r.track);
    if (shown.empty()) return;
    // A track in a folded group counts as the group.
    TrackId current = ui.editor().track;
    for (const Track* t = ui.project().findTrack(current); t != nullptr && std::find(shown.begin(), shown.end(), current) == shown.end(); t = ui.project().findTrack(current)) current = t->parent;
    const auto it = std::find(shown.begin(), shown.end(), current);
    const int now = it == shown.end() ? (direction > 0 ? -1 : static_cast<int>(shown.size())) : static_cast<int>(it - shown.begin());
    const TrackId next = shown[static_cast<std::size_t>(std::clamp(now + direction, 0, static_cast<int>(shown.size()) - 1))];
    area_ = Area::headers;
    selectTrack(ui, next);
    revealTrack(next);
}

void ArrangementView::stepClip(int direction, bool extend) {
    const EditorState& e = ui.editor();
    const Track* t = ui.project().findTrack(e.track);
    if (t == nullptr || t->clips.empty()) return;
    // From the outermost selected clip of this track; without one from the playhead.
    const int count = static_cast<int>(t->clips.size());
    int first = -1, last = -1;
    for (int i = 0; i < count; ++i)
        if (stage_.index.isSelected(t->clips[static_cast<std::size_t>(i)]->id)) {
            if (first < 0) first = i;
            last = i;
        }
    int next = direction < 0 ? first - 1 : last + 1;
    if (first < 0) {
        const double at = ui.engine().transport().tick;
        next = static_cast<int>(std::count_if(t->clips.begin(), t->clips.end(), [&](const auto& c) { return static_cast<double>(c->end()) <= at; }));
        if (direction < 0 && next > 0 && (next == count || static_cast<double>(t->clips[static_cast<std::size_t>(next)]->start) > at)) --next;
    }
    if (next < 0 || next >= count) return;
    const ClipId clip = t->clips[static_cast<std::size_t>(next)]->id;
    area_ = Area::timeline;
    if (extend) {
        auto clips = e.clips;
        clips.push_back(clip);
        stage_.selectClips(std::move(clips), clip);
    } else {
        stage_.selectOnly(clip);
    }
    revealClip(clip);
}

void ArrangementView::toggleAutomation() {
    auto tracks = ui.editor().selectedTracks();
    if (tracks.empty())                                 // nothing is selected: of all tracks that have some
        for (const auto& t : ui.project().tracks)
            if (!t->automation.empty()) tracks.push_back(t->id);
    // All off when one of them shows something, otherwise all on.
    const bool shows = std::any_of(tracks.begin(), tracks.end(), [&](TrackId id) {
        const Track* t = ui.project().findTrack(id);
        return t != nullptr && std::any_of(t->automation.begin(), t->automation.end(), [](const auto& l) { return l->visible; });
    });
    for (const TrackId id : tracks) headers_.showLanes(id, !shows);
}

void ArrangementView::toggleFold() {
    const Track* t = ui.project().findTrack(ui.editor().track);
    if (t != nullptr && t->type != TrackType::group) t = ui.project().findTrack(t->parent);
    if (t == nullptr) return;
    const bool folded = !t->folded;
    const TrackId group = t->id;
    ui.run("track_view", {{"track", group.str()}, {"folded", folded}});
    if (folded && ui.editor().track != group) selectTrack(ui, group);       // the selected one is out of sight now
}

void ArrangementView::changeHeights(float factor) {
    Json tracks = idsOf(ui.editor().selectedTracks());
    const Track* t = ui.project().findTrack(ui.editor().track);
    if (t == nullptr) return;
    const float height = std::clamp(std::round(Rows::heightOf(*t) * factor), Rows::kLeast, Rows::kMost);
    ui.run("track_view", {{"track", std::move(tracks)}, {"height", static_cast<int>(std::abs(height - Rows::kTrack) < 4.0f ? Rows::kTrack : height)}});
    stage_.refresh();
    revealTrack(ui.editor().track);
}

}  // namespace bitlody::ui::arrange
