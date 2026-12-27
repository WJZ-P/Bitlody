#include "ui/arrange/Timeline.h"

#include "api/ParamAccess.h"
#include "engine/Engine.h"
#include "ui/Particles.h"
#include "ui/SongWatch.h"
#include "ui/arrange/SongDrag.h"
#include "ui/controls/Control.h"
#include "ui/controls/Paint.h"
#include "ui/song/DragItems.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace bitlody::ui::arrange {

using edit::Edge;
using Cursor = juce::MouseCursor;

namespace {

constexpr float kEdgeInside = 6.0f, kEdgeOutside = 3.0f;        // reach of the edges of a clip, ux.md 1.5
constexpr int kMostSparks = 8;                                  // places per frame

std::string altKey() { return shortcutText("alt"); }

int colorOf(const Clip& clip, const Track& track) noexcept { return clip.color >= 0 ? clip.color : track.color; }

bool isLeft(const juce::MouseEvent& e) { return e.mods.isLeftButtonDown() && !e.mods.isPopupMenu(); }

}  // namespace

Timeline::Timeline(UiContext& context, Stage& stage) : View(context), stage_(stage), painter_(context), curves_(context) {
    id = "arrange.timeline";
    setMouseClickGrabsKeyboardFocus(false);
}

Timeline::~Timeline() = default;

void Timeline::songLoaded() {
    if (gesture_) gesture_->abandon();
    end();
    pressed_ = {};
    beforeClick_.clear();
    turning_ = 0.0;
    over_.reset();
    hoverClip_ = {};
    dims_.clear();
}

// ------------------------------------------------------------------------------ what is below the pointer
Pointer Timeline::pointerFor(float x, float y, juce::ModifierKeys mods) const { return {x, y, stage_.axis.tickAt(x), mods}; }

Timeline::Hit Timeline::hitAt(float x, float y) const {
    Hit h;
    h.row = stage_.rowAt(y);
    if (h.row == nullptr || h.row->kind == Row::Kind::proposed) return h;
    h.track = stage_.index.track(h.row->track);
    if (h.track == nullptr) return h;
    const float top = stage_.yOf(*h.row);
    if (h.row->kind == Row::Kind::lane) {
        for (const auto& l : h.track->automation)
            if (l->id == h.row->lane) h.lane = &*l;
        if (h.lane == nullptr) return h;
        h.part = Hit::Part::lane;
        h.curve = LanePainter::hit(stage_.axis, *h.lane, stage_.lanes.of(stage_.index, *h.track, *h.lane), {top, h.row->height}, x, y, stage_.pointsOf == h.lane->id ? &stage_.points : nullptr);
        return h;
    }

    const auto& clips = h.track->clips;
    const TimeAxis& axis = stage_.axis;
    const double tick = axis.tickAt(x);
    const auto after = std::upper_bound(clips.begin(), clips.end(), tick, [](double t, const Cow<Clip>& c) { return t < static_cast<double>(c->start); });
    const Clip* const left = after != clips.begin() ? &**std::prev(after) : nullptr;
    const Clip* const right = after != clips.end() ? &**after : nullptr;
    const auto isLoop = [&](const ClipShape& s) { return s.loopHeight > 0.0f && y >= s.loopTop; };
    if (left == nullptr || tick >= static_cast<double>(left->end())) {
        // Beside a clip its edge can still be taken.
        if (left != nullptr && x - axis.xOf(left->end()) <= kEdgeOutside) {
            h.clip = left;
            h.part = isLoop(shapeOf(axis, *left, top, h.row->height)) ? Hit::Part::loop : Hit::Part::end;
        } else if (right != nullptr && axis.xOf(right->start) - x <= kEdgeOutside) {
            h.clip = right;
            h.part = Hit::Part::start;
        }
        return h;
    }

    h.clip = left;
    h.part = Hit::Part::body;
    const ClipShape s = shapeOf(axis, *left, top, h.row->height);
    const float x0 = axis.xOf(left->start), x1 = axis.xOf(left->end()), w = x1 - x0;
    if (s.hasHandles) {
        if (std::abs(x - s.fadeInX) <= 5.5f && std::abs(y - s.fadeY) <= 5.5f) h.part = Hit::Part::fadeIn;
        else if (std::abs(x - s.fadeOutX) <= 5.5f && std::abs(y - s.fadeY) <= 5.5f) h.part = Hit::Part::fadeOut;
        else if (std::abs(x - s.gainX) <= 8.5f && std::abs(y - s.gainY) <= 4.5f) h.part = Hit::Part::gain;
        if (h.part != Hit::Part::body) return h;
    }
    const float reach = w >= 24.0f ? kEdgeInside : std::max(2.0f, w / 4.0f);
    if (x1 - x <= reach) h.part = isLoop(s) ? Hit::Part::loop : Hit::Part::end;
    else if (x - x0 <= reach && w >= 16.0f) h.part = Hit::Part::start;
    else if (left->loop && left->loopLength > 0 && y > s.box.y + s.title) {
        const Tick line = left->start - floorMod(left->offset, left->loopLength) + left->loopLength;
        if (line < left->end() && std::abs(axis.xOf(line) - x) <= 3.0f) h.part = Hit::Part::loopLine;
    }
    return h;
}

Timeline::Spot Timeline::spotOf(const Hit& h) const {
    Spot s;
    s.part = h.part;
    s.curve = h.curve.part;
    s.point = h.curve.point;
    if (h.row != nullptr) s.track = h.row->track;
    if (h.clip != nullptr) s.clip = h.clip->id;
    if (h.lane != nullptr) s.lane = h.lane->id;
    // Two clicks on one clip belong together also when the second one is a little further to the side.
    if (s.part == Hit::Part::start || s.part == Hit::Part::end || s.part == Hit::Part::loop || s.part == Hit::Part::loopLine) s.part = Hit::Part::body;
    return s;
}

Timeline::Target Timeline::targetAt(float x, float y) {
    stage_.refresh();
    const Hit h = hitAt(x, y);
    Target t;
    if (h.row != nullptr) t.track = h.row->track;
    if (h.clip != nullptr) t.clip = h.clip->id;
    if (h.lane != nullptr) {
        t.lane = h.lane->id;
        if (h.curve.part != LaneHit::Part::nothing) t.point = h.curve.point;
    }
    t.at = stage_.snapped(stage_.axis.tickAt(x), {});
    return t;
}

RectF Timeline::areaOf(const Row& row, Tick from, Tick to) const {
    const float x0 = stage_.axis.xOf(from), x1 = stage_.axis.xOf(to);
    return {x0, stage_.yOf(row), x1 - x0, row.height};
}

// ------------------------------------------------------------------------------------------ gestures
std::unique_ptr<Gesture> Timeline::gestureFor(const Hit& hit, const Pointer& at, bool twice) {
    using Part = Hit::Part;
    const Tool tool = ui.editor().arrangeTool;
    const bool main = at.mods.isCommandDown(), shift = at.mods.isShiftDown(), alt = at.mods.isAltDown();

    if (hit.part == Part::lane) {
        const LaneId lane = hit.lane->id;
        if (tool == Tool::erase) return erasePointsGesture(stage_, at, lane);
        if (hit.curve.part == LaneHit::Part::point) return movePointsGesture(stage_, *this, at, lane, hit.curve.point);
        const bool bends = hit.curve.point >= 0 && hit.curve.point + 1 < static_cast<int>(hit.lane->points.size()) && !stage_.lanes.of(stage_.index, *hit.track, *hit.lane).isStepped();
        if (hit.curve.part == LaneHit::Part::bend || (hit.curve.part == LaneHit::Part::line && alt && bends)) return bendGesture(stage_, at, lane, hit.curve.point);
        if (tool == Tool::draw) return drawAutomationGesture(stage_, *this, at, lane);
        if (hit.curve.part == LaneHit::Part::line && !main) return addPointGesture(stage_, *this, at, lane, NewPoint::onCurve);
        if (hit.curve.part == LaneHit::Part::nothing && twice) return addPointGesture(stage_, *this, at, lane, NewPoint::atPointer);
        return selectPointsGesture(stage_, at, lane);
    }

    if (hit.clip != nullptr) {
        const ClipId clip = hit.clip->id;
        const bool isAudio = hit.clip->type == ClipType::audio;
        if (tool == Tool::erase) return sweepGesture(stage_, at, Sweep::erase);
        if (tool == Tool::mute) return sweepGesture(stage_, at, Sweep::mute);
        if (tool == Tool::split) return cutGesture(stage_, at);
        if (main && shift && !alt && isAudio) return gainClipsGesture(stage_, *this, at, clip);
        switch (hit.part) {
            case Part::fadeIn: return fadeClipsGesture(stage_, at, clip, Edge::start);
            case Part::fadeOut: return fadeClipsGesture(stage_, at, clip, Edge::end);
            case Part::gain: return gainClipsGesture(stage_, *this, at, clip);
            case Part::start: return resizeClipsGesture(stage_, at, clip, Edge::start, alt ? Pull::stretch : Pull::edge);
            case Part::end: return resizeClipsGesture(stage_, at, clip, Edge::end, alt ? Pull::stretch : Pull::edge);
            case Part::loop: return resizeClipsGesture(stage_, at, clip, Edge::end, alt ? Pull::stretch : Pull::loop);
            case Part::loopLine: return loopLengthGesture(stage_, at, clip);
            case Part::body:
            case Part::lane:
            case Part::nothing: break;
        }
        return main && alt ? slipClipsGesture(stage_, at, clip) : moveClipsGesture(stage_, at, clip);
    }

    // An empty place
    if (tool == Tool::erase) return sweepGesture(stage_, at, Sweep::erase);
    if (tool == Tool::mute) return sweepGesture(stage_, at, Sweep::mute);
    if (tool == Tool::draw && !main && !(alt && shift) && hit.track != nullptr) {
        if (hit.track->type == TrackType::instrument) return drawClipGesture(stage_, at, hit.track->id);
        if (hit.track->type == TrackType::audio && ui.overlay != nullptr) ui.overlay->toast(ui.tr("Audio tracks take sounds: drag one in, or press R to record", "音频轨放的是声音：把声音拖进来，或者按 R 待录"));
    }
    return selectAreaGesture(stage_, at);
}

void Timeline::begin(std::unique_ptr<Gesture> gesture, const juce::MouseEvent& e, const Pointer& at) {
    gesture_ = std::move(gesture);
    if (!gesture_) return;
    drag_.begin(e);
    last_ = at;
    edgeX_.begin(at.x);
    edgeY_.begin(at.y);
    stage_.dragging = true;
    gesture_->press(at);
    stage_.refresh();
    if (gesture_) setMouseCursor(Cursor(gesture_->cursor(at.mods)));
}

void Timeline::end() {
    gesture_.reset();
    drag_.cancel();
    stage_.dragging = false;
    requestFrame();
}

bool Timeline::cancelGesture() {
    if (!gesture_) return false;
    gesture_->cancel();
    end();
    stage_.refresh();
    return true;
}

void Timeline::feed(const Pointer& at) {
    last_ = at;
    gesture_->move(at);
    stage_.refresh();
    if (gesture_) setMouseCursor(Cursor(gesture_->cursor(at.mods)));
    requestFrame();
}

void Timeline::mouseDown(const juce::MouseEvent& e) {
    requestFrame();
    const juce::Component::SafePointer<juce::Component> alive(this);
    Control::finishTyping(ui);
    if (alive == nullptr) return;
    if (onPress) onPress();
    // The other button during a drag: take it back.
    if (gesture_) {
        cancelGesture();
        return;
    }
    stage_.refresh();
    const Pointer at = pointerFor(mouseX(e), mouseY(e), e.mods);
    if (e.mods.isMiddleButtonDown()) {
        begin(panGesture(stage_, at), e, at);
        return;
    }
    const Hit hit = hitAt(at.x, at.y);
    if (!isLeft(e)) {
        target_ = targetAt(at.x, at.y);
        if (target_.clip) takeHold(stage_, target_.clip, {});
        else if (hit.part == Hit::Part::lane && target_.point >= 0 && hit.curve.part == LaneHit::Part::point && (stage_.pointsOf != target_.lane || std::find(stage_.points.begin(), stage_.points.end(), target_.point) == stage_.points.end())) {
            stage_.pointsOf = target_.lane;
            stage_.points = {target_.point};
        } else if (target_.track && !ui.editor().isSelected(target_.track)) selectTrack(ui, target_.track);
        stage_.refresh();
        if (onMenu) onMenu(at.x, at.y);
        return;
    }
    // A double click counts from the second press on, but only for something that was there before the first one.
    const Spot spot = spotOf(hit), first = std::exchange(pressed_, spot);
    const bool twice = e.getNumberOfClicks() == 2 && spot == first;
    if (twice && doubleClick(hit, at)) {
        pressed_ = {};
        return;
    }
    beforeClick_.clear();
    if (hit.clip != nullptr && hit.clip->type == ClipType::midi && !at.mods.isAnyModifierKeyDown() && stage_.index.isSelected(spot.clip) && stage_.firstOfSeveralMidi()) {
        beforeClick_ = ui.editor().clips;
        beforeVersion_ = stage_.index.version();
    }
    begin(gestureFor(hit, at, twice), e, at);
}

void Timeline::mouseDrag(const juce::MouseEvent& e) {
    if (!gesture_) return;
    if (e.mods.isLeftButtonDown() && e.mods.isRightButtonDown()) {
        cancelGesture();
        return;
    }
    if (drag_.update(e)) feed(pointerFor(mouseX(e), mouseY(e), e.mods));
}

void Timeline::mouseUp(const juce::MouseEvent& e) {
    if (!gesture_) return;
    const bool wasDrag = drag_.dragging(), dragged = drag_.finish(e);
    const Pointer at = pointerFor(mouseX(e), mouseY(e), drag_.mods());
    if (dragged) {
        // The keys of this moment count, or those that were let go together with the button.
        if (!wasDrag || at.x != last_.x || at.y != last_.y || at.mods.withoutMouseButtons() != last_.mods.withoutMouseButtons()) feed(at);
        if (gesture_) gesture_->finish(at);
    } else {
        gesture_->click(at);
    }
    end();
    stage_.refresh();
    look(at.x, at.y, e.mods);
}

void Timeline::modifierKeysChanged(const juce::ModifierKeys& mods) {
    if (gesture_ && drag_.dragging()) {
        Pointer at = last_;
        at.mods = mods;
        feed(at);
    } else if (over_ && !gesture_) {
        look(over_->x, over_->y, mods);
    }
}

bool Timeline::doubleClick(const Hit& hit, const Pointer& at) {
    using Part = Hit::Part;
    if (hit.part == Part::lane) {
        const LaneId lane = hit.lane->id;
        const auto change = [&](const char* english, const char* chinese, const std::function<Result<void>(Project&)>& fn) { return ui.doc().edit({ui.tr(english, chinese)}, fn).ok(); };
        if (hit.curve.part == LaneHit::Part::point) {
            stage_.dropPoints();
            return change("Delete automation points", "删除自动化点", [&](Project& p) { return edit::removePoints(p, lane, {hit.curve.point}); });
        }
        if (hit.curve.part == LaneHit::Part::bend)
            return change("Straighten automation", "拉直自动化", [&](Project& p) -> Result<void> {
                p.editLane(lane)->points[static_cast<std::size_t>(hit.curve.point)].curve = 0.0;
                return {};
            });
        return false;                               // on an empty place gestureFor() adds a point that stays in the hand
    }
    if (hit.clip != nullptr) {
        const Tool tool = ui.editor().arrangeTool;
        if (tool == Tool::erase || tool == Tool::mute || tool == Tool::split) return false;
        const ClipId clip = hit.clip->id;
        if (hit.part == Part::fadeIn) return ui.run("clip_set", {{"clip", clip.str()}, {"fade_in", "0"}});
        if (hit.part == Part::fadeOut) return ui.run("clip_set", {{"clip", clip.str()}, {"fade_out", "0"}});
        if (hit.part == Part::gain) return ui.run("clip_set", {{"clip", clip.str()}, {"gain", "0dB"}});
        // Keep the first click immediate, but open the original MIDI selection on a double click.
        const auto& selected = ui.editor().clips;
        if (!beforeClick_.empty() && stage_.index.version() == beforeVersion_ && selected.size() == 1 && selected.front() == clip)
            stage_.selectClips(std::move(beforeClick_), clip);
        if (onOpen) onOpen(clip);
        return true;
    }
    if (stage_.isBelowTracks(at.y) && (hit.track == nullptr || hit.track->type == TrackType::master)) {
        if (hit.track == nullptr && onAddTrack) onAddTrack();
        return hit.track == nullptr;
    }
    if (hit.track == nullptr || ui.editor().arrangeTool != Tool::select) return false;
    if (hit.track->type == TrackType::audio) {
        if (ui.overlay != nullptr) ui.overlay->toast(ui.tr("Audio tracks take sounds: drag one in, or press R to record", "音频轨放的是声音：把声音拖进来，或者按 R 待录"));
        return true;
    }
    if (hit.track->type != TrackType::instrument) return false;

    // An empty clip that fills the bar, or what other clips leave of it.
    const TempoMap& tempo = stage_.index.tempo();
    const Tick here = std::max<Tick>(0, static_cast<Tick>(at.tick));
    const int bar = tempo.barIndexAt(here);
    Tick start = tempo.barStart(bar), end = tempo.barStart(bar + 1);
    for (const auto& c : hit.track->clips) {
        if (c->end() <= here) start = std::max(start, c->end());
        if (c->start > here) end = std::min(end, c->start);
    }
    ClipId made;
    const TrackId track = hit.track->id;
    const auto done = ui.doc().edit({ui.tr("New clip", "新建片段")}, [&](Project& p) -> Result<void> {
        const auto id = edit::addMidiClip(p, track, start, end - start, p.findTrack(track)->name);
        if (!id) return id.error();
        made = *id;
        return {};
    });
    if (!done) return false;
    stage_.refresh();
    stage_.selectOnly(made);
    if (onOpen) onOpen(made);
    return true;
}

bool Timeline::turnValue(float x, float y, float notches, bool fine) {
    if (gesture_) return false;
    stage_.refresh();
    const Hit h = hitAt(x, y);
    if (h.part == Hit::Part::lane && h.curve.part == LaneHit::Part::point) {
        const LaneInfo& info = stage_.lanes.of(stage_.index, *h.track, *h.lane);
        const LaneId lane = h.lane->id;
        const int point = h.curve.point;
        const bool chosen = stage_.pointsOf == lane && std::find(stage_.points.begin(), stage_.points.end(), point) != stage_.points.end();
        const std::vector<int> points = chosen ? stage_.points : std::vector<int>{point};
        const std::string key = "arrange.points:" + lane.str();
        ui.edit(ui.tr("Change automation points", "修改自动化点"), key, [&](Project& p) { (void) edit::movePoints(p, lane, points, 0, static_cast<double>(notches) * (fine ? 0.002 : 0.01), info.scale()); });
        showsTurning(key);
        return true;
    }
    if (h.clip == nullptr || h.clip->type != ClipType::audio) return false;
    const auto ids = stage_.index.isSelected(h.clip->id) ? stage_.selectedClips() : std::vector<ClipId>{h.clip->id};
    const double by = static_cast<double>(notches) * (fine ? 0.1 : 0.5);
    ui.edit(ui.tr("Gain of clips", "片段增益"), "arrange.gain", [&](Project& p) {
        for (const ClipId id : ids) {
            const Clip* c = p.findClip(id);
            if (c == nullptr || c->type != ClipType::audio) continue;
            edit::ClipChanges changes;
            changes.gainDb = std::clamp(c->audio.gainDb + by, kSilenceDb, 24.0);
            (void) edit::setClips(p, {id}, changes);
        }
    });
    if (const Clip* c = ui.project().findClip(h.clip->id); c != nullptr && ui.overlay != nullptr) ui.overlay->showValue(*this, {x - 5.0f, y - 5.0f, 10.0f, 10.0f}, (c->audio.gainDb > 0.0 ? "+" : "") + juce::String(c->audio.gainDb, 1).toStdString() + " dB");
    showsTurning("arrange.gain");
    return true;
}

void Timeline::showsTurning(const std::string& key) {
    stage_.keepStepOpen(key);
    turning_ = 0.6;
    requestFrame();
}

// -------------------------------------------------------------------------------------------- hover
void Timeline::mouseMove(const juce::MouseEvent& e) { look(mouseX(e), mouseY(e), e.mods); }

void Timeline::mouseExit(const juce::MouseEvent&) {
    over_.reset();
    hoverPart_ = Hit::Part::nothing;
    hoverClip_ = {};
    hoverLane_ = {};
    hoverCurve_ = {};
    stage_.pointerAt.reset();
    requestFrame();
}

void Timeline::look(float x, float y, juce::ModifierKeys mods) {
    if (!area().contains(x, y)) return;
    stage_.refresh();
    const Hit h = hitAt(x, y);
    over_ = pointerFor(x, y, mods);
    const ClipId clip = h.clip != nullptr ? h.clip->id : ClipId();
    if (clip != hoverClip_) {
        seenFor_ = 0.0;
        handles_.restart();
    }
    hoverPart_ = h.part;
    hoverClip_ = clip;
    hoverLane_ = h.lane != nullptr ? h.lane->id : LaneId();
    hoverCurve_ = h.curve;
    stage_.pointerAt = static_cast<Tick>(std::max(0.0, over_->tick));
    updateCursor(h, mods);
    requestFrame();
}

void Timeline::updateCursor(const Hit& h, juce::ModifierKeys mods) {
    using Part = Hit::Part;
    const Tool tool = ui.editor().arrangeTool;
    auto type = Cursor::NormalCursor;
    if (h.part == Part::lane) {
        if (tool == Tool::draw || tool == Tool::erase) type = Cursor::CrosshairCursor;
        else if (h.curve.part == LaneHit::Part::point) type = Cursor::PointingHandCursor;
        else if (h.curve.part == LaneHit::Part::bend || (h.curve.part == LaneHit::Part::line && mods.isAltDown())) type = Cursor::UpDownResizeCursor;
        else if (h.curve.part == LaneHit::Part::line) type = Cursor::CrosshairCursor;
    } else if (tool == Tool::erase || tool == Tool::mute) {
        type = Cursor::CrosshairCursor;
    } else if (h.clip == nullptr) {
        if (tool == Tool::draw && h.track != nullptr && h.track->type == TrackType::instrument) type = Cursor::CrosshairCursor;
    } else if (tool == Tool::split) {
        type = Cursor::IBeamCursor;
    } else {
        switch (h.part) {
            case Part::start: type = mods.isAltDown() ? Cursor::LeftRightResizeCursor : Cursor::LeftEdgeResizeCursor; break;
            case Part::end: type = mods.isAltDown() ? Cursor::LeftRightResizeCursor : Cursor::RightEdgeResizeCursor; break;
            case Part::loop: type = Cursor::RightEdgeResizeCursor; break;
            case Part::loopLine: type = Cursor::LeftRightResizeCursor; break;
            case Part::fadeIn: type = Cursor::TopLeftCornerResizeCursor; break;
            case Part::fadeOut: type = Cursor::TopRightCornerResizeCursor; break;
            case Part::gain: type = Cursor::UpDownResizeCursor; break;
            case Part::body:
            case Part::lane:
            case Part::nothing:
                if (mods.isAltDown() && mods.isCommandDown()) type = Cursor::LeftRightResizeCursor;
                else if (mods.isAltDown() && !mods.isShiftDown()) type = Cursor::IBeamCursor;
                break;
        }
    }
    setMouseCursor(Cursor(type));
}

std::string Timeline::hintText() {
    if (gesture_) {
        if (auto text = gesture_->readout(); !text.empty()) return text;
    }
    if (!over_) return {};
    return describe(hitAt(over_->x, over_->y), over_->mods);
}

std::string Timeline::describe(const Hit& h, juce::ModifierKeys mods) const {
    using Part = Hit::Part;
    juce::ignoreUnused(mods);
    const auto tr = [this](const char* english, const char* chinese) { return std::string(ui.tr(english, chinese)); };
    const std::string at = stage_.position(over_ ? over_->tick : 0.0);
    if (h.part == Part::lane) {
        const LaneInfo& info = stage_.lanes.of(stage_.index, *h.track, *h.lane);
        if (h.curve.part == LaneHit::Part::point) {
            const AutomationPoint& p = h.lane->points[static_cast<std::size_t>(h.curve.point)];
            return info.name + " " + info.text(p.value, ui.chinese) + " @ " + stage_.position(static_cast<double>(p.pos)) + tr(" · Drag · Double-click removes · ", " · 拖动 · 双击删除 · ") + altKey() + tr("-drag the line to bend", " 拖线弯曲");
        }
        if (h.curve.part != LaneHit::Part::nothing) return info.name + tr(" · Click the line to add a point · ", " · 点曲线加点 · ") + altKey() + tr("-drag bends it · Pencil draws", " 拖动弯曲 · 画笔可以直接画");
        return info.name + tr(" · Double-click adds a point · Drag to select points", " · 双击加点 · 拖动框选");
    }
    if (h.clip != nullptr) {
        const Clip& c = *h.clip;
        const std::string name = c.name.empty() ? tr("Clip", "片段") : tr("Clip \"", "片段“") + c.name + tr("\"", "”");
        switch (h.part) {
            case Part::fadeIn:
            case Part::fadeOut: return tr("Fade · Drag to change its length · Double-click removes it", "淡化 · 拖动改变长度 · 双击去掉");
            case Part::gain: return tr("Clip gain · Drag up or down · Shift finer · Double-click for 0 dB", "片段增益 · 上下拖动 · Shift 更细 · 双击回到 0 dB");
            case Part::loop: return name + tr(" · Drag to repeat it · Upper part of the edge: length", " · 拖动来重复 · 边缘上半部改长度");
            case Part::loopLine: return name + tr(" · Drag to change the length of the loop", " · 拖动改变循环长度");
            case Part::start:
            case Part::end: return name + tr(" · Drag to change the length · Shift no snap · ", " · 拖动改变长度 · Shift 不吸附 · ") + altKey() + tr(" stretches the content", " 伸缩内容");
            case Part::body:
            case Part::lane:
            case Part::nothing: break;
        }
        return name + " " + stage_.length(c.start, c.end()) + tr(" · Drag to move · ", " · 拖动移动 · ") + altKey() + tr(" copies · Edges resize · Double-click opens", " 复制 · 边缘改长度 · 双击打开");
    }
    if (h.track == nullptr) return tr("Double-click to add a track · Drop instruments or sounds here", "双击添加轨道 · 也可以把乐器或声音拖到这里");
    if (h.track->type == TrackType::instrument) return at + tr(" · Double-click for a new clip · Drag to select", " · 双击新建片段 · 拖动框选");
    if (h.track->type == TrackType::audio) return at + tr(" · Drop sounds here · Drag to select", " · 把声音拖到这里 · 拖动框选");
    return at + tr(" · Drag to select", " · 拖动框选");
}

// --------------------------------------------------------------------------------------------- time
void Timeline::tick(double dt) {
    if (turning_ > 0.0) {
        turning_ -= dt;
        requestFrame();
        if (turning_ <= 0.0 && ui.overlay != nullptr) ui.overlay->hideValue();
    }
    take_.update(ui, stage_.index);
    if (take_.isRunning()) requestFrame();
    scrollAtEdges(dt);
    followPlayback(dt);
    if (gesture_) {
        gesture_->tick(dt);
        // The view has moved below the pointer: zoomed, scrolled, turned a page.
        if (drag_.dragging() && std::abs(stage_.axis.tickAt(last_.x) - last_.tick) * stage_.axis.perTick() > 0.01) feed(pointerFor(last_.x, last_.y, last_.mods));
    }
    updateProposal();
    stage_.effects.tick(dt);
    settleEffects();

    if (ui.reducedMotion) handles_.finish();
    if (hoverClip_ && handles_.step(dt)) requestFrame();
    if (hoverClip_ && isHovered() && stage_.effects.isMarked(hoverClip_)) {
        seenFor_ += dt;
        requestFrame();
        if (seenFor_ > 1.0) stage_.effects.seen(hoverClip_);
    }
    for (const auto& t : stage_.index.song().tracks) {
        const float wanted = stage_.index.isHeard(t->id) ? 1.0f : 0.45f;
        const auto [it, fresh] = dims_.try_emplace(t->id, wanted, 0.10f, 1.0f);
        Spring& s = it->second;
        s.set(wanted);
        if (ui.reducedMotion) s.snap(wanted);
        else if (s.step(dt)) requestFrame();
    }
    if (ghostsAppear_.step(dt)) requestFrame();
}

void Timeline::scrollAtEdges(double dt) {
    if (!gesture_ || !drag_.dragging() || gesture_->follows() == Gesture::Follow::nowhere) return;
    const double x = static_cast<double>(edgeX_.speed(last_.x, area().w)) * dt;
    const double y = gesture_->follows() == Gesture::Follow::everywhere ? static_cast<double>(edgeY_.speed(last_.y, area().h)) * dt : 0.0;
    if (x == 0.0 && y == 0.0) return;
    const double before = stage_.axis.targetStart(), beforeY = stage_.scroll.target();
    if (x != 0.0) {
        stage_.axis.setContent(std::max(static_cast<double>(stage_.index.end()), stage_.axis.end() + stage_.axis.span()));      // there is always more song
        stage_.axis.scroll(x, false);
    }
    if (y != 0.0) stage_.scroll.moveBy(y, false);
    if (stage_.axis.targetStart() == before && stage_.scroll.target() == beforeY) return;
    stage_.followPaused = true;
    feed(pointerFor(last_.x, last_.y, last_.mods));
}

void Timeline::followPlayback(double dt) {
    const auto t = ui.engine().transport();
    trail_.set(t.playing ? 1.0f : 0.0f);
    if (trail_.step(dt)) requestFrame();
    if (!t.playing) {
        lastTick_ = -1.0;
        return;
    }
    requestFrame();
    TimeAxis& axis = stage_.axis;
    const bool begins = lastTick_ < 0.0;
    if (begins) stage_.followPaused = false;
    if (ui.editor().followPlayhead && !stage_.followPaused && !gesture_) {
        const double start = axis.targetStart(), span = axis.targetSpan();
        if (t.tick > start + span * 0.9 || t.tick < start) axis.turnTo(std::max(0.0, t.tick - span * 0.1));
    }

    // Clips light up when the playhead reaches them.
    const double from = begins ? t.tick - 1.0 : lastTick_, to = t.tick;
    lastTick_ = t.tick;
    if (to <= from || to - from > static_cast<double>(kTicksPerBeat) * 2.0) return;
    int sparks = 0;
    for (const Row& row : stage_.rows.all()) {
        const float y = stage_.yOf(row);
        if (!row.isTrack() || y + row.height < 0.0f || y > area().h || !stage_.index.isHeard(row.track)) continue;
        const Track* track = stage_.index.track(row.track);
        if (track == nullptr) continue;
        const auto next = std::partition_point(track->clips.begin(), track->clips.end(), [&](const Cow<Clip>& c) { return static_cast<double>(c->start) <= from; });
        if (next == track->clips.end() || static_cast<double>((*next)->start) > to || (*next)->muted) continue;
        stage_.effects.hit((*next)->id);
        const float x = axis.xOf((*next)->start);
        if (ui.particles != nullptr && !ui.reducedMotion && ++sparks <= kMostSparks && x >= 0.0f && x <= area().w) {
            const auto p = ui.particles->getLocalPoint(this, juce::Point<float>(x, y + row.height * 0.5f));
            ui.particles->sparkle(p.x, p.y, theme().track(colorOf(**next, *track)).base.lighter(0.3f), 5);
        }
    }
}

void Timeline::settleEffects() {
    for (const auto& moved : stage_.effects.takeMoved()) {
        const auto now = stage_.index.find(moved.clip);
        const Row *from = stage_.rows.find(moved.track), *to = now ? stage_.rows.find(now.track->id) : nullptr;
        if (to == nullptr) continue;
        const float dx = stage_.axis.xOf(moved.start) - stage_.axis.xOf(now.clip->start), dy = from != nullptr ? from->y() - to->y() : 0.0f;
        if (std::abs(dx) < area().w * 1.5f) stage_.effects.glide(moved.clip, dx, dy);
    }
    int clouds = 0;
    for (const auto& dust : stage_.effects.takeDust()) {
        const Row* row = stage_.rows.find(dust.track);
        if (row == nullptr || ui.particles == nullptr || ui.reducedMotion || clouds >= kMostSparks) continue;
        const RectF r = areaOf(*row, dust.start, dust.start + dust.length).intersect(area());
        if (r.empty()) continue;
        ++clouds;
        const auto p = ui.particles->getLocalPoint(this, juce::Point<float>(r.x, r.y));
        const Color color = dust.color < 0 ? theme().ai : theme().track(dust.color).clipHeader;
        if (dust.appears) ui.particles->assemble({p.x, p.y, r.w, r.h}, color);
        else ui.particles->crumble({p.x, p.y, r.w, r.h}, color);
    }
}

// ----------------------------------------------------------------------------------------- pictures
void Timeline::draw(Canvas& c) {
    if (stage_.density != c.scale()) {
        stage_.density = c.scale();
        stage_.axis.setDensity(static_cast<double>(c.scale()));
    }
    drawLanes(c);
    drawGrid(c);

    const float scroll = stage_.scrollY();
    const auto& rows = stage_.rows.all();
    const bool sliding = stage_.rows.isSliding();           // then rows can be anywhere
    const int first = sliding ? 0 : stage_.rows.firstBelow(scroll);
    const auto visible = [&](const auto& fn) {
        for (std::size_t i = static_cast<std::size_t>(first); i < rows.size(); ++i) {
            const Row& r = rows[i];
            const float y = stage_.yOf(r);
            if (!sliding && y >= area().h) break;
            if (y + r.height <= 0.0f || y >= area().h) continue;
            // While a row opens or closes its content is cut, not squeezed.
            if (r.height < r.full - 0.5f || r.full == 0.0f) {
                const gfx::ScopedClip clip(c, {0.0f, y, area().w, r.height});
                fn(r);
            } else {
                fn(r);
            }
        }
    };
    const auto content = [&](const Row& r) {
        if (r.kind == Row::Kind::lane) drawAutomation(c, r);
        else if (r.isTrack()) drawTrack(c, r);
    };
    visible([&](const Row& r) { if (!r.carried) content(r); });
    if (stage_.rows.isCarrying())
        visible([&](const Row& r) {                         // on their way to another place, above the others
            if (!r.carried) return;
            const Track* t = stage_.index.track(r.track);
            const float y = stage_.yOf(r);
            c.rect({0.0f, y, area().w, r.height}, theme().laneB.withAlpha(0.92f));
            if (t != nullptr) c.rect({0.0f, y, area().w, r.height}, theme().track(t->color).laneTint);
            content(r);
        });
    drawProposal(c);
    drawTake(c);

    // What the mouse holds floats above everything else.
    if (gesture_)
        visible([&](const Row& r) {
            const Track* t = r.isTrack() ? stage_.index.track(r.track) : nullptr;
            if (t == nullptr) return;
            for (const auto& k : t->clips) {
                if (gesture_->showsHidden(k->id)) painter_.drawHidden(c, stage_.axis, stage_.index.song(), stage_.index.tempo(), *k, shapeOf(stage_.axis, *k, stage_.yOf(r), Rows::heightOf(*t)), colorOf(*k, *t));
                const float lift = gesture_->lift(k->id);
                if (lift <= 0.0f) continue;
                ClipLook look = lookOf(*t, *k);
                look.lift = lift;
                painter_.draw(c, stage_.axis, stage_.index.song(), stage_.index.tempo(), *k, shapeOf(stage_.axis, *k, stage_.yOf(r), Rows::heightOf(*t)), look);
            }
        });
    drawInvitation(c);
    drawPlayhead(c);
    drawDrop(c);
    if (gesture_) gesture_->draw(c);
    else if (over_ && hoverPart_ == Hit::Part::body && over_->mods.isAltDown() && !over_->mods.isCommandDown() && !over_->mods.isShiftDown() && ui.editor().arrangeTool == Tool::select) {
        // Alt over a clip: a click cuts here
        if (const Row* row = stage_.rowAt(over_->y)) {
            const float x = stage_.axis.xOf(stage_.snapped(over_->tick, over_->mods)), y = stage_.yOf(*row);
            for (float d = 0.0f; d < row->height; d += 5.0f) c.rect({x - 0.5f, y + d, 1.5f, 3.0f}, theme().text);
        }
    } else if (over_ && hoverClip_ && ui.editor().arrangeTool == Tool::split) {
        if (const Row* row = stage_.rowAt(over_->y)) {
            const float x = stage_.axis.xOf(stage_.snapped(over_->tick, over_->mods)), y = stage_.yOf(*row);
            for (float d = 0.0f; d < row->height; d += 5.0f) c.rect({x - 0.5f, y + d, 1.5f, 3.0f}, theme().text);
        }
    }
    drawPointers(c);
}

void Timeline::drawLanes(Canvas& c) {
    const Theme& t = theme();
    c.rect(area(), t.laneA);
    const EditorState& e = ui.editor();
    const bool sliding = stage_.rows.isSliding();
    for (const Row& r : stage_.rows.all()) {
        const float y = stage_.yOf(r);
        if (y + r.height <= 0.0f || r.carried) continue;
        if (y >= area().h) {
            if (sliding) continue;
            break;
        }
        const RectF lane{0.0f, y, area().w, r.height};
        if (r.kind == Row::Kind::proposed) {
            c.rect(lane, t.aiSoft.withAlpha(0.30f));
            continue;
        }
        if (r.odd) c.rect(lane, t.laneB);
        const Track* track = stage_.index.track(r.track);
        if (track == nullptr) continue;
        if (e.isSelected(r.track)) c.rect(lane, t.track(track->color).laneTint);
        if (r.kind == Row::Kind::lane) {
            c.rect(lane, t.inset.withAlpha(0.45f));
            c.rect({0.0f, y, area().w, c.hairline()}, t.gridBeat);
        }
        // An AI has just done something here.
        if (const float glow = ui.watch->aiGlow(r.track); glow > 0.01f) c.rect(lane, t.ai.withAlpha(0.10f * glow));
    }
    const LoopRange& loop = stage_.index.song().loop;
    if (loop.enabled) {
        const float x0 = stage_.axis.xOf(loop.start), x1 = stage_.axis.xOf(loop.end);
        c.rect({x0, 0.0f, x1 - x0, area().h}, t.loop.withAlpha(0.045f));
    }
    if (e.rangeEnd > e.rangeStart) {
        const float x0 = stage_.axis.xOf(e.rangeStart), x1 = stage_.axis.xOf(e.rangeEnd);
        c.rect({x0, 0.0f, x1 - x0, area().h}, t.accent.withAlpha(0.10f));
        c.rect({x0, 0.0f, 1.0f, area().h}, t.accent.withAlpha(0.6f));
        c.rect({x1 - 1.0f, 0.0f, 1.0f, area().h}, t.accent.withAlpha(0.6f));
    }
}

void Timeline::drawGrid(Canvas& c) {
    const Theme& t = theme();
    const TimeAxis& axis = stage_.axis;
    const float h = area().h, thin = c.hairline();
    stage_.grid.visitLines(stage_.index.tempo(), static_cast<Tick>(axis.tickAt(0.0)), static_cast<Tick>(axis.tickAt(area().w)) + 1, [&](Tick at, Grid::Line kind) {
        const float x = axis.xOf(at);
        if (x < -1.0f || x > area().w) return;
        c.rect({x, 0.0f, kind == Grid::Line::bar ? 1.0f : thin, h}, kind == Grid::Line::bar ? t.gridBar : kind == Grid::Line::beat ? t.gridBeat : t.gridSub);
    });
    Tick at = 0;
    if (const float light = stage_.effects.snapFlash(at); light > 0.01f) {
        const float x = axis.xOf(at);
        c.rect({x - 0.5f, 0.0f, 2.0f, h}, t.accent.withAlpha(0.55f * light));
    }
}

float Timeline::dimOf(TrackId track) const {
    const auto it = dims_.find(track);
    return it != dims_.end() ? it->second.value() : 1.0f;
}

ClipLook Timeline::lookOf(const Track& track, const Clip& clip) const {
    ClipLook look;
    look.color = colorOf(clip, track);
    look.selected = stage_.index.isSelected(clip.id);
    look.linked = stage_.index.isLinked(clip);
    look.dim = dimOf(track.id);
    look.leaves = leaving_.count(clip.id) > 0;
    look.effect = stage_.effects.of(clip.id);
    if (clip.id == hoverClip_ && !gesture_) look.handles = handles_.easeOut();
    if (gesture_ && clip.id == hoverClip_ && (hoverPart_ == Hit::Part::fadeIn || hoverPart_ == Hit::Part::fadeOut || hoverPart_ == Hit::Part::gain)) look.handles = 1.0f;
    if (const auto it = noteChanges_.find(clip.id); it != noteChanges_.end()) look.proposedNotes = &it->second;
    if (lastTick_ >= static_cast<double>(clip.start) && lastTick_ < static_cast<double>(clip.end()) && !clip.muted && look.dim > 0.9f) look.playhead = lastTick_;
    return look;
}

void Timeline::drawTrack(Canvas& c, const Row& row) {
    const Track* t = stage_.index.track(row.track);
    if (t == nullptr) return;
    if (t->type == TrackType::group) {
        drawGroup(c, row, *t);
        return;
    }
    const TimeAxis& axis = stage_.axis;
    const float y = stage_.yOf(row), height = Rows::heightOf(*t);
    const double from = axis.tickAt(-12.0), to = axis.tickAt(area().w + 12.0);
    const auto draw = [&](const Clip& k) { painter_.draw(c, axis, stage_.index.song(), stage_.index.tempo(), k, shapeOf(axis, k, y, height), lookOf(*t, k)); };
    for (auto it = std::partition_point(t->clips.begin(), t->clips.end(), [&](const Cow<Clip>& k) { return static_cast<double>(k->end()) < from; }); it != t->clips.end() && static_cast<double>((*it)->start) <= to; ++it) {
        const Clip& k = **it;
        if (gesture_ && gesture_->lift(k.id) > 0.0f) continue;
        draw(k);
    }
    for (const auto& r : stage_.effects.remains()) {
        if (r.track != row.track) continue;
        ClipLook look;
        look.color = r.color;
        look.effect.missing = r.gone.linear();
        painter_.draw(c, axis, stage_.index.song(), stage_.index.tempo(), *r.clip, shapeOf(axis, *r.clip, y, height), look);
    }
}

// A group shows what is inside: every member as a line of small blocks.
void Timeline::drawGroup(Canvas& c, const Row& row, const Track& group) {
    const Project& p = stage_.index.song();
    int members = 0;
    const auto isInside = [&](const Track& t) {
        for (TrackId up = t.parent; up;) {
            if (up == group.id) return true;
            const Track* next = stage_.index.track(up);
            up = next != nullptr ? next->parent : TrackId();
        }
        return false;
    };
    const std::size_t begin = static_cast<std::size_t>(std::max(0, row.index)) + 1;
    std::size_t end = begin;
    while (end < p.tracks.size() && isInside(*p.tracks[end])) {
        if (p.tracks[end]->type != TrackType::group) ++members;
        ++end;
    }
    if (members == 0) return;
    const TimeAxis& axis = stage_.axis;
    const float top = stage_.yOf(row) + 5.0f, room = Rows::heightOf(group) - 10.0f, each = std::min(9.0f, room / static_cast<float>(members));
    const double from = axis.tickAt(0.0), to = axis.tickAt(area().w);
    const float strength = group.folded ? 0.85f : 0.42f;
    float y = top + (room - each * static_cast<float>(members)) / 2.0f;
    for (std::size_t i = begin; i < end; ++i) {
        const Track& t = *p.tracks[i];
        if (t.type == TrackType::group) continue;
        const float h = std::max(1.0f, each - 1.5f), dim = dimOf(t.id);
        for (auto it = std::partition_point(t.clips.begin(), t.clips.end(), [&](const Cow<Clip>& k) { return static_cast<double>(k->end()) < from; }); it != t.clips.end() && static_cast<double>((*it)->start) <= to; ++it) {
            const float x0 = axis.xOf((*it)->start), x1 = axis.xOf((*it)->end());
            c.box({x0 + 1.0f, y, std::max(1.0f, x1 - x0 - 1.5f), h}, theme().track(colorOf(**it, t)).base.withAlpha(strength * dim * ((*it)->muted ? 0.4f : 1.0f)), std::min(2.0f, h / 2.0f));
        }
        y += each;
    }
}

void Timeline::drawAutomation(Canvas& c, const Row& row) {
    const Track* t = stage_.index.track(row.track);
    if (t == nullptr) return;
    for (const auto& l : t->automation) {
        if (l->id != row.lane) continue;
        const LaneInfo& info = stage_.lanes.of(stage_.index, *t, *l);
        LanePainter::Look look;
        look.color = theme().track(t->color).base;
        look.selected = stage_.pointsOf == l->id ? &stage_.points : nullptr;
        if (hoverLane_ == l->id && !gesture_) look.hover = hoverCurve_;
        if (l->points.empty())
            if (const auto now = paramInSong(ui.engine(), stage_.index.song(), t->id, l->target, info.spec)) look.current = info.normal(*now);
        const LaneFrame frame{stage_.yOf(row), stage_.rows.laneHeight(l->id)};
        const gfx::ScopedAlpha dim(c, dimOf(t->id));
        curves_.draw(c, stage_.axis, *l, info, frame, look);
        // The curve that a proposal would put here
        if (const Project* proposed = ui.watch->proposed(); proposed != nullptr && ui.watch->isProposed(l->id))
            if (const AutomationLane* next = proposed->findLane(l->id)) {
                look.ghost = true;
                look.selected = nullptr;
                look.hover = {};
                curves_.draw(c, stage_.axis, *next, info, frame, look);
            }
        return;
    }
}

// ----------------------------------------------------------------------------------------- proposals
void Timeline::updateProposal() {
    const Project* proposed = ui.watch->proposed();
    if (proposed == ghostsOf_ && (proposed == nullptr || ghostsVersion_ == stage_.index.version())) return;
    const bool begins = ghostsOf_ == nullptr;
    ghostsOf_ = proposed;
    ghostsVersion_ = stage_.index.version();
    ghosts_.clear();
    leaving_.clear();
    noteChanges_.clear();
    requestFrame();
    if (proposed == nullptr) return;
    const ProjectDiff& diff = ui.watch->proposalDiff();
    std::unordered_set<ClipId> wanted(diff.clipsAdded.begin(), diff.clipsAdded.end());
    wanted.insert(diff.clipsChanged.begin(), diff.clipsChanged.end());
    for (const auto& t : proposed->tracks)
        for (const auto& k : t->clips)
            if (wanted.count(k->id) > 0) ghosts_.push_back({k, t->id, colorOf(*k, *t)});
    leaving_.insert(diff.clipsRemoved.begin(), diff.clipsRemoved.end());
    leaving_.insert(diff.clipsChanged.begin(), diff.clipsChanged.end());
    for (const auto& n : diff.notes)
        if (leaving_.count(n.clip) == 0) noteChanges_[n.clip] = n;
    if (begins && !ui.reducedMotion) ghostsAppear_.restart();
}

void Timeline::drawProposal(Canvas& c) {
    if (ghosts_.empty() || ghostsOf_ == nullptr) return;
    for (const Ghost& g : ghosts_) {
        const Row* row = stage_.rows.find(g.track);
        if (row == nullptr) continue;
        const float y = stage_.yOf(*row);
        if (y + row->height < 0.0f || y > area().h) continue;
        ClipLook look;
        look.color = g.color;
        look.ghost = true;
        look.effect.missing = 1.0f - ghostsAppear_.linear();
        painter_.draw(c, stage_.axis, *ghostsOf_, stage_.index.tempo(), *g.clip, shapeOf(stage_.axis, *g.clip, y, row->full > 0.0f ? row->full : row->height), look);
    }
}

// ----------------------------------------------------------------------------------------- recording
void Timeline::drawTake(Canvas& c) {
    if (!take_.isRunning()) return;
    const Theme& t = theme();
    const TimeAxis& axis = stage_.axis;
    const float x0 = axis.xOf(take_.start()), x1 = axis.xOf(take_.now());
    for (const Take::Part& part : take_.parts()) {
        const Row* row = stage_.rows.find(part.track);
        if (row == nullptr) continue;
        // Notes are in the song as soon as their keys go up; from then on the real clip is there.
        if (const Track* track = stage_.index.track(part.track); !part.isAudio && track != nullptr)
            if (std::any_of(track->clips.begin(), track->clips.end(), [&](const Cow<Clip>& k) { return static_cast<double>(k->start) < take_.now() && static_cast<double>(k->end()) > take_.start(); })) {
                c.rect({x0, stage_.yOf(*row) + row->height - 3.0f, std::max(1.0f, x1 - x0), 2.0f}, t.record.withAlpha(0.8f));
                continue;
            }
        const RectF r{x0, stage_.yOf(*row) + 1.5f, std::max(2.0f, x1 - x0), row->height - 3.0f};
        if (!c.isVisible(r)) continue;
        const float radius = std::min(t.clipRadius, r.w / 2.0f);
        c.box(r, t.record.withAlpha(0.22f), radius);
        gfx::BoxStyle strip;
        strip.fill = t.record.withAlpha(0.85f);
        strip.radius = radius;
        strip.corners = gfx::topCorners;
        c.box({r.x, r.y, r.w, 13.0f}, strip);
        const float blink = 0.6f + 0.4f * std::sin(static_cast<float>(ui.now) * 5.0f);
        if (r.w > 14.0f) c.circle(std::max(r.x, 0.0f) + 8.0f, r.y + 6.5f, 2.6f, t.textOnAccent.fade(blink));
        if (r.w > 30.0f) c.textIn(gfx::Font{gfx::Face::bold, 9.5f}, {std::max(r.x, 0.0f) + 15.0f, r.y, r.right() - std::max(r.x, 0.0f) - 18.0f, 13.0f}, ui.tr("Recording", "录音中"), t.textOnAccent);
        const RectF in{r.x + 2.0f, r.y + 16.0f, r.w - 4.0f, r.h - 19.0f};
        const float left = std::max(in.x, 0.0f), right = std::min(in.right(), area().w);
        auto level = part.levels.begin();
        for (float x = left; x < right; x += 2.0f) {
            const double tick = axis.tickAt(x), next = axis.tickAt(x + 2.0);
            level = std::lower_bound(level, part.levels.end(), tick, [](const Take::Level& l, double at) { return l.tick < at; });
            float loud = 0.0f;
            for (auto i = level; i != part.levels.end() && (i == level || i->tick < next); ++i) loud = std::max(loud, i->level);
            const float half = std::max(0.5f, std::pow(std::min(1.0f, loud), 0.7f) * in.h * 0.5f);
            c.rect({x, in.cy() - half, 1.5f, half * 2.0f}, t.record.lighter(0.45f));
        }
        c.outline(r, t.record, radius, 1.2f);
    }
}

// ----------------------------------------------------------------------------------------- the rest
void Timeline::drawPlayhead(Canvas& c) {
    const Theme& t = theme();
    const float x = stage_.axis.xOf(ui.engine().transport().tick);
    if (x < -2.0f || x > area().w + 30.0f) return;
    const Color color = take_.isRunning() ? t.record : t.playhead;
    c.setSnap(false);
    if (trail_ > 0.01f) c.gradient({x - 26.0f, 0.0f, 26.0f, area().h}, color.withAlpha(0.0f), color.withAlpha(0.10f * trail_), true);
    c.rect({x - 0.25f, 0.0f, 1.5f, area().h}, color);
    c.setSnap(true);
}

void Timeline::drawInvitation(Canvas& c) {
    // Tracks, but nothing on them yet: say what to do. Without tracks the panel shows more, see EmptySong.
    const Project& p = stage_.index.song();
    if (p.tracks.empty() || take_.isRunning() || !ghosts_.empty() || gesture_ || dropping_) return;
    for (const auto& t : p.tracks)
        if (!t->clips.empty()) return;
    const float bottom = std::min(area().h, stage_.rows.height() - stage_.scrollY());
    const float y = std::clamp(bottom + 30.0f, 40.0f, area().h - 40.0f);
    const char* const line = ui.tr("Double-click a track to make a clip, or drop a sound here", "双击轨道新建片段，或者把声音拖进来");
    c.text(gfx::fonts::body, area().cx(), y, line, theme().textFaint, Align::center);
}

void Timeline::drawPointers(Canvas& c) {
    const auto& pointers = stage_.effects.pointers();
    if (pointers.empty()) return;
    // One arrow per side is enough.
    const Theme& t = theme();
    bool done[4] = {};
    const auto arrow = [&](int side, float x, float y, const char* icon, Color color) {
        if (std::exchange(done[side], true)) return;
        const gfx::ScopedAlpha fade(c, std::clamp(stage_.effects.pointerLight(), 0.0f, 1.0f));
        c.shadow({x - 11.0f, y - 11.0f, 22.0f, 22.0f}, 11.0f, 6.0f, t.shadow);
        c.circle(x, y, 11.0f, color);
        c.iconIn(icon, {x - 11.0f, y - 11.0f, 22.0f, 22.0f}, 12.0f, t.textOnAccent);
    };
    bool seen = false;
    for (const auto& p : pointers)
        if (const Row* row = stage_.rows.find(p.track)) {
            const RectF r = areaOf(*row, p.from, p.to);
            if (!r.intersect(area()).empty()) seen = true;
        }
    if (seen) return;                               // enough of it is on show
    for (const auto& p : pointers) {
        const Row* row = stage_.rows.find(p.track);
        if (row == nullptr) continue;
        const RectF r = areaOf(*row, p.from, p.to);
        const float y = std::clamp(r.cy(), 20.0f, area().h - 20.0f), x = std::clamp(r.cx(), 20.0f, area().w - 20.0f);
        if (r.right() <= 0.0f) arrow(0, 18.0f, y, "caret-left", p.color);
        else if (r.x >= area().w) arrow(1, area().w - 18.0f, y, "caret-right", p.color);
        else if (r.bottom() <= 0.0f) arrow(2, x, 18.0f, "caret-up", p.color);
        else if (r.y >= area().h) arrow(3, x, area().h - 18.0f, "caret-down", p.color);
    }
}

// --------------------------------------------------------------------------------------------- drops
bool Timeline::canDrop(const DragItem& item, float x, float y) {
    stage_.refresh();
    const DragContent content = contentOf(item);
    const Row* row = stage_.rowAt(y);
    const bool below = stage_.isBelowTracks(y);
    Dropping d;
    d.at = stage_.snapped(stage_.axis.tickAt(x), juce::ModifierKeys::currentModifiers, Grid::Round::nearest);
    d.label = item.label;
    d.isAudio = content == DragContent::audio;
    d.color = theme().accent;
    if (row != nullptr && !below && canDropOnTimeline(ui, item, row->track)) {
        d.track = row->track;
        if (const Track* t = stage_.index.track(row->track)) d.color = theme().track(t->color).base;
    } else if (canDropAsNewTrack(ui, item) && (below || content == DragContent::audio || content == DragContent::midi)) {
        d.fresh = true;
    } else {
        dragLeft();
        return false;
    }
    if (d.isAudio) {
        d.length = previewLength(ui, item, d.at);
        if (const auto it = item.data.find("path"); it != item.data.end() && it->is_string()) d.file = it->get<std::string>();
    }
    if (!dropping_ || dropping_->at != d.at) stage_.effects.snapped(d.at);
    dropping_ = std::move(d);
    stage_.dropAt = dropping_->at;
    requestFrame();
    return true;
}

void Timeline::dragLeft() {
    dropping_.reset();
    stage_.dropAt.reset();
    requestFrame();
}

void Timeline::drop(const DragItem& item, float x, float y) {
    if (!canDrop(item, x, y)) return;
    const Dropping d = *dropping_;
    dragLeft();
    if (d.fresh) {
        const auto& tracks = stage_.index.song().tracks;
        const auto before = static_cast<std::size_t>(stage_.index.lastBeforeReturns());
        dropAsNewTrack(ui, item, before < tracks.size() ? tracks[before]->id : TrackId(), d.at);
    } else {
        dropOnTimeline(ui, item, d.track, d.at);
    }
    if (onPress) onPress();
}

void Timeline::drawDrop(Canvas& c) {
    if (!dropping_) return;
    const Theme& t = theme();
    const Dropping& d = *dropping_;
    const float x = stage_.axis.xOf(d.at);
    RectF lane;
    if (d.fresh) {
        const auto& rows = stage_.rows.all();
        float y = 0.0f;                             // behind the last normal track
        for (const Row& r : rows)
            if (const Track* track = stage_.index.track(r.track); track != nullptr && track->type != TrackType::fxReturn && track->type != TrackType::master) y = r.bottom();
        y -= stage_.scrollY();
        lane = {0.0f, std::clamp(y, 0.0f, std::max(0.0f, area().h - Rows::kTrack)), area().w, Rows::kTrack};
        c.rect(lane, t.panel.withAlpha(0.85f));
        c.rect(lane, d.color.withAlpha(0.14f));
        c.rect({0.0f, lane.y - 1.0f, area().w, 2.0f}, d.color);
        if (!d.isAudio) c.textIn(gfx::fonts::strong, lane.inset(14.0f, 0.0f), ui.tr("New track: ", "新轨道：") + d.label, t.text);
    } else if (const Row* row = stage_.rows.find(d.track)) {
        lane = {0.0f, stage_.yOf(*row), area().w, row->height};
        c.rect(lane, d.color.withAlpha(0.12f));
        c.outline(lane.inset(0.5f), d.color.withAlpha(0.9f), 3.0f, 1.5f);
    }
    if (!d.isAudio) return;
    const float w = d.length > 0 ? stage_.axis.xOf(d.at + d.length) - x : 120.0f;
    const auto peaks = d.file.empty() ? nullptr : ui.engine().media().peaksForFile(juce::File(toJuce(d.file)));
    painter_.drawIncoming(c, {x + 1.0f, lane.y + 1.5f, std::max(8.0f, w - 1.5f), lane.h - 3.0f}, d.label, peaks.get(), d.color);
}

}  // namespace bitlody::ui::arrange
