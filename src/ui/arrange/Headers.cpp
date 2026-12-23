#include "ui/arrange/Headers.h"

#include "core/Edit.h"
#include "ui/arrange/LaneHeader.h"
#include "ui/arrange/TrackHeader.h"
#include "ui/controls/Control.h"
#include "ui/song/DragItems.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::ui::arrange {

using Cursor = juce::MouseCursor;

namespace {

constexpr float kEdgeInside = 3.0f, kEdgeOutside = 2.0f;        // reach of the lower edge of a row, ux.md 1.5
constexpr const char* kSweepKey = "arrange.sweep";

bool isLeft(const juce::MouseEvent& e) { return e.mods.isLeftButtonDown() && !e.mods.isPopupMenu(); }

template <class List, class T>
bool isAmong(const List& list, const T& value) { return std::find(list.begin(), list.end(), value) != list.end(); }

// The first track behind `index` that is not inside of it.
int behind(const Project& p, int index) {
    const int count = static_cast<int>(p.tracks.size());
    const auto isInside = [&](const Track& t, TrackId group) {
        const Track* up = &t;
        for (int guard = 0; up != nullptr && up->parent && guard < 64; ++guard) {
            if (up->parent == group) return true;
            up = p.findTrack(up->parent);
        }
        return false;
    };
    const TrackId group = p.tracks[static_cast<std::size_t>(index)]->id;
    int next = index + 1;
    while (next < count && isInside(*p.tracks[static_cast<std::size_t>(next)], group)) ++next;
    return next;
}

std::vector<TrackId> orderOf(const Project& p) {
    std::vector<TrackId> ids;
    ids.reserve(p.tracks.size());
    for (const auto& t : p.tracks) ids.push_back(t->id);
    return ids;
}

Json idsOf(const std::vector<TrackId>& tracks) {
    Json list = Json::array();
    for (const TrackId id : tracks) list.push_back(id.str());
    return list;
}

}  // namespace

// --------------------------------------------------------------------------------------- one header
RowHeader::RowHeader(UiContext& context, HeaderList& list, Stage& stage, const Row& row) : View(context), list_(list), stage_(stage), row_(row) {
    setMouseClickGrabsKeyboardFocus(false);
}

void RowHeader::follow(const Row& row) { row_ = row; }

void RowHeader::mouseMove(const juce::MouseEvent& e) { setMouseCursor(Cursor(list_.isEdge(mouseY(e.getEventRelativeTo(&list_))) ? Cursor::UpDownResizeCursor : Cursor::NormalCursor)); }
void RowHeader::mouseDown(const juce::MouseEvent& e) { list_.press(*this, e.getEventRelativeTo(&list_)); }
void RowHeader::mouseDrag(const juce::MouseEvent& e) { list_.drag(e.getEventRelativeTo(&list_)); }
void RowHeader::mouseUp(const juce::MouseEvent& e) { list_.release(e.getEventRelativeTo(&list_)); }
void RowHeader::modifierKeysChanged(const juce::ModifierKeys& mods) { list_.changeModifiers(mods); }

void RowHeader::drawRails(Canvas& c) {
    const Project& p = stage_.index.song();
    const Track* t = stage_.index.track(row_.track);
    for (int depth = row_.depth - 1; depth >= 0 && t != nullptr; --depth) {
        t = p.findTrack(t->parent);
        if (t != nullptr) c.rect({6.0f + 10.0f * static_cast<float>(depth) + 1.5f, 0.0f, 2.0f, area().h}, theme().track(t->color).base.withAlpha(0.55f));
    }
}

// --------------------------------------------------------------------------------------- the column
HeaderList::HeaderList(UiContext& context, Stage& stage) : View(context), stage_(stage) {
    id = "arrange.headers";
    setMouseClickGrabsKeyboardFocus(false);
}
HeaderList::~HeaderList() = default;

void HeaderList::songLoaded() {
    stop();
    swept_.clear();
    renaming_ = {};
    if (stage_.rows.isCarrying()) stage_.rows.putDown();
    for (auto& [k, header] : headers_) header->setVisible(false);       // made anew in the next tick
    requestFrame();
}

std::vector<TrackId> HeaderList::meant(TrackId track) const {
    const EditorState& e = ui.session.editor();
    return e.isSelected(track) ? e.selectedTracks() : std::vector<TrackId>{track};
}

const Row* HeaderList::edgeAt(float y) const {
    const float at = y + stage_.scrollY();
    const Row* row = stage_.rows.at(std::max(0.0f, at - kEdgeOutside));
    return row != nullptr && at >= row->bottom() - kEdgeInside && row->kind != Row::Kind::proposed ? row : nullptr;
}

bool HeaderList::isEdge(float y) const { return edgeAt(y) != nullptr; }

void HeaderList::rename(TrackId track) {
    stage_.refresh();
    if (stage_.index.track(track) == nullptr) return;
    // It may be inside of a folded group.
    std::vector<TrackId> folded;
    for (const Track* t = stage_.index.track(track); t != nullptr && t->parent; t = stage_.index.track(t->parent))
        if (const Track* group = stage_.index.track(t->parent); group != nullptr && group->folded) folded.push_back(group->id);
    for (const TrackId id : folded) ui.run("track_view", {{"track", id.str()}, {"folded", false}});
    stage_.refresh();
    if (const Row* row = stage_.rows.find(track)) stage_.scroll.reveal(row->top, row->top + row->full, 8.0, true);
    renaming_ = track;
    requestFrame();
}

void HeaderList::placeHeaders() {
    const float h = area().h, density = std::max(0.5f, stage_.density);
    ++round_;
    for (const Row& row : stage_.rows.all()) {
        const float y = stage_.yOf(row);
        const std::uint64_t k = key(row);
        auto it = headers_.find(k);
        const bool isTyping = it != headers_.end() && it->second->isTyping();
        if ((y + row.height <= 0.0f || y >= h) && !isTyping) continue;
        // Another object with the same id: a new song, or a track that only a proposal had until now.
        if (it != headers_.end() && it->second->row().kind != row.kind && !it->second->isPressed()) {
            headers_.erase(it);
            it = headers_.end();
        }
        if (it == headers_.end()) {
            std::unique_ptr<RowHeader> made;
            if (row.kind == Row::Kind::lane) made = std::make_unique<LaneHeader>(ui, *this, stage_, row);
            else if (row.kind == Row::Kind::proposed) made = std::make_unique<ProposedHeader>(ui, *this, stage_, row);
            else made = std::make_unique<TrackHeader>(ui, *this, stage_, row);
            addAndMakeVisible(*made);
            it = headers_.emplace(k, std::move(made)).first;
        }
        RowHeader& header = *it->second;
        header.seen_ = round_;
        header.follow(row);
        header.setVisible(true);
        // Bounds are whole units; the rest is up to the picture, on whole pixels.
        const float top = std::floor(y), exact = std::round(y * density) / density;
        header.setBounds(0, static_cast<int>(top), getWidth(), std::max(1, static_cast<int>(std::ceil(row.height - 0.01f))));
        header.slideY = exact - top;
        if (row.carried && getChildComponent(getNumChildComponents() - 1) != &header) header.toFront(false);
    }
    // Headers that are out of sight go. Not while the mouse or the keyboard is in them.
    for (auto it = headers_.begin(); it != headers_.end();) {
        RowHeader& header = *it->second;
        const bool isHeld = ui.pressed != nullptr && (ui.pressed == &header || header.isParentOf(ui.pressed));
        if (header.seen_ == round_) ++it;
        else if (isHeld && stage_.rows.find(header.trackId()) != nullptr) {
            header.setTopLeftPosition(0, getHeight() + 100);
            ++it;
        } else it = headers_.erase(it);
    }
}

void HeaderList::tick(double dt) {
    // The header that held the mouse is gone with its track.
    if (mode_ != Mode::none && source_ == nullptr) cancelDrag();
    if (!swept_.empty() && ui.pressed == nullptr) {
        endSweep();
        ui.doc().endGesture();
    }
    scrollAtEdges(dt);
    placeHeaders();
    below_.set(isHovered() && ui.overlay != nullptr && ui.overlay->dragging() == nullptr ? 1.0f : 0.0f);
    if (ui.reducedMotion) below_.snap(below_.target());
    else if (below_.step(dt)) requestFrame();
    if (renaming_)
        if (const auto it = headers_.find(renaming_.value); it != headers_.end()) {
            renaming_ = {};
            it->second->rename();
        }
}

void HeaderList::scrollAtEdges(double dt) {
    if (mode_ != Mode::reorder) return;
    const float speed = edge_.speed(y_, area().h);
    if (speed == 0.0f) return;
    const double before = stage_.scroll.target();
    stage_.scroll.moveBy(static_cast<double>(speed) * dt, false);
    if (stage_.scroll.target() != before) reorderTo(y_, drag_.mods());
}

// ------------------------------------------------------------------------------------------- mouse
void HeaderList::press(RowHeader& header, const juce::MouseEvent& e) {
    requestFrame();
    const juce::Component::SafePointer<juce::Component> alive(this), source(&header);
    Control::finishTyping(ui);
    if (alive == nullptr || source == nullptr) return;
    if (onPress) onPress();
    if (mode_ != Mode::none) {                          // the other button during a drag: take it back
        cancelDrag();
        return;
    }
    stage_.refresh();
    if (header.row().kind == Row::Kind::proposed) return;
    track_ = header.trackId();
    lane_ = header.laneId();
    x_ = mouseX(e);
    y_ = mouseY(e);
    source_ = &header;
    if (!isLeft(e)) {
        if (e.mods.isMiddleButtonDown()) return;
        if (!ui.editor().isSelected(track_)) selectTrack(ui, track_);
        mode_ = Mode::menu;                             // it opens when the button goes up
        return;
    }
    const Row* edge = edgeAt(y_);
    onEdge_ = edge != nullptr;
    if (edge != nullptr) {
        track_ = edge->track;
        lane_ = edge->lane;
        if (e.getNumberOfClicks() == 2 || e.mods.isAltDown()) {
            resetHeight(*edge, e.mods.isCommandDown());
            return;
        }
    } else {
        const float x = x_ - static_cast<float>(header.getX()), y = y_ - static_cast<float>(header.getY());
        if (header.pressedAt(x, y, e)) return;
        if (e.getNumberOfClicks() == 2 && !e.mods.isAnyModifierKeyDown()) {
            header.doubleClickedAt(x, y);
            return;
        }
        wasSelected_ = ui.editor().isSelected(track_);
        if (!wasSelected_ || e.mods.isCommandDown() || e.mods.isShiftDown()) selectTrack(ui, track_, e.mods);
    }
    mode_ = Mode::pressed;
    drag_.begin(e);
}

void HeaderList::drag(const juce::MouseEvent& e) {
    if (mode_ == Mode::none || mode_ == Mode::menu) return;
    if (e.mods.isLeftButtonDown() && e.mods.isRightButtonDown()) {
        cancelDrag();
        return;
    }
    if (!drag_.update(e)) return;
    x_ = mouseX(e);
    y_ = mouseY(e);
    stage_.refresh();
    if (mode_ == Mode::pressed) {
        const Row* row = lane_ ? stage_.rows.find(lane_) : stage_.rows.find(track_);
        if (row != nullptr && onEdge_) beginResize(*row);
        else if (row != nullptr) beginReorder();
        if (mode_ == Mode::pressed) {                   // it cannot be dragged
            stop();
            return;
        }
    }
    if (mode_ == Mode::resize) resizeTo(drag_.dy(), drag_.mods());
    else if (mode_ == Mode::reorder) reorderTo(y_, drag_.mods());
    requestFrame();
}

void HeaderList::changeModifiers(const juce::ModifierKeys& mods) {
    if (mode_ == Mode::resize) resizeTo(drag_.dy(), mods);
    else if (mode_ == Mode::reorder) reorderTo(y_, mods);
}

void HeaderList::release(const juce::MouseEvent& e) {
    const Mode mode = mode_;
    if (mode == Mode::none) return;
    if (mode == Mode::menu) {
        const TrackId track = track_;
        const LaneId lane = lane_;
        stop();
        if (onMenu) onMenu(track, lane, mouseX(e), mouseY(e));
        return;
    }
    const bool dragged = drag_.finish(e);
    if (mode == Mode::reorder) {
        reorderTo(mouseY(e), drag_.mods());
        finishReorder();
    } else if (mode == Mode::pressed && !dragged && !onEdge_ && wasSelected_ && !e.mods.isCommandDown() && !e.mods.isShiftDown()) {
        selectTrack(ui, track_);                        // of several only this one stays
    }
    stop();
}

void HeaderList::stop() {
    mode_ = Mode::none;
    source_ = nullptr;
    drag_.cancel();
    stage_.rows.direct = false;
    stage_.dragging = false;
    stage_.insertion.reset();
    place_.reset();
    moving_.clear();
    along_.clear();
    heights_.clear();
    requestFrame();
}

bool HeaderList::cancelDrag() {
    if (mode_ == Mode::none) return false;
    if (mode_ == Mode::resize) {
        if (lane_) stage_.rows.setLaneHeight(lane_, startHeight_);
        else
            (void) ui.doc().edit(EditInfo(ui.tr("Track height", "轨道高度"), Actor::user(), {}, false), [&](Project& p) -> Result<void> {
                for (const auto& [id, height] : heights_)
                    if (const Track* t = p.findTrack(id); t != nullptr && t->height != height) p.editTrack(id)->height = height;
                return {};
            });
        stage_.refresh();
    }
    if (stage_.rows.isCarrying()) stage_.rows.putDown();
    stop();
    return true;
}

void HeaderList::mouseDown(const juce::MouseEvent& e) {
    requestFrame();
    const juce::Component::SafePointer<juce::Component> alive(this);
    Control::finishTyping(ui);
    if (alive == nullptr) return;
    if (onPress) onPress();
    if (mode_ != Mode::none) {
        cancelDrag();
        return;
    }
    if (isLeft(e) && e.getNumberOfClicks() == 2 && onAddTrack) onAddTrack();
    track_ = {};
    lane_ = {};
    if (!isLeft(e) && !e.mods.isMiddleButtonDown()) {
        mode_ = Mode::menu;
        source_ = this;
    }
}

void HeaderList::mouseUp(const juce::MouseEvent& e) {
    if (mode_ == Mode::menu) release(e);
}

// ------------------------------------------------------------------------------------------ heights
void HeaderList::beginResize(const Row& row) {
    mode_ = Mode::resize;
    stage_.dragging = true;
    stage_.rows.direct = true;
    startHeight_ = row.full;
    heights_.clear();
    const Project& p = stage_.index.song();
    for (const auto& t : p.tracks) heights_.emplace_back(t->id, t->height);
    heights_.emplace_back(p.master->id, p.master->height);
}

void HeaderList::resizeTo(float dy, juce::ModifierKeys mods) {
    float height = std::clamp(startHeight_ + dy, Rows::kLeast, Rows::kMost);
    const float usual = lane_ ? Rows::kLane : Rows::kTrack;
    if (std::abs(height - usual) < 3.0f && !mods.isShiftDown()) height = usual;         // the usual height holds it for a moment
    height = std::round(height);
    if (lane_) {
        stage_.rows.setLaneHeight(lane_, height);
        return;
    }
    const auto tracks = meant(track_);
    const Project& now = stage_.index.song();
    std::vector<std::pair<TrackId, int>> wanted;
    for (const auto& [id, old] : heights_) {
        // With Ctrl or Cmd all of them; those go back when the key is let go.
        const int h = mods.isCommandDown() || isAmong(tracks, id) ? (height == usual ? 0 : static_cast<int>(height)) : old;
        if (const Track* t = now.findTrack(id); t != nullptr && t->height != h) wanted.emplace_back(id, h);
    }
    if (wanted.empty()) return;
    (void) ui.doc().edit(EditInfo(ui.tr("Track height", "轨道高度"), Actor::user(), {}, false), [&](Project& p) -> Result<void> {
        for (const auto& [id, h] : wanted) p.editTrack(id)->height = h;
        return {};
    });
    stage_.refresh();
}

void HeaderList::resetHeight(const Row& row, bool all) {
    if (row.lane) {
        stage_.rows.setLaneHeight(row.lane, Rows::kLane);
        requestFrame();
        return;
    }
    const auto tracks = all ? orderOf(stage_.index.song()) : meant(row.track);
    ui.run("track_view", {{"track", idsOf(tracks)}, {"height", static_cast<int>(Rows::kTrack)}});
}

// -------------------------------------------------------------------------------------------- order
float HeaderList::bottomOf(int from, int to) const {
    float bottom = 0.0f;
    for (const Row& r : stage_.rows.all())
        if (r.index >= from && r.index < to) bottom = r.bottom();
    return bottom;
}

std::optional<HeaderList::Place> HeaderList::placeAt(float y, bool returns) const {
    const Project& p = stage_.index.song();
    const int count = static_cast<int>(p.tracks.size());
    int firstReturn = 0;
    while (firstReturn < count && p.tracks[static_cast<std::size_t>(firstReturn)]->type != TrackType::fxReturn) ++firstReturn;
    const int from = returns ? firstReturn : 0, to = returns ? count : firstReturn;     // the tracks among which it goes

    const float at = std::max(0.0f, y + stage_.scrollY());
    const Row* row = stage_.rows.at(at);
    if (row == nullptr || row->index < 0 || row->index >= to) {
        const int end = to;
        float bottom = bottomOf(from, end);
        if (from == end && from > 0) bottom = bottomOf(0, from);
        if (row != nullptr && row->kind == Row::Kind::proposed) return std::nullopt;
        return Place{end, {}, bottom, 0, false};
    }
    if (row->index < from) return Place{from, {}, bottomOf(0, from), 0, false};
    const Track& t = *p.tracks[static_cast<std::size_t>(row->index)];
    const bool isGroup = t.type == TrackType::group;
    const float way = row->isTrack() ? (at - row->top) / std::max(1.0f, row->height) : 1.0f;    // lanes are the lower part of their track
    const int next = behind(p, row->index);
    if (isGroup && way > 0.25f && way < 0.75f) return Place{next, t.id, bottomOf(row->index, next), row->depth + 1, true};
    if (way < (isGroup ? 0.25f : 0.5f)) return Place{row->index, t.parent, row->top, row->depth, false};
    if (isGroup && !t.folded && next > row->index + 1) return Place{row->index + 1, t.id, bottomOf(row->index, row->index + 1), row->depth + 1, false};
    return Place{next, t.parent, bottomOf(row->index, next), row->depth, false};
}

// New tracks go in front of another one, and into its group. Sounds always get tracks outside of groups, the tracks of a
// MIDI file come last, and an effect makes a return track.
std::optional<HeaderList::Place> HeaderList::dropPlaceAt(const DragItem& item, float y) const {
    const DragContent content = contentOf(item);
    auto place = placeAt(content == DragContent::midi ? 1.0e6f : y, content == DragContent::audioEffect);
    if (!place) return place;
    const Project& p = stage_.index.song();
    const auto parentAt = [&](int index) { return index < static_cast<int>(p.tracks.size()) ? p.tracks[static_cast<std::size_t>(index)]->parent : TrackId(); };
    TrackId parent = parentAt(place->index);
    if (content == DragContent::audio)
        while (parent) {
            place->index = behind(p, p.trackIndex(parent));
            parent = parentAt(place->index);
        }
    int depth = 0;
    for (const Track* up = p.findTrack(parent); up != nullptr && depth < 64; up = p.findTrack(up->parent)) ++depth;
    return Place{place->index, parent, bottomOf(0, place->index), depth, false};
}

void HeaderList::beginReorder() {
    const Track* held = stage_.index.track(track_);
    if (lane_ || held == nullptr || held->type == TrackType::master) return;
    const bool returns = held->type == TrackType::fxReturn;
    const auto selected = meant(track_);
    moving_.clear();
    along_.clear();
    for (const auto& t : stage_.index.song().tracks) {           // groups come before their members
        if (t->parent && along_.count(t->parent) > 0) along_.insert(t->id);
        else if (isAmong(selected, t->id) && (t->type == TrackType::fxReturn) == returns) {
            moving_.push_back(t->id);
            along_.insert(t->id);
        }
    }
    mode_ = Mode::reorder;
    stage_.dragging = true;
    grabbedY_ = drag_.startY() + stage_.scrollY();
    edge_.begin(drag_.startY());
}

void HeaderList::reorderTo(float y, juce::ModifierKeys mods) {
    const Project& p = stage_.index.song();
    moving_.erase(std::remove_if(moving_.begin(), moving_.end(), [&](TrackId id) { return stage_.index.track(id) == nullptr; }), moving_.end());
    if (moving_.empty()) {                              // somebody has deleted them
        cancelDrag();
        return;
    }
    copies_ = mods.isAltDown();
    place_ = placeAt(y, stage_.index.track(moving_.front())->type == TrackType::fxReturn);
    // Nothing goes into itself. The place right behind or in front is where it is already.
    if (place_ && !copies_ && place_->parent && along_.count(place_->parent) > 0) place_.reset();

    stage_.insertion.reset();
    float line = place_ ? place_->y : 0.0f;
    if (copies_) {
        // The originals stay where they are.
        if (stage_.rows.isCarrying()) stage_.rows.putDown();
    } else {
        auto order = orderOf(p);
        if (place_) {
            Project preview = p;
            if (edit::moveTracks(preview, moving_, place_->index, place_->parent)) order = orderOf(preview);
            else place_.reset();
        }
        line = stage_.rows.carry(along_, y + stage_.scrollY() - grabbedY_, order);
    }
    if (place_ && !place_->into) stage_.insertion = Stage::Insertion{line, place_->depth, theme().accent};
    if (source_ != nullptr) source_->setMouseCursor(Cursor(!place_ ? Cursor::NormalCursor : copies_ ? Cursor::CopyingCursor : Cursor::DraggingHandCursor));
    requestFrame();
}

void HeaderList::finishReorder() {
    if (stage_.rows.isCarrying()) stage_.rows.putDown();
    if (source_ != nullptr) source_->setMouseCursor(Cursor(Cursor::NormalCursor));
    if (!place_) return;
    const Place place = *place_;
    const Project& p = stage_.index.song();
    if (copies_) {
        const int count = static_cast<int>(p.tracks.size());
        const TrackId before = place.index < count ? p.tracks[static_cast<std::size_t>(place.index)]->id : TrackId();
        std::vector<TrackId> made;
        const bool ok = ui.doc().edit({moving_.size() == 1 ? ui.tr("Duplicate track", "复制轨道") : ui.tr("Duplicate tracks", "复制多条轨道")}, [&](Project& q) -> Result<void> {
            auto copies = edit::duplicateTracks(q, moving_);
            if (!copies) return copies.error();
            made = *copies;
            return edit::moveTracks(q, made, before ? q.trackIndex(before) : static_cast<int>(q.tracks.size()), place.parent);
        }).ok();
        if (ok && !made.empty()) {
            ui.editor().track = made.front();
            ui.editor().tracks = made;
            ui.editor().notify();
        }
        return;
    }
    // Back at its old place it is no step for undo.
    Project moved = p;
    if (!edit::moveTracks(moved, moving_, place.index, place.parent)) return;
    bool same = moved.tracks.size() == p.tracks.size();
    for (std::size_t i = 0; same && i < p.tracks.size(); ++i) same = moved.tracks[i]->id == p.tracks[i]->id && moved.tracks[i]->parent == p.tracks[i]->parent;
    if (same) return;
    const auto ids = moving_;
    (void) ui.doc().edit({ids.size() == 1 ? ui.tr("Move track", "移动轨道") : ui.tr("Move tracks", "移动多条轨道")}, [&](Project& q) { return edit::moveTracks(q, ids, place.index, place.parent); });
    stage_.refresh();
}

// ---------------------------------------------------------------------------------- lights and letters
void HeaderList::setFlag(TrackId track, Flag flag, bool on, juce::ModifierKeys mods) {
    const Json one = Json::array({track.str()});
    if (mods.isCommandDown()) {
        // Only this one: heard for the light and S, recorded for R.
        const Track* t = ui.project().findTrack(track);
        if (t == nullptr) return;
        const auto& tracks = ui.project().tracks;
        const auto has = [&](const Track& k) { return flag == Flag::armed ? k.armed : k.solo; };
        const bool isOnlyOne = has(*t) && std::none_of(tracks.begin(), tracks.end(), [&](const auto& k) { return k->id != track && has(*k); });
        ui.run(flag == Flag::armed ? "track_arm" : "track_solo", {{"track", one}, {"on", !isOnlyOne}, {"exclusive", true}});
        return;
    }
    swept_ = meant(track);
    if (flag == Flag::armed) {
        std::vector<TrackId> able;
        for (const TrackId id : swept_)
            if (const Track* t = ui.project().findTrack(id); t != nullptr && (t->type == TrackType::instrument || t->type == TrackType::audio)) able.push_back(id);
        if (!able.empty()) ui.run("track_arm", {{"track", idsOf(able)}, {"on", on}});
        return;
    }
    const char* label = flag == Flag::solo ? ui.tr("Solo", "独奏") : ui.tr("Mute", "静音");
    ui.edit(label, kSweepKey, [&](Project& p) {
        for (const TrackId id : swept_)
            if (const Track* t = p.findTrack(id); t != nullptr && t->type != TrackType::master) {
                if (flag == Flag::solo && t->solo != on) p.editTrack(id)->solo = on;
                if (flag == Flag::heard && t->mute == on) p.editTrack(id)->mute = !on;
            }
    });
}

void HeaderList::sweepFlag(TrackId from, Flag flag, float y) {
    const Track* first = ui.project().findTrack(from);
    const Row* row = stage_.rowAt(y);
    if (first == nullptr || row == nullptr || !row->isTrack() || row->index < 0 || swept_.empty() || isAmong(swept_, row->track)) return;
    const bool on = flag == Flag::heard ? !first->mute : flag == Flag::solo ? first->solo : first->armed;
    const Track* t = ui.project().findTrack(row->track);
    auto done = swept_;
    done.push_back(row->track);
    const bool is = flag == Flag::heard ? !t->mute : flag == Flag::solo ? t->solo : t->armed;
    if (is != on) {
        if (flag == Flag::armed) {
            if (t->type == TrackType::instrument || t->type == TrackType::audio) ui.run("track_arm", {{"track", t->id.str()}, {"on", on}});
        } else {
            const TrackId id = t->id;
            ui.edit(flag == Flag::solo ? ui.tr("Solo", "独奏") : ui.tr("Mute", "静音"), kSweepKey, [&](Project& p) {
                if (flag == Flag::solo) p.editTrack(id)->solo = on;
                else p.editTrack(id)->mute = !on;
            });
        }
    }
    swept_ = std::move(done);
}

void HeaderList::showLanes(TrackId track, bool on) {
    const Track* t = ui.project().findTrack(track);
    if (t == nullptr) return;
    if (t->automation.empty()) {
        if (on) ui.run("automation_lane_add", {{"track", track.str()}, {"param", "volume"}});
        return;
    }
    (void) ui.doc().edit(EditInfo(ui.tr("Show automation", "显示自动化"), Actor::user(), {}, false), [&](Project& p) -> Result<void> {
        for (auto& lane : p.editTrack(track)->automation)
            if (lane->visible != on) lane.edit().visible = on;
        return {};
    });
}

// ------------------------------------------------------------------------------------------- picture
void HeaderList::draw(Canvas& c) {
    const Theme& t = theme();
    // The group that takes what is dragged, or the header on which it would land.
    const auto light = [&](TrackId id) {
        if (const Row* row = stage_.rows.find(id)) c.outline(areaOf(*row).inset(4.0f, 0.0f), t.accent.withAlpha(0.9f), 7.0f, 2.0f);
    };
    // Below the last one: here is room for more.
    if (const float on = std::clamp(below_.value(), 0.0f, 1.0f); on > 0.01f) {
        const RectF r{6.0f, stage_.rows.height() - stage_.scrollY() + 6.0f, area().w - 12.0f, 34.0f};
        c.outline(r, t.textFaint.withAlpha(0.45f * on), 5.0f, 1.0f);
        c.icon("plus", r.x + 14.0f, r.cy() - 6.0f, 12.0f, t.textDim.fade(on));
        c.textIn(gfx::fonts::small, {r.x + 34.0f, r.y, r.w - 40.0f, r.h}, ui.tr("Double-click for a new track", "双击添加一条轨道"), t.textDim.fade(on));
    }
    if (mode_ == Mode::reorder && place_ && place_->into) light(place_->parent);
    if (dropOn_) light(dropOn_);
}

std::string HeaderList::hintText() { return ui.tr("Tracks · Double-click adds one · Drop an instrument or a sound here · Right-click for more", "轨道 · 双击空白添加轨道 · 可以拖入乐器或声音 · 右键更多"); }

// --------------------------------------------------------------------------------------------- drops
bool HeaderList::canDrop(const DragItem& item, float x, float y) {
    juce::ignoreUnused(x);
    stage_.refresh();
    dropOn_ = {};
    dropPlace_.reset();
    stage_.insertion.reset();
    requestFrame();
    const Row* row = stage_.rowAt(y);
    if (row != nullptr && row->kind != Row::Kind::proposed) {
        // The middle of a header takes it, its upper and lower part mean the gap to the next one.
        const float way = row->isTrack() ? (y + stage_.scrollY() - row->top) / std::max(1.0f, row->height) : 0.5f;
        const bool fits = canDropOnTrack(ui, item, row->track), asNew = canDropAsNewTrack(ui, item);
        if (fits && ((way > 0.25f && way < 0.75f) || !asNew || row->index < 0)) {
            dropOn_ = row->track;
            return true;
        }
    }
    if (!canDropAsNewTrack(ui, item)) return false;
    dropPlace_ = dropPlaceAt(item, y);
    if (dropPlace_) stage_.insertion = Stage::Insertion{dropPlace_->y, dropPlace_->depth, theme().accent};
    return dropPlace_.has_value();
}

void HeaderList::dragLeft() {
    dropOn_ = {};
    dropPlace_.reset();
    stage_.insertion.reset();
    requestFrame();
}

void HeaderList::drop(const DragItem& item, float x, float y) {
    const bool fits = canDrop(item, x, y);
    const TrackId on = dropOn_;
    const auto place = dropPlace_;
    dragLeft();
    if (!fits) return;
    if (on) {
        if (dropOnTrack(ui, item, on)) selectTrack(ui, on);
        return;
    }
    const auto& tracks = ui.project().tracks;
    const int index = place->index;
    const Tick at = static_cast<Tick>(std::llround(ui.engine().transport().tick));
    dropAsNewTrack(ui, item, index < static_cast<int>(tracks.size()) ? tracks[static_cast<std::size_t>(index)]->id : TrackId(), at);
}

}  // namespace bitlody::ui::arrange
