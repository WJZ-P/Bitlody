#include "ui/pianoroll/Gestures.h"

#include "core/Edit.h"
#include "core/Music.h"
#include "ui/Overlay.h"
#include "ui/controls/Paint.h"
#include "ui/overlay/Shortcuts.h"
#include "ui/song/DragItems.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <optional>

namespace bitlody::ui::roll {

namespace {

constexpr double kPullAfter = 8.0;              // units: a pencil that only trembles must not change the length

bool has(const std::vector<NoteId>& sorted, NoteId id) { return std::binary_search(sorted.begin(), sorted.end(), id); }

void insertSorted(std::vector<NoteId>& ids, NoteId id) {
    const auto it = std::lower_bound(ids.begin(), ids.end(), id);
    if (it == ids.end() || *it != id) ids.insert(it, id);
}

// How many steps of the scale lead from one pitch to another.
int scaleSteps(int from, int to, const Key& key) {
    int steps = 0;
    const int way = to > from ? 1 : -1;
    while (steps * way < 75 && (way > 0 ? stepInScale(from, steps, key.root, key.scale) < to : stepInScale(from, steps, key.root, key.scale) > to)) steps += way;
    return steps;
}

// Calls fn(tick, pitch) along the way from one pointer position to the next, close enough to miss no note.
template <class Fn>
void along(const Roll& roll, const Pointer& from, const Pointer& to, Fn&& fn) {
    const double dx = (to.tick - from.tick) * roll.time.scale(), dy = (to.row - from.row) * roll.rows.scale();
    const int steps = std::clamp(static_cast<int>(std::ceil(std::max(std::abs(dx) / 3.0, std::abs(dy) / (roll.rows.scale() * 0.5)))), 1, 2000);
    for (int i = 1; i <= steps; ++i) {
        const double t = static_cast<double>(i) / steps;
        fn(from.tick + (to.tick - from.tick) * t, roll.pitchAt(from.row + (to.row - from.row) * t));
    }
}

std::string countText(const Roll& roll, std::size_t notes) {
    if (roll.ui.chinese) return std::to_string(notes) + " 个音符";
    return notes == 1 ? "1 note" : std::to_string(notes) + " notes";
}

}  // namespace

ModNames modNames() {
    if (Shortcuts::isMac()) return {"⌘", "⌥", "⇧"};
    return {"Ctrl", "Alt", "Shift"};
}

// ------------------------------------------------------------------------------------------- move
MoveNotes::MoveNotes(Roll& roll, const Grab& grab, const Pointer& at)
    : Gesture(roll), stroke_(roll, roll.ui.tr("Move notes", "移动音符")), grab_(grab), press_(at), before_(roll.selection()) {
    if (const Note* n = stroke_.find(grab.id)) note_ = *n;
    start_ = roll.frame().toSong(note_.start, grab.pass);
    pitch_ = note_.pitch;
    wasSelected_ = roll.isSelected(grab.id);
    if (!wasSelected_) {
        std::vector<NoteId> ids;
        if (at.mods.isCommandDown() || at.mods.isShiftDown()) ids = before_;
        ids.push_back(grab.id);
        roll.select(std::move(ids));
    }
    which_ = roll.selection();
    roll.drawWith(note_.length, note_.velocity);
    roll.hear({{note_.pitch, note_.velocity}});
}

void MoveNotes::move(const Pointer& p) {
    const bool snap = roll_.snaps(p.mods);
    double ticks = p.tick - press_.tick;
    int rows = p.pitch - press_.pitch;
    if (p.mods.isCommandDown()) {               // only along the axis with the longer way
        if (std::abs(ticks) * roll_.time.scale() >= std::abs(p.row - press_.row) * roll_.rows.scale()) rows = 0;
        else ticks = 0.0;
    }
    const Tick step = roll_.grid.step();
    Tick by = snap ? std::llround(ticks / static_cast<double>(step)) * step : std::llround(ticks);

    // Together they stop where the first one would get lost: at the start of the clip, or at the end of the loop.
    const ClipFrame& f = stroke_.frame();
    Tick first = edit::kMaxPosition, last = 0;
    for (const auto& n : stroke_.notes())
        if (has(which_, n.id)) {
            first = std::min(first, n.start);
            last = std::max(last, n.start);
        }
    by = std::max(by, (first >= f.firstContent() ? f.firstContent() : 0) - first);
    if (f.loops) {
        const Tick room = std::max<Tick>(0, f.span - 1 - last);
        by = std::min(by, snap ? snapTickDown(room, step) : room);
    }

    const Key& key = roll_.song().key;
    const int target = roll_.allowed(note_.pitch + rows);
    const bool byScale = roll_.keepsScale() && rows != 0;
    const int degrees = byScale ? scaleSteps(note_.pitch, target, key) : 0;
    copying_ = p.mods.isAltDown();
    int pitch = note_.pitch;
    std::vector<NoteId> moved;
    stroke_.setLabel(copying_ ? roll_.ui.tr("Copy notes", "复制音符") : roll_.ui.tr("Move notes", "移动音符"));
    stroke_.apply([&](MidiContent& m) {
        NoteId grabbed = note_.id;
        moved = which_;
        if (copying_) {
            moved.clear();
            const std::size_t count = m.notes.size();
            for (std::size_t i = 0; i < count; ++i) {
                Note n = m.notes[i];
                if (!has(which_, n.id)) continue;
                const NoteId id = stroke_.newId(moved.size());
                if (n.id == grabbed) grabbed = id;
                n.id = id;
                moved.push_back(id);
                m.notes.push_back(n);
            }
        }
        if (degrees != 0) (void)edit::transposeInScale(m, moved, degrees, key);
        (void)edit::moveNotes(m, moved, {by, byScale ? 0 : target - note_.pitch});
        for (const auto& n : m.notes)
            if (n.id == grabbed) {
                pitch = n.pitch;
                start_ = f.toSong(n.start, grab_.pass);
            }
        return moved;
    });
    roll_.select(moved);
    if (snap && by != 0) roll_.markLine(roll_.grid.nearest(roll_.tempo(), start_));
    if (pitch != pitch_) roll_.hear({{pitch, note_.velocity}});
    pitch_ = pitch;
}

void MoveNotes::release(const Pointer& p, bool dragged) {
    if (dragged) {
        move(p);
        stroke_.commit();
        for (const NoteId id : roll_.selection())
            if (roll_.selection().size() <= 200) roll_.motion.flash(id);
    } else {
        click(p);
    }
    roll_.audition.stop();
}

void MoveNotes::click(const Pointer& p) {
    if (press_.mods.isAltDown() && !press_.mods.isCommandDown()) {
        const ClipFrame& f = stroke_.frame();
        const Tick at = roll_.snaps(p.mods) ? roll_.grid.nearest(roll_.tempo(), static_cast<Tick>(press_.tick)) : static_cast<Tick>(press_.tick);
        const Tick start = f.toSong(note_.start, grab_.pass);
        // A note as short as the grid has no line inside: cut it where the pointer is.
        const Tick inside = at > start && at < start + note_.length ? at : static_cast<Tick>(press_.tick);
        std::vector<std::pair<NoteId, Tick>> cuts;
        for (const NoteId id : wasSelected_ ? which_ : std::vector<NoteId>{note_.id}) cuts.emplace_back(id, inside - f.base(grab_.pass));
        stroke_.setLabel(roll_.ui.tr("Split notes", "切开音符"));
        if (cutNotes(roll_, stroke_, cuts)) stroke_.commit();
        return;
    }
    if (!wasSelected_) return;
    if (press_.mods.isCommandDown() || press_.mods.isShiftDown()) {
        std::vector<NoteId> rest = before_;
        rest.erase(std::remove(rest.begin(), rest.end(), note_.id), rest.end());
        roll_.select(std::move(rest));
    } else {
        roll_.select({note_.id});
    }
}

void MoveNotes::cancel() {
    stroke_.cancel();
    roll_.select(which_);
}

std::string MoveNotes::hint() const {
    const auto k = modNames();
    const std::string count = countText(roll_, which_.size()), place = barBeat(roll_.song(), start_) + " " + roll_.rowName(pitch_);
    if (roll_.ui.chinese) return (copying_ ? "复制 " : "移动 ") + count + " → " + place + " · " + k.alt + " 复制 · " + k.shift + (roll_.ui.editor().snap ? " 不吸附 · " : " 吸附 · ") + k.main + " 锁轴 · Esc 取消";
    return (copying_ ? "Copy " : "Move ") + count + " → " + place + " · " + k.alt + " copy · " + k.shift + (roll_.ui.editor().snap ? " no snap · " : " snap · ") + k.main + " lock axis · Esc cancel";
}

// ----------------------------------------------------------------------------------------- resize
ResizeNotes::ResizeNotes(Roll& roll, const Grab& grab, const Pointer& at)
    : Gesture(roll), stroke_(roll, roll.ui.tr("Resize notes", "调整音符长度")), grab_(grab), press_(at) {
    if (const Note* n = stroke_.find(grab.id)) note_ = *n;
    length_ = note_.length;
    if (!roll.isSelected(grab.id)) roll.select({grab.id});
    which_ = roll.selection();
    roll.hear({{note_.pitch, note_.velocity}});
}

void ResizeNotes::move(const Pointer& p) {
    const ClipFrame& f = stroke_.frame();
    const bool snap = roll_.snaps(p.mods) && !p.mods.isCommandDown(), atEnd = grab_.zone == Zone::end;
    const bool stretch = atEnd && p.mods.isAltDown() && which_.size() > 1;
    const Tick start = f.toSong(note_.start, grab_.pass), end = start + note_.length;
    const Tick least = snap ? std::min(roll_.grid.step(), note_.length) : edit::kShortest;
    Tick to = std::llround(static_cast<double>(atEnd ? end : start) + p.tick - press_.tick);
    if (snap) to = roll_.grid.nearest(roll_.tempo(), to);
    if (atEnd) {
        to = std::max(to, start + least);
        if (f.loops) to = std::min(to, f.base(grab_.pass) + f.span);
    } else {
        to = std::clamp(to, std::min(start, f.toSong(f.firstContent(), grab_.pass)), end - least);
    }
    if (snap) roll_.markLine(to);
    stroke_.setLabel(stretch ? roll_.ui.tr("Stretch notes", "伸缩音符") : roll_.ui.tr("Resize notes", "调整音符长度"));
    stroke_.apply([&](MidiContent& m) {
        if (stretch) {
            Tick first = note_.start;
            for (const auto& n : m.notes)
                if (has(which_, n.id)) first = std::min(first, n.start);
            const double before = static_cast<double>(note_.start + note_.length - first), after = static_cast<double>(to - f.base(grab_.pass) - first);
            if (after > 0.0) (void)edit::stretchNotes(m, which_, after / before, first);
        } else {
            (void)edit::resizeNotes(m, which_, atEnd ? edit::Edge::end : edit::Edge::start, to - (atEnd ? end : start));
        }
        if (f.loops)                            // nothing rings on behind the end of a loop
            for (auto& n : m.notes)
                if (has(which_, n.id)) n.length = std::max(edit::kShortest, std::min(n.length, f.span - n.start));
        for (const auto& n : m.notes)
            if (n.id == note_.id) length_ = n.length;
        return which_;
    });
}

void ResizeNotes::release(const Pointer& p, bool dragged) {
    if (dragged) {
        move(p);
        stroke_.commit();
        roll_.drawWith(length_, note_.velocity);
    } else if (!press_.mods.isAnyModifierKeyDown()) {
        roll_.select({note_.id});
        roll_.drawWith(note_.length, note_.velocity);
    }
    roll_.audition.stop();
}

std::string ResizeNotes::hint() const {
    const auto k = modNames();
    const Tick bar = roll_.tempo().barLengthAt(roll_.frame().toSong(note_.start, grab_.pass));
    const std::string length = lengthText(length_, bar, roll_.ui.chinese), more = which_.size() > 1 && grab_.zone == Zone::end ? (roll_.ui.chinese ? " · " + k.alt + " 整组伸缩" : " · " + k.alt + " stretch all") : "";
    if (roll_.ui.chinese) return countText(roll_, which_.size()) + " · 长度 " + length + more + " · " + k.shift + (roll_.ui.editor().snap ? " 不吸附" : " 吸附") + " · Esc 取消";
    return countText(roll_, which_.size()) + " · Length " + length + more + " · " + k.shift + (roll_.ui.editor().snap ? " no snap" : " snap") + " · Esc cancel";
}

// ------------------------------------------------------------------------------------------- draw
DrawNotes::DrawNotes(Roll& roll, const Pointer& at)
    : Gesture(roll), stroke_(roll, roll.stamp != nullptr ? roll.ui.tr("Add chord", "添加和弦") : roll.ui.tr("Draw note", "画音符")), press_(at), shape_(roll.stamp), velocity_(std::clamp(roll.ui.editor().lastVelocity, 1, 127)) {
    const ClipFrame& f = roll.frame();
    song_ = roll.snaps(at.mods) ? roll.grid.down(roll.tempo(), static_cast<Tick>(at.tick)) : static_cast<Tick>(at.tick);
    song_ = std::max(song_, f.start);           // a clip may begin between two lines
    content_ = f.toContent(song_);
    length_ = std::max(edit::kShortest, roll.ui.editor().lastLength);
    pitch_ = roll.allowed(at.pitch);
    write();
    for (const NoteId id : ids_) roll.motion.flash(id);
    roll.select(ids_);
}

void DrawNotes::write() {
    const ClipFrame& f = stroke_.frame();
    if (f.loops) length_ = std::min(length_, f.span - content_);
    const std::vector<int> pitches = shape_ != nullptr ? chordPitches(*shape_, pitch_, roll_.song().key) : std::vector<int>{pitch_};
    stroke_.apply([&](MidiContent& m) {
        ids_.clear();
        for (const int pitch : pitches) {
            Note n;
            n.id = stroke_.newId(ids_.size());
            n.pitch = static_cast<std::uint8_t>(pitch);
            n.velocity = static_cast<std::uint8_t>(velocity_);
            n.start = content_;
            n.length = length_;
            ids_.push_back(n.id);
            m.notes.push_back(n);
        }
        return ids_;
    });
    Audition::Notes notes;
    for (const int pitch : pitches) notes.emplace_back(pitch, velocity_);
    roll_.hear(notes);
}

void DrawNotes::move(const Pointer& p) {
    const int pitch = roll_.allowed(p.pitch);
    Tick length = length_;
    pulling_ = pulling_ || std::abs(p.tick - press_.tick) * roll_.time.scale() >= kPullAfter;
    if (pulling_) {
        const bool snap = roll_.snaps(p.mods);
        const Tick to = snap ? std::max(roll_.grid.nearest(roll_.tempo(), static_cast<Tick>(p.tick)), roll_.grid.next(roll_.tempo(), song_)) : std::max(static_cast<Tick>(p.tick), song_ + edit::kShortest);
        length = to - song_;
        if (snap && length != length_) roll_.markLine(to);
    }
    if (pitch == pitch_ && length == length_) return;
    pitch_ = pitch;
    length_ = length;
    write();
}

void DrawNotes::release(const Pointer& p, bool dragged) {
    if (dragged) move(p);
    stroke_.commit();
    if (pulling_) roll_.drawWith(length_, velocity_);
    if (shape_ != nullptr && !roll_.stampStays) roll_.stamp = nullptr;
    roll_.audition.stop();
}

void DrawNotes::cancel() {
    stroke_.cancel();
    roll_.select({});
}

std::string DrawNotes::hint() const {
    const auto k = modNames();
    const std::string place = roll_.rowName(pitch_) + " · " + barBeat(roll_.song(), song_), length = lengthText(length_, roll_.tempo().barLengthAt(song_), roll_.ui.chinese);
    if (roll_.ui.chinese) return place + " · 长度 " + length + " · 上下改音高 · 左右改长度 · " + k.shift + " 不吸附 · Esc 取消";
    return place + " · Length " + length + " · Up/down pitch · Left/right length · " + k.shift + " no snap · Esc cancel";
}

// ------------------------------------------------------------------------------------------ paint
PaintNotes::PaintNotes(Roll& roll, const Pointer& at)
    : Gesture(roll), stroke_(roll, roll.ui.tr("Paint notes", "刷音符")), press_(at), last_(at.tick), lastPitch_(roll.allowed(at.pitch)), velocity_(std::clamp(roll.ui.editor().lastVelocity, 1, 127)) {
    paint(static_cast<Tick>(at.tick), lastPitch_, at.mods.isShiftDown());
    write();
}

void PaintNotes::paint(Tick song, int pitch, bool alone) {
    const ClipFrame& f = stroke_.frame();
    const Tick line = roll_.grid.down(roll_.tempo(), song);
    if (line < f.start || (f.loops && line >= f.end)) return;
    const Tick start = f.toContent(line), length = roll_.grid.next(roll_.tempo(), line) - line;
    for (auto& cell : cells_) {
        if (cell.start != start || (cell.pitch != pitch && !alone)) continue;
        cell = {start, length, pitch, alone};
        return;
    }
    if (!alone)                                 // what is there already stays as it is
        for (const auto& n : stroke_.notes())
            if (n.pitch == pitch && n.start <= start && n.end() > start) return;
    cells_.push_back({start, length, pitch, alone});
    roll_.hear({{pitch, velocity_}});
}

void PaintNotes::write() {
    if (cells_.empty()) return;
    stroke_.apply([&](MidiContent& m) {
        for (const auto& cell : cells_)
            if (cell.alone) m.notes.erase(std::remove_if(m.notes.begin(), m.notes.end(), [&](const Note& n) { return n.start >= cell.start && n.start < cell.start + cell.length; }), m.notes.end());
        const std::size_t known = ids_.size();
        for (std::size_t i = 0; i < cells_.size(); ++i) {
            Note n;
            n.id = stroke_.newId(i);
            n.pitch = static_cast<std::uint8_t>(cells_[i].pitch);
            n.velocity = static_cast<std::uint8_t>(velocity_);
            n.start = cells_[i].start;
            n.length = cells_[i].length;
            if (i >= known) ids_.push_back(n.id);
            m.notes.push_back(n);
        }
        return ids_;
    });
}

void PaintNotes::move(const Pointer& p) {
    const bool alone = p.mods.isShiftDown();
    const int pitch = alone ? roll_.allowed(p.pitch) : roll_.allowed(press_.pitch);
    const std::size_t known = cells_.size();
    // Cell by cell from where the pointer was.
    const double step = static_cast<double>(roll_.grid.step()), way = p.tick - last_;
    const int steps = std::min(4000, static_cast<int>(std::ceil(std::abs(way) / (step * 0.5))));
    for (int i = 1; i <= steps; ++i) {
        const double t = static_cast<double>(i) / steps;
        paint(static_cast<Tick>(last_ + way * t), alone ? roll_.allowed(static_cast<int>(std::lround(lastPitch_ + (pitch - lastPitch_) * t))) : pitch, alone);
    }
    if (steps == 0) paint(static_cast<Tick>(p.tick), pitch, alone);
    last_ = p.tick;
    lastPitch_ = pitch;
    write();
    for (std::size_t i = known; i < ids_.size(); ++i) roll_.motion.flash(ids_[i]);
}

void PaintNotes::release(const Pointer& p, bool dragged) {
    if (dragged) move(p);
    stroke_.commit();
    roll_.select(ids_);
    roll_.audition.stop();
}

void PaintNotes::cancel() {
    stroke_.cancel();
    roll_.audition.stop();
}

std::string PaintNotes::hint() const {
    const auto k = modNames();
    if (roll_.ui.chinese) return "刷子 · " + countText(roll_, cells_.size()) + " · " + k.shift + " 跟随音高并替换同一列 · Esc 取消";
    return "Brush · " + countText(roll_, cells_.size()) + " · " + k.shift + " follows the pitch and replaces the column · Esc cancel";
}

// ------------------------------------------------------------------------------------------ erase
EraseNotes::EraseNotes(Roll& roll, const Pointer& at) : Gesture(roll), stroke_(roll, roll.ui.tr("Delete notes", "删除音符")), last_(at) { touch(at); }

void EraseNotes::touch(const Pointer& p) {
    std::vector<Note> fresh;
    along(roll_, last_, p, [&](double tick, int pitch) {
        const auto hit = roll_.noteAt(tick, pitch);
        if (!hit || has(gone_, hit->note->id)) return;
        insertSorted(gone_, hit->note->id);
        fresh.push_back(*hit->note);
    });
    last_ = p;
    if (fresh.empty()) return;
    stroke_.apply([&](MidiContent& m) {
        m.notes.erase(std::remove_if(m.notes.begin(), m.notes.end(), [&](const Note& n) { return has(gone_, n.id); }), m.notes.end());
        return std::vector<NoteId>{};
    });
    for (const auto& n : fresh) roll_.motion.die(n);
}

void EraseNotes::move(const Pointer& p) { touch(p); }

void EraseNotes::release(const Pointer& p, bool dragged) {
    if (dragged) touch(p);
    if (gone_.empty() && !dragged && onNothing) onNothing(p);
    stroke_.commit();
}

std::string EraseNotes::hint() const {
    if (gone_.empty()) return {};
    return roll_.ui.chinese ? "删除 " + countText(roll_, gone_.size()) + " · 按住拖动连续擦除 · Esc 取消" : "Deleted " + countText(roll_, gone_.size()) + " · Keep dragging to erase more · Esc cancel";
}

// ------------------------------------------------------------------------------------------- mute
MuteNotes::MuteNotes(Roll& roll, const Pointer& at) : Gesture(roll), stroke_(roll, roll.ui.tr("Mute notes", "静音音符")), last_(at) { touch(at); }

void MuteNotes::touch(const Pointer& p) {
    const std::size_t known = touched_.size();
    along(roll_, last_, p, [&](double tick, int pitch) {
        const auto hit = roll_.noteAt(tick, pitch);
        if (!hit) return;
        if (!mute_) mute_ = !hit->note->muted;
        // The first press on one of several selected notes means all of them.
        if (touched_.empty() && roll_.isSelected(hit->note->id)) touched_ = roll_.selection();
        else insertSorted(touched_, hit->note->id);
    });
    last_ = p;
    if (touched_.size() == known) return;
    stroke_.setLabel(*mute_ ? roll_.ui.tr("Mute notes", "静音音符") : roll_.ui.tr("Unmute notes", "取消静音音符"));
    stroke_.apply([&](MidiContent& m) {
        for (auto& n : m.notes)
            if (has(touched_, n.id)) n.muted = *mute_;
        return std::vector<NoteId>{};
    });
}

void MuteNotes::move(const Pointer& p) { touch(p); }

void MuteNotes::release(const Pointer& p, bool dragged) {
    if (dragged) touch(p);
    stroke_.commit();
}

// ------------------------------------------------------------------------------------------ split
bool cutNotes(Roll& roll, Stroke& stroke, const std::vector<std::pair<NoteId, Tick>>& cuts) {
    struct Half { NoteId left, right; };
    std::vector<Half> halves;
    const auto cutsThrough = [&](const Note& n) -> std::optional<Tick> {
        for (const auto& [id, at] : cuts)
            if (id == n.id && at - n.start >= edit::kShortest && n.end() - at >= edit::kShortest) return at;
        return std::nullopt;
    };
    if (std::none_of(stroke.notes().begin(), stroke.notes().end(), [&](const Note& n) { return cutsThrough(n).has_value(); })) return false;
    stroke.apply([&](MidiContent& m) {
        halves.clear();
        const std::size_t count = m.notes.size();
        for (std::size_t i = 0; i < count; ++i) {
            const auto at = cutsThrough(m.notes[i]);
            if (!at) continue;
            Note right = m.notes[i];
            right.id = stroke.newId(halves.size());
            right.start = *at;
            right.length = m.notes[i].end() - *at;
            m.notes[i].length = *at - m.notes[i].start;
            halves.push_back({m.notes[i].id, right.id});
            m.notes.push_back(right);
        }
        return std::vector<NoteId>{};
    });
    const double apart = 3.0 / roll.time.scale();
    std::vector<NoteId> selected = roll.selection();
    for (const auto& h : halves) {
        roll.motion.glide(h.left, 0.0, 0.0f, -apart);
        roll.motion.glide(h.right, apart, 0.0f, -apart);
        if (roll.isSelected(h.left)) selected.push_back(h.right);
    }
    roll.select(std::move(selected));
    return true;
}

SplitNotes::SplitNotes(Roll& roll, const Pointer& at) : Gesture(roll), stroke_(roll, roll.ui.tr("Split notes", "切开音符")), press_(at), now_(at) {}

void SplitNotes::release(const Pointer& p, bool dragged) {
    const ClipFrame& f = stroke_.frame();
    const bool snap = roll_.snaps(p.mods);
    std::vector<std::pair<NoteId, Tick>> cuts;
    const auto cut = [&](const Shown& s, double tick) {
        const Tick exact = static_cast<Tick>(tick), line = snap ? roll_.grid.nearest(roll_.tempo(), exact) : exact;
        cuts.emplace_back(s.note->id, (line > s.start && line < s.end() ? line : exact) - f.base(s.pass));
    };
    if (!dragged) {
        const auto hit = roll_.noteAt(press_.tick, press_.pitch);
        if (!hit) return;
        cut(*hit, press_.tick);
        const Tick at = cuts.front().second;
        if (roll_.isSelected(hit->note->id))
            for (const NoteId id : roll_.selection())
                if (id != hit->note->id) cuts.emplace_back(id, at);
    } else {
        const Pointer &a = press_.row <= p.row ? press_ : p, &b = press_.row <= p.row ? p : press_;
        roll_.visit(std::min(a.tick, b.tick), std::max(a.tick, b.tick) + 1.0, [&](const Shown& s) {
            const double row = 127.5 - s.note->pitch;                       // the middle of its row
            if (row < a.row - 0.5 || row > b.row + 0.5) return;
            const double t = b.row - a.row < 1.0e-6 ? 0.5 : std::clamp((row - a.row) / (b.row - a.row), 0.0, 1.0), tick = a.tick + (b.tick - a.tick) * t;
            if (tick > static_cast<double>(s.start) && tick < static_cast<double>(s.end())) cut(s, tick);
        });
    }
    if (cutNotes(roll_, stroke_, cuts)) stroke_.commit();
}

void SplitNotes::draw(Canvas& c) const {
    const float x0 = roll_.time.toView(press_.tick), y0 = roll_.rows.toView(press_.row), x1 = roll_.time.toView(now_.tick), y1 = roll_.rows.toView(now_.row);
    if (std::hypot(x1 - x0, y1 - y0) < 3.0f) return;
    c.line(x0, y0, x1, y1, roll_.ui.theme->text.withAlpha(0.9f), 1.5f);
    c.circle(x0, y0, 2.5f, roll_.ui.theme->text);
}

// ------------------------------------------------------------------------------------------ select
RubberBand::RubberBand(Roll& roll, const Pointer& at, Mode mode) : Gesture(roll), press_(at), now_(at), mode_(mode), before_(roll.ui.editor().notesByClip()) {
    for (auto& [id, notes] : before_) std::sort(notes.begin(), notes.end());
}

void RubberBand::move(const Pointer& p) {
    now_ = p;
    const double from = std::min(press_.tick, p.tick), to = std::max(press_.tick, p.tick), top = std::min(press_.row, p.row), bottom = std::max(press_.row, p.row);
    NotesByClip inside;
    const auto consider = [&](ClipId clip, const Shown& s) {
        const double row = 127.0 - s.note->pitch;
        if (row < bottom && row + 1.0 > top) inside[clip].push_back(s.note->id);
    };
    const double right = std::max(to, from + 1.0);
    roll_.visit(from, right, [&](const Shown& s) { consider(roll_.clipId(), s); });
    for (const auto& part : roll_.participants())
        if (part.clip != roll_.clip()) Roll::visitPart(part, from, right, [&](const Shown& s) { consider(part.clip->id, s); });
    // One loop pass can be inside the box several times. Toggling is per original note.
    for (auto& [id, ids] : inside) {
        std::sort(ids.begin(), ids.end());
        ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    }
    if (mode_ != Mode::replace) {
        for (const auto& [id, previous] : before_) {
            auto& ids = inside[id];
            if (mode_ == Mode::add) ids.insert(ids.end(), previous.begin(), previous.end());
            else {
                std::vector<NoteId> out;
                std::set_symmetric_difference(ids.begin(), ids.end(), previous.begin(), previous.end(), std::back_inserter(out));
                if (out.empty()) inside.erase(id);
                else ids = std::move(out);
            }
        }
    }
    roll_.selectOwned(std::move(inside));
    roll_.ui.requestFrame();
}

void RubberBand::release(const Pointer& p, bool dragged) {
    if (dragged) move(p);
    else if (mode_ == Mode::replace) roll_.select({});
}

void RubberBand::draw(Canvas& c) const {
    const float x0 = roll_.time.toView(std::min(press_.tick, now_.tick)), x1 = roll_.time.toView(std::max(press_.tick, now_.tick));
    const float y0 = roll_.rows.toView(std::min(press_.row, now_.row)), y1 = roll_.rows.toView(std::max(press_.row, now_.row));
    if (x1 - x0 < 1.0f && y1 - y0 < 1.0f) return;
    const RectF r{x0, y0, x1 - x0, y1 - y0};
    const Color color = roll_.ui.theme->accent;
    c.box(r, color.withAlpha(0.12f), 3.0f);
    c.outline(r, color.withAlpha(0.9f), 3.0f, 1.0f);
}

std::string RubberBand::hint() const {
    std::size_t selected = 0;
    for (const auto& [id, ids] : roll_.ui.editor().notesByClip()) selected += ids.size();
    const std::string count = countText(roll_, selected);
    return roll_.ui.chinese ? "选中 " + count + " · 碰到就算 · Esc 取消" : count + " selected · Touching is enough · Esc cancel";
}

SlideSelect::SlideSelect(Roll& roll, const Pointer& at) : Gesture(roll), last_(at), before_(roll.selection()) { move(at); }

void SlideSelect::move(const Pointer& p) {
    std::vector<NoteId> ids = roll_.selection();
    along(roll_, last_, p, [&](double tick, int pitch) {
        if (const auto hit = roll_.noteAt(tick, pitch)) insertSorted(ids, hit->note->id);
    });
    last_ = p;
    roll_.select(std::move(ids));
}

// ---------------------------------------------------------------------------------------- velocity
DragVelocity::DragVelocity(Roll& roll, const Grab& grab, const Pointer& at, View& area)
    : Gesture(roll), stroke_(roll, roll.ui.tr("Change velocity", "调整力度")), press_(at), area_(area) {
    if (const Note* n = stroke_.find(grab.id)) note_ = *n;
    song_ = roll.frame().toSong(note_.start, grab.pass);
    if (!roll.isSelected(grab.id)) roll.select({grab.id});
    which_ = roll.selection();
    move(at);
}

DragVelocity::~DragVelocity() {
    if (roll_.ui.overlay != nullptr) roll_.ui.overlay->hideValue();
}

void DragVelocity::move(const Pointer& p) {
    const int by = static_cast<int>(std::lround((press_.y - p.y) * 0.5f));
    int now = note_.velocity;
    if (by != 0 || stroke_.isOpen()) {
        stroke_.apply([&](MidiContent& m) {
            (void)edit::scaleVelocity(m, which_, 1.0, by);
            for (const auto& n : m.notes)
                if (n.id == note_.id) now = n.velocity;
            return std::vector<NoteId>{};
        });
        roll_.drawWith(note_.length, now);
    }
    if (roll_.ui.overlay == nullptr) return;
    const RectF r{roll_.time.toView(static_cast<double>(song_)), roll_.rowTop(note_.pitch), static_cast<float>(static_cast<double>(note_.length) * roll_.time.scale()), roll_.rowHeight()};
    const std::string change = which_.size() > 1 && by != 0 ? " (" + std::string(by > 0 ? "+" : "") + std::to_string(by) + ")" : "";
    roll_.ui.overlay->showValue(area_, r, std::to_string(now) + change);
}

void DragVelocity::release(const Pointer& p, bool dragged) {
    if (dragged) move(p);
    stroke_.commit();
}

// ------------------------------------------------------------------------------------------- others
void PanView::move(const Pointer& p) {
    roll_.time.scrollBy(static_cast<double>(last_.x - p.x), false);
    roll_.rows.scrollBy(static_cast<double>(last_.y - p.y), false);
    last_ = p;
    roll_.ui.requestFrame();
}

void Scrub::move(const Pointer& p) {
    const Tick at = std::max<Tick>(0, static_cast<Tick>(p.tick));
    roll_.ui.engine().setPosition(roll_.snaps(p.mods) ? roll_.grid.nearest(roll_.tempo(), at) : at);
    roll_.ui.requestFrame();
}

}  // namespace bitlody::ui::roll
