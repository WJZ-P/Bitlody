#include "ui/arrange/Ruler.h"

#include "engine/Engine.h"
#include "ui/arrange/SongDrag.h"
#include "ui/controls/Control.h"
#include "ui/controls/Paint.h"
#include "ui/song/DragItems.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::ui::arrange {

using Cursor = juce::MouseCursor;

namespace {

constexpr float kMarkers = 15.0f, kLoop = 24.0f;            // where the lanes end
constexpr float kEndInside = 5.0f, kEndOutside = 4.0f;      // reach of the ends of the loop and of sections
constexpr gfx::Font kName{gfx::Face::bold, 9.5f};

}  // namespace

Ruler::Ruler(UiContext& context, Stage& stage) : View(context), stage_(stage) {
    id = "arrange.ruler";
    setMouseClickGrabsKeyboardFocus(false);
}

Ruler::~Ruler() = default;

void Ruler::resized() { requestFrame(); }

// -------------------------------------------------------------------------------------------- places
RectF Ruler::areaOf(const Marker& m, Tick next) const {
    const float x0 = stage_.axis.xOf(m.pos);
    if (m.length > 0) return {x0 + 1.0f, 2.0f, stage_.axis.xOf(m.pos + m.length) - x0 - 2.0f, 13.0f};
    // The flag of a marker is as long as its name, unless the next one is closer.
    const float w = ui.gfx.text.measureAsIs(kName, m.name) + 15.0f;
    return {x0, 2.0f, std::max(9.0f, std::min(w, stage_.axis.xOf(next) - x0 - 2.0f)), 13.0f};
}

Ruler::Hit Ruler::hitAt(float x, float y) const {
    Hit h;
    h.lane = y < kMarkers ? Lane::markers : y < kLoop ? Lane::loop : Lane::numbers;
    const Project& p = stage_.index.song();
    const auto ends = [&](float x0, float x1) {
        const float inside = std::min(kEndInside, (x1 - x0) / 3.0f);
        return x >= x1 - inside && x <= x1 + kEndOutside ? Part::end : x >= x0 - kEndOutside && x <= x0 + inside ? Part::start : x > x0 && x < x1 ? Part::body : Part::nothing;
    };
    if (h.lane == Lane::loop) {
        h.part = ends(stage_.axis.xOf(p.loop.start), stage_.axis.xOf(p.loop.end));
    } else if (h.lane == Lane::markers) {
        for (std::size_t i = p.markers.size(); i-- > 0;) {
            const Marker& m = p.markers[i];
            const RectF r = areaOf(m, i + 1 < p.markers.size() ? p.markers[i + 1].pos : edit::kMaxPosition);
            const Part part = m.length > 0 ? ends(r.x, r.right()) : r.contains(x, 5.0f) ? Part::body : Part::nothing;
            if (part == Part::nothing) continue;
            h.part = part;
            h.marker = m.id;
            break;
        }
    }
    return h;
}

// ------------------------------------------------------------------------------------------ actions
void Ruler::setLoop(LoopRange range) {
    if (range.start > range.end) std::swap(range.start, range.end);
    if (range.end - range.start < edit::kShortest) range.end = range.start + edit::kShortest;
    const LoopRange& now = ui.project().loop;
    if (now.enabled == range.enabled && now.start == range.start && now.end == range.end) return;
    (void) ui.doc().edit(EditInfo(ui.tr("Loop range", "循环范围"), Actor::user(), {}, false), [&](Project& p) -> Result<void> {
        p.loop = range;
        return {};
    });
}

void Ruler::locate(float x, juce::ModifierKeys mods) {
    // Shift: exactly here, whatever the grid says.
    const double tick = std::max(0.0, stage_.axis.tickAt(x));
    const Tick at = mods.isShiftDown() || !ui.editor().snap ? static_cast<Tick>(tick) : stage_.grid.snap(stage_.index.tempo(), static_cast<Tick>(tick));
    ui.engine().setPosition(at);
    requestFrame();
}

bool Ruler::cancelDrag() {
    if (mode_ == Mode::none) return false;
    if (mode_ == Mode::newLoop || mode_ == Mode::moveLoop || mode_ == Mode::loopStart || mode_ == Mode::loopEnd) setLoop(before_);
    song_.reset();
    mode_ = Mode::none;
    drag_.cancel();
    stage_.dragging = false;
    requestFrame();
    return true;
}

void Ruler::songLoaded() {
    if (song_ != nullptr) song_->abandon();
    song_.reset();
    mode_ = Mode::none;
    drag_.cancel();
    stage_.dragging = false;
    marker_ = made_ = naming_ = {};
    if (name_ != nullptr) name_->setVisible(false);
    over_.reset();
    requestFrame();
}

void Ruler::rename(MarkerId marker) {
    stage_.refresh();
    const auto& markers = stage_.index.song().markers;
    const auto it = std::find_if(markers.begin(), markers.end(), [&](const Marker& m) { return m.id == marker; });
    if (it == markers.end()) return;
    naming_ = marker;
    name_ = std::make_unique<TextField>(ui);
    name_->id = "arrange.marker_name";
    name_->font = gfx::fonts::small;
    name_->setText(it->name);
    name_->onCommit = [this](const std::string& text) { finishNaming(text); };
    name_->onCancel = [this] { finishNaming({}); };
    const float x = std::clamp(stage_.axis.xOf(it->pos), 0.0f, std::max(0.0f, area().w - 130.0f));
    name_->setBounds(juce::roundToInt(x), 0, 130, 19);
    addAndMakeVisible(*name_);
    name_->startTyping();
}

void Ruler::finishNaming(const std::string& name) {
    const MarkerId marker = std::exchange(naming_, MarkerId());
    if (name_ != nullptr) name_->setVisible(false);         // runs inside a callback of the field, so it goes later
    if (!marker || name.empty()) return;
    const auto& markers = ui.project().markers;
    const auto it = std::find_if(markers.begin(), markers.end(), [&](const Marker& m) { return m.id == marker; });
    if (it == markers.end() || it->name == name) return;
    (void) ui.doc().edit({ui.tr("Rename marker", "标记改名")}, [&](Project& p) {
        edit::MarkerChanges changes;
        changes.name = name;
        return edit::setMarker(p, marker, changes);
    });
}

// --------------------------------------------------------------------------------------------- mouse
void Ruler::mouseMove(const juce::MouseEvent& e) {
    stage_.refresh();
    over_ = hitAt(mouseX(e), mouseY(e));
    overX_ = mouseX(e);
    updateCursor(*over_);
    requestFrame();
}

void Ruler::mouseExit(const juce::MouseEvent&) {
    over_.reset();
    requestFrame();
}

void Ruler::updateCursor(const Hit& h) {
    auto type = Cursor::NormalCursor;
    if (h.part == Part::start || h.part == Part::end) type = Cursor::LeftRightResizeCursor;
    else if (h.part == Part::body) type = h.lane == Lane::loop ? Cursor::DraggingHandCursor : Cursor::PointingHandCursor;
    else if (h.lane == Lane::loop) type = Cursor::CrosshairCursor;
    setMouseCursor(Cursor(type));
}

void Ruler::mouseDown(const juce::MouseEvent& e) {
    requestFrame();
    const juce::Component::SafePointer<juce::Component> alive(this);
    Control::finishTyping(ui);
    if (alive == nullptr) return;
    if (onPress) onPress();
    if (cancelDrag()) return;                               // the other button during a drag
    stage_.refresh();
    const float x = mouseX(e), y = mouseY(e);
    const Hit h = hitAt(x, y);
    if (h.marker) marker_ = h.marker;
    else marker_ = {};
    if (e.mods.isPopupMenu()) {
        if (ui.overlay != nullptr) ui.overlay->showContextMenu(menuAt(x, y), *this, x, y);
        return;
    }
    if (!e.mods.isLeftButtonDown()) return;

    const bool twice = e.getNumberOfClicks() == 2, main = e.mods.isCommandDown(), alt = e.mods.isAltDown();
    drag_.begin(e);
    grabbed_ = stage_.axis.tickAt(x);
    onLoop_ = false;
    mods_ = e.mods;
    lastX_ = x;
    lastY_ = zoomY_ = y;
    edge_.begin(x);
    before_ = ui.project().loop;
    made_ = {};
    const Tick here = stage_.snapped(grabbed_, e.mods);

    if (h.lane == Lane::numbers) {
        locate(x, e.mods);
        if (twice) ui.engine().playFrom(static_cast<Tick>(ui.engine().transport().tick));
        mode_ = Mode::undecided;                            // sideways: the playhead follows; up and down: zoom
    } else if (h.lane == Lane::loop) {
        if (main || alt) {
            LoopRange loop = before_;
            loop.enabled = true;
            (main ? loop.start : loop.end) = here;
            if (loop.end <= loop.start) (main ? loop.end : loop.start) = main ? here + stage_.index.tempo().barLengthAt(here) : std::max<Tick>(0, here - stage_.index.tempo().barLengthAt(here));
            setLoop(loop);
            drag_.cancel();
            return;
        }
        if (twice && h.part == Part::body) {
            const double room = static_cast<double>(before_.end - before_.start) * 0.04;
            stage_.axis.show(static_cast<double>(before_.start) - room, static_cast<double>(before_.end) + room, true);
            LoopRange loop = before_;                       // the first click has switched it
            loop.enabled = true;
            setLoop(loop);
            drag_.cancel();
            return;
        }
        // A loop that is switched off is in nobody's way: a click switches it on, a drag draws a new one over it.
        onLoop_ = h.part != Part::nothing;
        mode_ = !onLoop_ || !before_.enabled ? Mode::newLoop : h.part == Part::start ? Mode::loopStart : h.part == Part::end ? Mode::loopEnd : Mode::moveLoop;
    } else if (h.marker) {
        const auto& markers = stage_.index.song().markers;
        old_ = *std::find_if(markers.begin(), markers.end(), [&](const Marker& m) { return m.id == h.marker; });
        if (twice) {
            drag_.cancel();
            rename(h.marker);
            return;
        }
        mode_ = h.part == Part::start ? Mode::markerStart : h.part == Part::end ? Mode::markerEnd : Mode::moveMarker;
    } else if (main) {
        mode_ = Mode::newSection;
    } else if (twice) {
        drag_.cancel();
        const auto made = ui.doc().editWith<MarkerId>({ui.tr("Add marker", "添加标记")}, [&](Project& p) { return edit::addMarker(p, here, ui.tr("Marker", "标记")); });
        if (made) {
            marker_ = *made;
            rename(*made);
        }
        return;
    }
    stage_.dragging = mode_ != Mode::none;
}

void Ruler::mouseDrag(const juce::MouseEvent& e) {
    if (mode_ == Mode::none) return;
    if (e.mods.isRightButtonDown() && e.mods.isLeftButtonDown()) {
        cancelDrag();
        return;
    }
    if (drag_.update(e)) drag(mouseX(e), mouseY(e), e.mods);
}

void Ruler::modifierKeysChanged(const juce::ModifierKeys& mods) {
    if (mode_ != Mode::none && drag_.dragging()) drag(lastX_, lastY_, mods);
}

void Ruler::drag(float x, float y, juce::ModifierKeys mods) {
    requestFrame();
    stage_.refresh();
    if (mode_ == Mode::undecided) {
        if (std::hypot(x - drag_.startX(), y - drag_.startY()) < 6.0f) return;
        mode_ = std::abs(y - drag_.startY()) > std::abs(x - drag_.startX()) ? Mode::zoom : Mode::locate;
        zoomY_ = y;
    }
    const float beforeY = std::exchange(zoomY_, y);
    lastX_ = x;
    lastY_ = y;
    mods_ = mods;
    const double at = stage_.axis.tickAt(x), way = at - grabbed_;
    const auto place = [&](Tick from) { return stage_.snapped(static_cast<double>(from) + way, mods); };
    LoopRange loop = before_;
    switch (mode_) {
        case Mode::locate: locate(x, mods); break;
        case Mode::zoom:                                    // down: closer, 60 units are a factor of two
            stage_.axis.zoom(std::exp2(static_cast<double>(y - beforeY) / 60.0), static_cast<double>(drag_.startX()), false);
            stage_.followPaused = true;
            break;
        case Mode::newLoop: {
            const Tick a = stage_.snapped(std::min(grabbed_, at), mods, Grid::Round::down), b = stage_.snapped(std::max(grabbed_, at), mods, Grid::Round::up);
            setLoop({true, a, std::max(b, a + edit::kShortest)});
            break;
        }
        case Mode::moveLoop: {
            const Tick start = place(before_.start), length = before_.end - before_.start;
            setLoop({before_.enabled, start, start + length});
            break;
        }
        case Mode::loopStart:
            loop.start = std::min(place(before_.start), before_.end - edit::kShortest);
            setLoop(loop);
            break;
        case Mode::loopEnd:
            loop.end = std::max(place(before_.end), before_.start + edit::kShortest);
            setLoop(loop);
            break;
        case Mode::newSection: {
            const Tick a = stage_.snapped(std::min(grabbed_, at), mods, Grid::Round::down), b = std::max(stage_.snapped(std::max(grabbed_, at), mods, Grid::Round::up), a + edit::kShortest);
            if (!song_) song_ = std::make_unique<SongDrag>(ui, ui.tr("Add section", "添加段落"));
            song_->step([this, a, b, name = std::string(ui.tr("Section", "段落"))](Project& p) -> Result<void> {
                const auto made = edit::addMarker(p, a, name, b - a);
                if (!made) return made.error();
                made_ = *made;
                return {};
            });
            break;
        }
        case Mode::moveMarker:
        case Mode::markerStart:
        case Mode::markerEnd: {
            edit::MarkerChanges changes;
            const bool copies = mode_ == Mode::moveMarker && mods.isAltDown();
            if (mode_ == Mode::moveMarker) {
                changes.pos = place(old_.pos);
            } else if (mode_ == Mode::markerStart) {
                const Tick end = old_.pos + old_.length, start = std::min(place(old_.pos), end - edit::kShortest);
                changes.pos = start;
                changes.length = end - start;
            } else {
                changes.length = std::max(place(old_.pos + old_.length) - old_.pos, edit::kShortest);
            }
            if (!song_) song_ = std::make_unique<SongDrag>(ui, ui.tr("Move marker", "移动标记"));
            song_->step([this, changes, copies](Project& p) -> Result<void> {
                if (!copies) return edit::setMarker(p, old_.id, changes);
                const auto made = edit::addMarker(p, *changes.pos, old_.name, old_.length, old_.color);
                return made ? Result<void>() : Result<void>(made.error());
            });
            break;
        }
        case Mode::none:
        case Mode::undecided: break;
    }
}

void Ruler::mouseUp(const juce::MouseEvent& e) {
    const Mode mode = std::exchange(mode_, Mode::none);
    stage_.dragging = false;
    if (mode == Mode::none) return;
    const bool dragged = drag_.finish(e);
    requestFrame();
    if (dragged) {
        if (song_) song_->finish();
        song_.reset();
        if (mode == Mode::newSection && made_) {
            stage_.refresh();
            marker_ = made_;
            rename(made_);
        }
        return;
    }
    song_.reset();
    if (onLoop_ && (mode == Mode::moveLoop || mode == Mode::newLoop)) {
        LoopRange loop = before_;
        loop.enabled = !loop.enabled;
        setLoop(loop);
        on_.kick(6.0f);
    } else if (mode == Mode::moveMarker) {
        // A marker takes the playhead along; the name of a section selects its time.
        if (old_.length > 0) {
            EditorState& ed = ui.editor();
            ed.rangeStart = old_.pos;
            ed.rangeEnd = old_.pos + old_.length;
            ed.notify();
        } else {
            ui.engine().setPosition(old_.pos);
        }
    }
}

std::vector<MenuItem> Ruler::menuAt(float x, float y) {
    stage_.refresh();
    const Hit h = hitAt(x, y);
    UiContext* u = &ui;
    const Tick at = stage_.snapped(stage_.axis.tickAt(x), {});
    const std::string here = barBeat(stage_.index.song(), at);
    std::vector<MenuItem> items;
    const juce::Component::SafePointer<Ruler> self(this);
    if (h.marker) {
        const auto& markers = stage_.index.song().markers;
        const Marker m = *std::find_if(markers.begin(), markers.end(), [&](const Marker& k) { return k.id == h.marker; });
        const std::string marker = m.id.str();
        items.push_back(item(ui.tr("Rename...", "改名…"), "pencil-simple", [self, m] { if (self != nullptr) self->rename(m.id); }));
        items.push_back(colorItem(ui, m.color, [u, marker](int color) { u->run("marker_set", {{"section", marker}, {"color", color}}); }));
        if (m.length > 0) {
            const Tick start = m.pos, end = m.pos + m.length;
            items.push_back(item(ui.tr("Loop this section", "循环这一段"), "repeat", [self, start, end] { if (self != nullptr) self->setLoop({true, start, end}); }));
            items.push_back(item(ui.tr("Select this section", "选中这一段"), "selection-plus", [u, start, end] {
                u->editor().rangeStart = start;
                u->editor().rangeEnd = end;
                u->editor().notify();
            }));
        }
        items.push_back(item(ui.tr("Play from here", "从这里播放"), "play", [u, pos = m.pos] { u->engine().playFrom(pos); }));
        if (ui.askAi) {
            items.push_back(MenuItem::line());
            items.push_back(item(ui.tr("Ask AI about this...", "问 AI…"), "sparkle", [u, marker, name = m.name] { if (u->askAi) u->askAi({marker}, name); }));
        }
        items.push_back(MenuItem::line());
        items.push_back(commandItem(ui, "marker_remove", {{"section", marker}}, "trash", ui.tr("Delete", "删除")));
        items.back().danger = true;
        return items;
    }
    items.push_back(item(ui.tr("Play from here", "从这里播放"), "play", [u, at] { u->engine().playFrom(at); }));
    items.push_back(MenuItem::line());
    items.push_back(commandItem(ui, "loop_toggle", Json::object(), "repeat", ui.tr("Loop", "循环")));
    items.back().checked = stage_.index.song().loop.enabled;
    const EditorState& e = ui.editor();
    if (!e.clips.empty() || e.rangeEnd > e.rangeStart) items.push_back(commandItem(ui, "loop_set", Json::object(), "selection-plus", ui.tr("Loop the selection", "循环所选范围")));
    items.push_back(MenuItem::line());
    items.push_back(item(ui.tr("Add marker here", "在此添加标记"), "flag", [self, at] {
        if (self == nullptr) return;
        UiContext& c = self->ui;
        const auto made = c.doc().editWith<MarkerId>({c.tr("Add marker", "添加标记")}, [&](Project& p) { return edit::addMarker(p, at, c.tr("Marker", "标记")); });
        if (made) self->rename(*made);
    }));
    items.push_back(item(ui.tr("Tempo change here...", "在此改变速度…"), "metronome", [u, here, bpm = stage_.index.tempo().bpmAt(static_cast<double>(at))] {
        if (u->overlay != nullptr) u->overlay->askText(u->tr("Tempo from here on", "从这里开始的速度"), juce::String(bpm, 2).toStdString(), [u, here](std::string text) { u->run("tempo_set", {{"bpm", juce::String(text).getDoubleValue()}, {"at", here}}); });
    }));
    const auto meter = stage_.index.tempo().meterAt(at);
    items.push_back(item(ui.tr("Time signature here...", "在此改变拍号…"), "music-notes-simple", [u, here, text = std::to_string(meter.num) + "/" + std::to_string(meter.den)] {
        if (u->overlay != nullptr) u->overlay->askText(u->tr("Time signature from here on", "从这里开始的拍号"), text, [u, here](std::string t) { u->run("meter_set", {{"meter", t}, {"at", here}}); });
    }));
    const bool range = e.rangeEnd > e.rangeStart;
    const LoopRange loop = stage_.index.song().loop;
    if (range || loop.enabled) {
        // Whole pieces of time: of the selection, or of the loop.
        const Tick from = range ? e.rangeStart : loop.start, to = range ? e.rangeEnd : loop.end;
        const std::string bars = barBeat(stage_.index.song(), from) + "-" + barBeat(stage_.index.song(), to);
        items.push_back(MenuItem::line());
        items.push_back(commandItem(ui, "time_duplicate", {{"bars", bars}}, "copy", range ? ui.tr("Repeat the selected time", "重复所选时间") : ui.tr("Repeat the time of the loop", "重复循环范围的时间")));
        items.push_back(commandItem(ui, "time_delete", {{"bars", bars}}, "trash", range ? ui.tr("Delete the selected time", "删除所选时间") : ui.tr("Delete the time of the loop", "删除循环范围的时间")));
        items.back().danger = true;
    }
    items.push_back(MenuItem::line());
    items.push_back(commandItem(ui, "time_insert", {{"at", here}, {"length", "1 bar"}}, "arrows-out-line-horizontal", ui.tr("Insert a bar here", "在此插入一小节")));
    return items;
}

// ------------------------------------------------------------------------------------------- picture
void Ruler::tick(double dt) {
    if (naming_ && name_ != nullptr && name_->isVisible() && !name_->hasFocus()) finishNaming({});
    // The view follows when a drag comes to its edge.
    if (mode_ != Mode::none && mode_ != Mode::undecided && mode_ != Mode::zoom && drag_.dragging()) {
        const float speed = edge_.speed(lastX_, area().w);
        if (speed > 0.0f || (speed < 0.0f && stage_.axis.start() > 0.0)) {
            stage_.axis.setContent(std::max(static_cast<double>(stage_.index.end()), stage_.axis.end() + stage_.axis.span()));
            stage_.axis.scroll(static_cast<double>(speed) * dt, false);
            stage_.followPaused = true;
            drag(lastX_, lastY_, mods_);
        }
    }
    const bool over = over_ && over_->lane == Lane::loop && over_->part != Part::nothing && isHovered();
    loopLight_.set(over || mode_ == Mode::moveLoop || mode_ == Mode::loopStart || mode_ == Mode::loopEnd ? 1.0f : 0.0f);
    on_.set(stage_.index.song().loop.enabled ? 1.0f : 0.0f);
    for (Spring* s : {&loopLight_, &on_}) {
        if (ui.reducedMotion) s->snap(s->target());
        else if (s->step(dt)) requestFrame();
    }
}

std::string Ruler::hintText() {
    const auto tr = [this](const char* english, const char* chinese) { return std::string(ui.tr(english, chinese)); };
    const LoopRange& loop = ui.project().loop;
    if (mode_ == Mode::newLoop || mode_ == Mode::moveLoop || mode_ == Mode::loopStart || mode_ == Mode::loopEnd)
        return tr("Loop ", "循环 ") + stage_.position(static_cast<double>(loop.start)) + " – " + stage_.position(static_cast<double>(loop.end)) + " · " + stage_.length(loop.start, loop.end) + tr(" · Shift no snap · Esc cancel", " · Shift 不吸附 · Esc 取消");
    if (!over_) return {};
    if (over_->lane == Lane::loop) return over_->part == Part::nothing ? tr("Drag to set a loop", "拖动画出循环范围") : tr("Loop · Drag to move · Ends change it · Click switches it on or off", "循环 · 拖动平移 · 两端改范围 · 点一下开关");
    if (over_->lane == Lane::markers) {
        if (over_->marker) return tr("Marker · Drag to move · Double-click to rename · Right-click for more", "标记 · 拖动移动 · 双击改名 · 右键更多");
        return tr("Double-click to add a marker · ", "双击添加标记 · ") + shortcutText("ctrl") + tr("-drag to draw a section", " 拖动画出段落");
    }
    return tr("Ruler ", "标尺 ") + stage_.position(stage_.axis.tickAt(overX_)) + tr(" · Click to locate · Drag down to zoom in · Drag the row above to loop · Right-click for more", " · 点击定位 · 向下拖放大 · 上面一行拖出循环 · 右键更多");
}

void Ruler::draw(Canvas& c) {
    const Theme& t = theme();
    const TimeAxis& axis = stage_.axis;
    const Project& p = stage_.index.song();
    const TempoMap& tempo = stage_.index.tempo();
    const auto transport = ui.engine().transport();
    const RectF r = area();
    c.box(r, transport.recording && transport.playing ? t.inset.mix(t.record, 0.28f) : t.inset, 5.0f);
    const float thin = c.hairline();

    // Sections and markers
    for (std::size_t i = 0; i < p.markers.size(); ++i) {
        const Marker& m = p.markers[i];
        const RectF q = areaOf(m, i + 1 < p.markers.size() ? p.markers[i + 1].pos : edit::kMaxPosition);
        if (!c.isVisible(q) || m.id == naming_) continue;
        const gfx::ScopedVerbatim literal(c);
        const Color base = t.track(m.color).base, ink = t.dark ? base.lighter(0.4f) : base.darker(0.45f);
        const bool lit = m.id == marker_ || (over_ && over_->marker == m.id && isHovered());
        if (m.length > 0) {
            c.box(q, base.withAlpha(lit ? 0.45f : 0.28f), 3.0f);
            c.box({q.x, q.y, 3.0f, q.h}, base, 1.5f);
            // The name of a long section stays in view.
            const float x = std::max(q.x, 0.0f) + 8.0f;
            if (q.right() - x > 10.0f) c.textIn(kName, {x, q.y, q.right() - x - 3.0f, q.h}, m.name, ink);
        } else {
            gfx::BoxStyle flag;
            flag.fill = base.withAlpha(lit ? 0.75f : 0.5f);
            flag.radius = 3.0f;
            flag.corners = gfx::topRight | gfx::bottomRight;
            c.box({q.x, q.y, q.w, q.h - 2.0f}, flag);
            c.rect({q.x, q.y, 1.5f, r.h - q.y - 2.0f}, base);
            if (q.w > 14.0f) c.textIn(kName, {q.x + 6.0f, q.y, q.w - 8.0f, q.h - 2.0f}, m.name, t.text);
        }
    }

    // The loop
    {
        const float x0 = axis.xOf(p.loop.start), x1 = axis.xOf(p.loop.end), light = std::clamp(loopLight_.value(), 0.0f, 1.0f), on = std::clamp(on_.value(), 0.0f, 1.0f);
        const float h = 5.0f + 2.0f * light, y = 20.5f - h / 2.0f;
        const RectF bar{x0, y, std::max(3.0f, x1 - x0), h};
        if (c.isVisible(bar.inset(-6.0f)) && (on > 0.01f || light > 0.01f || p.loop.end > p.loop.start)) {
            if (on > 0.3f && light > 0.01f) c.glow(bar, h / 2.0f, 5.0f, t.loop.withAlpha(0.35f * light * t.glow));
            c.box(bar, t.loop.mix(t.textFaint, (1.0f - on) * 0.8f).withAlpha(0.30f + 0.60f * on + 0.10f * light), h / 2.0f);
            if (light > 0.01f)
                for (const float x : {bar.x + 3.0f, bar.right() - 5.0f}) c.box({x, y + 1.5f, 2.0f, h - 3.0f}, t.textOnAccent.fade(0.7f * light), 1.0f);
        }
    }

    // Bar numbers, as many as there is room for
    const double from = std::max(0.0, axis.tickAt(-40.0)), to = axis.tickAt(static_cast<double>(r.w));
    const float beat = axis.perBeat(), bar = static_cast<float>(axis.perTick() * static_cast<double>(tempo.barLengthAt(static_cast<Tick>(from))));
    int every = 1;
    while (static_cast<float>(every) * bar < 30.0f && every < 4096) every *= 2;
    const int strong = every * 4;
    const float base = r.h - 3.0f;
    for (int i = tempo.barIndexAt(static_cast<Tick>(from)) / every * every;; i += every) {
        const Tick start = tempo.barStart(i);
        if (static_cast<double>(start) > to) break;
        const float x = axis.xOf(start);
        const bool main = i % strong == 0;
        c.rect({x, r.h - 9.0f, thin, 9.0f}, main ? t.textFaint : t.textFaint.fade(0.5f));
        c.text(gfx::fonts::tiny, x + 4.0f, base, std::to_string(i + 1), main ? t.text : t.textFaint);
        if (every > 1 || beat < 34.0f) continue;
        // Closer: beats, then steps
        const Meter meter = tempo.meterAt(start);
        const Tick each = kTicksPerBeat * 4 / meter.den;
        for (int b = 0; b < meter.num; ++b) {
            const float bx = axis.xOf(start + b * each);
            if (b > 0 && bx > -40.0f && bx < r.w) {
                c.rect({bx, r.h - 6.0f, thin, 6.0f}, t.textFaint.fade(0.5f));
                c.text(gfx::fonts::tiny, bx + 3.0f, base, std::to_string(i + 1) + "." + std::to_string(b + 1), t.textFaint.fade(0.85f));
            }
            if (axis.perTick() * static_cast<double>(kTicks16th) >= 44.0)
                for (int s = 1; s < static_cast<int>(each / kTicks16th); ++s) {
                    const float sx = axis.xOf(start + b * each + s * kTicks16th);
                    if (sx < -50.0f || sx > r.w) continue;
                    c.rect({sx, r.h - 4.0f, thin, 4.0f}, t.textFaint.fade(0.4f));
                    c.text(gfx::fonts::tiny, sx + 3.0f, base, std::to_string(i + 1) + "." + std::to_string(b + 1) + "." + std::to_string(s + 1), t.textFaint.fade(0.6f));
                }
        }
    }
    // Where tempo or meter change
    const auto change = [&](Tick at, const std::string& text) {
        const float x = axis.xOf(at);
        if (x < -30.0f || x > r.w) return;
        const float w = c.measure(gfx::fonts::tiny, text) + 6.0f;
        c.box({x + 20.0f, r.h - 11.0f, w, 10.0f}, t.raised, 3.0f);
        c.text(gfx::fonts::tiny, x + 23.0f, base, text, t.textDim);
    };
    for (std::size_t i = 1; i < p.meters.size(); ++i) change(p.meters[i].pos, std::to_string(p.meters[i].num) + "/" + std::to_string(p.meters[i].den));
    for (std::size_t i = 1; i < p.tempo.size(); ++i) change(p.tempo[i].pos, juce::String(p.tempo[i].bpm, std::abs(p.tempo[i].bpm - std::round(p.tempo[i].bpm)) < 0.005 ? 0 : 1).toStdString());

    // The pointer over the timeline, and what is dropped there
    if (stage_.pointerAt && !transport.playing) {
        const float x = axis.xOf(*stage_.pointerAt);
        c.rect({x, kLoop, thin, r.h - kLoop}, t.textDim.fade(0.6f));
    }
    if (stage_.dropAt) c.rect({axis.xOf(*stage_.dropAt) - 0.5f, 0.0f, 2.0f, r.h}, t.accent);

    // The head of the playhead
    const float x = axis.xOf(transport.tick);
    if (x > -8.0f && x < r.w + 8.0f) {
        const Color color = transport.recording && transport.playing ? t.record : t.playhead;
        c.setSnap(false);
        c.shadow({x - 5.0f, kLoop + 1.0f, 11.0f, 10.0f}, 3.0f, 4.0f, t.shadow);
        c.box({x - 5.0f, kLoop, 11.0f, 10.0f}, color, 3.0f);
        c.rect({x - 0.25f, kLoop + 3.0f, 1.5f, 4.0f}, t.textOnAccent.fade(0.55f));
        c.setSnap(true);
    }
}

}  // namespace bitlody::ui::arrange
