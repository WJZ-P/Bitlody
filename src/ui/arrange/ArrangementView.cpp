#include "ui/arrange/ArrangementView.h"

#include "engine/Engine.h"
#include "ui/SongWatch.h"
#include "ui/arrange/SongDrag.h"
#include "ui/controls/Control.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>

namespace bitlody::ui::arrange {

namespace {

constexpr float kMargin = 6.0f;                             // to the right and below
constexpr float kNotch = 70.0f;                             // what wheelDistance() makes of one notch
constexpr float kNotchY = 48.0f, kNotchX = 64.0f;           // ux.md 1.4

double beats(double n) noexcept { return n * static_cast<double>(kTicksPerBeat); }

}  // namespace

ArrangementView::ArrangementView(UiContext& context)
    : View(context),
      stage_(context),
      toolbar_(context, stage_),
      addTrack_(context, {"Add track", "添加轨道"}, "plus", Button::Look::flat),
      headers_(context, stage_),
      ruler_(context, stage_),
      timeline_(context, stage_),
      bar_(context, stage_.scroll, true),
      empty_(context) {
    id = "arrangement";
    setMouseClickGrabsKeyboardFocus(false);
    for (View* v : std::initializer_list<View*>{&toolbar_, &addTrack_, &headers_, &ruler_, &timeline_, &bar_}) addAndMakeVisible(*v);
    addChildComponent(empty_);

    toolbar_.onZoom = [this](double factor) { zoomInPlace(factor); };
    toolbar_.onAction = [this](const std::string& what) {
        touched(area_);
        if (const auto action = actionFor(what)) action();
    };
    addTrack_.id = "arrange.add_track";
    addTrack_.font = gfx::fonts::small;
    addTrack_.onClick = [this] {
        if (ui.overlay != nullptr) ui.overlay->showMenu(addTrackMenu(ui), addTrack_, addTrack_.area());
    };

    headers_.onPress = [this] { touched(Area::headers); };
    headers_.onMenu = [this](TrackId track, LaneId lane, float x, float y) { showHeaderMenu(track, lane, headers_, x, y); };
    headers_.onAddTrack = [this] { ui.run("track_add"); };
    headers_.onChooseParam = [this](TrackId track, LaneId lane) {
        const Row* row = lane ? stage_.rows.find(lane) : stage_.rows.find(track);
        if (row != nullptr) chooseParam(track, lane, headers_, headers_.areaOf(*row));
    };
    ruler_.onPress = [this] { touched(Area::ruler); };
    timeline_.onPress = [this] { touched(Area::timeline); };
    timeline_.onAddTrack = [this] { ui.run("track_add"); };
    timeline_.onOpen = [this](ClipId clip) { openClip(clip, false); };
    timeline_.onMenu = [this](float x, float y) { showTimelineMenu(x, y); };
    empty_.onPress = [this] { touched(Area::timeline); };

    connections_.push_back(ui.watch->songChanged.connect([this](const DocumentChange& change, const ProjectDiff* diff) { songChanged(change, diff); }));
    connections_.push_back(ui.watch->proposalChanged.connect([this] { requestFrame(); }));
    connections_.push_back(ui.editor().changed.connect([this] { requestFrame(); }));
    stage_.refresh();
}

ArrangementView::~ArrangementView() = default;

void ArrangementView::touched(Area area) {
    area_ = area;
    if (area != Area::ruler) ruler_.forgetMarker();
    if (!hasFocus()) takeFocus();
}

void ArrangementView::mouseDown(const juce::MouseEvent&) {
    const juce::Component::SafePointer<juce::Component> alive(this);
    Control::finishTyping(ui);
    if (alive != nullptr) touched(area_);
}

// ------------------------------------------------------------------------------------------ the song
void ArrangementView::songChanged(const DocumentChange& change, const ProjectDiff* diff) {
    stage_.refresh();
    requestFrame();
    if (diff == nullptr) {
        timeline_.songLoaded();
        headers_.songLoaded();
        ruler_.songLoaded();
        stage_.effects.clear();
        stage_.dropPoints();
        stage_.scroll.moveTo(0.0, false);
        stage_.rows.settle();
        sight_.reset();
        lastMoved_.reset();
        fresh_ = true;
        return;
    }
    stage_.effects.songChanged(change, diff, SongDrag::isWriting() && timeline_.isMovingByHand());
    noteMovedParam(change, *diff);
}

void ArrangementView::noteMovedParam(const DocumentChange& change, const ProjectDiff& diff) {
    if (change.kind != DocumentChange::Kind::edit || change.actor.isAi()) return;
    for (const TrackId id : diff.tracksChanged) {
        const Track *was = change.before->findTrack(id), *is = change.after->findTrack(id);
        if (was == nullptr || is == nullptr) continue;
        if (was->volumeDb != is->volumeDb) lastMoved_ = {id, ParamRef{{}, "volume"}};
        else if (was->pan != is->pan) lastMoved_ = {id, ParamRef{{}, "pan"}};
        else
            for (const auto& send : is->sends)
                for (const auto& old : was->sends)
                    if (old.target == send.target && old.levelDb != send.levelDb) lastMoved_ = {id, ParamRef{{}, "send:" + send.target.str()}};
    }
    for (const DeviceId id : diff.devicesChanged) {
        const Track* owner = nullptr;
        const Device *is = change.after->findDevice(id, &owner), *was = change.before->findDevice(id);
        if (was == nullptr || is == nullptr) continue;
        // One moved knob, not a new preset.
        const std::string* moved = nullptr;
        int count = 0;
        for (const auto& [name, value] : is->params)
            if (const auto it = was->params.find(name); it == was->params.end() || it->second != value) {
                moved = &name;
                ++count;
            }
        if (count == 1) lastMoved_ = {owner->id, ParamRef{id, *moved}};
    }
}

// ------------------------------------------------------------------------------------------ the view
void ArrangementView::fit() {
    const TimeAxis& axis = stage_.axis;
    const TempoMap& tempo = stage_.index.tempo();
    // All of a short song; of a long one as much as can be read.
    const double least = static_cast<double>(tempo.barStart(16)), all = static_cast<double>(stage_.index.end()) * 1.03;
    const double readable = beats(axis.width() / 8.0);
    stage_.axis.show(0.0, std::max(least, std::min(all, readable)), false);
}

void ArrangementView::showAll() {
    const double all = std::max(static_cast<double>(stage_.index.tempo().barStart(8)), static_cast<double>(stage_.index.end()) * 1.03);
    stage_.axis.show(0.0, all, true);
    stage_.scroll.moveTo(0.0, !ui.reducedMotion);
    stage_.followPaused = true;
    requestFrame();
}

void ArrangementView::zoom(double factor, float x) {
    stage_.axis.zoom(factor, static_cast<double>(x), true);
    requestFrame();
}

void ArrangementView::zoomInPlace(double factor) {
    const float at = stage_.axis.xOf(ui.engine().transport().tick);
    zoom(factor, at >= 0.0f && at <= timeline_.area().w ? at : timeline_.area().w / 2.0f);
}

void ArrangementView::zoomRows(float factor, float y) {
    // The row below the pointer stays there.
    const Row* row = stage_.rowAt(y);
    const TrackId held = row != nullptr ? row->track : TrackId();
    const float way = row != nullptr ? std::clamp((y + stage_.scrollY() - row->top) / std::max(1.0f, row->height), 0.0f, 1.0f) : 0.0f;
    const auto changed = [factor](const Track& t) {
        const float now = Rows::heightOf(t), next = std::clamp(std::round(now * factor), Rows::kLeast, Rows::kMost);
        const float moved = next != now ? next : std::clamp(now + (factor > 1.0f ? 1.0f : -1.0f), Rows::kLeast, Rows::kMost);
        return std::abs(moved - Rows::kTrack) < 2.0f ? 0 : static_cast<int>(moved);
    };
    (void) ui.doc().edit(EditInfo(ui.tr("Track height", "轨道高度"), Actor::user(), {}, false), [&](Project& p) -> Result<void> {
        for (auto& t : p.tracks)
            if (const int h = changed(*t); h != t->height) t.edit().height = h;
        if (const int h = changed(*p.master); h != p.master->height) p.master.edit().height = h;
        return {};
    });
    stage_.refresh();
    if (const Row* now = held ? stage_.rows.find(held) : nullptr) {
        stage_.scroll.setExtent(static_cast<double>(stage_.rows.fullHeight() + size::below), static_cast<double>(timeline_.area().h));
        stage_.scroll.moveTo(static_cast<double>(stage_.rows.restingTop(*now) + way * now->full - y), !ui.reducedMotion);
    }
    requestFrame();
}

std::optional<std::pair<Tick, Tick>> ArrangementView::selectedTime() const {
    const EditorState& e = ui.session.editor();
    if (e.rangeEnd > e.rangeStart) return std::pair(e.rangeStart, e.rangeEnd);
    std::optional<std::pair<Tick, Tick>> time;
    const auto add = [&](Tick from, Tick to) { time = time ? std::pair(std::min(time->first, from), std::max(time->second, to)) : std::pair(from, to); };
    if (hasPoints()) {
        if (const AutomationLane* lane = stage_.index.song().findLane(stage_.pointsOf))
            for (const int i : stage_.points)
                if (i < static_cast<int>(lane->points.size())) add(lane->points[static_cast<std::size_t>(i)].pos, lane->points[static_cast<std::size_t>(i)].pos);
        if (time && time->second > time->first) return time;
    }
    for (const ClipId id : e.clips)
        if (const auto place = stage_.index.find(id)) add(place.clip->start, place.clip->end());
    if (time && time->second > time->first) return time;
    if (const LoopRange& loop = stage_.index.song().loop; loop.enabled && loop.end > loop.start) return std::pair(loop.start, loop.end);
    return std::nullopt;
}

void ArrangementView::zoomToSelection() {
    const TimeAxis& axis = stage_.axis;
    const auto isClose = [&](double a, double b) { return std::abs(a - b) < axis.targetSpan() * 0.02; };
    if (sight_ && isClose(axis.targetStart(), zoomed_.from) && isClose(axis.targetStart() + axis.targetSpan(), zoomed_.to)) {
        const Sight back = *sight_;
        sight_.reset();
        stage_.axis.show(back.from, back.to, true);
        stage_.scroll.moveTo(back.y, !ui.reducedMotion);
        requestFrame();
        return;
    }
    const auto time = selectedTime();
    if (!time) return;
    sight_ = Sight{axis.targetStart(), axis.targetStart() + axis.targetSpan(), stage_.scroll.target()};
    const double length = static_cast<double>(time->second - time->first), margin = std::max(length * 0.04, beats(0.25));
    stage_.axis.show(std::max(0.0, static_cast<double>(time->first) - margin), static_cast<double>(time->second) + margin, true);
    zoomed_ = {axis.targetStart(), axis.targetStart() + axis.targetSpan(), 0.0};
    stage_.followPaused = true;
    const auto clips = stage_.selectedClips();
    if (!clips.empty())
        if (const auto place = stage_.index.find(clips.front())) revealTrack(place.track->id);
    requestFrame();
}

void ArrangementView::revealTrack(TrackId track) {
    if (const Row* row = stage_.rows.find(track)) stage_.scroll.reveal(static_cast<double>(row->top), static_cast<double>(row->top + row->full), 6.0, !ui.reducedMotion);
    requestFrame();
}

void ArrangementView::revealClip(ClipId clip) {
    const auto place = stage_.index.find(clip);
    if (!place) return;
    revealTrack(place.track->id);
    stage_.axis.reveal(static_cast<double>(place.clip->start), static_cast<double>(place.clip->end()), 24.0, true);
}

std::optional<RectF> ArrangementView::locate(TrackId track, ClipId clip, DeviceId device, bool scrollThere) {
    stage_.refresh();
    if (!clip && device) {
        const Track* owner = nullptr;
        if (ui.project().findDevice(device, &owner) != nullptr) track = owner->id;
    }
    const auto place = stage_.index.find(clip);
    if (place) track = place.track->id;
    const Track* t = stage_.index.track(track);
    if (t == nullptr) return std::nullopt;
    if (scrollThere) {
        // It may be hidden in a folded group.
        for (const Track* up = stage_.index.track(t->parent); up != nullptr; up = stage_.index.track(up->parent))
            if (up->folded) ui.run("track_view", {{"track", up->id.str()}, {"folded", false}});
        stage_.refresh();
        if (place) revealClip(clip);
        else revealTrack(track);
        stage_.followPaused = true;
    }
    const Row* row = stage_.rows.find(track);
    if (row == nullptr) return std::nullopt;
    // Where it is going to be, when the view is on its way there.
    const float y = static_cast<float>(timeline_.getY()) + stage_.rows.restingTop(*row) - static_cast<float>(stage_.scroll.target());
    const RectF body{kMargin, static_cast<float>(timeline_.getY()), area().w - 2.0f * kMargin, timeline_.area().h};
    RectF r{kMargin, y, size::headers - 2.0f * kMargin, row->full};
    if (const auto now = stage_.index.find(clip)) {
        const double perTick = stage_.axis.width() / stage_.axis.targetSpan(), left = static_cast<double>(timeline_.getX());
        const double x0 = left + (static_cast<double>(now.clip->start) - stage_.axis.targetStart()) * perTick, x1 = left + (static_cast<double>(now.clip->end()) - stage_.axis.targetStart()) * perTick;
        const double from = std::max(x0, left), to = std::min(x1, left + stage_.axis.width());
        if (to - from < 2.0) return std::nullopt;
        r = {static_cast<float>(from), y, static_cast<float>(to - from), row->full};
    }
    r = r.intersect(body);
    return r.h < 2.0f ? std::nullopt : std::optional(r);
}

// ----------------------------------------------------------------------------------------- the wheel
void ArrangementView::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    const auto at = e.getEventRelativeTo(&timeline_);
    const float x = std::clamp(mouseX(at), 0.0f, timeline_.area().w), y = mouseY(at);
    if (e.mods.isAltDown()) {
        if (!wheel.isInertial && timeline_.area().contains(mouseX(at), y)) timeline_.turnValue(mouseX(at), y, wheelNotches(wheel), e.mods.isShiftDown());
        return;
    }
    if (e.mods.isCommandDown() || e.mods.isCtrlDown()) {
        if (wheel.isInertial) return;                       // a zoom does not coast
        const float notches = wheelNotches(wheel);
        if (notches == 0.0f) return;
        if (e.mods.isShiftDown()) zoomRows(std::pow(1.15f, notches), y);
        else zoom(std::pow(1.15, static_cast<double>(notches)), x);
        return;
    }
    // Mice send notches and the view glides; trackpads send distances and it stays under the fingers.
    const bool sideways = e.mods.isShiftDown() && std::abs(wheel.deltaX) < std::abs(wheel.deltaY), glides = !wheel.isSmooth && !ui.reducedMotion;
    const float scaleX = wheel.isSmooth ? 1.0f : kNotchX / kNotch, scaleY = wheel.isSmooth ? 1.0f : kNotchY / kNotch;
    const float dx = wheelDistance(sideways ? wheel.deltaY : wheel.deltaX, wheel) * scaleX, dy = sideways ? 0.0f : wheelDistance(wheel.deltaY, wheel) * scaleY;
    if (dx != 0.0f) {
        stage_.axis.scroll(static_cast<double>(-dx), glides);
        stage_.followPaused = true;
    }
    if (dy != 0.0f && stage_.scroll.canScroll()) {
        stage_.scroll.moveBy(static_cast<double>(-dy), glides);
        bar_.wake();
    }
    requestFrame();
}

void ArrangementView::mouseMagnify(const juce::MouseEvent& e, float factor) {
    const auto at = e.getEventRelativeTo(&timeline_);
    if (factor <= 0.0f) return;
    if (e.mods.isAltDown()) zoomRows(factor, mouseY(at));
    else {
        stage_.axis.zoom(static_cast<double>(factor), static_cast<double>(std::clamp(mouseX(at), 0.0f, timeline_.area().w)), false);
        requestFrame();
    }
}

// ----------------------------------------------------------------------------------------- the frame
void ArrangementView::resized() {
    const int w = getWidth(), h = getHeight(), headers = static_cast<int>(size::headers), top = static_cast<int>(size::toolbar), ruler = static_cast<int>(size::ruler), margin = static_cast<int>(kMargin);
    toolbar_.setBounds(0, 0, w, top);
    addTrack_.setBounds(margin, top + 5, headers - 2 * margin, 24);
    ruler_.setBounds(headers, top, std::max(1, w - headers - margin), ruler);
    const int y = top + ruler, height = std::max(1, h - y - margin);
    headers_.setBounds(0, y, headers, height);
    timeline_.setBounds(headers, y, std::max(1, w - headers - margin), height);
    empty_.setBounds(margin, y, std::max(1, w - 2 * margin), height);
    bar_.setBounds(w - margin - ScrollBar::kThickness, y, ScrollBar::kThickness, height);
    stage_.axis.setWidth(static_cast<double>(timeline_.getWidth()));
    requestFrame();
}

void ArrangementView::showEmptySong(bool empty) {
    if (empty_.isVisible() == empty) return;
    empty_.setVisible(empty);
    headers_.setVisible(!empty);
    timeline_.setVisible(!empty);
    bar_.setVisible(!empty);
    requestFrame();
}

void ArrangementView::tick(double dt) {
    stage_.refresh();
    if (fresh_ && timeline_.getWidth() > 40) {
        fresh_ = false;
        fit();
        stage_.rows.settle();
    }
    const Project* proposed = ui.watch->proposed();
    showEmptySong(stage_.index.song().tracks.empty() && (proposed == nullptr || proposed->tracks.empty()));

    stage_.tick(dt);
    bool moving = stage_.axis.step(dt);
    moving |= stage_.rows.step(dt, ui.reducedMotion);
    stage_.scroll.setExtent(static_cast<double>(stage_.rows.height() + size::below), static_cast<double>(timeline_.area().h));
    moving |= stage_.scroll.step(dt);
    if (moving) requestFrame();
    stage_.grid.update(ui.editor(), stage_.axis.perTick());

    EditorState& e = ui.editor();
    e.arrangeStartBeat = stage_.axis.start() / static_cast<double>(kTicksPerBeat);
    e.arrangeEndBeat = stage_.axis.end() / static_cast<double>(kTicksPerBeat);
    if (e.dock == DockTab::pianoRoll || e.dock == DockTab::stepGrid) lastEditor_ = e.dock;
}

void ArrangementView::draw(Canvas& c) {
    c.box(area(), theme().panel, 6.0f);
}

void ArrangementView::drawOver(Canvas& c) {
    if (!stage_.insertion || !headers_.isVisible()) return;
    // Where tracks go that are moved or dropped: one line through headers and timeline.
    const auto& line = *stage_.insertion;
    const float x = kMargin + 10.0f * static_cast<float>(line.depth), y = static_cast<float>(headers_.getY()) + line.y - stage_.scrollY();
    if (y < static_cast<float>(headers_.getY()) - 4.0f || y > area().h) return;
    c.box({x, y - 1.25f, area().w - kMargin - x, 2.5f}, line.color, 1.25f);
    c.circle(x + 1.0f, y, 4.0f, line.color);
}

bool ArrangementView::keyPressed(const juce::KeyPress& key) {
    if (key.getKeyCode() == juce::KeyPress::escapeKey) {
        if (timeline_.cancelGesture() || headers_.cancelDrag() || ruler_.cancelDrag()) return true;
        if (ui.engine().transport().recording) return true;             // a take is not lost by accident
    }
    const unsigned scopes = scope::arrangement | (ui.watch->proposal() != nullptr ? static_cast<unsigned>(scope::proposal) : 0u);
    if (timeline_.isBusy() || headers_.isBusy() || ruler_.isBusy()) {
        // The mouse holds a piece of the song: playing goes on, but nothing else changes it now.
        const Shortcut* s = shortcuts(ui).find(key, scopes, ui.editor().typingKeyboard);
        if (s != nullptr && s->group != ShortcutGroup::transport && s->group != ShortcutGroup::view) return true;
    }
    if (hasPoints() && !key.getModifiers().isCommandDown() && !key.getModifiers().isAltDown()) {
        const double step = key.getModifiers().isShiftDown() ? 0.002 : 0.01;
        if (key.getKeyCode() == juce::KeyPress::upKey || key.getKeyCode() == juce::KeyPress::downKey) {
            nudgePoints(key.getKeyCode() == juce::KeyPress::upKey ? step : -step);
            return true;
        }
    }
    return runShortcut(ui, key, scopes);
}

}  // namespace bitlody::ui::arrange
