#include "ui/pianoroll/RollRuler.h"

#include "core/Edit.h"
#include "music/Harmony.h"
#include "ui/pianoroll/Navigate.h"
#include "ui/song/DragItems.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::ui::roll {

namespace {
constexpr float kLoopRow = 6.0f;                // the upper edge of the numbers belongs to the loop
constexpr std::size_t kMostNotes = 20000;       // for chord names; more would be felt
}  // namespace

RollRuler::RollRuler(UiContext& context, Roll& roll) : View(context), roll_(roll) {
    id = "roll.ruler";
    chordsOn_ = ui.session.settings().get<bool>("roll.chordNames", true);
}

void RollRuler::setChords(bool on) {
    chordsOn_ = on;
    stale_ = true;
    ui.session.settings().set("roll.chordNames", on);
}

// ------------------------------------------------------------------------------------------ chords
void RollRuler::songChanged(const ProjectDiff* diff) {
    foreign_ = foreign_ || (grouped_ && !applying_);
    // Turning a knob does not change the harmony.
    if (diff != nullptr && diff->notes.empty() && diff->clipsAdded.empty() && diff->clipsRemoved.empty() && diff->clipsChanged.empty() && diff->tracksAdded.empty() && diff->tracksRemoved.empty() && diff->tracksChanged.empty() && !diff->keyChanged && !diff->metersChanged) return;
    stale_ = true;
    quiet_ = 0.0;
    requestFrame();
}

void RollRuler::readChords() {
    stale_ = false;
    chords_.clear();
    const Clip* clip = roll_.clip();
    if (clip == nullptr || !showsChords()) return;
    // Everything that is heard in the bars of the clip, counted from the first of them.
    const TempoMap& tempo = roll_.tempo();
    const Tick zero = tempo.barStart(tempo.barIndexAt(clip->start)), last = clip->end();
    std::vector<Note> notes;
    for (const auto& track : roll_.song().tracks) {
        if (track->type != TrackType::instrument || track->mute || track->clips.empty() || playsDrums(*track)) continue;
        for (const auto& other : track->clips) {
            if (other->start >= last) break;
            if (other->end() <= zero || other->muted || other->type != ClipType::midi) continue;
            visitClipNotes(*other, [&](const Note& n, Tick start, Tick length) {
                if (n.muted || start < zero || start >= last || notes.size() > kMostNotes) return;
                notes.push_back(n);
                notes.back().start = start - zero;
                notes.back().length = length;
            });
        }
    }
    if (notes.empty() || notes.size() > kMostNotes) return;
    std::sort(notes.begin(), notes.end(), noteOrder);
    const auto progression = music::recogniseProgression(notes, clip->end() - zero, roll_.song().key, tempo.meterAt(zero));
    for (const auto& span : progression.chords) {
        if (span.silent()) continue;
        const Tick start = std::max(clip->start, zero + span.start), end = std::min(clip->end(), zero + span.end());
        if (end <= start) continue;
        if (!chords_.empty() && chords_.back().text == span.chord.name && chords_.back().end == start) chords_.back().end = end;
        else chords_.push_back({start, end, span.chord.name});
    }
}

const RollRuler::Name* RollRuler::chordAt(float x) const {
    const double tick = roll_.time.toContent(x);
    for (const auto& c : chords_)
        if (tick >= static_cast<double>(c.start) && tick < static_cast<double>(c.end)) return &c;
    return nullptr;
}

void RollRuler::tick(double dt) {
    if (scrollAtEdges(dt)) requestFrame();
    if (!stale_ || roll_.stroke != nullptr || grouped_) return;
    // Not in the middle of a row of changes; at once when there are no names yet.
    quiet_ += dt;
    if (quiet_ > 0.25 || chords_.empty()) readChords();
    requestFrame();
}

// ----------------------------------------------------------------------------------------- picture
void RollRuler::draw(Canvas& c) {
    const Theme& t = theme();
    const TempoMap& tempo = roll_.tempo();
    const RectF r{0.0f, 0.0f, area().w, static_cast<float>(kHeight)};
    const auto x = [&](Tick tick) { return roll_.time.toView(static_cast<double>(tick)); };
    c.box(r, t.inset, 4.0f);
    const gfx::ScopedClip clip(c, r);

    // The clip along the lower edge.
    if (roll_.clip() != nullptr) {
        const ClipFrame& f = roll_.frame();
        const Color color = t.track(roll_.colorIndex()).base;
        const float left = std::max(-4.0f, x(f.start)), right = std::min(r.w + 4.0f, x(f.end));
        if (right > left) c.rect({left, r.h - 2.0f, right - left, 2.0f}, color.withAlpha(0.75f));
        if (f.loops)
            for (int k = std::max(1, f.passAt(static_cast<Tick>(roll_.time.start()))); k < f.passes(); ++k) {
                const float at = x(f.base(k));
                if (at > r.w) break;
                if (k == 1) c.box({at - 3.5f, r.h - 7.0f, 7.0f, 7.0f}, color.lighter(over_ == Part::passEnd ? 0.3f : 0.0f), 2.0f);
                else c.rect({at - 0.5f, r.h - 6.0f, 1.0f, 6.0f}, color.withAlpha(0.8f));
            }
        c.box({x(f.end) - 5.0f, r.h - 7.0f, 5.0f, 7.0f}, color.lighter(over_ == Part::clipEnd ? 0.3f : 0.0f), 2.0f);
    }

    const LoopRange& loop = roll_.song().loop;
    if (loop.end > loop.start) {
        const float left = x(loop.start), right = x(loop.end);
        const bool lit = over_ == Part::loopMiddle || over_ == Part::loopStart || over_ == Part::loopEnd;
        c.box({left, 0.0f, right - left, 3.5f}, (loop.enabled ? t.loop : t.textFaint).withAlpha(loop.enabled ? 1.0f : 0.4f).lighter(lit ? 0.15f : 0.0f), 1.5f);
    }

    const double scale = roll_.time.scale();
    const Tick from = static_cast<Tick>(roll_.time.start()), to = static_cast<Tick>(roll_.time.end());
    int bar = tempo.barIndexAt(std::max<Tick>(0, from)), every = 1;
    while (static_cast<double>(tempo.barLengthAt(from)) * scale * every < 26.0) every *= 2;
    for (bar -= bar % every;; bar += every) {
        const Tick start = tempo.barStart(bar);
        if (start > to) break;
        c.text(gfx::fonts::tiny, x(start) + 4.0f, 13.0f, std::to_string(bar + 1), t.text);
        const Tick beat = kTicksPerBeat * 4 / std::max(1, tempo.meterAt(start).den);
        if (every > 1 || static_cast<double>(beat) * scale < 34.0) continue;
        const Tick end = tempo.barStart(bar + 1);
        int number = 2;
        for (Tick at = start + beat; at < end && at <= to; at += beat, ++number) c.text(gfx::fonts::tiny, x(at) + 4.0f, 13.0f, std::to_string(bar + 1) + "." + std::to_string(number), t.textFaint);
    }

    const float head = roll_.time.toView(roll_.transport.tick);
    if (head > -6.0f && head < r.w + 6.0f) {
        const Color color = roll_.transport.recording ? t.record : t.playhead;
        c.setSnap(false);
        c.box({head - 4.5f, 5.0f, 9.0f, 9.0f}, color, 3.0f);
        c.rect({head - 0.75f, 11.0f, 1.5f, 7.0f}, color);
        c.setSnap(true);
    }
    if (!showsChords()) return;

    c.popClip();
    c.pushClip(area());
    const float y = static_cast<float>(kHeight) + 1.0f, h = static_cast<float>(kChordHeight) - 2.0f;
    const Name* hovered = over_ == Part::chord ? chordAt(overX_) : nullptr;
    for (const auto& name : chords_) {
        const float left = x(name.start), right = x(name.end);
        if (right < 0.0f) continue;
        if (left > r.w) break;
        const RectF b{left + 1.0f, y, right - left - 2.0f, h};
        if (b.w < 6.0f) continue;
        const bool on = roll_.transport.playing && roll_.transport.tick >= static_cast<double>(name.start) && roll_.transport.tick < static_cast<double>(name.end);
        c.box(b, t.raised.withAlpha(&name == hovered ? 0.9f : on ? 0.8f : 0.42f), 3.0f);
        // The name stays in sight while its chord does.
        const float text = std::max(b.x, 0.0f);
        if (b.right() - text > 14.0f) c.textIn(gfx::fonts::tiny, {text + 5.0f, y, b.right() - text - 7.0f, h}, name.text, on ? t.accent : t.textDim);
    }
}

// ------------------------------------------------------------------------------------------- mouse
RollRuler::Part RollRuler::partAt(float x, float y) const {
    if (y >= static_cast<float>(kHeight)) return chordAt(x) != nullptr ? Part::chord : Part::none;
    const auto nearby = [&](Tick tick, float out) { return std::abs(x - roll_.time.toView(static_cast<double>(tick))) <= out; };
    if (roll_.clip() != nullptr && y > static_cast<float>(kHeight) - 9.0f) {
        if (nearby(roll_.frame().end, 5.0f)) return Part::clipEnd;
        if (roll_.frame().loops && roll_.frame().passes() > 1 && nearby(roll_.frame().base(1), 5.0f)) return Part::passEnd;
    }
    if (y >= kLoopRow) return Part::numbers;
    const LoopRange& loop = roll_.song().loop;
    if (nearby(loop.start, 4.0f)) return Part::loopStart;
    if (nearby(loop.end, 4.0f)) return Part::loopEnd;
    const double tick = roll_.time.toContent(x);
    return tick > static_cast<double>(loop.start) && tick < static_cast<double>(loop.end) ? Part::loopMiddle : Part::loopEmpty;
}

void RollRuler::updateCursor(Part part) {
    using Cursor = juce::MouseCursor;
    const bool edge = part == Part::loopStart || part == Part::loopEnd || part == Part::clipEnd || part == Part::passEnd;
    setMouseCursor(edge ? Cursor::LeftRightResizeCursor : part == Part::loopEmpty ? Cursor::CrosshairCursor : part == Part::chord ? Cursor::PointingHandCursor : Cursor::NormalCursor);
}

void RollRuler::mouseMove(const juce::MouseEvent& e) {
    const Part part = partAt(mouseX(e), mouseY(e));
    if (part != over_ || part == Part::chord) requestFrame();
    over_ = part;
    overX_ = mouseX(e);
    updateCursor(part);
}

void RollRuler::mouseExit(const juce::MouseEvent& e) {
    over_ = Part::none;
    View::mouseExit(e);
}

Tick RollRuler::snapped(double tick, juce::ModifierKeys mods) const {
    const Tick at = std::max<Tick>(0, static_cast<Tick>(std::llround(tick)));
    return roll_.snaps(mods) ? roll_.grid.nearest(roll_.tempo(), at) : at;
}

void RollRuler::setLoop(Tick from, Tick to, bool on) {
    if (to < from) std::swap(from, to);
    // The loop belongs to the session: it is not undone.
    (void)ui.doc().edit(EditInfo(ui.tr("Set loop", "设置循环"), Actor::user(), {}, false), [&](Project& p) -> Result<void> {
        p.loop.start = from;
        p.loop.end = std::max(to, from + 1);
        p.loop.enabled = on;
        return {};
    });
}

void RollRuler::mouseDown(const juce::MouseEvent& e) {
    takeFocus();
    if (cancelDrag()) return;                   // the other mouse button
    part_ = partAt(mouseX(e), mouseY(e));
    pressTick_ = roll_.time.toContent(mouseX(e));
    pressScale_ = roll_.time.scale();
    pressLoop_ = roll_.song().loop;
    if (e.mods.isPopupMenu()) {
        if (onMenu) onMenu(mouseX(e), mouseY(e), snapped(pressTick_, e.mods));
        return;
    }
    drag_.begin(e);
    switch (part_) {
        case Part::none: return;
        case Part::chord:
            if (const Name* chord = chordAt(mouseX(e))) {
                std::vector<NoteId> ids = e.mods.isShiftDown() || e.mods.isCommandDown() ? roll_.selection() : std::vector<NoteId>{};
                roll_.visit(static_cast<double>(chord->start), static_cast<double>(chord->end), [&](const Shown& s) {
                    if (s.start >= chord->start) ids.push_back(s.note->id);
                });
                roll_.select(std::move(ids));
            }
            return;
        case Part::numbers:
            if (e.getNumberOfClicks() == 2) {                   // from here
                ui.engine().playFrom(snapped(pressTick_, e.mods));
                return;
            }
            ui.engine().setPosition(snapped(pressTick_, e.mods));
            mode_ = Drag::open;
            break;
        case Part::clipEnd:
        case Part::passEnd: mode_ = Drag::clip; break;
        case Part::loopEmpty:
        case Part::loopStart:
        case Part::loopEnd:
        case Part::loopMiddle: mode_ = Drag::loop; break;
    }
    roll_.gripped = true;
}

void RollRuler::mouseDrag(const juce::MouseEvent& e) {
    requestFrame();
    if (mode_ == Drag::none || !drag_.update(e)) return;
    drag(mouseX(e), drag_.mods());
}

void RollRuler::drag(float x, juce::ModifierKeys mods) {
    const double tick = roll_.time.toContent(x);
    if (mode_ == Drag::open) mode_ = std::abs(drag_.dy()) > std::abs(drag_.dx()) * 1.5f ? Drag::zoom : Drag::locate;     // the first way decides
    if (mode_ == Drag::locate) {
        ui.engine().setPosition(snapped(tick, mods));
    } else if (mode_ == Drag::zoom) {
        const double wanted = pressScale_ * std::pow(2.0, static_cast<double>(drag_.dy()) / 60.0);
        roll_.time.zoomAt(wanted / roll_.time.targetScale(), drag_.startX(), false);
        roll_.followPaused = roll_.transport.playing;
    } else if (mode_ == Drag::loop) {
        const double by = tick - pressTick_;
        const Tick length = pressLoop_.end - pressLoop_.start;
        if (part_ == Part::loopEmpty) {
            const Tick a = snapped(pressTick_, mods), b = snapped(tick, mods);
            if (a != b) setLoop(a, b, true);
        } else if (part_ == Part::loopStart) {
            setLoop(std::min(snapped(static_cast<double>(pressLoop_.start) + by, mods), pressLoop_.end - 1), pressLoop_.end, pressLoop_.enabled);
        } else if (part_ == Part::loopEnd) {
            setLoop(pressLoop_.start, std::max(snapped(static_cast<double>(pressLoop_.end) + by, mods), pressLoop_.start + 1), pressLoop_.enabled);
        } else {
            const Tick start = snapped(static_cast<double>(pressLoop_.start) + by, mods);
            setLoop(start, start + length, pressLoop_.enabled);
        }
    } else if (mode_ == Drag::clip && roll_.clip() != nullptr) {
        const Tick at = snapped(tick, mods);
        const ClipId id = roll_.clipId();
        const ClipFrame f = roll_.frame();
        if (part_ == Part::clipEnd) {
            const Tick end = std::clamp(at, f.start + edit::kShortest, roll_.room());
            changeClip(ui.tr("Resize clip", "调整片段长度"), [&](Project& p) { (void)edit::resizeClip(p, id, edit::Edge::end, end); });
        } else {
            const Tick length = std::max<Tick>(roll_.grid.step(), at - f.origin);
            changeClip(ui.tr("Change clip loop", "调整片段循环"), [&](Project& p) { (void)edit::setClipLoop(p, id, true, length); });
        }
        roll_.markLine(at);
    }
}

void RollRuler::changeClip(const std::string& label, const std::function<void(Project&)>& change) {
    Document& doc = ui.doc();
    if (!grouped_) {
        pressSong_ = doc.snapshot();
        doc.beginGroup(EditInfo(label));
        grouped_ = true;
        foreign_ = false;
    }
    applying_ = true;
    (void)doc.edit(EditInfo(label), [&](Project& p) -> Result<void> {
        change(p);
        return {};
    });
    applying_ = false;
}

void RollRuler::endDrag() {
    mode_ = Drag::none;
    drag_.cancel();
    pressSong_ = nullptr;
    grouped_ = false;
    roll_.gripped = false;
    requestFrame();
}

bool RollRuler::cancelDrag() {
    if (mode_ == Drag::none) return false;
    if (mode_ == Drag::loop && drag_.dragging()) setLoop(pressLoop_.start, pressLoop_.end, pressLoop_.enabled);
    if (grouped_ && !foreign_) {
        applying_ = true;
        ui.doc().cancelGroup();
        applying_ = false;
    } else if (grouped_) {
        // Something else was changed in the meantime and stays: put back only the clip.
        const ClipId id = roll_.clipId();
        if (const Clip* before = pressSong_->findClip(id))
            changeClip(ui.tr("Resize clip", "调整片段长度"), [&](Project& p) {
                Clip* c = p.editClip(id);
                if (c == nullptr) return;
                c->length = before->length;
                c->loop = before->loop;
                c->loopLength = before->loopLength;
            });
        ui.doc().endGroup();
    }
    endDrag();
    return true;
}

void RollRuler::abandonDrag() {
    if (grouped_ && ui.doc().inGroup()) ui.doc().endGroup();
    endDrag();
}

void RollRuler::mouseUp(const juce::MouseEvent& e) {
    View::mouseUp(e);
    if (mode_ == Drag::none) return;
    const bool dragged = drag_.finish(e);
    if (mode_ == Drag::loop && !dragged && part_ == Part::loopMiddle) setLoop(pressLoop_.start, pressLoop_.end, !pressLoop_.enabled);
    if (grouped_) ui.doc().endGroup();
    endDrag();
}

// Dragged to the edge the picture goes on by itself.
bool RollRuler::scrollAtEdges(double dt) {
    if (!drag_.dragging() || (mode_ != Drag::locate && mode_ != Drag::loop && mode_ != Drag::clip)) return false;
    const double by = edgeSpeed(drag_.x(), drag_.startX(), area().w) * dt, before = roll_.time.start();
    if (by == 0.0) return false;
    roll_.time.scrollBy(by, false);
    if (roll_.time.start() != before) drag(drag_.x(), drag_.mods());
    return true;
}

void RollRuler::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    // Nothing goes up and down here, so the wheel zooms.
    navigate(roll_, mouseX(e), 0.0f, e.mods.isShiftDown() ? e.mods : e.mods.withFlags(juce::ModifierKeys::commandModifier), wheel);
}

void RollRuler::mouseMagnify(const juce::MouseEvent& e, float factor) { pinch(roll_, mouseX(e), 0.0f, {}, factor); }

std::string RollRuler::hintText() {
    const std::string at = barBeat(roll_.song(), std::max<Tick>(0, static_cast<Tick>(roll_.time.toContent(overX_))));
    switch (mode_ == Drag::none ? over_ : part_) {
        case Part::loopEmpty: return ui.tr("Drag to loop a part of the song", "拖动画出歌曲的循环区");
        case Part::loopStart:
        case Part::loopEnd: return ui.tr("Drag to move the end of the loop", "拖动改变循环的端点");
        case Part::loopMiddle: return ui.tr("Loop · Drag to move · Click switches it on and off", "循环区 · 拖动平移 · 点击开关");
        case Part::clipEnd: return ui.tr("Drag to make the clip longer or shorter", "拖动改变片段长度");
        case Part::passEnd: return ui.tr("Drag to change how much of the clip repeats", "拖动改变片段循环的长度");
        case Part::chord:
            if (const Name* c = chordAt(overX_)) return c->text + ui.tr(" · Click selects its notes", " · 点击选中它的音符");
            return {};
        default: return at + ui.tr(" · Click to locate · Drag up and down to zoom · Double-click plays from here", " · 点击定位 · 上下拖动缩放 · 双击从这里播放");
    }
}

}  // namespace bitlody::ui::roll
