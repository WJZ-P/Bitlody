#include "ui/pianoroll/Lanes.h"

#include "core/Edit.h"
#include "ui/controls/Paint.h"
#include "ui/pianoroll/Backdrop.h"
#include "ui/pianoroll/Gestures.h"
#include "ui/pianoroll/Navigate.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <utility>

namespace bitlody::ui::roll {

namespace {

constexpr float kAbove = 8.0f, kBelow = 4.0f;           // room above the highest and below the lowest value
constexpr double kReach = 4.0;                          // units around a stem that still mean it
constexpr const char* kShapeIcons[] = {"pencil-simple", "line-segment", "bezier-curve"};

float normal(LaneKind kind, double value) noexcept { return static_cast<float>((value - kind.low()) / (kind.high() - kind.low())); }

}  // namespace

// ------------------------------------------------------------------------------------------- lane
Lane::Lane(UiContext& context, Roll& roll, LaneKind what, int margin) : View(context), kind(what), roll_(roll), margin_(margin) { id = "roll.lane"; }

Lane::~Lane() = default;

float Lane::yOf(double value) const noexcept { return area().h - kBelow - (area().h - kAbove - kBelow) * std::clamp(normal(kind, value), 0.0f, 1.0f); }

Lane::Spot Lane::spotAt(float x, float y) const {
    const double t = std::clamp(static_cast<double>((area().h - kBelow - y) / std::max(1.0f, area().h - kAbove - kBelow)), 0.0, 1.0);
    return {roll_.time.toContent(x - static_cast<float>(margin_)), kind.low() + t * (kind.high() - kind.low())};
}

double Lane::curve(double t) const noexcept { return shape == LaneShape::curve ? (keys_.isShiftDown() ? 1.0 - (1.0 - t) * (1.0 - t) : t * t) : t; }

RectF Lane::shapeButton(int index) const noexcept { return {5.0f + 17.0f * static_cast<float>(index), area().h - 21.0f, 17.0f, 17.0f}; }

int Lane::shapeAt(float x, float y) const {
    if (area().h < 46.0f) return -1;
    for (int i = 0; i < 3; ++i)
        if (shapeButton(i).contains(x, y)) return i;
    return -1;
}

// ----------------------------------------------------------------------------------------- picture
void Lane::draw(Canvas& c) {
    const RectF r = body();
    c.box(r, theme().inset, 4.0f);
    {
        const gfx::ScopedClip clip(c, r);
        drawGridLines(c, theme(), roll_, r, 0.55f);
        if (kind.isCentred()) c.rect({r.x, yOf((kind.low() + kind.high() + 1) / 2) - 0.5f, r.w, 1.0f}, theme().lineSoft);
        if (kind.ofNotes()) drawNotes(c, r);
        else drawControls(c, r);
        drawClipEdges(c, theme(), roll_, r);
        drawPending(c);
        drawPlayhead(c, theme(), roll_, r);
    }
    drawTitle(c);
}

void Lane::drawTitle(Canvas& c) const {
    const bool lit = over_ && x_ < static_cast<float>(margin_), menu = ui.overlay != nullptr && ui.overlay->isOpenFor(*this);
    const RectF name{2.0f, 3.0f, static_cast<float>(margin_) - 5.0f, 18.0f};
    if ((lit && name.contains(x_, y_)) || menu) c.box(name, theme().raisedHover.withAlpha(0.6f), 4.0f);
    // A long name takes the room of the arrow, until the pointer comes.
    const std::string text = kind.title(ui.chinese);
    const bool arrow = lit || menu || c.measure(gfx::fonts::small, text) <= name.w - 20.0f;
    c.textIn(gfx::fonts::small, {5.0f, name.y, name.w - (arrow ? 16.0f : 3.0f), name.h}, text, lit || menu ? theme().text : theme().textDim);
    if (arrow) c.iconIn("caret-down", {name.right() - 13.0f, name.y, 12.0f, name.h}, 9.0f, lit || menu ? theme().text : theme().textFaint);
    if (area().h < 46.0f) return;
    for (int i = 0; i < 3; ++i) {
        const RectF b = shapeButton(i);
        const bool on = static_cast<int>(shape) == i, hot = lit && b.contains(x_, y_);
        if (on || hot) c.box(b.inset(0.5f), on ? theme().raised : theme().raisedHover.withAlpha(0.5f), 3.5f);
        c.iconIn(kShapeIcons[i], b, 11.0f, on ? theme().accent : hot ? theme().text : theme().textFaint);
    }
}

void Lane::drawNotes(Canvas& c, RectF r) const {
    const Color base = theme().track(roll_.colorIndex()).base;
    const double scale = roll_.time.scale();
    const bool tight = static_cast<double>(kTicks16th) * scale < 7.0, dice = kind.id == LaneKind::chance;
    const float stem = tight ? 1.5f : 2.5f, dot = tight ? 2.2f : 3.6f, bottom = r.h - kBelow;
    const auto draw = [&](const Shown& s, bool selected) {
        const int value = selected && joint_ && joint_->revision == ui.doc().revision() ? joint_->value : valueOf(*s.note);
        const float x = r.x + roll_.time.toView(static_cast<double>(s.start)) + (tight ? 1.0f : 3.0f), y = yOf(value);
        const float strength = (s.heard ? 1.0f : 0.4f) * (s.note->muted ? 0.4f : 1.0f);
        const bool hot = s.note->id == roll_.hovered;
        const Color color = (selected ? theme().text : hot ? base.lighter(0.35f) : base).fade(strength);
        c.box({x - stem * 0.5f, y, stem, std::max(1.0f, bottom - y)}, color.fade(0.65f), stem * 0.5f);
        const float size = hot ? dot + 0.8f : dot;
        if (dice) c.box({x - size, y - size, size * 2.0f, size * 2.0f}, color, 1.5f);
        else c.circle(x, y, size, color);
    };
    const double from = roll_.time.start() - 8.0 / scale, to = roll_.time.end() + 8.0 / scale;
    const bool any = !roll_.selection().empty();
    roll_.visit(from, to, [&](const Shown& s) {
        if (!any || !roll_.isSelected(s.note->id)) draw(s, false);
    });
    if (any)
        roll_.visit(from, to, [&](const Shown& s) {
            if (roll_.isSelected(s.note->id)) draw(s, true);
        });
    if (!dice && roll_.jointSelection())
        for (const auto& part : roll_.participants())
            if (part.clip != roll_.clip()) Roll::visitPart(part, from, to, [&](const Shown& s) {
                if (roll_.isSelected(part.clip->id, s.note->id)) draw(s, true);
            });
}

void Lane::drawControls(Canvas& c, RectF r) const {
    if (roll_.clip() == nullptr) return;
    const auto& controls = roll_.clip()->midi->controls;
    const ClipFrame& f = roll_.frame();
    const Color base = theme().track(roll_.colorIndex()).base;
    const float zero = kind.isCentred() ? yOf((kind.low() + kind.high() + 1) / 2) : r.h - kBelow;
    const bool any = std::any_of(controls.begin(), controls.end(), [&](const ControlPoint& p) { return p.kind == kind.id; });
    if (!any) {
        for (float x = r.x + 4.0f; x < r.right(); x += 9.0f) c.rect({x, yOf(kind.usual()) - 0.5f, 5.0f, 1.0f}, theme().textFaint.withAlpha(0.5f));
        if (over_ && x_ >= static_cast<float>(margin_) && r.h > 44.0f && !stroke_) c.textIn(gfx::fonts::small, r, ui.tr("Drag here to draw", "在这里拖动来画"), theme().textFaint, Align::center);
        return;
    }
    for (int pass = f.loops ? f.passAt(static_cast<Tick>(roll_.time.start())) : 0; pass < f.passes(); ++pass) {
        const float start = r.x + roll_.time.toView(static_cast<double>(f.base(pass))), end = std::min(r.right(), r.x + roll_.time.toView(static_cast<double>(f.base(pass) + f.span)));
        if (start > r.right()) break;
        const float right = f.loops ? end : r.right();
        float x = std::max(r.x, start), y = yOf(kind.usual());
        bool set = false;                               // before the first value nothing is known
        const auto level = [&](float to) {
            const float a = std::max(x, r.x), b = std::min(to, right);
            if (b <= a) return;
            const float top = std::min(y, zero), tall = std::abs(zero - y);
            c.rect({a, top, b - a, tall}, base.withAlpha(set ? 0.24f : 0.08f));
            c.rect({a, y - 0.75f, b - a, 1.5f}, base.withAlpha(set ? 1.0f : 0.35f));
        };
        for (const auto& p : controls) {
            if (p.kind != kind.id) continue;
            if (f.loops && p.pos >= f.span) break;
            const float at = r.x + roll_.time.toView(static_cast<double>(f.toSong(p.pos, pass)));
            const float next = yOf(p.value);
            if (at - x < 0.75f && at > r.x && set) {    // several in one pixel: the last one counts
                y = next;
                continue;
            }
            level(at);
            if (at > r.x && at < right) c.rect({at - 0.75f, std::min(y, next), 1.5f, std::abs(next - y)}, base.withAlpha(0.8f));
            x = at;
            y = next;
            set = true;
            if (at > right) break;
        }
        level(right);
    }
}

void Lane::drawPending(Canvas& c) const {
    if (!stroke_ || !dragged_ || !line_) return;
    const float left = static_cast<float>(margin_), x0 = left + roll_.time.toView(press_.tick), x1 = left + roll_.time.toView(last_.tick);
    float px = x0, py = yOf(press_.value);
    for (int i = 1; i <= 24; ++i) {
        const double t = i / 24.0;
        const float x = x0 + (x1 - x0) * static_cast<float>(t), y = yOf(press_.value + (last_.value - press_.value) * curve(t));
        c.line(px, py, x, y, theme().accent, 1.5f);
        px = x;
        py = y;
    }
    c.circle(x0, yOf(press_.value), 3.0f, theme().accent);
    c.circle(x1, yOf(last_.value), 3.0f, theme().accent);
}

// ------------------------------------------------------------------------------------------ values
std::vector<NoteId> Lane::notesNear(double from, double to) const {
    const double reach = kReach / roll_.time.scale();
    const bool selectedOnly = roll_.selection().size() > 1;
    std::vector<NoteId> out;
    const Note* covering = nullptr;
    Tick column = -1;                                   // a single selected note is meant alone in its chord
    roll_.visit(from - reach, to + reach, [&](const Shown& s) {
        const bool selected = roll_.isSelected(s.note->id);
        if (selectedOnly && !selected) return;
        if (static_cast<double>(s.start) >= from - reach && static_cast<double>(s.start) <= to + reach) {
            out.push_back(s.note->id);
            if (selected && !selectedOnly) column = s.note->start;
        } else if (static_cast<double>(s.start) < from && static_cast<double>(s.end()) > from && (covering == nullptr || s.note->start > covering->start || (s.note->start == covering->start && (selected || !roll_.isSelected(covering->id))))) {
            covering = s.note;
        }
    });
    if (column >= 0) out.erase(std::remove_if(out.begin(), out.end(), [&](NoteId id) {
        const Note* n = roll_.find(id);
        return n != nullptr && n->start == column && !roll_.isSelected(id);
    }), out.end());
    if (out.empty() && covering != nullptr && to - from < 2.0 * reach) {
        // The pointer is between two stems: the note that sounds there is meant, with its chord.
        const Tick start = covering->start;
        for (const auto& n : roll_.notes())
            if (n.start == start && (roll_.selection().empty() || roll_.isSelected(covering->id) == roll_.isSelected(n.id)) && (!selectedOnly || roll_.isSelected(n.id))) out.push_back(n.id);
    }
    return out;
}

int Lane::controlAt(double songTick) const {
    int value = kind.usual();
    if (roll_.clip() == nullptr) return value;
    const Tick at = roll_.frame().toContent(static_cast<Tick>(songTick));
    for (const auto& p : roll_.clip()->midi->controls) {
        if (p.pos > at) break;
        if (p.kind == kind.id) value = p.value;
    }
    return value;
}

void Lane::showValue(float x, int value) {
    if (ui.overlay == nullptr) return;
    const float at = std::clamp(x, static_cast<float>(margin_), area().w);
    ui.overlay->showValue(*this, {at - 1.0f, yOf(value) - 6.0f, 2.0f, 12.0f}, kind.valueText(value));
    bubble_ = 0.5;
}

// ------------------------------------------------------------------------------------------ mouse
void Lane::mouseMove(const juce::MouseEvent& e) {
    x_ = mouseX(e);
    y_ = mouseY(e);
    over_ = true;
    keys_ = e.mods;
    const bool title = x_ < static_cast<float>(margin_);
    setMouseCursor(title ? juce::MouseCursor::NormalCursor : juce::MouseCursor::CrosshairCursor);
    NoteId hovered;
    if (!title && kind.ofNotes())
        if (const auto nearby = notesNear(spotAt(x_, y_).tick, spotAt(x_, y_).tick); !nearby.empty()) hovered = nearby.back();
    roll_.hovered = hovered;
    requestFrame();
}

void Lane::mouseExit(const juce::MouseEvent& e) {
    over_ = false;
    roll_.hovered = {};
    View::mouseExit(e);
}

void Lane::mouseDown(const juce::MouseEvent& e) {
    takeFocus();
    if (cancelDrag()) return;
    x_ = mouseX(e);
    y_ = mouseY(e);
    keys_ = e.mods;
    requestFrame();
    if (x_ < static_cast<float>(margin_) || (e.mods.isPopupMenu() && kind.ofNotes())) {
        const int index = shapeAt(x_, y_);
        if (index >= 0 && !e.mods.isPopupMenu()) {
            shape = static_cast<LaneShape>(index);
            if (onChanged) onChanged();
        } else if (makeMenu && ui.overlay != nullptr) {
            if (x_ < static_cast<float>(margin_)) ui.overlay->showMenu(makeMenu(), *this, {2.0f, 3.0f, static_cast<float>(margin_) - 5.0f, 18.0f});
            else ui.overlay->showContextMenu(makeMenu(), *this, x_, y_);
        }
        return;
    }
    if (roll_.clip() == nullptr) return;
    if (kind.ofNotes() && roll_.jointSelection()) {
        if (kind.id != LaneKind::velocity) {
            if (ui.overlay) ui.overlay->toast(ui.tr("Select notes in one clip to change probability.", "请先选中单个片段中的音符再调整概率。"));
            return;
        }
        // Set one level for the entire selection. Keep it as a preview until mouse up.
        buttons_ = e.mods.withOnlyMouseButtons();
        const int value = e.mods.isAltDown() ? kind.usual() : static_cast<int>(std::lround(spotAt(x_, y_).value));
        joint_ = JointVelocity{ui.doc().revision(), ui.editor().notesByClip(), value};
        roll_.gripped = true;
        showValue(x_, value);
        return;
    }
    drag_.begin(e);
    buttons_ = e.mods.withOnlyMouseButtons();
    press_ = last_ = spotAt(x_, y_);
    pass_ = roll_.frame().passAt(static_cast<Tick>(press_.tick));
    dragged_ = line_ = false;
    erasing_ = e.mods.isPopupMenu();
    values_.clear();
    points_.clear();
    const std::string label = kind.id == LaneKind::velocity ? ui.tr("Change velocity", "调整力度") : kind.id == LaneKind::chance ? ui.tr("Change chance", "调整概率") : erasing_ ? (ui.chinese ? "擦除" + kind.name(true) : "Erase " + kind.name(false)) : (ui.chinese ? "画" + kind.name(true) : "Draw " + kind.name(false));
    stroke_ = std::make_unique<Stroke>(roll_, label);
    roll_.gripped = true;
    // The pencil works at once; a line, and putting back with Alt, become clear only later.
    if (shape == LaneShape::free && !e.mods.isAltDown() && !erasing_) move(x_, y_, e.mods);
}

void Lane::mouseDrag(const juce::MouseEvent& e) {
    requestFrame();
    if (!isBusy()) return;
    if (e.mods.withOnlyMouseButtons() != buttons_) {
        cancelDrag();
        return;
    }
    x_ = mouseX(e);
    y_ = mouseY(e);
    keys_ = e.mods;
    if (joint_) {
        joint_->value = static_cast<int>(std::lround(spotAt(x_, y_).value));
        showValue(x_, joint_->value);
        return;
    }
    if (!drag_.update(e)) return;
    dragged_ = true;
    move(x_, y_, e.mods);
}

void Lane::move(float x, float y, juce::ModifierKeys mods) {
    keys_ = mods;
    const Spot now = spotAt(x, y);
    line_ = !erasing_ && (shape != LaneShape::free || mods.isAltDown());
    if (kind.ofNotes()) moveNotes(now, mods);
    else moveControls(now, mods);
    last_ = now;
    if (mods.isCommandDown() && !line_) last_.value = press_.value;
}

void Lane::moveNotes(const Spot& now, juce::ModifierKeys mods) {
    const Spot from = line_ ? press_ : last_;
    const double level = mods.isCommandDown() && !line_ ? press_.value : now.value;
    if (line_) values_.clear();
    const double a = std::min(from.tick, now.tick), b = std::max(from.tick, now.tick);
    int shown = static_cast<int>(std::lround(level));
    for (const NoteId id : notesNear(a, b)) {
        const Note* n = stroke_->find(id);
        if (n == nullptr) continue;
        double value = level;
        if (std::abs(now.tick - from.tick) > 1.0 && !(mods.isCommandDown() && !line_)) {
            // Where on the way the note is: in the pass that is nearest to the pointer.
            const double at = static_cast<double>(roll_.frame().toSong(n->start, roll_.frame().passAt(static_cast<Tick>(now.tick))));
            const double t = std::clamp((at - from.tick) / (now.tick - from.tick), 0.0, 1.0);
            value = from.value + (now.value - from.value) * (line_ ? curve(t) : t);
        }
        values_[id] = std::clamp(static_cast<int>(std::lround(value)), kind.low(), kind.high());
        shown = values_[id];
    }
    showValue(x_, line_ ? static_cast<int>(std::lround(now.value)) : shown);
    applyNotes();
}

void Lane::applyNotes() {
    if (values_.empty() && !stroke_->isOpen()) return;
    stroke_->apply([&](MidiContent& m) {
        for (auto& n : m.notes) {
            const auto it = values_.find(n.id);
            if (it == values_.end()) continue;
            (kind.id == LaneKind::chance ? n.chance : n.velocity) = static_cast<std::uint8_t>(it->second);
        }
        return std::vector<NoteId>{};
    });
}

void Lane::moveControls(const Spot& now, juce::ModifierKeys mods) {
    const ClipFrame& f = stroke_->frame();
    // As fine as can be seen: about three units, on whole steps, so that lines drawn twice do not pile up.
    const Tick grain = std::clamp<Tick>(static_cast<Tick>(std::lround(3.0 / roll_.time.scale())), 10, 240);
    const auto content = [&](double song) { return std::clamp<Tick>(static_cast<Tick>(std::llround(song)) - f.base(pass_), f.firstContent(), std::max(f.firstContent(), (f.loops ? f.span : roll_.frame().lastContent()) - 1)); };
    const Spot from = line_ ? press_ : last_;
    const double level = mods.isCommandDown() && !line_ ? press_.value : now.value, before = mods.isCommandDown() && !line_ ? press_.value : from.value;
    const Tick a = snapTickDown(content(std::min(from.tick, now.tick)), grain), b = snapTickDown(content(std::max(from.tick, now.tick)), grain);
    if (line_ || (points_.empty() && !erasing_) || (erasing_ && from_ == to_)) {
        points_.clear();
        from_ = a;
        to_ = b + grain;
    }
    from_ = std::max(f.firstContent(), std::min(from_, a));
    to_ = std::max(to_, b + grain);
    if (!erasing_)
        for (Tick at = a; at <= b; at += grain) {
            const double song = static_cast<double>(at + f.base(pass_)), way = now.tick - from.tick;
            const double t = std::abs(way) < 1.0 ? 1.0 : std::clamp((song - from.tick) / way, 0.0, 1.0);
            points_[std::max(at, f.firstContent())] = std::clamp(static_cast<int>(std::lround(before + (level - before) * (line_ ? curve(t) : t))), kind.low(), kind.high());
        }
    if (!erasing_) showValue(x_, static_cast<int>(std::lround(level)));
    applyControls();
}

void Lane::applyControls() {
    stroke_->apply([&](MidiContent& m) {
        std::vector<ControlPoint> points;
        for (const auto& [pos, value] : points_)
            if (points.empty() || points.back().value != value) points.push_back({pos, kind.id, value});
        Tick end = to_;
        if (!erasing_) {
            // Behind the drawn part it goes on as before, if there was anything.
            std::optional<int> after;
            bool exact = false;
            for (const auto& p : m.controls) {
                if (p.pos > to_) break;
                if (p.kind != kind.id) continue;
                after = p.value;
                exact = p.pos == to_;
            }
            if (after && !exact && !points.empty() && points.back().value != *after) points.push_back({end++, kind.id, *after});
        }
        (void)edit::replaceControls(m, kind.id, from_, end, points);
        return std::vector<NoteId>{};
    });
}

void Lane::resetAt(double tick) {
    if (kind.ofNotes()) {
        for (const NoteId id : notesNear(tick, tick)) values_[id] = kind.usual();
        if (values_.empty()) return;
        showValue(x_, kind.usual());
        return applyNotes();
    }
    const Tick song = static_cast<Tick>(tick), line = roll_.grid.down(roll_.tempo(), song);
    from_ = std::max(stroke_->frame().firstContent(), line - stroke_->frame().base(pass_));
    to_ = from_ + (roll_.grid.next(roll_.tempo(), song) - line);
    erasing_ = true;
    applyControls();
}

void Lane::mouseUp(const juce::MouseEvent& e) {
    requestFrame();
    if (joint_) {
        const bool current = joint_->revision == ui.doc().revision() && joint_->notes == ui.editor().notesByClip();
        const int value = joint_->value;
        joint_.reset();
        roll_.gripped = false;
        if (current) ui.run("notes_edit_selection", {{"velocity", value}});
        return;
    }
    if (!stroke_) return;
    drag_.finish(e);
    if (!dragged_ && drag_.mods().isAltDown() && !erasing_) resetAt(press_.tick);
    else if (!dragged_ && !erasing_ && shape != LaneShape::free) move(x_, y_, e.mods.withoutMouseButtons());
    else if (!dragged_ && erasing_) resetAt(press_.tick);
    stroke_->commit();
    if (kind.id == LaneKind::velocity && values_.size() == 1)
        if (const Note* n = roll_.find(values_.begin()->first)) roll_.drawWith(n->length, n->velocity);
    stroke_.reset();
    roll_.gripped = false;
}

bool Lane::cancelDrag() {
    if (!isBusy()) return false;
    if (stroke_) stroke_->cancel();
    joint_.reset();
    stroke_.reset();
    roll_.gripped = false;
    requestFrame();
    return true;
}

void Lane::abandonDrag() {
    if (!isBusy()) return;
    if (stroke_) stroke_->abandon();
    joint_.reset();
    stroke_.reset();
    roll_.gripped = false;
}

void Lane::modifierKeysChanged(const juce::ModifierKeys& mods) {
    if (mods.withoutMouseButtons() == keys_.withoutMouseButtons()) return;
    keys_ = mods;
    if (stroke_ && dragged_) move(x_, y_, mods);
    requestFrame();
}

void Lane::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    const float x = mouseX(e);
    if (!e.mods.isAltDown() || x < static_cast<float>(margin_) || !kind.ofNotes()) {
        navigate(roll_, x - static_cast<float>(margin_), 0.0f, e.mods, wheel);
        return;
    }
    const float notches = wheelNotches(wheel);
    if (isBusy() || wheel.isInertial || notches == 0.0f) return;
    const int by = (notches > 0.0f ? 1 : -1) * std::max(1, static_cast<int>(std::lround(std::abs(notches)))) * (e.mods.isShiftDown() ? 1 : 5);
    if (roll_.jointSelection()) {
        if (kind.id == LaneKind::velocity) ui.run("notes_edit_selection", {{"velocity_delta", std::clamp(by, -126, 126)}});
        return;
    }
    const double tick = spotAt(x, 0.0f).tick;
    const auto which = notesNear(tick, tick);
    if (which.empty()) return;
    int now = kind.usual();
    ui.edit(kind.id == LaneKind::chance ? ui.tr("Change chance", "调整概率") : ui.tr("Change velocity", "调整力度"), "roll.lane.wheel", [&](Project& p) {
        (void)edit::editNotes(p, roll_.clipId(), [&](MidiContent& m) -> Result<void> {
            for (auto& n : m.notes) {
                if (std::find(which.begin(), which.end(), n.id) == which.end()) continue;
                now = std::clamp(valueOf(n) + by, kind.low(), kind.high());
                (kind.id == LaneKind::chance ? n.chance : n.velocity) = static_cast<std::uint8_t>(now);
            }
            return {};
        });
    });
    wheelLeft_ = 0.6;
    showValue(x, now);
    requestFrame();
}

void Lane::mouseMagnify(const juce::MouseEvent& e, float factor) { pinch(roll_, mouseX(e) - static_cast<float>(margin_), 0.0f, {}, factor); }

void Lane::tick(double dt) {
    if (wheelLeft_ > 0.0) {
        wheelLeft_ -= dt;
        if (wheelLeft_ <= 0.0) ui.doc().endGesture();
        requestFrame();
    }
    if (bubble_ > 0.0 && !isBusy()) {
        bubble_ -= dt;
        if (bubble_ <= 0.0 && ui.overlay != nullptr) ui.overlay->hideValue();
        requestFrame();
    }
}

std::string Lane::hintText() {
    const auto k = modNames();
    const std::string name = kind.longName(ui.chinese);
    if (x_ < static_cast<float>(margin_)) {
        static constexpr const char *kEn[] = {"Draw freely", "Draw straight lines", "Draw curves · Shift bends the other way"}, *kZh[] = {"自由绘制", "画直线", "画曲线 · Shift 反向弯曲"};
        if (const int index = shapeAt(x_, y_); index >= 0) return ui.tr(kEn[index], kZh[index]);
        return name + ui.tr(" · Click to show something else here", " · 点击换成别的数据");
    }
    if (roll_.jointSelection() && kind.id == LaneKind::velocity)
        return ui.tr("Drag to set the velocity of all selected notes · Esc cancels", "拖动统一设置所选音符的力度 · Esc 取消");
    const double tick = spotAt(x_, y_).tick;
    std::string value;
    if (kind.ofNotes()) {
        const Note* n = roll_.find(roll_.hovered);
        if (n != nullptr) value = " " + kind.valueText(valueOf(*n)) + " · " + roll_.rowName(n->pitch);
    } else {
        value = " " + kind.valueText(controlAt(tick));
    }
    const std::string erase = kind.ofNotes() ? std::string() : ui.tr(" · Right-drag erases", " · 右键拖动擦除");
    return ui.chinese ? name + value + " · 拖动绘制 · " + k.main + " 保持同一高度 · " + k.alt + " 画直线 · " + k.alt + " 点击复位" + erase : name + value + " · Drag to draw · " + k.main + " one level · " + k.alt + " straight line · " + k.alt + "-click resets" + erase;
}

// ------------------------------------------------------------------------------------------ stack
LaneStack::LaneStack(UiContext& context, Roll& roll, int margin) : View(context), roll_(roll), margin_(margin) {
    id = "roll.lanes";
    setInterceptsMouseClicks(false, true);
    open_ = ui.session.settings().get<bool>("roll.lanesOpen", true);
    const Json saved = ui.session.settings().get<Json>("roll.lanes", Json());
    if (saved.is_array())
        for (const auto& entry : saved) {
            if (!entry.is_object() || lanes_.size() >= static_cast<std::size_t>(kMostLanes)) continue;
            const int kind = entry.value("kind", 0);
            if (kind < LaneKind::chance || kind > ControlPoint::pressure) continue;
            Lane& lane = add({kind});
            lane.height = std::clamp(entry.value("height", Lane::kUsual), Lane::kLeast, Lane::kMost);
            lane.shape = static_cast<LaneShape>(std::clamp(entry.value("shape", 0), 0, 2));
        }
    if (lanes_.empty()) add({LaneKind::velocity});
}

LaneStack::~LaneStack() = default;

Lane& LaneStack::add(LaneKind kind) {
    auto handle = std::make_unique<Splitter>(ui, false);
    auto lane = std::make_unique<Lane>(ui, roll_, kind, margin_);
    Lane* const raw = lane.get();
    lane->makeMenu = [this, raw] { return menu(raw); };
    lane->onChanged = [this] { save(); };
    handle->onBegin = [this, raw] {
        before_ = raw->getHeight();
        top_ = getY();
    };
    handle->onDrag = [this, raw](float distance) {
        // Counted from this view, whose upper edge moves along with the handle.
        raw->height = std::clamp(before_ - static_cast<int>(std::lround(distance)) - (getY() - top_), Lane::kLeast, Lane::kMost);
        if (onResize) onResize();
    };
    handle->onEnd = [this] { save(); };
    handle->onReset = [this, raw] {
        raw->height = Lane::kUsual;
        save();
        if (onResize) onResize();
    };
    addAndMakeVisible(*handle);
    addAndMakeVisible(*lane);
    handles_.push_back(std::move(handle));
    lanes_.push_back(std::move(lane));
    return *raw;
}

void LaneStack::save() {
    Json list = Json::array();
    for (const auto& lane : lanes_) list.push_back({{"kind", lane->kind.id}, {"height", lane->height}, {"shape", static_cast<int>(lane->shape)}});
    ui.session.settings().set("roll.lanes", std::move(list));
}

int LaneStack::wantedHeight() const {
    if (!open_) return 0;
    int sum = 0;
    for (const auto& lane : lanes_) sum += lane->height + kGap;
    return sum;
}

void LaneStack::layOut(int height) {
    granted_ = height;
    resized();
}

void LaneStack::resized() {
    int wanted = 0;
    for (const auto& lane : lanes_) wanted += lane->height;
    const int count = static_cast<int>(lanes_.size()), room = std::max(0, granted_ - count * kGap);
    int y = 0;
    for (std::size_t i = 0; i < lanes_.size(); ++i) {
        const int h = wanted <= room ? lanes_[i]->height : room * lanes_[i]->height / std::max(1, wanted);
        handles_[i]->setBounds(margin_, y, std::max(0, getWidth() - margin_), kGap);
        lanes_[i]->setBounds(0, y + kGap, getWidth(), h);
        y += kGap + h;
    }
}

void LaneStack::setOpen(bool open) {
    if (open_ == open) return;
    cancelDrag();
    open_ = open;
    ui.session.settings().set("roll.lanesOpen", open);
    if (onResize) onResize();
    requestFrame();
}

void LaneStack::show(LaneKind kind) {
    open_ = true;
    ui.session.settings().set("roll.lanesOpen", true);
    const bool there = std::any_of(lanes_.begin(), lanes_.end(), [&](const auto& l) { return l->kind == kind; });
    if (!there) {
        if (lanes_.size() >= static_cast<std::size_t>(kMostLanes)) lanes_.back()->kind = kind;
        else add(kind);
    }
    save();
    if (onResize) onResize();
    requestFrame();
}

void LaneStack::remove(Lane* lane) {
    const auto it = std::find_if(lanes_.begin(), lanes_.end(), [&](const auto& l) { return l.get() == lane; });
    if (it == lanes_.end()) return;
    if (lanes_.size() == 1) return setOpen(false);
    lane->cancelDrag();
    const auto index = it - lanes_.begin();
    lanes_.erase(it);
    handles_.erase(handles_.begin() + index);
    save();
    if (onResize) onResize();
    requestFrame();
}

void LaneStack::choose(Lane* lane, LaneKind kind) {
    if (lane == nullptr) return show(kind);
    const auto there = std::find_if(lanes_.begin(), lanes_.end(), [&](const auto& l) { return l.get() == lane; });
    if (there == lanes_.end()) return;
    // One of the lanes shows it already: let the two change places.
    for (const auto& other : lanes_)
        if (other.get() != lane && other->kind == kind) other->kind = lane->kind;
    lane->kind = kind;
    save();
    requestFrame();
}

void LaneStack::askController(Lane* lane) {
    if (ui.overlay == nullptr) return;
    const juce::Component::SafePointer<Lane> safe(lane);
    ui.overlay->askText(ui.tr("Controller number (0-127)", "控制器编号（0-127）"), "1", [this, safe, added = lane == nullptr](const std::string& text) {
        const int number = std::atoi(text.c_str());
        if (number < 0 || number > 127 || text.empty() || (!added && safe == nullptr)) return;
        choose(safe.getComponent(), {number});
    });
}

std::vector<MenuItem> LaneStack::menu(Lane* lane) {
    std::vector<MenuItem> items;
    const auto entry = [&](LaneKind kind, Lane* target) {
        MenuItem m = item(kind.longName(ui.chinese), {}, [this, kind, target] { choose(target, kind); });
        m.checked = target != nullptr && target->kind == kind;
        return m;
    };
    const auto list = [&](Lane* target) {
        std::vector<MenuItem> out;
        std::vector<LaneKind> kinds = commonLanes();
        // First what the clip has data for, so that nothing stays hidden.
        if (roll_.clip() != nullptr)
            for (const LaneKind used : usedLanes(*roll_.clip()->midi))
                if (std::find(kinds.begin(), kinds.end(), used) == kinds.end()) kinds.push_back(used);
        for (const LaneKind kind : kinds) {
            out.push_back(entry(kind, target));
            if (kind.id == LaneKind::chance) out.push_back(MenuItem::line());
        }
        out.push_back(MenuItem::line());
        out.push_back(item(ui.tr("Other controller...", "其他控制器…"), {}, [this, target] { askController(target); }));
        return out;
    };
    items = list(lane);
    items.push_back(MenuItem::line());
    if (lane != nullptr) {
        MenuItem more = submenu(ui.tr("Add a lane", "加一条"), "plus", list(nullptr));
        more.enabled = lanes_.size() < static_cast<std::size_t>(kMostLanes);
        items.push_back(std::move(more));
        items.push_back(item(ui.tr("Close this lane", "关闭这一条"), "x", [this, lane] { remove(lane); }));
        if (!lane->kind.ofNotes()) {
            const int kind = lane->kind.id;
            MenuItem clear = item(ui.tr("Delete its values", "清除数据"), "trash", [this, kind] {
                ui.edit(ui.tr("Delete controller values", "清除控制器数据"), {}, [&](Project& p) {
                    (void)edit::editNotes(p, roll_.clipId(), [&](MidiContent& m) { return edit::replaceControls(m, kind, 0, edit::kMaxPosition, {}); });
                });
            });
            clear.danger = true;
            items.push_back(std::move(clear));
        }
    } else {
        items.push_back(item(ui.tr("Hide the lanes", "收起下面的数据栏"), "x", [this] { setOpen(false); }));
    }
    return items;
}

bool LaneStack::cancelDrag() {
    return std::any_of(lanes_.begin(), lanes_.end(), [](const auto& lane) { return lane->cancelDrag(); });
}

void LaneStack::abandonDrag() {
    for (const auto& lane : lanes_) lane->abandonDrag();
}

}  // namespace bitlody::ui::roll
