#include "ui/stepgrid/StepCells.h"

#include "core/Diff.h"
#include "ui/Overlay.h"
#include "ui/Particles.h"
#include "ui/SongWatch.h"
#include "ui/controls/Control.h"
#include "ui/controls/Paint.h"
#include "ui/stepgrid/StepLook.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iterator>

namespace bitlody::ui::stepgrid {

namespace {

constexpr float kVelocityPerUnit = 0.5f;                // two units of the mouse are one of velocity, as in the piano roll
constexpr std::size_t kMostEffects = 160;
constexpr int kMostSparkles = 8;                        // per frame
constexpr double kNumberStays = 0.8;                    // seconds, the bubble after a turn of the wheel

bool isBefore(const Step& step, int column) noexcept { return step.column < column; }

}  // namespace

// What is the same for all rows of one picture.
struct StepCells::Frame {
    int first, last;                                    // columns
    const std::vector<Column>& columns;
    const Column& operator[](int column) const { return columns[static_cast<std::size_t>(column - first)]; }
};

StepCells::StepCells(UiContext& context, StepModel& model, Scroller& scroll) : View(context), model_(model), scroll_(scroll) {
    id = "steps.cells";
    lamps_.reserve(64);
    effects_.reserve(kMostEffects);
    proposals_ = ui.watch->proposalChanged.connect([this] { ghostsIn_.restart(); });
}

// ------------------------------------------------------------------------------------------ geometry
float StepCells::scrolled() const { return static_cast<float>(std::lround(scroll_.position())); }

RectF StepCells::cellArea(int row, int column) const {
    const auto& p = model_.pager;
    return {kPad + p.xOf(column) + steplook::kGap / 2.0f, rowTop(row) + steplook::kRowGap / 2.0f, p.cell() - steplook::kGap, static_cast<float>(rowHeight) - steplook::kRowGap};
}

Cell StepCells::cellAt(float x, float y) const {
    if (rowHeight <= 0) return {};
    const Cell c{static_cast<int>(std::floor((y + scrolled()) / static_cast<float>(rowHeight))), model_.pager.columnAt(x - kPad)};
    return c.row >= 0 && c.row < model_.rows().count() && c.column >= 0 && c.column < model_.pager.columns() ? c : Cell{};
}

// ------------------------------------------------------------------------------------------- drawing
float StepCells::lampAt(Cell cell) const noexcept {
    float light = 0.0f;
    for (const auto& l : lamps_)
        if (l.cell.column == cell.column && l.cell.row == cell.row) light = std::max(light, l.light);
    return light;
}

float StepCells::hoverAt(Cell cell) const noexcept {
    for (const auto& h : hovers_)
        if (h.cell == cell) return h.glow.value();
    return 0.0f;
}

void StepCells::draw(Canvas& c) {
    if (!model_.clip() || rowHeight <= 0) return;
    const Color dark = steplook::dark(theme(), false), offBeat = steplook::dark(theme(), true);
    columns_.clear();
    for (int column = model_.pager.first(); column <= model_.pager.last(); ++column) columns_.push_back({model_.isOffBeat(column) ? offBeat : dark, lampAt({-1, column})});
    if (columns_.empty()) return;
    const Frame frame{model_.pager.first(), model_.pager.last(), columns_};
    const int from = std::max(0, static_cast<int>(scrolled()) / rowHeight), to = std::min(model_.rows().count() - 1, static_cast<int>(scrolled() + area().h) / rowHeight);
    for (int row = from; row <= to; ++row) drawRow(c, row, frame);
    drawGhosts(c, frame);
    drawEffects(c, frame);
    if (showsCursor && cursor && cursor.row < model_.rows().count()) {
        const RectF cell = cellArea(cursor.row, cursor.column);
        c.outline(cell.inset(-2.0f), theme().accent, steplook::radius(theme(), cell) + 2.0f, 1.5f);
    }
    drawSelectionFrame(c);
}

void StepCells::drawRow(Canvas& c, int row, const Frame& frame) {
    drawDarkCells(c, row, frame);
    drawTails(c, row, frame);
    drawLitCells(c, row, frame);
}

void StepCells::drawDarkCells(Canvas& c, int row, const Frame& frame) {
    const Theme& t = theme();
    const Color own = t.track(model_.rows()[row].color).base;
    const bool muted = model_.isRowMuted(row);
    const auto& steps = model_.table().row(row);
    auto lit = std::lower_bound(steps.begin(), steps.end(), frame.first, isBefore);
    for (int column = frame.first; column <= frame.last; ++column) {
        if (lit != steps.end() && lit->column == column) {      // drawn later, on top of the tails
            ++lit;
            continue;
        }
        Color face = frame[column].face;
        if (muted) face = face.mix(t.panel, 0.45f);
        RectF cell = cellArea(row, column);
        if (from_ == Cell{row, column}) cell = cell.inset(1.2f * sink_);
        // Under the pointer a dark cell already hints at the colour that a click gives it.
        if (const float hover = hoverAt({row, column}); hover > 0.01f) face = face.mix(own, 0.30f * hover);
        steplook::drawDark(c, t, cell, face, frame[column].lamp);
    }
}

// Notes that last longer than their step go on as a thin bar.
void StepCells::drawTails(Canvas& c, int row, const Frame& frame) {
    const Theme& t = theme();
    const auto& layout = model_.layout();
    const auto& steps = model_.table().row(row);
    const Color own = t.track(model_.rows()[row].color).base;
    auto it = std::upper_bound(steps.begin(), steps.end(), frame.last, [](int column, const Step& s) { return column < s.column; });
    const float left = kPad + model_.pager.xOf(frame.first), right = kPad + model_.pager.xOf(frame.last + 1);
    for (int before = 0; it != steps.begin() && before < 4;) {
        --it;
        if (it->column < frame.first) ++before;                 // of those that begin on an earlier page the last few are enough
        if (it->end <= layout.startOf(it->column + 1) + layout.step / 8) continue;
        const RectF cell = cellArea(row, it->column);
        const float from = std::max(left, cell.right() - 1.0f);
        const float to = std::min(right, kPad + model_.pager.xOf(static_cast<double>(it->end - layout.origin) / static_cast<double>(layout.step)) - steplook::kGap / 2.0f);
        if (to - from < 1.0f) continue;
        const Color face = steplook::lit(t, own, t.panel, it->velocity, it->muted);
        c.box({from, cell.cy() - 2.5f, to - from, 5.0f}, face.withAlpha(0.72f), 2.5f);
    }
}

void StepCells::drawLitCells(Canvas& c, int row, const Frame& frame) {
    const Theme& t = theme();
    const Color own = t.track(model_.rows()[row].color).base;
    const auto& steps = model_.table().row(row);
    const auto& notes = model_.clip()->midi->notes;
    for (auto it = std::lower_bound(steps.begin(), steps.end(), frame.first, isBefore); it != steps.end() && it->column <= frame.last; ++it) {
        const Cell at{row, it->column};
        RectF cell = cellArea(row, it->column);
        if (from_ == at) cell = cell.inset(1.6f * sink_);
        const float hover = hoverAt(at), lamp = std::max(0.35f * frame[it->column].lamp, lampAt(at));
        steplook::drawStep(c, t, cell, model_.pager.cell(), *it, model_.table(), model_.layout(), own.mix(t.dark ? own.lighter(0.25f) : own.darker(0.12f), hover), frame[it->column].face, lamp);
        if (it->chance < 100 && cell.w >= 24.0f && hover > 0.05f)
            c.textIn(gfx::fonts::tiny, cell, std::to_string(it->chance) + "%", paint::onFill(t, own).withAlpha(hover), Align::center);
        const float radius = steplook::radius(t, cell);
        if (model_.isSelected(*it)) c.outline(cell.inset(-1.5f), t.accent, radius + 1.5f, 1.5f);
        if (const float glow = ui.watch->aiGlow(notes[it->note].id); glow > 0.0f) {
            c.glow(cell, radius, 10.0f, t.ai.withAlpha(0.8f * glow * std::max(0.4f, t.glow)));
            c.outline(cell.inset(-1.5f), t.ai.withAlpha(glow), radius + 1.5f, 1.5f);
        }
    }
}

// What a pending proposal of an AI would do to this pattern.
void StepCells::drawGhosts(Canvas& c, const Frame& frame) {
    const NoteChanges* changes = ui.watch->proposedNotes(model_.clip()->id);
    if (!changes) return;
    const Theme& t = theme();
    c.setDissolve(1.0f - ghostsIn_.linear());
    const auto cellOf = [&](const Note& n) -> RectF {
        const int row = model_.rows().find(n.pitch), column = model_.layout().columnOf(n.start);
        return row < 0 || column < frame.first || column > frame.last ? RectF{} : cellArea(row, column);
    };
    for (const auto& n : changes->added)
        if (const RectF cell = cellOf(n); !cell.empty() && c.isVisible(cell)) {
            c.box(cell, t.ai.withAlpha(0.22f + 0.33f * static_cast<float>(n.velocity) / 127.0f), steplook::radius(t, cell));
            c.outline(cell, t.ai, steplook::radius(t, cell), 1.5f);
        }
    for (const auto& n : changes->removed)
        if (const RectF cell = cellOf(n); !cell.empty() && c.isVisible(cell)) {
            c.box(cell, t.panel.withAlpha(0.7f), steplook::radius(t, cell));
            c.outline(cell, t.ai.withAlpha(0.75f), steplook::radius(t, cell), 1.0f);
            c.line(cell.x + 5.0f, cell.cy(), cell.right() - 5.0f, cell.cy(), t.ai, 1.5f);
        }
    for (const auto& [before, after] : changes->changed)
        for (const Note* n : {&before, &after})
            if (const RectF cell = cellOf(*n); !cell.empty() && c.isVisible(cell)) c.outline(cell, t.ai.withAlpha(n == &after ? 1.0f : 0.5f), steplook::radius(t, cell), 1.5f);
    c.setDissolve(0.0f);
}

void StepCells::drawEffects(Canvas& c, const Frame& frame) {
    const Theme& t = theme();
    for (const auto& e : effects_) {
        const int row = model_.rows().find(e.pitch);
        if (row < 0 || e.column < frame.first || e.column > frame.last || e.age.done()) continue;
        const RectF cell = cellArea(row, e.column);
        if (!c.isVisible(cell)) continue;
        const float left = 1.0f - e.age.linear(), radius = steplook::radius(t, cell);
        if (e.kind == Effect::Kind::off) {
            c.setDissolve(e.age.linear());
            steplook::drawLit(c, t, cell, steplook::lit(t, t.track(model_.rows()[row].color).base, frame[e.column].face, e.velocity, e.muted), 0.0f);
            c.setDissolve(0.0f);
        } else if (e.kind == Effect::Kind::on) {
            c.box(cell, (t.dark ? t.text : t.raisedHover).withAlpha(0.6f * left * left), radius);
        } else {
            c.outline(cell.inset(-1.0f - 2.0f * e.age.linear()), t.text.withAlpha(0.8f * left), radius + 1.0f, 1.5f);
        }
    }
}

void StepCells::drawSelectionFrame(Canvas& c) {
    if (stroke_ != Stroke::frame || !drag_.dragging()) return;
    const RectF r{std::min(drag_.startX(), drag_.x()), std::min(drag_.startY(), drag_.y()), std::abs(drag_.dx()), std::abs(drag_.dy())};
    c.setSnap(false);
    c.box(r, theme().accent.withAlpha(0.12f), 3.0f);
    c.outline(r, theme().accent.withAlpha(0.85f), 3.0f, 1.0f);
    c.setSnap(true);
}

// ----------------------------------------------------------------------------------------- effects
void StepCells::addEffect(Effect::Kind kind, int pitch, int column, int velocity, bool muted, float seconds) {
    if (ui.reducedMotion || column < 0 || effects_.size() >= kMostEffects) return;
    effects_.push_back({kind, pitch, column, velocity, muted, Progress(seconds, false)});
    requestFrame();
}

void StepCells::clearEffects() {
    effects_.clear();
    lamps_.clear();
    playing_ = -1;
}

void StepCells::showChanges(const NoteChanges& changes, const StepLayout& before, bool undone) {
    const auto& layout = model_.layout();
    using Kind = Effect::Kind;
    const bool few = changes.removed.size() <= 6;
    for (const auto& n : changes.removed) {
        const int column = before.columnOf(n.start), row = model_.rows().find(n.pitch);
        addEffect(Kind::off, n.pitch, column, n.velocity, n.muted, 0.12f);
        if (few && row >= 0 && column >= model_.pager.first() && column <= model_.pager.last() && ui.particles != nullptr && isShowing() && !ui.reducedMotion) {
            const RectF cell = cellArea(row, column).intersect(area());
            const auto corner = ui.particles->getLocalPoint(this, juce::Point<float>(cell.x, cell.y));
            if (!cell.empty()) ui.particles->crumble({corner.x, corner.y, cell.w, cell.h}, theme().track(model_.rows()[row].color).base);
        }
    }
    for (const auto& n : changes.added) addEffect(undone ? Kind::undone : Kind::on, n.pitch, layout.columnOf(n.start), n.velocity, n.muted, undone ? 0.24f : 0.16f);
    for (const auto& [was, is] : changes.changed)
        if (undone || was.start != is.start || was.pitch != is.pitch) addEffect(undone ? Kind::undone : Kind::on, is.pitch, layout.columnOf(is.start), is.velocity, is.muted, undone ? 0.24f : 0.16f);
}

void StepCells::walk(double dt) {
    for (auto& l : lamps_)
        if (l.cell.row >= 0 || l.cell.column != playing_) l.light -= static_cast<float>(dt) / (l.cell.row >= 0 ? 0.24f : 0.14f);
    lamps_.erase(std::remove_if(lamps_.begin(), lamps_.end(), [](const Lamp& l) { return l.light <= 0.0f; }), lamps_.end());
    if (!lamps_.empty()) requestFrame();

    const auto at = model_.playing();
    const int column = at ? static_cast<int>(*at) : -1;
    if (at) requestFrame();
    if (column == playing_) return;
    playing_ = column;
    if (column < 0 || column < model_.pager.first() || column > model_.pager.last()) return;
    lamps_.push_back({{-1, column}, 1.0f});
    if (!model_.isAudible()) return;
    int sparkles = 0;
    for (int row = 0; row < model_.rows().count(); ++row) {
        const Step* step = model_.table().find(row, column);
        if (!step || step->muted) continue;
        const RectF cell = cellArea(row, column);
        if (cell.bottom() < 0.0f || cell.y > area().h) continue;
        lamps_.push_back({{row, column}, 1.0f});
        if (ui.particles != nullptr && isShowing() && !ui.reducedMotion && sparkles++ < kMostSparkles) {
            const auto centre = ui.particles->getLocalPoint(this, juce::Point<float>(cell.cx(), cell.cy()));
            ui.particles->sparkle(centre.x, centre.y, theme().track(model_.rows()[row].color).base, 4);
        }
    }
}

void StepCells::tick(double dt) {
    walk(dt);
    for (auto& e : effects_) e.age.step(dt);
    effects_.erase(std::remove_if(effects_.begin(), effects_.end(), [](const Effect& e) { return e.age.done(); }), effects_.end());
    bool moving = !effects_.empty();
    for (auto& h : hovers_) {
        if (ui.reducedMotion) h.glow.snap(h.glow.target());
        moving |= h.glow.step(dt);
    }
    moving |= sink_.step(dt);
    moving |= ghostsIn_.step(dt);
    if (moving) requestFrame();
    if (stroke_ == Stroke::none && sink_.target() == 0.0f && !sink_.moving()) from_ = {};
    turnAtEdge(dt);

    if (numberUntil_ > 0.0) {
        requestFrame();
        if (ui.now >= numberUntil_) {
            numberUntil_ = 0.0;
            if (ui.overlay != nullptr) ui.overlay->hideValue();
        }
    }
    if (wheelUntil_ > 0.0 && ui.now >= wheelUntil_) {
        wheelUntil_ = 0.0;
        ui.doc().endGesture();
    }
}

// ---------------------------------------------------------------------------------------- keyboard
void StepCells::moveCursor(int rows, int columns) {
    const int count = model_.rows().count(), width = model_.pager.columns();
    if (count == 0 || width == 0) return;
    if (showsCursor) {
        cursor.row = std::clamp(cursor.row + rows, 0, count - 1);
        cursor.column = static_cast<int>(floorMod(cursor.column + columns, width));
    } else {
        // The first key only shows where it is: in the selected row, on the page that is visible.
        cursor.row = std::clamp(model_.row, 0, count - 1);
        cursor.column = std::clamp(cursor.column, model_.pager.first(), std::max(model_.pager.first(), model_.pager.last()));
        showsCursor = true;
    }
    model_.row = cursor.row;
    scroll_.reveal(cursor.row * rowHeight, (cursor.row + 1) * rowHeight, rowHeight * 0.5, true);
    if (const int page = model_.pager.pageOf(cursor.column); page != model_.pager.page() && onTurn) onTurn(page - model_.pager.page());
    requestFrame();
}

void StepCells::toggle(Cell cell) {
    if (!cell || cell.row >= model_.rows().count()) return;
    if (stepAt(cell)) {
        clear(cell);
    } else {
        light(cell);
        model_.audition(cell.row, ui.editor().lastVelocity);
    }
    model_.gesture.end();
}

void StepCells::changeVelocity(Cell cell, int by) {
    const Step* step = stepAt(cell);
    if (!step || by == 0 || !model_.clip()) return;
    std::vector<NoteId> notes;
    if (model_.isSelected(*step)) notes = ui.editor().notes;
    else model_.addNotesOf(*step, notes);
    const ClipId clip = model_.clip()->id;
    model_.editMerged(ui.tr("Velocity", "力度"), "steps.velocity." + clip.str() + "." + std::to_string(cell.row) + "." + std::to_string(cell.column),
                      [&](MidiContent& m) { return edit::scaleVelocity(m, notes, 1.0, by); });
    wheelUntil_ = ui.now + 0.6;
    if (const Step* now = stepAt(cell)) {
        ui.editor().lastVelocity = now->velocity;
        showNumber(cell, std::to_string(now->velocity));
        numberUntil_ = ui.now + kNumberStays;
    }
}

void StepCells::letGo() {
    if (stroke_ == Stroke::none) return;
    model_.gesture.end();
    end();
}

bool StepCells::cancelDrag() {
    if (stroke_ == Stroke::none) return false;
    const bool framed = stroke_ == Stroke::frame;
    model_.gesture.cancel();
    if (framed || stroke_ == Stroke::move) model_.select(picked_);
    end();
    model_.refresh();
    return true;
}

// ----------------------------------------------------------------------------------------- changes
void StepCells::light(Cell cell) {
    if (stepAt(cell)) return;
    const auto options = model_.newStep(cell.row);
    const int pitch = model_.rows()[cell.row].pitch;
    const StepLayout layout = model_.layout();
    model_.edit(ui.tr("Draw steps", "点亮步进格"), [&](MidiContent& m) { return steps::put(m, layout, pitch, cell.column, options); });
}

void StepCells::clear(Cell cell) {
    if (!stepAt(cell)) return;
    const int pitch = model_.rows()[cell.row].pitch;
    const StepLayout layout = model_.layout();
    model_.edit(ui.tr("Clear steps", "清除步进格"), [&](MidiContent& m) { return steps::clear(m, layout, pitch, cell.column); });
}

// All cells between the last one and this one, so that a fast mouse leaves no holes.
void StepCells::paintTo(Cell to, bool lit) {
    const int column = std::clamp(to.column, 0, model_.pager.columns() - 1), direction = column >= last_.column ? 1 : -1;
    for (int c = last_.column; c != column + direction; c += direction) {
        if (lit) light({from_.row, c});
        else clear({from_.row, c});
    }
    last_.column = column;
}

void StepCells::eraseTo(Cell to) {
    const int steps = std::max({1, std::abs(to.row - last_.row), std::abs(to.column - last_.column)});
    for (int i = 0; i <= steps; ++i) {
        const auto along = [&](int a, int b) { return a + static_cast<int>(std::lround(static_cast<double>((b - a) * i) / steps)); };
        clear({along(last_.row, to.row), along(last_.column, to.column)});
    }
    last_ = to;
}

void StepCells::beginVelocity(Cell cell) {
    const Step* step = stepAt(cell);
    if (!step) return;
    stroke_ = Stroke::velocity;
    startVelocity_ = step->velocity;
    std::vector<NoteId> notes;
    if (model_.isSelected(*step)) notes = ui.editor().notes;
    else model_.addNotesOf(*step, notes);
    std::sort(notes.begin(), notes.end());
    velocities_.clear();
    for (const auto& n : model_.clip()->midi->notes)
        if (std::binary_search(notes.begin(), notes.end(), n.id)) velocities_.emplace_back(n.id.value, n.velocity);
    std::sort(velocities_.begin(), velocities_.end());
    setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
    showNumber(cell, std::to_string(startVelocity_));
}

void StepCells::dragVelocity() {
    const int by = static_cast<int>(std::lround(-drag_.dy() * kVelocityPerUnit));
    model_.edit(ui.tr("Velocity", "力度"), [&](MidiContent& m) -> Result<void> {
        for (auto& n : m.notes) {
            const auto was = std::lower_bound(velocities_.begin(), velocities_.end(), n.id.value, [](const auto& v, std::uint32_t id) { return v.first < id; });
            if (was != velocities_.end() && was->first == n.id.value) n.velocity = static_cast<std::uint8_t>(std::clamp(was->second + by, 1, 127));
        }
        return {};
    });
    const int now = std::clamp(startVelocity_ + by, 1, 127);
    ui.editor().lastVelocity = now;
    showNumber(from_, std::to_string(now));
}

void StepCells::beginMove(Cell cell) {
    const Step* step = stepAt(cell);
    if (!step) return;
    picked_ = ui.editor().notes;
    if (!model_.isSelected(*step)) {
        std::vector<NoteId> notes;
        model_.addNotesOf(*step, notes);
        model_.select(std::move(notes));
        model_.refresh();
    }
    stroke_ = Stroke::move;
    content_ = model_.clip()->midi;
    moved_.clear();
    copies_.clear();
    for (const auto& n : content_->notes)
        if (ui.editor().isSelected(n.id) && model_.layout().columnOf(n.start) >= 0 && model_.rows().find(n.pitch) >= 0) moved_.push_back(n);
}

// Every step of the drag begins with the notes as they were when it started.
void StepCells::dragMove() {
    if (moved_.empty() || !model_.clip()) return;
    const StepLayout layout = model_.layout();
    const StepRows& rows = model_.rows();
    int columns = static_cast<int>(std::lround(drag_.dx() / model_.pager.cell())) + (model_.pager.page() - startPage_) * model_.pager.perPage();
    int down = static_cast<int>(std::lround((static_cast<double>(drag_.dy()) + scroll_.position() - startScroll_) / rowHeight));
    if (drag_.mods().isCommandDown()) (std::abs(drag_.dx()) >= std::abs(drag_.dy()) ? down : columns) = 0;     // locked to one direction
    for (const auto& n : moved_) {              // the selection stays inside as a whole
        const int column = layout.columnOf(n.start), row = rows.find(n.pitch);
        columns = std::clamp(columns, -column, layout.columns() - 1 - column);
        down = std::clamp(down, -row, rows.count() - 1 - row);
    }
    const bool copy = drag_.mods().isAltDown();
    const ClipId clip = model_.clip()->id;
    std::vector<NoteId> selected;
    const auto done = model_.gesture.edit(copy ? ui.tr("Copy steps", "复制步进格") : ui.tr("Move steps", "移动步进格"), [&](Project& p) {
        if (copy && copies_.empty())
            for (std::size_t i = 0; i < moved_.size(); ++i) copies_.push_back(p.makeId<NoteId>());
        return edit::editNotes(p, clip, [&](MidiContent& m) -> Result<void> {
            m = content_.get();
            const auto isMoved = [&](const Note& n) { return std::any_of(moved_.begin(), moved_.end(), [&](const Note& o) { return o.id == n.id; }); };
            if (!copy) std::erase_if(m.notes, isMoved);
            std::vector<Note> placed;
            for (std::size_t i = 0; i < moved_.size(); ++i) {
                Note n = moved_[i];
                n.start = std::max(layout.origin, n.start + layout.step * columns);
                n.pitch = static_cast<std::uint8_t>(rows[rows.find(n.pitch) + down].pitch);
                if (copy) n.id = copies_[i];
                placed.push_back(n);
                selected.push_back(n.id);
            }
            // What lies under them gives way.
            std::erase_if(m.notes, [&](const Note& n) {
                return std::any_of(placed.begin(), placed.end(), [&](const Note& o) { return o.pitch == n.pitch && layout.columnOf(o.start) == layout.columnOf(n.start) && layout.columnOf(n.start) >= 0; });
            });
            m.notes.insert(m.notes.end(), placed.begin(), placed.end());
            return {};
        });
    });
    if (done) model_.select(std::move(selected));
    model_.refresh();
    setMouseCursor(copy ? juce::MouseCursor::CopyingCursor : juce::MouseCursor::DraggingHandCursor);
}

void StepCells::dragFrame() {
    const float y0 = std::min(drag_.startY(), drag_.y()), y1 = std::max(drag_.startY(), drag_.y()), x0 = std::min(drag_.startX(), drag_.x()), x1 = std::max(drag_.startX(), drag_.x());
    std::vector<NoteId> notes = drag_.mods().isShiftDown() ? picked_ : std::vector<NoteId>();
    for (int row = 0; row < model_.rows().count(); ++row)
        for (const auto& s : model_.table().row(row)) {
            const RectF cell = cellArea(row, s.column);
            if (cell.right() >= x0 && cell.x <= x1 && cell.bottom() >= y0 && cell.y <= y1) model_.addNotesOf(s, notes);
        }
    std::sort(notes.begin(), notes.end());
    notes.erase(std::unique(notes.begin(), notes.end()), notes.end());
    model_.select(std::move(notes));
    model_.refresh();
}

void StepCells::repeatMore(Cell cell) {
    const Step* step = stepAt(cell);
    if (!step) return;
    const int pitch = model_.rows()[cell.row].pitch, count = step->hits >= 4 ? 1 : step->hits + 1;
    const StepLayout layout = model_.layout();
    model_.edit(ui.tr("Repeat step", "步进连击"), [&](MidiContent& m) { return steps::set(m, layout, pitch, cell.column, steps::Value::repeats, count); });
    model_.audition(cell.row, step->velocity);
    showNumber(cell, "\xC3\x97" + std::to_string(count));
    numberUntil_ = ui.now + kNumberStays;
}

void StepCells::showNumber(Cell cell, const std::string& text) {
    if (ui.overlay != nullptr) ui.overlay->showValue(*this, cellArea(cell.row, cell.column), text);
}

// -------------------------------------------------------------------------------------------- mouse
void StepCells::hover(Cell cell) {
    if (hovers_[0].cell == cell) return;
    std::rotate(hovers_.begin(), hovers_.end() - 1, hovers_.end());
    hovers_[0].cell = cell;
    hovers_[0].glow.snap(0.0f);
    if (cell) hovers_[0].glow.set(1.0f);
    for (std::size_t i = 1; i < hovers_.size(); ++i) {
        hovers_[i].glow.set(0.0f);
        if (cell && hovers_[i].cell == cell) {                  // came back before its light was out
            hovers_[0].glow.snap(hovers_[i].glow.value());
            hovers_[0].glow.set(1.0f);
            hovers_[i].cell = {};
        }
    }
    requestFrame();
}

void StepCells::updateCursor(juce::ModifierKeys mods) {
    if (stroke_ != Stroke::none) return;
    const bool lit = stepAt(hovers_[0].cell) != nullptr;
    if (mods.isCommandDown() && !(lit && mods.isShiftDown())) setMouseCursor(juce::MouseCursor::CrosshairCursor);
    else if (lit && ((mods.isCommandDown() && mods.isShiftDown()))) setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
    else setMouseCursor(juce::MouseCursor::NormalCursor);
}

void StepCells::mouseMove(const juce::MouseEvent& e) {
    hover(cellAt(mouseX(e), mouseY(e)));
    updateCursor(e.mods);
}

void StepCells::mouseExit(const juce::MouseEvent& e) {
    if (stroke_ == Stroke::none) hover({});
    View::mouseExit(e);
}

void StepCells::mouseDown(const juce::MouseEvent& e) {
    Control::finishTyping(ui);
    if (auto* panel = dynamic_cast<View*>(getParentComponent())) panel->takeFocus();
    View::mouseDown(e);
    if (stroke_ != Stroke::none || !model_.clip()) return;
    showsCursor = false;
    const Cell cell = cellAt(mouseX(e), mouseY(e));
    drag_.begin(e);
    from_ = last_ = cell;
    startScroll_ = scroll_.position();
    startPage_ = model_.pager.page();
    edge_ = 0.0;
    if (e.mods.isMiddleButtonDown()) {
        stroke_ = Stroke::pan;
        setMouseCursor(juce::MouseCursor::DraggingHandCursor);
        return;
    }
    if (cell) {
        cursor = cell;
        model_.row = cell.row;
        sink_.snap(1.0f);
    }
    if (e.mods.isPopupMenu()) {
        stroke_ = Stroke::erase;
        if (cell) clear(cell);
        return;
    }
    beginLeft(e, cell);
}

void StepCells::beginLeft(const juce::MouseEvent& e, Cell cell) {
    const Step* step = stepAt(cell);
    if (e.mods.isCommandDown()) {
        if (step && e.mods.isShiftDown()) {
            beginVelocity(cell);
            return;
        }
        picked_ = ui.editor().notes;
        stroke_ = Stroke::frame;
        return;
    }
    if (!cell) {
        model_.select({});
        from_ = {};
        return;
    }
    if (step) {
        stroke_ = e.mods.isAltDown() ? Stroke::repeat : Stroke::press;
        return;
    }
    model_.select({});
    stroke_ = Stroke::light;
    light(cell);
    model_.audition(cell.row, ui.editor().lastVelocity);
}

// A press has moved far enough to be a drag: now its direction says what it is.
void StepCells::decide() {
    const bool upright = std::abs(drag_.dy()) > 1.2f * std::abs(drag_.dx());
    if (stroke_ == Stroke::repeat) {
        beginMove(from_);
    } else if (stroke_ == Stroke::press) {
        const Step* step = stepAt(from_);
        if (step && model_.isSelected(*step)) beginMove(from_);
        else if (upright) beginVelocity(from_);
        else stroke_ = Stroke::clear;
    } else if (stroke_ == Stroke::light && upright) {
        beginVelocity(from_);
    }
}

void StepCells::follow() {
    const float bottom = static_cast<float>(model_.rows().count() * rowHeight) - scrolled() - 1.0f;
    const float x = std::clamp(drag_.x(), kPad, kPad + model_.pager.width() - 1.0f), y = std::clamp(drag_.y(), 0.0f, std::max(0.0f, std::min(area().h - 1.0f, bottom)));
    const Cell under = cellAt(x, y);
    if (stroke_ != Stroke::velocity && stroke_ != Stroke::pan) hover(under);
    switch (stroke_) {
        case Stroke::light: if (under) paintTo(under, true); break;
        case Stroke::clear: if (under) paintTo(under, false); break;
        case Stroke::erase:
            if (!under) break;
            if (last_) eraseTo(under);
            else clear(last_ = under);
            break;
        case Stroke::velocity: dragVelocity(); break;
        case Stroke::frame: dragFrame(); break;
        case Stroke::move: dragMove(); break;
        case Stroke::pan:
            scroll_.moveTo(startScroll_ - drag_.dy(), false);
            if (const int turns = static_cast<int>(-drag_.dx() / 120.0f), page = std::clamp(startPage_ + turns, 0, model_.pager.pages() - 1); page != model_.pager.page() && onTurn) onTurn(page - model_.pager.page());
            break;
        case Stroke::none:
        case Stroke::press:
        case Stroke::repeat: break;
    }
}

void StepCells::mouseDrag(const juce::MouseEvent& e) {
    View::mouseDrag(e);
    if (stroke_ == Stroke::none) return;
    if (e.mods.isRightButtonDown() && stroke_ != Stroke::erase) {       // the other button takes it back
        cancelDrag();
        return;
    }
    const bool wasDrag = drag_.dragging();
    if (!drag_.update(e)) return;
    if (!wasDrag) decide();
    follow();
}

void StepCells::modifierKeysChanged(const juce::ModifierKeys& mods) {
    updateCursor(mods);
    if (stroke_ != Stroke::move || !drag_.dragging()) return;
    // Alt switches between moving and copying while the mouse stands still. DragGesture reads keys from mouse events only.
    const auto now = juce::Time::getCurrentTime();
    const juce::MouseEvent e(juce::Desktop::getInstance().getMainMouseSource(), {drag_.x(), drag_.y()}, mods, juce::MouseInputSource::defaultPressure, 0.0f, 0.0f, 0.0f, 0.0f, this, this, now, {drag_.startX(), drag_.startY()}, now, 1, true);
    drag_.update(e);
    dragMove();
}

void StepCells::mouseUp(const juce::MouseEvent& e) {
    View::mouseUp(e);
    if (stroke_ == Stroke::none) return;
    const bool wasDrag = drag_.dragging(), dragged = drag_.finish(e);
    if (dragged && !wasDrag) decide();
    if (dragged) follow();
    finish();
}

void StepCells::finish() {
    const Cell cell = from_;
    const Step* step = stepAt(cell);
    switch (stroke_) {
        case Stroke::press: clear(cell); break;
        case Stroke::repeat: repeatMore(cell); break;
        case Stroke::frame:
            if (drag_.dx() != 0.0f || drag_.dy() != 0.0f) break;        // a frame, not a click
            if (!step) {
                model_.select({});
            } else {                                                    // a click adds the step or takes it out
                std::vector<NoteId> notes = picked_, own;
                model_.addNotesOf(*step, own);
                const bool add = !model_.isSelected(*step);
                notes.erase(std::remove_if(notes.begin(), notes.end(), [&](NoteId n) { return std::find(own.begin(), own.end(), n) != own.end(); }), notes.end());
                if (add) notes.insert(notes.end(), own.begin(), own.end());
                model_.select(std::move(notes));
            }
            break;
        case Stroke::velocity:
            if (step) model_.audition(cell.row, step->velocity);
            break;
        case Stroke::none:
        case Stroke::light:
        case Stroke::clear:
        case Stroke::erase:
        case Stroke::move:
        case Stroke::pan: break;
    }
    model_.gesture.end();
    end();
}

void StepCells::end() {
    if (stroke_ == Stroke::velocity && ui.overlay != nullptr) ui.overlay->hideValue();
    stroke_ = Stroke::none;
    drag_.cancel();
    content_ = {};
    moved_.clear();
    copies_.clear();
    velocities_.clear();
    sink_.set(0.0f);
    setMouseCursor(juce::MouseCursor::NormalCursor);
    requestFrame();
}

// Painting, selecting or moving at the edge of the page goes on to the next one.
void StepCells::turnAtEdge(double dt) {
    const bool reaches = stroke_ == Stroke::light || stroke_ == Stroke::clear || stroke_ == Stroke::erase || stroke_ == Stroke::move || stroke_ == Stroke::frame;
    if (!reaches || !drag_.dragging() || model_.pager.pages() < 2) return;
    const float right = kPad + model_.pager.width();
    const int side = drag_.x() > right - 4.0f ? 1 : drag_.x() < kPad + 4.0f ? -1 : 0;
    const int page = model_.pager.page() + side;
    if (side == 0 || page < 0 || page >= model_.pager.pages()) {
        edge_ = 0.0;
        return;
    }
    requestFrame();
    edge_ += dt;
    if (edge_ < 0.45) return;
    edge_ = 0.0;
    if (onTurn) onTurn(side);
    follow();
}

void StepCells::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    if (e.mods.isAltDown()) {
        if (wheel.isInertial || stroke_ != Stroke::none) return;
        notches_ += wheelNotches(wheel);
        const float whole = std::trunc(notches_);
        notches_ -= whole;
        changeVelocity(cellAt(mouseX(e), mouseY(e)), static_cast<int>(whole) * (e.mods.isShiftDown() ? 1 : 5));
        return;
    }
    if (e.mods.isCommandDown()) {
        zoom_ += wheelNotches(wheel);
        const int by = static_cast<int>(zoom_ / 1.0f);
        zoom_ -= static_cast<float>(by);
        if (by != 0 && onZoom) onZoom(by > 0 ? 1 : -1);
        return;
    }
    const bool across = e.mods.isShiftDown() || std::abs(wheel.deltaX) > std::abs(wheel.deltaY);
    if (!across) {
        scroll_.moveBy(-wheelDistance(wheel.deltaY, wheel), !wheel.isSmooth);
        requestFrame();
        return;
    }
    // One swipe turns one page.
    if (wheel.isInertial || ui.now - turned_ < 0.22) return;
    sideways_ += wheelDistance(std::abs(wheel.deltaX) > std::abs(wheel.deltaY) ? wheel.deltaX : wheel.deltaY, wheel);
    if (std::abs(sideways_) < 40.0f) return;
    if (onTurn) onTurn(sideways_ > 0.0f ? -1 : 1);
    sideways_ = 0.0f;
    turned_ = ui.now;
}

// --------------------------------------------------------------------------------------------- hint
std::string StepCells::hintText() {
    if (!model_.clip()) return {};
    const Cell cell = stroke_ == Stroke::none ? hovers_[0].cell : from_;
    if (!cell || cell.row >= model_.rows().count())
        return ui.tr("Step grid · Click switches a step · Right-click clears · ", "步进格 · 点击开关一步 · 右键熄灭 · ") + shortcutText("ctrl") + ui.tr("-drag selects", " 拖动框选");
    std::string text = model_.rows()[cell.row].name + (ui.chinese ? " 第 " : " step ") + std::to_string(cell.column + 1) + (ui.chinese ? " 步" : "");
    const Step* step = stepAt(cell);
    if (stroke_ == Stroke::move) {
        const int by = static_cast<int>(std::lround(drag_.dx() / model_.pager.cell()));
        return (ui.chinese ? "移动 " : "Move ") + std::to_string(moved_.size()) + (ui.chinese ? " 个音符 " : " notes ") + (by > 0 ? "+" : "") + std::to_string(by) + (ui.chinese ? " 步" : " steps") + " · " + shortcutText("alt") + ui.tr(" copy", " 复制") + ui.tr(" · Esc cancels", " · Esc 取消");
    }
    if (!step) return text + ui.tr(" · Click lights it up · Drag sideways to paint, up/down for velocity", " · 左键点亮 · 左右拖连续点亮 · 上下拖调力度");
    text += (ui.chinese ? " 力度 " : " vel ") + std::to_string(step->velocity);
    if (step->chance < 100) text += (ui.chinese ? " 概率 " : " chance ") + std::to_string(step->chance) + "%";
    if (step->hits > 1) text += " \xC3\x97" + std::to_string(step->hits);
    if (stroke_ == Stroke::velocity) return text + ui.tr(" · Esc cancels", " · Esc 取消");
    return text + ui.tr(" · Click toggles · Right-click clears · Drag up/down for velocity · ", " · 左键开关 · 右键熄灭 · 上下拖调力度 · ") + shortcutText("alt") + ui.tr("-click repeats", " 点击连击");
}

}  // namespace bitlody::ui::stepgrid
