// Everything the mouse does with clips, and on the empty places between them.
#include "ui/arrange/ClipMath.h"
#include "ui/arrange/ClipPainter.h"
#include "ui/arrange/Gesture.h"
#include "ui/arrange/SongDrag.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>
#include <unordered_set>
#include <utility>

namespace bitlody::ui::arrange {

using edit::Edge;
using Cursor = juce::MouseCursor;

// ------------------------------------------------------------------------------------------- helpers
Magnets::Magnets(const Stage& stage, const std::vector<ClipId>& without) : stage_(stage) {
    const Project& p = stage.index.song();
    const std::unordered_set<ClipId> held(without.begin(), without.end());
    for (const auto& t : p.tracks)
        for (const auto& c : t->clips)
            if (held.count(c->id) == 0) {
                places_.push_back(c->start);
                places_.push_back(c->end());
            }
    for (const auto& m : p.markers) {
        places_.push_back(m.pos);
        if (m.length > 0) places_.push_back(m.pos + m.length);
    }
    places_.push_back(p.loop.start);
    places_.push_back(p.loop.end);
    places_.push_back(static_cast<Tick>(std::llround(stage.ui.engine().transport().tick)));
    std::sort(places_.begin(), places_.end());
    places_.erase(std::unique(places_.begin(), places_.end()), places_.end());
}

std::optional<double> Magnets::nearest(double tick) const {
    const auto after = std::lower_bound(places_.begin(), places_.end(), tick, [](Tick a, double t) { return static_cast<double>(a) < t; });
    std::optional<double> best;
    const double reach = kReach / stage_.axis.perTick();
    const auto look = [&](Tick place) {
        const double distance = static_cast<double>(place) - tick;
        if (std::abs(distance) <= reach && (!best || std::abs(distance) < std::abs(*best))) best = distance;
    };
    if (after != places_.end()) look(*after);
    if (after != places_.begin()) look(*std::prev(after));
    return best;
}

Tick Magnets::snap(double tick, juce::ModifierKeys mods) const {
    if (stage_.snaps(mods))
        if (const auto distance = nearest(tick)) return static_cast<Tick>(std::llround(tick + *distance));
    return stage_.snapped(tick, mods);
}

Tick Magnets::snapWhole(double start, Tick length, juce::ModifierKeys mods) const {
    if (stage_.snaps(mods)) {
        const auto a = nearest(start), b = nearest(start + static_cast<double>(length));
        if (a || b) return std::max<Tick>(0, static_cast<Tick>(std::llround(start + (!b || (a && std::abs(*a) <= std::abs(*b)) ? *a : *b))));
    }
    return stage_.snapped(start, mods);
}

bool takeHold(Stage& stage, ClipId clip, juce::ModifierKeys mods) {
    stage.effects.seen(clip);
    if (stage.index.isSelected(clip)) return true;
    if ((mods.isShiftDown() || mods.isCommandDown()) && !mods.isAltDown()) stage.toggle(clip);
    else stage.selectOnly(clip);
    stage.refresh();
    return false;
}

bool cutClips(Stage& stage, std::vector<ClipId> ids, Tick at) {
    ids.erase(std::remove_if(ids.begin(), ids.end(), [&](ClipId id) {
        const auto place = stage.index.find(id);
        return !place || at <= place.clip->start || at >= place.clip->end();
    }), ids.end());
    if (ids.empty()) return false;
    std::vector<std::pair<ClipId, ClipId>> halves;
    const auto done = stage.ui.doc().edit({ids.size() == 1 ? stage.ui.tr("Split clip", "切开片段") : stage.ui.tr("Split clips", "切开多个片段")}, [&](Project& p) -> Result<void> {
        for (const ClipId id : ids) {
            const auto right = edit::splitClip(p, id, at);
            if (!right) return right.error();
            halves.emplace_back(id, *right);
        }
        return {};
    });
    if (!done) return false;
    stage.refresh();
    auto selected = stage.ui.editor().clips;
    const std::size_t before = selected.size();
    for (const auto& [left, right] : halves) {
        if (stage.index.isSelected(left)) selected.push_back(right);
        stage.effects.split(left, right);
    }
    if (selected.size() != before) stage.selectClips(std::move(selected));
    return true;
}

namespace {

std::string modKey() { return shortcutText("ctrl"); }
std::string altKey() { return shortcutText("alt"); }
std::string counted(const UiContext& ui, std::size_t n) { return n == 1 ? ui.tr("1 clip", "1 个片段") : std::to_string(n) + ui.tr(" clips", " 个片段"); }
bool contains(const std::vector<ClipId>& ids, ClipId id) { return std::find(ids.begin(), ids.end(), id) != ids.end(); }

// The clips a gesture works on: the whole selection when the clip belongs to it.
std::vector<ClipId> clipsFor(const Stage& stage, ClipId grabbed) {
    auto ids = stage.index.isSelected(grabbed) ? stage.selectedClips() : std::vector<ClipId>{grabbed};
    return ids.empty() ? std::vector<ClipId>{grabbed} : ids;
}

std::string dbText(double db) { return db <= kSilenceDb ? "-inf dB" : (db > 0.0 ? "+" : "") + juce::String(db, 1).toStdString() + " dB"; }

// ---------------------------------------------------------------------------------- common to all of them
class ClipGesture : public Gesture {
public:
    ClipGesture(Stage& stage, const Pointer& at, ClipId grabbed, std::string label)
        : s(stage), from(at), grabbed(grabbed), ids(clipsFor(stage, grabbed)), clip(*stage.index.find(grabbed).clip), label_(std::move(label)) {}

    void finish(const Pointer&) override {
        if (drag) drag->finish(finalLabel());
        for (const ClipId id : ids) s.effects.flash(id, s.theme().text.withAlpha(0.55f));
    }
    void cancel() override { drag.reset(); }
    void abandon() override {
        if (drag) drag->abandon();
        drag.reset();
    }
    void tick(double dt) override {
        if (s.ui.reducedMotion) lifted_.finish();
        if (drag && lifted_.step(dt)) s.ui.requestFrame();
    }

protected:
    // The first step opens the undo group: a click must not leave anything behind.
    SongDrag& song() {
        if (!drag) {
            drag = std::make_unique<SongDrag>(s.ui, label_);
            lifted_.restart();
        }
        return *drag;
    }
    float lifted() const noexcept { return std::max(0.01f, lifted_.easeOut()); }
    virtual std::string finalLabel() const { return {}; }
    std::string noSnap() const { return std::string("Shift ") + (s.ui.editor().snap ? s.ui.tr("no snap", "不吸附") : s.ui.tr("snap", "吸附")); }
    std::string escape() const { return std::string("Esc ") + s.ui.tr("cancel", "取消"); }

    Stage& s;
    const Pointer from;
    const ClipId grabbed;
    const std::vector<ClipId> ids;
    const Clip clip;                                // as it was
    std::unique_ptr<SongDrag> drag;

private:
    std::string label_;
    Progress lifted_{0.06f};
};

// -------------------------------------------------------------------------------------------- moving
class MoveClips final : public ClipGesture {
public:
    MoveClips(Stage& stage, const Pointer& at, ClipId grabbed, bool wasSelected)
        : ClipGesture(stage, at, grabbed, stage.ui.tr("Move clips", "移动片段")), wasSelected_(wasSelected), linked_(at.mods.isAltDown() && at.mods.isShiftDown()), shiftHeld_(at.mods.isShiftDown()),
          magnets_(stage, ids), pointer_(at) {
        for (const ClipId id : ids)
            if (const auto p = stage.index.find(id)) {
                first_ = std::min(first_, p.clip->start);
                hasMidi_ |= p.clip->type == ClipType::midi;
            }
    }

    void move(const Pointer& at) override {
        pointer_ = at;
        SongDrag& d = song();
        copies_ = at.mods.isAltDown();
        // Shift has chosen linked copies, or added to the selection, when the drag began. It means "do not snap" only
        // when it is pressed again.
        juce::ModifierKeys mods = at.mods;
        if (!mods.isShiftDown()) shiftHeld_ = false;
        if (shiftHeld_) mods = mods.withoutFlags(juce::ModifierKeys::shiftModifier);

        // The clip that was grabbed goes to a line of the grid, the others keep their distance to it.
        const Tick to = magnets_.snapWhole(static_cast<double>(clip.start) + at.tick - from.tick, clip.length, mods);
        Tick ticks = std::max(to - clip.start, -first_);

        const Track* owner = nullptr;
        d.before().findClip(grabbed, &owner);
        const int home = owner != nullptr ? d.before().trackIndex(owner->id) : -1;
        bool fresh = s.isBelowTracks(at.y);
        int rows = 0;
        if (const Row* row = s.rowAt(at.y); row != nullptr && !fresh && row->index >= 0) rows = row->index - home;
        // Ctrl keeps the movement on one axis: the one with more distance behind it.
        if (mods.isCommandDown()) {
            if (std::abs(at.x - from.x) >= std::abs(at.y - from.y)) {
                rows = 0;
                fresh = false;
            } else {
                ticks = 0;
            }
        }
        if (rows != 0 && !edit::shiftedTargets(d.before(), ids, ticks, rows)) rows = rows_;     // these clips cannot go there: stay on the last track that was all right
        if (!fresh) rows_ = rows;
        if (ticks != ticks_ && s.snaps(mods)) s.effects.snapped(clip.start + ticks);
        fresh_ = fresh;
        ticks_ = ticks;

        if (!copies_ && ticks == 0 && rows == 0 && !fresh) {
            d.rest();
            held_ = ids;
            return;
        }
        d.step([this, ticks, rows, fresh, copy = copies_](Project& p) -> Result<void> {
            auto targets = edit::shiftedTargets(p, ids, ticks, fresh ? 0 : rows);
            if (!targets) return targets.error();
            if (fresh)
                if (auto r = toNewTracks(p, *targets); !r) return r;
            if (!copy) {
                held_ = ids;
                return edit::moveClips(p, *targets);
            }
            auto made = edit::copyClips(p, *targets, linked_);
            if (!made) return made.error();
            held_ = std::move(*made);
            return {};
        });
    }

    void finish(const Pointer&) override {
        if (drag) drag->finish(finalLabel());
        s.refresh();
        if (copies_ && !held_.empty()) s.selectClips(held_, held_.front());
        else s.selectClips(ids, grabbed);
        for (const ClipId id : held_) s.effects.flash(id, s.theme().text.withAlpha(0.55f));
    }

    void click(const Pointer& at) override {
        if (at.mods.isAltDown()) {
            if (!at.mods.isCommandDown() && !at.mods.isShiftDown()) cutClips(s, ids, s.snapped(at.tick, at.mods));
        } else if (wasSelected_) {
            if (at.mods.isCommandDown() || at.mods.isShiftDown()) s.toggle(grabbed);
            else s.selectOnly(grabbed);
        }
    }

    void cancel() override {
        // Back to where they were, visibly.
        struct Old { ClipId id; float x, y; };
        std::vector<Old> old;
        const auto placeOf = [&](ClipId id) -> std::optional<Old> {
            const auto p = s.index.find(id);
            const Row* row = p ? s.rows.find(p.track->id) : nullptr;
            return row != nullptr ? std::optional<Old>(Old{id, s.axis.xOf(p.clip->start), row->y()}) : std::nullopt;
        };
        if (!copies_)
            for (const ClipId id : ids)
                if (const auto o = placeOf(id)) old.push_back(*o);
        ClipGesture::cancel();
        s.refresh();
        for (const Old& o : old)
            if (const auto now = placeOf(o.id)) s.effects.glide(o.id, o.x - now->x, o.y - now->y);
    }

    float lift(ClipId id) const override { return drag && contains(held_, id) ? lifted() : 0.0f; }

    void draw(Canvas& c) override {
        if (!copies_ || !drag) return;
        // A plus beside the pointer: letting go now makes copies.
        const Theme& t = s.theme();
        const bool link = linked_ && hasMidi_;
        const RectF r{pointer_.x + 12.0f, pointer_.y + 10.0f, link ? 30.0f : 16.0f, 16.0f};
        c.shadow(r, 8.0f, 6.0f, t.shadow);
        c.box(r, t.accent, 8.0f);
        c.iconIn("plus", {r.x + 1.0f, r.y, 14.0f, 16.0f}, 10.0f, t.textOnAccent);
        if (link) c.iconIn("link-simple", {r.x + 14.0f, r.y, 14.0f, 16.0f}, 11.0f, t.textOnAccent);
    }

    juce::MouseCursor::StandardCursorType cursor(juce::ModifierKeys mods) const override { return mods.isAltDown() ? Cursor::CopyingCursor : Cursor::DraggingHandCursor; }
    Follow follows() const override { return Follow::everywhere; }

    std::string readout() const override {
        if (!drag) return {};
        const UiContext& ui = s.ui;
        const std::string what = !copies_ ? ui.tr("Move ", "移动 ") : linked_ && hasMidi_ ? ui.tr("Linked copy of ", "链接复制 ") : ui.tr("Copy ", "复制 ");
        return what + counted(ui, ids.size()) + " → " + s.position(static_cast<double>(clip.start + ticks_)) + (fresh_ ? ui.tr(" on a new track", " 到新轨道") : "") + " · " + altKey() + " " + ui.tr("copy", "复制") + " · "
               + noSnap() + " · " + modKey() + " " + ui.tr("lock axis", "锁轴") + " · " + escape();
    }

private:
    std::string finalLabel() const override {
        const UiContext& ui = s.ui;
        return !copies_ ? ui.tr("Move clips", "移动片段") : linked_ && hasMidi_ ? ui.tr("Copy clips as links", "链接复制片段") : ui.tr("Copy clips", "复制片段");
    }

    // Below the last track: every track that clips come from gets a new one like itself.
    static Result<void> toNewTracks(Project& p, std::vector<edit::ClipTarget>& targets) {
        std::vector<std::pair<TrackId, TrackId>> made;
        for (auto& t : targets) {
            const Track* owner = nullptr;
            p.findClip(t.clip, &owner);
            const TrackId source = owner->id;
            auto known = std::find_if(made.begin(), made.end(), [&](const auto& m) { return m.first == source; });
            if (known == made.end()) {
                const auto fresh = trackLike(p, source);
                if (!fresh) return fresh.error();
                known = made.insert(made.end(), {source, *fresh});
            }
            t.track = known->second;
        }
        return {};
    }

    const bool wasSelected_, linked_;
    bool shiftHeld_;
    const Magnets magnets_;
    Tick first_ = edit::kMaxPosition, ticks_ = 0;
    int rows_ = 0;
    bool copies_ = false, fresh_ = false, hasMidi_ = false;
    std::vector<ClipId> held_;                      // the ones in the hand: moved clips or fresh copies
    Pointer pointer_;
};

// -------------------------------------------------------------------------------------------- edges
class ResizeClips final : public ClipGesture {
public:
    ResizeClips(Stage& stage, const Pointer& at, ClipId grabbed, Edge edge, Pull pull) : ClipGesture(stage, at, grabbed, labelFor(stage.ui, pull)), edge_(edge), pull_(pull), magnets_(stage, ids) {
        place_ = old_ = edge == Edge::start ? clip.start : clip.end();
    }

    void move(const Pointer& at) override {
        const juce::ModifierKeys mods = at.mods;
        const bool snapping = s.snaps(mods) && !mods.isCommandDown();
        const double wanted = static_cast<double>(old_) + at.tick - from.tick;
        Tick to = snapping ? magnets_.snap(wanted, mods) : std::max<Tick>(0, static_cast<Tick>(std::llround(wanted)));
        // Not shorter than one step of the grid, or what core allows without it.
        const Tick least = std::min(clip.length, snapping ? s.grid.stepAt(s.index.tempo(), clip.start) : edit::kShortest);
        to = edge_ == Edge::start ? std::min(to, clip.end() - least) : std::max(to, clip.start + least);
        const Tick by = to - old_;
        if (to != place_ && snapping) s.effects.snapped(to);
        place_ = to;
        if (by == 0) {
            if (drag) drag->rest();
            return;
        }
        song().step([ids = ids, edge = edge_, pull = pull_, by](Project& p) -> Result<void> {
            for (const ClipId id : ids) {
                const Clip* c = p.findClip(id);
                if (c == nullptr) continue;         // another one of them has covered it
                const Tick at = (edge == Edge::start ? c->start : c->end()) + by;
                if (pull == Pull::edge) {
                    if (const auto r = edit::resizeClip(p, id, edge, at); !r) return r.error();
                } else if (auto r = pull == Pull::loop ? repeatClip(p, id, std::max(at, c->start + edit::kShortest)) : stretchClip(p, id, edge, at); !r) {
                    return r;
                }
            }
            return {};
        });
    }

    void click(const Pointer& at) override {
        if (!at.mods.isAltDown() && s.ui.editor().clips.size() > 1 && !at.mods.isCommandDown() && !at.mods.isShiftDown()) s.selectOnly(grabbed);
    }

    juce::MouseCursor::StandardCursorType cursor(juce::ModifierKeys) const override { return edge_ == Edge::start ? Cursor::LeftEdgeResizeCursor : Cursor::RightEdgeResizeCursor; }

    std::string readout() const override {
        const UiContext& ui = s.ui;
        // Where the edge really is: the content of a clip can end earlier than the hand goes.
        const auto now = s.index.find(grabbed);
        const Tick start = now ? now.clip->start : clip.start, end = pull_ == Pull::loop ? place_ : now ? now.clip->end() : clip.end();
        const std::string what = pull_ == Pull::loop ? ui.tr("Repeat up to ", "重复到 ") : pull_ == Pull::stretch ? ui.tr("Stretch to ", "伸缩到 ") : edge_ == Edge::start ? ui.tr("Start ", "起点 ") : ui.tr("End ", "终点 ");
        return what + s.position(static_cast<double>(edge_ == Edge::start ? start : end)) + " · " + s.length(start, end) + " · " + noSnap() + " · " + escape();
    }

private:
    static std::string labelFor(const UiContext& ui, Pull pull) {
        return pull == Pull::loop ? ui.tr("Repeat clips", "重复片段") : pull == Pull::stretch ? ui.tr("Stretch clips", "伸缩片段") : ui.tr("Resize clips", "改变片段长度");
    }
    const Edge edge_;
    const Pull pull_;
    const Magnets magnets_;
    Tick old_ = 0, place_ = 0;
};

// The first line of a loop: how much of the content is repeated.
class ChangeLoop final : public ClipGesture {
public:
    ChangeLoop(Stage& stage, const Pointer& at, ClipId grabbed) : ClipGesture(stage, at, grabbed, stage.ui.tr("Change loop length", "改变循环长度")), length_(clip.loopLength) {}
    void move(const Pointer& at) override {
        const Tick begin = clip.start - floorMod(clip.offset, clip.loopLength), end = s.snapped(static_cast<double>(begin + clip.loopLength) + at.tick - from.tick, at.mods);
        length_ = std::max(end - begin, s.snaps(at.mods) ? s.grid.stepAt(s.index.tempo(), clip.start) : edit::kShortest);
        if (length_ != clip.loopLength || drag) song().step([id = grabbed, length = length_](Project& p) { return edit::setClipLoop(p, id, true, length); });
    }
    juce::MouseCursor::StandardCursorType cursor(juce::ModifierKeys) const override { return Cursor::LeftRightResizeCursor; }
    std::string readout() const override { return s.ui.tr("Loop length ", "循环长度 ") + s.length(clip.start, clip.start + length_) + " · " + noSnap() + " · " + escape(); }

private:
    Tick length_;
};

class SlipClips final : public ClipGesture {
public:
    SlipClips(Stage& stage, const Pointer& at, ClipId grabbed) : ClipGesture(stage, at, grabbed, stage.ui.tr("Slip content", "滑移内容")) {}
    void move(const Pointer& at) override {
        const double by = at.tick - from.tick;
        // The content moves by whole steps of the grid and keeps its small shifts.
        const Tick step = s.snaps(at.mods) ? s.grid.stepAt(s.index.tempo(), clip.start) : 1;
        by_ = static_cast<Tick>(std::llround(by / static_cast<double>(step))) * step;
        if (by_ == 0 && !drag) return;
        song().step([ids = ids, by = by_](Project& p) -> Result<void> {
            for (const ClipId id : ids)
                if (auto r = slipClip(p, id, by); !r) return r;
            return {};
        });
    }
    bool showsHidden(ClipId id) const override { return drag != nullptr && contains(ids, id); }
    juce::MouseCursor::StandardCursorType cursor(juce::ModifierKeys) const override { return Cursor::LeftRightResizeCursor; }
    std::string readout() const override {
        const juce::String beats(ticksToBeats(by_), 2);
        return s.ui.tr("Slip content ", "滑移内容 ") + std::string(by_ > 0 ? "+" : "") + beats.toStdString() + " " + s.ui.tr("beats", "拍") + " · " + noSnap() + " · " + escape();
    }

private:
    Tick by_ = 0;
};

// ------------------------------------------------------------------------------------- fades and gain
class FadeClips final : public ClipGesture {
public:
    FadeClips(Stage& stage, const Pointer& at, ClipId grabbed, Edge edge) : ClipGesture(stage, at, grabbed, stage.ui.tr("Fade clips", "淡化片段")), edge_(edge) {
        length_ = edge == Edge::start ? clip.audio.fadeIn : clip.audio.fadeOut;
        for (const ClipId id : ids)
            if (const auto p = stage.index.find(id); p && p.clip->type == ClipType::audio) audio_.push_back(id);
    }
    void move(const Pointer& at) override {
        const Tick old = edge_ == Edge::start ? clip.audio.fadeIn : clip.audio.fadeOut;
        const double way = (at.tick - from.tick) * (edge_ == Edge::start ? 1.0 : -1.0);
        const Tick end = edge_ == Edge::start ? clip.start + old : clip.end() - old;
        const Tick to = s.snapped(static_cast<double>(end) + (edge_ == Edge::start ? way : -way), at.mods);
        length_ = std::clamp<Tick>(edge_ == Edge::start ? to - clip.start : clip.end() - to, 0, clip.length);
        song().step([ids = audio_, edge = edge_, length = length_](Project& p) {
            edit::ClipChanges changes;
            (edge == Edge::start ? changes.fadeIn : changes.fadeOut) = length;
            return edit::setClips(p, ids, changes);
        });
    }
    juce::MouseCursor::StandardCursorType cursor(juce::ModifierKeys) const override { return edge_ == Edge::start ? Cursor::TopLeftCornerResizeCursor : Cursor::TopRightCornerResizeCursor; }
    std::string readout() const override {
        return (edge_ == Edge::start ? s.ui.tr("Fade in ", "淡入 ") : s.ui.tr("Fade out ", "淡出 ")) + s.length(clip.start, clip.start + length_) + " · " + noSnap() + " · " + s.ui.tr("Double-click removes it", "双击去掉") + " · " + escape();
    }

private:
    const Edge edge_;
    Tick length_ = 0;
    std::vector<ClipId> audio_;
};

class GainClips final : public ClipGesture {
public:
    GainClips(Stage& stage, View& owner, const Pointer& at, ClipId grabbed) : ClipGesture(stage, at, grabbed, stage.ui.tr("Gain of clips", "片段增益")), owner_(owner), lastY_(at.y) {
        for (const ClipId id : ids)
            if (const auto p = stage.index.find(id); p && p.clip->type == ClipType::audio) old_.emplace_back(id, p.clip->audio.gainDb);
    }
    ~GainClips() override {
        if (s.ui.overlay != nullptr) s.ui.overlay->hideValue();
    }
    void move(const Pointer& at) override {
        // 0.2 dB per unit, or a tenth of it. Counted from step to step, so that Shift can come and go without a jump.
        by_ += static_cast<double>(lastY_ - at.y) * (at.mods.isShiftDown() && !at.mods.isCommandDown() ? 0.02 : 0.2);
        lastY_ = at.y;
        by_ = std::clamp(by_, kSilenceDb - 24.0, 24.0 - kSilenceDb);
        song().step([this, by = by_](Project& p) -> Result<void> {
            for (const auto& [id, old] : old_) {
                edit::ClipChanges changes;
                changes.gainDb = std::clamp(old + by, kSilenceDb, 24.0);
                if (auto r = edit::setClips(p, {id}, changes); !r) return r;
            }
            return {};
        });
        if (s.ui.overlay != nullptr) s.ui.overlay->showValue(owner_, {at.x - 6.0f, at.y - 8.0f, 12.0f, 12.0f}, dbText(now()));
    }
    juce::MouseCursor::StandardCursorType cursor(juce::ModifierKeys) const override { return Cursor::UpDownResizeCursor; }
    std::string readout() const override { return s.ui.tr("Clip gain ", "片段增益 ") + dbText(now()) + " · Shift " + s.ui.tr("finer", "更细") + " · " + s.ui.tr("Double-click for 0 dB", "双击回到 0 dB") + " · " + escape(); }
    Follow follows() const override { return Follow::nowhere; }

private:
    double now() const { return std::clamp(clip.audio.gainDb + by_, kSilenceDb, 24.0); }
    View& owner_;
    std::vector<std::pair<ClipId, double>> old_;
    float lastY_;
    double by_ = 0.0;
};

// ------------------------------------------------------------------------------------------- scissors
class Cut final : public Gesture {
public:
    Cut(Stage& stage, const Pointer& at) : s_(stage), at_(at) {}
    void move(const Pointer& at) override { at_ = at; }
    void finish(const Pointer& at) override { click(at); }
    void click(const Pointer& at) override {
        s_.refresh();
        const Row* row = s_.rowAt(at.y);
        const Track* t = row != nullptr && row->isTrack() ? s_.index.track(row->track) : nullptr;
        if (t == nullptr) return;
        const Tick tick = s_.snapped(at.tick, at.mods);
        for (const auto& c : t->clips)
            if (at.tick >= static_cast<double>(c->start) && at.tick < static_cast<double>(c->end())) {
                cutClips(s_, clipsFor(s_, c->id), tick);
                return;
            }
    }
    void draw(Canvas& c) override {
        const Row* row = s_.rowAt(at_.y);
        if (row == nullptr) return;
        const float x = s_.axis.xOf(s_.snapped(at_.tick, at_.mods)), y = s_.yOf(*row);
        for (float d = 0.0f; d < row->height; d += 5.0f) c.rect({x - 0.5f, y + d, 1.5f, 3.0f}, s_.theme().text);
    }
    juce::MouseCursor::StandardCursorType cursor(juce::ModifierKeys) const override { return Cursor::IBeamCursor; }
    std::string readout() const override {
        return s_.ui.tr("Split at ", "切开于 ") + s_.position(static_cast<double>(s_.snapped(at_.tick, at_.mods))) + " · Shift " + (s_.ui.editor().snap ? s_.ui.tr("anywhere", "任意位置") : s_.ui.tr("snap", "吸附"));
    }

private:
    Stage& s_;
    Pointer at_;
};

// ------------------------------------------------------------------------------------ eraser, mute tool
class SweepClips final : public Gesture {
public:
    SweepClips(Stage& stage, const Pointer& at, Sweep what) : s_(stage), what_(what), last_(at) {}
    void press(const Pointer& at) override { touch(at); }
    void move(const Pointer& at) override {
        // A fast hand skips clips, so everything on the way counts.
        const int steps = std::clamp(static_cast<int>(std::hypot(at.x - last_.x, at.y - last_.y) / 3.0f), 1, 400);
        const Pointer start = last_;
        for (int i = 1; i <= steps; ++i) {
            const float way = static_cast<float>(i) / static_cast<float>(steps);
            Pointer p = at;
            p.x = start.x + (at.x - start.x) * way;
            p.y = start.y + (at.y - start.y) * way;
            p.tick = s_.axis.tickAt(p.x);
            touch(p);
        }
        last_ = at;
    }
    void finish(const Pointer&) override { end(); }
    void click(const Pointer&) override { end(); }
    void cancel() override { drag_.reset(); }
    void abandon() override {
        if (drag_) drag_->abandon();
        drag_.reset();
    }
    juce::MouseCursor::StandardCursorType cursor(juce::ModifierKeys) const override { return Cursor::CrosshairCursor; }
    std::string readout() const override { return (what_ == Sweep::erase ? s_.ui.tr("Erase ", "擦除 ") : s_.ui.tr("Mute ", "静音 ")) + counted(s_.ui, touched_.size()); }
    bool byHand() const override { return false; }
    Follow follows() const override { return Follow::everywhere; }

private:
    void end() {
        if (drag_) drag_->finish();
    }
    void touch(const Pointer& at) {
        s_.refresh();
        const Row* row = s_.rowAt(at.y);
        const Track* t = row != nullptr && row->isTrack() ? s_.index.track(row->track) : nullptr;
        if (t == nullptr) return;
        for (const auto& c : t->clips) {
            if (at.tick < static_cast<double>(c->start) || at.tick >= static_cast<double>(c->end())) continue;
            if (contains(touched_, c->id)) return;
            if (touched_.empty()) mutes_ = !c->muted;           // the first one decides whether this mutes or unmutes
            touched_.push_back(c->id);
            if (!drag_) drag_ = std::make_unique<SongDrag>(s_.ui, what_ == Sweep::erase ? s_.ui.tr("Delete clips", "删除片段") : s_.ui.tr("Mute clips", "静音片段"));
            drag_->step([this](Project& p) {
                if (what_ == Sweep::erase) return edit::removeClips(p, touched_);
                edit::ClipChanges changes;
                changes.muted = mutes_;
                return edit::setClips(p, touched_, changes);
            });
            return;
        }
    }
    Stage& s_;
    const Sweep what_;
    Pointer last_;
    bool mutes_ = true;
    std::vector<ClipId> touched_;
    std::unique_ptr<SongDrag> drag_;
};

// -------------------------------------------------------------------------------------------- pencil
class DrawClip final : public Gesture {
public:
    DrawClip(Stage& stage, const Pointer& at, TrackId track) : s_(stage), from_(at), track_(track) {
        if (const Track* t = stage.index.track(track)) name_ = t->name;
    }
    void move(const Pointer& at) override {
        const Tick a = s_.snapped(from_.tick, at.mods, Grid::Round::down), step = s_.snaps(at.mods) ? s_.grid.stepAt(s_.index.tempo(), a) : edit::kShortest;
        if (at.tick >= static_cast<double>(a)) make(a, std::max(s_.snapped(at.tick, at.mods, Grid::Round::up), a + step));
        else make(s_.snapped(at.tick, at.mods, Grid::Round::down), a + step);
    }
    void click(const Pointer& at) override {
        // Without a movement: as long as the bar.
        const TempoMap& tempo = s_.index.tempo();
        const Tick start = s_.snapped(at.tick, at.mods, Grid::Round::down);
        make(start, start + tempo.barLengthAt(start));
        finish(at);
    }
    void finish(const Pointer&) override {
        if (!drag_) return;
        drag_->finish();
        s_.refresh();
        s_.selectOnly(made_);
    }
    void cancel() override { drag_.reset(); }
    void abandon() override {
        if (drag_) drag_->abandon();
        drag_.reset();
    }
    juce::MouseCursor::StandardCursorType cursor(juce::ModifierKeys) const override { return Cursor::CrosshairCursor; }
    std::string readout() const override {
        return s_.ui.tr("New clip ", "新片段 ") + s_.position(static_cast<double>(start_)) + " · " + s_.length(start_, end_) + " · Shift " + (s_.ui.editor().snap ? s_.ui.tr("no snap", "不吸附") : s_.ui.tr("snap", "吸附")) + " · Esc "
               + s_.ui.tr("cancel", "取消");
    }

private:
    void make(Tick start, Tick end) {
        start_ = start;
        end_ = end;
        if (!drag_) drag_ = std::make_unique<SongDrag>(s_.ui, s_.ui.tr("Draw clip", "画片段"));
        drag_->step([this, start, end](Project& p) -> Result<void> {
            const auto id = edit::addMidiClip(p, track_, start, end - start, name_);
            if (!id) return id.error();
            made_ = *id;
            return {};
        });
    }
    Stage& s_;
    const Pointer from_;
    const TrackId track_;
    std::string name_;
    Tick start_ = 0, end_ = 0;
    ClipId made_;
    std::unique_ptr<SongDrag> drag_;
};

// ---------------------------------------------------------------------------------- selecting an area
class SelectArea final : public Gesture {
public:
    SelectArea(Stage& stage, const Pointer& at) : s_(stage), from_(at), top_(at.y + stage.scrollY()), old_(stage.ui.editor().clips), at_(at) {}

    void move(const Pointer& at) override {
        at_ = at;
        shown_ = true;
        const double low = std::min(from_.tick, at.tick), high = std::max(from_.tick, at.tick);
        const float y = at.y + s_.scrollY(), up = std::min(top_, y), down = std::max(top_, y);
        std::vector<ClipId> touched;
        for (const Row& r : s_.rows.all()) {
            if (!r.isTrack() || r.bottom() <= up || r.top >= down) continue;
            if (const Track* t = s_.index.track(r.track))
                for (const auto& c : t->clips)
                    if (static_cast<double>(c->end()) > low && static_cast<double>(c->start) < high) touched.push_back(c->id);
        }
        std::vector<ClipId> chosen;
        if (from_.mods.isCommandDown() && !from_.mods.isShiftDown() && !drawing()) {          // turns the selection around
            for (const ClipId id : old_)
                if (!contains(touched, id)) chosen.push_back(id);
            for (const ClipId id : touched)
                if (!contains(old_, id)) chosen.push_back(id);
        } else {
            if (from_.mods.isShiftDown()) chosen = old_;
            for (const ClipId id : touched)
                if (!contains(chosen, id)) chosen.push_back(id);
        }
        if (chosen != s_.ui.editor().clips) s_.selectClips(std::move(chosen));
    }

    void click(const Pointer& at) override {
        if (at.mods.isAltDown() && at.mods.isShiftDown()) {
            s_.ui.engine().setPosition(s_.snapped(at.tick, at.mods.withoutFlags(juce::ModifierKeys::shiftModifier)));
            return;
        }
        if (at.mods.isShiftDown() || at.mods.isCommandDown()) return;
        EditorState& e = s_.ui.editor();
        if (const Row* row = s_.rowAt(at.y); row != nullptr && row->kind != Row::Kind::proposed) {
            e.track = row->track;
            e.tracks.clear();
        }
        s_.clearSelection();
    }

    void cancel() override { s_.selectClips(old_); }

    void draw(Canvas& c) override {
        if (!shown_) return;
        const Theme& t = s_.theme();
        const float x0 = s_.axis.xOf(from_.tick), y0 = top_ - s_.scrollY();
        const RectF r{std::min(x0, at_.x), std::min(y0, at_.y), std::abs(at_.x - x0), std::abs(at_.y - y0)};
        c.box(r, t.accent.withAlpha(0.12f), 2.0f);
        c.outline(r, t.accent.withAlpha(0.85f), 2.0f, 1.0f);
    }

    juce::MouseCursor::StandardCursorType cursor(juce::ModifierKeys) const override { return Cursor::NormalCursor; }
    std::string readout() const override {
        return shown_ ? counted(s_.ui, s_.ui.editor().clips.size()) + s_.ui.tr(" selected", " 已选") + " · " + s_.position(std::min(from_.tick, at_.tick)) + " – " + s_.position(std::max(from_.tick, at_.tick)) : std::string();
    }
    Follow follows() const override { return Follow::everywhere; }

private:
    bool drawing() const { return s_.ui.editor().arrangeTool == Tool::draw; }        // there Ctrl has called the frame itself
    Stage& s_;
    const Pointer from_;
    const float top_;
    const std::vector<ClipId> old_;
    Pointer at_;
    bool shown_ = false;
};

// --------------------------------------------------------------------------------------------- moving the view
class Pan final : public Gesture {
public:
    Pan(Stage& stage, const Pointer& at) : s_(stage), x_(at.x), y_(at.y) {}
    void move(const Pointer& at) override {
        s_.axis.scroll(x_ - at.x, false);
        s_.scroll.moveBy(y_ - at.y, false);
        x_ = at.x;
        y_ = at.y;
        s_.followPaused = true;
    }
    juce::MouseCursor::StandardCursorType cursor(juce::ModifierKeys) const override { return Cursor::DraggingHandCursor; }
    Follow follows() const override { return Follow::nowhere; }

private:
    Stage& s_;
    float x_, y_;
};

}  // namespace

// ------------------------------------------------------------------------------------------- factories
std::unique_ptr<Gesture> moveClipsGesture(Stage& stage, const Pointer& at, ClipId grabbed) {
    const bool was = takeHold(stage, grabbed, at.mods);
    return std::make_unique<MoveClips>(stage, at, grabbed, was);
}
std::unique_ptr<Gesture> resizeClipsGesture(Stage& stage, const Pointer& at, ClipId grabbed, Edge edge, Pull pull) {
    takeHold(stage, grabbed, at.mods);
    return std::make_unique<ResizeClips>(stage, at, grabbed, edge, pull);
}
std::unique_ptr<Gesture> loopLengthGesture(Stage& stage, const Pointer& at, ClipId grabbed) {
    takeHold(stage, grabbed, at.mods);
    return std::make_unique<ChangeLoop>(stage, at, grabbed);
}
std::unique_ptr<Gesture> slipClipsGesture(Stage& stage, const Pointer& at, ClipId grabbed) {
    takeHold(stage, grabbed, {});
    return std::make_unique<SlipClips>(stage, at, grabbed);
}
std::unique_ptr<Gesture> fadeClipsGesture(Stage& stage, const Pointer& at, ClipId grabbed, Edge edge) {
    takeHold(stage, grabbed, at.mods);
    return std::make_unique<FadeClips>(stage, at, grabbed, edge);
}
std::unique_ptr<Gesture> gainClipsGesture(Stage& stage, View& owner, const Pointer& at, ClipId grabbed) {
    takeHold(stage, grabbed, {});
    return std::make_unique<GainClips>(stage, owner, at, grabbed);
}
std::unique_ptr<Gesture> cutGesture(Stage& stage, const Pointer& at) { return std::make_unique<Cut>(stage, at); }
std::unique_ptr<Gesture> sweepGesture(Stage& stage, const Pointer& at, Sweep what) { return std::make_unique<SweepClips>(stage, at, what); }
std::unique_ptr<Gesture> drawClipGesture(Stage& stage, const Pointer& at, TrackId track) { return std::make_unique<DrawClip>(stage, at, track); }
std::unique_ptr<Gesture> selectAreaGesture(Stage& stage, const Pointer& at) { return std::make_unique<SelectArea>(stage, at); }
std::unique_ptr<Gesture> panGesture(Stage& stage, const Pointer& at) { return std::make_unique<Pan>(stage, at); }

}  // namespace bitlody::ui::arrange
