#include "ui/pianoroll/NoteArea.h"

#include "api/ErrorText.h"
#include "core/Edit.h"
#include "core/NoteSelection.h"
#include "engine/graph/SongTime.h"
#include "ui/Overlay.h"
#include "ui/Particles.h"
#include "ui/controls/Paint.h"
#include "ui/controls/Scroll.h"
#include "ui/pianoroll/Backdrop.h"
#include "ui/pianoroll/Chords.h"
#include "ui/pianoroll/Gestures.h"
#include "ui/pianoroll/Navigate.h"
#include "ui/song/DragItems.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

namespace bitlody::ui::roll {

namespace {

constexpr double kLookedAt = 1.0;               // seconds until a change by an AI counts as seen

// Move all voices in song coordinates. Unlike a single-clip Stroke this publishes nothing
// while the pointer moves, so Esc and intervening edits never need a compensating undo.
class SelectionDrag final : public Gesture {
public:
    SelectionDrag(Roll& roll, const Pointer& p, ClipId clip, NoteId note, NotePainter& painter)
        : Gesture(roll), press_(p), owner_(clip), note_(note), painter_(painter),
          revision_(roll.ui.doc().revision()), selected_(roll.ui.editor().notesByClip()),
          plan_(edit::planNoteSelection(roll.song(), selected_)), velocity_(p.mods.isCommandDown() && p.mods.isShiftDown()) {}

    void move(const Pointer& p) override {
        if (revision_ != roll_.ui.doc().revision() || !plan_) return;
        edit::SelectionChange request;
        if (velocity_) {
            request.velocityDelta = std::clamp(static_cast<int>(std::lround((press_.y - p.y) * 0.5f)), -126, 126);
        } else {
            const double ticks = p.tick - press_.tick;
            const Tick step = roll_.snaps(p.mods) ? roll_.grid.step() : 1;
            request.ticks = std::llround(ticks / static_cast<double>(step)) * step;
            request.semitones = roll_.allowed(p.pitch) - press_.pitch;
            if (p.mods.isCommandDown()) {
                if (std::abs(ticks) * roll_.time.scale() >= std::abs(p.row - press_.row) * roll_.rows.scale()) request.semitones = 0;
                else request.ticks = 0;
            }
        }
        change_ = plan_->constrained(request);
        roll_.ui.requestFrame();
    }

    void release(const Pointer& p, bool dragged) override {
        UiContext& ui = roll_.ui;
        if (revision_ != ui.doc().revision() || selected_ != ui.editor().notesByClip()) {
            if (ui.overlay) ui.overlay->toast(ui.tr("Song or selection changed. Drag cancelled.", "工程或选区已变化，已取消拖动。"), Overlay::Tone::warning);
            return;
        }
        if (!dragged) {
            if (press_.mods.isCommandDown() || press_.mods.isShiftDown()) {
                auto& ids = selected_.at(owner_);
                std::erase(ids, note_);
                if (ids.empty()) selected_.erase(owner_);
                roll_.selectOwned(std::move(selected_));
            } else if (owner_ != roll_.clipId()) roll_.switchClip(owner_);
            else roll_.select({note_});
            return;
        }
        if (!plan_) {
            const auto why = errorText(plan_.error(), ui.chinese);
            if (ui.session.ui.toast) ui.session.ui.toast(why, "error");
            else if (ui.overlay) ui.overlay->toast(why, Overlay::Tone::error);
            return;
        }
        move(p);
        if (change_.ticks || change_.semitones || change_.velocityDelta)
            ui.run("notes_edit_selection", {{"beats", ticksToBeats(change_.ticks)}, {"semitones", change_.semitones}, {"velocity_delta", change_.velocityDelta}});
    }

    void cancel() override {}
    bool scrolls() const override { return !velocity_ && plan_.ok() && revision_ == roll_.ui.doc().revision(); }
    juce::MouseCursor cursor() const override { return velocity_ ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::DraggingHandCursor; }
    std::string hint() const override {
        if (!plan_) return errorText(plan_.error(), roll_.ui.chinese);
        if (velocity_) return std::string(roll_.ui.tr("Velocity change ", "力度变化 ")) + std::to_string(change_.velocityDelta) + roll_.ui.tr(" · Esc cancel", " · Esc 取消");
        return edit::beatsText(change_.ticks) + roll_.ui.tr(" beats · ", " 拍 · ") + std::to_string(change_.semitones) + roll_.ui.tr(" semitones · Esc cancel", " 个半音 · Esc 取消");
    }
    void draw(Canvas& c) const override {
        if (revision_ != roll_.ui.doc().revision() || (!change_.ticks && !change_.semitones && !change_.velocityDelta)) return;
        const Theme& theme = *roll_.ui.theme;
        const double by = static_cast<double>(change_.ticks);
        for (const auto& part : roll_.participants()) {
            const auto it = selected_.find(part.clip->id);
            if (it == selected_.end()) continue;
            const auto& ids = it->second;
            Roll::visitPart(part, roll_.time.start() - by, roll_.time.end() - by, [&](const Shown& s) {
                if (!std::binary_search(ids.begin(), ids.end(), s.note->id)) return;
                const int pitch = s.note->pitch + change_.semitones;
                const RectF b = painter_.areaOf(s.start + change_.ticks, s.length, pitch);
                const int velocity = std::clamp(s.note->velocity + change_.velocityDelta, 1, 127);
                painter_.single(c, b, pitch, velocity, theme.track(part.track->color).base);
                c.outline(b, theme.text, theme.noteRadius, 1.2f);
                if (velocity_) c.rect({b.x, b.bottom() - 2.0f, b.w * static_cast<float>(velocity) / 127.0f, 2.0f}, theme.text);
            });
        }
    }

private:
    Pointer press_;
    ClipId owner_;
    NoteId note_;
    NotePainter& painter_;
    std::uint64_t revision_;
    NotesByClip selected_;
    Result<edit::SelectionPlan> plan_;
    bool velocity_;
    edit::SelectionChange change_;
};

}  // namespace

NoteArea::NoteArea(UiContext& context, Roll& roll, NotePainter& painter) : View(context), roll_(roll), painter_(painter) {
    id = "roll.notes";
    heldSince_.fill(-1.0);
}

NoteArea::~NoteArea() = default;

// --------------------------------------------------------------------------------------- pointer
Pointer NoteArea::pointerAt(float x, float y, juce::ModifierKeys mods) const {
    Pointer p;
    p.x = x;
    p.y = y;
    p.tick = roll_.time.toContent(x);
    p.row = roll_.rows.toContent(y);
    p.pitch = roll_.pitchAt(p.row);
    p.mods = mods;
    return p;
}

// The note under the pointer and the part of it. Edges reach a little beyond the note, but only where nothing else is.
Grab NoteArea::grabAt(float x, float y, ClipId* other, NoteId* otherNote) const {
    const double tick = roll_.time.toContent(x);
    const int pitch = roll_.pitchAt(roll_.rows.toContent(y));
    Grab grab;
    if (const auto hit = roll_.noteAt(tick, pitch)) {
        const RectF r = painter_.areaOf(*hit);
        const float width = r.w + 1.5f, inX = x - (r.x - 1.0f), right = width < 10.0f ? width * 0.5f : 5.0f;
        grab = {hit->note->id, hit->pass, Zone::body};
        if (inX >= width - right) grab.zone = Zone::end;
        else if (width >= 14.0f && inX < 4.0f) grab.zone = Zone::start;
        return grab;
    }
    if (const auto* part = painter_.participantAt(tick, pitch, otherNote)) {
        if (other) *other = part->clip->id;
        return {};
    }
    const double before = roll_.time.toContent(x - 4.0f);
    if (const auto hit = roll_.noteAt(before, pitch)) grab = {hit->note->id, hit->pass, Zone::end};
    return grab;
}

void NoteArea::refreshHover() {
    if (inside_ && !gesture_) hover(pointerAt(pointer_.x, pointer_.y, keys_));
}

void NoteArea::hover(const Pointer& p) {
    const Grab was = over_;
    pointer_ = p;
    inside_ = true;
    keys_ = p.mods;
    overPart_ = {};
    over_ = roll_.clip() != nullptr ? grabAt(p.x, p.y, &overPart_) : Grab{};
    if (over_.id != was.id || over_.pass != was.pass) watched_ = 0.0;
    if (roll_.hovered != over_.id || roll_.hoveredPitch != p.pitch || over_.zone != was.zone) requestFrame();
    roll_.hovered = over_.id;
    roll_.hoveredPitch = p.pitch;
    updateCursor();
}

void NoteArea::updateCursor() {
    using Cursor = juce::MouseCursor;
    if (gesture_) return setMouseCursor(gesture_->cursor());
    if (overPart_) return setMouseCursor(Cursor::PointingHandCursor);
    const Tool tool = ui.editor().rollTool;
    if (tool == Tool::split) return setMouseCursor(Cursor::IBeamCursor);
    if (tool == Tool::erase || tool == Tool::mute) return setMouseCursor(Cursor::CrosshairCursor);
    if (over_) {
        if (keys_.isCommandDown() && keys_.isShiftDown()) return setMouseCursor(Cursor::UpDownResizeCursor);
        if (over_.zone != Zone::body) return setMouseCursor(Cursor::LeftRightResizeCursor);
        return setMouseCursor(keys_.isAltDown() ? Cursor::IBeamCursor : Cursor::NormalCursor);
    }
    const bool pencil = (tool == Tool::draw) != keys_.isAltDown();
    setMouseCursor(pencil && !keys_.isCommandDown() && roll_.isFree(pointer_.tick) ? Cursor::CrosshairCursor : Cursor::NormalCursor);
}

// ------------------------------------------------------------------------------------------ press
std::unique_ptr<Gesture> NoteArea::begin(const Pointer& p, const juce::MouseEvent& e) {
    const auto mods = p.mods;
    if (e.mods.isMiddleButtonDown()) return std::make_unique<PanView>(roll_, p);
    ClipId otherPart;
    NoteId otherNote;
    const Grab grab = grabAt(p.x, p.y, &otherPart, &otherNote);
    const Tool tool = ui.editor().rollTool;
    if (roll_.multiClip() && (otherPart || grab) && (tool == Tool::draw || tool == Tool::select)) {
        const ClipId owner = otherPart ? otherPart : roll_.clipId();
        const NoteId hit = otherPart ? otherNote : grab.id;
        if (roll_.isSelected(owner, hit) && (roll_.jointSelection() || grab.zone == Zone::body)) {
            if (mods.isPopupMenu()) {
                menuWanted_ = true;
                return nullptr;
            }
            return std::make_unique<SelectionDrag>(roll_, p, owner, hit, painter_);
        }
        if (!mods.isPopupMenu() && (mods.isShiftDown() || mods.isCommandDown()) && !mods.isAltDown()) {
            auto selection = ui.editor().notesByClip();
            selection[owner].push_back(hit);
            roll_.selectOwned(std::move(selection));
            return nullptr;
        }
    }
    if (otherPart) {
        // Consume the entire press. No pencil, eraser or drag should start on the newly active clip.
        if (e.mods.isPopupMenu()) menuWanted_ = true;
        else roll_.switchClip(otherPart);
        return nullptr;
    }
    const auto nothing = [this](const Pointer&) { menuWanted_ = true; };
    if (e.mods.isPopupMenu()) {
        if (ui.session.settings().get<std::string>("input.rightClickNotes", "delete") == "menu") {
            if (grab && !roll_.isSelected(grab.id)) roll_.select({grab.id});
            menuWanted_ = true;
            return nullptr;
        }
        auto erase = std::make_unique<EraseNotes>(roll_, p);
        erase->onNothing = nothing;
        return erase;
    }

    if (tool == Tool::erase) return std::make_unique<EraseNotes>(roll_, p);
    if (tool == Tool::split) return std::make_unique<SplitNotes>(roll_, p);
    if (tool == Tool::mute) return std::make_unique<MuteNotes>(roll_, p);
    if (grab) {
        if (mods.isCommandDown() && mods.isShiftDown()) return std::make_unique<DragVelocity>(roll_, grab, p, *this);
        if (grab.zone != Zone::body) return std::make_unique<ResizeNotes>(roll_, grab, p);
        if (mods.isShiftDown() && !mods.isAltDown() && !roll_.isSelected(grab.id)) return std::make_unique<SlideSelect>(roll_, p);
        return std::make_unique<MoveNotes>(roll_, grab, p);
    }

    if (mods.isAltDown() && mods.isShiftDown()) return std::make_unique<Scrub>(roll_, p);
    const bool pencil = (tool == Tool::draw) != mods.isAltDown();       // Alt lends the other tool
    if (!pencil || mods.isCommandDown()) {
        if (e.getNumberOfClicks() == 2 && !mods.isAnyModifierKeyDown()) {
            // The clip of another track that shows through here, or else a new note.
            if (const auto other = painter_.otherAt(p.tick, p.pitch)) {
                ui.run("ui_select", {{"clip", other->clip.str()}});
                return nullptr;
            }
            if (roll_.isFree(p.tick)) return std::make_unique<DrawNotes>(roll_, p);
        }
        const bool toggle = !pencil && mods.isCommandDown();
        return std::make_unique<RubberBand>(roll_, p, mods.isShiftDown() ? RubberBand::Mode::add : toggle ? RubberBand::Mode::toggle : RubberBand::Mode::replace);
    }
    if (!roll_.isFree(p.tick)) {
        roll_.select({});
        return nullptr;
    }
    if (roll_.brush && roll_.stamp == nullptr) return std::make_unique<PaintNotes>(roll_, p);
    return std::make_unique<DrawNotes>(roll_, p);
}

void NoteArea::mouseDown(const juce::MouseEvent& e) {
    takeFocus();
    if (cancelGesture()) return;                // the other mouse button
    if (roll_.clip() == nullptr) return;
    const Pointer p = pointerAt(mouseX(e), mouseY(e), e.mods);
    pointer_ = p;
    keys_ = e.mods;
    menuWanted_ = false;
    buttons_ = e.mods.withOnlyMouseButtons();
    drag_.begin(e);
    gesture_ = begin(p, e);
    roll_.gripped = gesture_ != nullptr;
    if (over_) roll_.motion.seen(over_.id);
    updateCursor();
    requestFrame();
}

void NoteArea::mouseDrag(const juce::MouseEvent& e) {
    requestFrame();
    if (!gesture_) return;
    if (e.mods.withOnlyMouseButtons() != buttons_) {        // another button was pressed as well: take everything back
        cancelGesture();
        return;
    }
    pointer_ = pointerAt(mouseX(e), mouseY(e), e.mods);
    keys_ = e.mods;
    roll_.hoveredPitch = pointer_.pitch;
    if (!drag_.update(e)) return;
    gesture_->move(pointer_);
    updateCursor();
}

void NoteArea::mouseUp(const juce::MouseEvent& e) {
    requestFrame();
    const Pointer p = pointerAt(mouseX(e), mouseY(e), e.mods);
    if (gesture_) {
        const bool dragged = drag_.finish(e);
        Pointer last = p;
        last.mods = drag_.mods();
        // A click on another selected voice may change the writing clip synchronously.
        if (dynamic_cast<SelectionDrag*>(gesture_.get())) {
            auto finishing = std::move(gesture_);
            finishing->release(last, dragged);
        } else gesture_->release(last, dragged);
        endGesture();
    }
    if (std::exchange(menuWanted_, false) && onMenu) onMenu(*this, p.x, p.y);
    if (getLocalBounds().toFloat().contains(p.x, p.y)) hover(p);
    else mouseExit(e);
}

void NoteArea::endGesture() {
    gesture_.reset();
    drag_.cancel();
    roll_.gripped = false;
    updateCursor();
}

bool NoteArea::cancelGesture() {
    if (!gesture_) return false;
    gesture_->cancel();
    roll_.audition.stop();
    endGesture();
    requestFrame();
    return true;
}

void NoteArea::abandonGesture() {
    if (!gesture_) return;
    if (Stroke* s = gesture_->stroke()) s->abandon();
    roll_.audition.stop();
    endGesture();
}

void NoteArea::mouseMove(const juce::MouseEvent& e) {
    hover(pointerAt(mouseX(e), mouseY(e), e.mods));
    // The pencil shows what it would set.
    if (!over_ && ui.editor().rollTool == Tool::draw) requestFrame();
}

void NoteArea::mouseExit(const juce::MouseEvent& e) {
    inside_ = false;
    over_ = {};
    overPart_ = {};
    roll_.hovered = {};
    roll_.hoveredPitch = -1;
    View::mouseExit(e);
}

void NoteArea::modifierKeysChanged(const juce::ModifierKeys& mods) {
    if (mods.withoutMouseButtons() == keys_.withoutMouseButtons()) return;
    keys_ = mods;
    pointer_.mods = gesture_ ? mods.withoutMouseButtons().withFlags(buttons_.getRawFlags()) : mods;
    if (gesture_ && drag_.dragging()) gesture_->move(pointerAt(pointer_.x, pointer_.y, pointer_.mods));
    updateCursor();
    requestFrame();
}

// ------------------------------------------------------------------------------------------ wheel
void NoteArea::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    if (roll_.clip() == nullptr) return;
    const auto mods = e.mods;
    if (mods.isAltDown() && !mods.isCommandDown()) {
        ClipId other;
        NoteId note;
        const Grab grab = grabAt(mouseX(e), mouseY(e), &other, &note);
        const float notches = wheelNotches(wheel);
        if (wheel.isInertial || notches == 0.0f || gesture_) return;
        const int by = (notches > 0.0f ? 1 : -1) * std::max(1, static_cast<int>(std::lround(std::abs(notches)))) * (mods.isShiftDown() ? 1 : 5);
        if (roll_.multiClip() && roll_.isSelected(other ? other : roll_.clipId(), other ? note : grab.id)) ui.run("notes_edit_selection", {{"velocity_delta", std::clamp(by, -126, 126)}});
        else if (grab) changeVelocity(grab.id, by);
        return;
    }
    navigate(roll_, mouseX(e), mouseY(e), mods, wheel);
}

void NoteArea::mouseMagnify(const juce::MouseEvent& e, float factor) { pinch(roll_, mouseX(e), mouseY(e), e.mods, factor); }

void NoteArea::changeVelocity(NoteId note, int by) {
    if (gesture_) return;
    const auto which = roll_.withSelection(note);
    int now = 0;
    ui.edit(ui.tr("Change velocity", "调整力度"), "roll.velocity.wheel", [&](Project& p) {
        (void)edit::editNotes(p, roll_.clipId(), [&](MidiContent& m) {
            auto done = edit::scaleVelocity(m, which, 1.0, by);
            for (const auto& n : m.notes)
                if (n.id == note) now = n.velocity;
            return done;
        });
    });
    velocityLeft_ = 0.6;
    if (const Note* n = roll_.find(note)) roll_.drawWith(n->length, now);
    if (ui.overlay != nullptr)
        roll_.visit(pointer_.tick, pointer_.tick + 1.0, [&](const Shown& s) {
            if (s.note->id == note) ui.overlay->showValue(*this, painter_.areaOf(s), std::to_string(now));
        });
    requestFrame();
}

// ------------------------------------------------------------------------------------------ frame
bool NoteArea::scrollAtEdges(double dt) {
    if (!gesture_ || !drag_.dragging() || !gesture_->scrolls()) return false;
    const double dx = edgeSpeed(pointer_.x, drag_.startX(), area().w) * dt, dy = edgeSpeed(pointer_.y, drag_.startY(), area().h) * dt;
    if (dx == 0.0 && dy == 0.0) return false;
    const double x = roll_.time.start(), y = roll_.rows.start();
    if (dx != 0.0) roll_.time.scrollBy(dx, false);
    if (dy != 0.0) roll_.rows.scrollBy(dy, false);
    pointer_ = pointerAt(pointer_.x, pointer_.y, pointer_.mods);
    if (x != roll_.time.start() || y != roll_.rows.start()) gesture_->move(pointer_);
    return true;
}

void NoteArea::tick(double dt) {
    bool moving = scrollAtEdges(dt);
    moving |= arrowTime_.step(dt);
    if (velocityLeft_ > 0.0) {
        velocityLeft_ -= dt;
        moving = true;
        if (velocityLeft_ <= 0.0) {
            ui.doc().endGesture();
            if (ui.overlay != nullptr) ui.overlay->hideValue();
        }
    }
    if (inside_ && !gesture_) {
        // What is under the pointer changes when the picture moves, too.
        if (roll_.time.moving() || roll_.rows.moving()) hover(pointerAt(pointer_.x, pointer_.y, keys_));
        if (over_ && roll_.motion.hasUnseen() && roll_.motion.look(over_.id, 0).unseen) {
            watched_ += dt;
            moving = true;
            if (watched_ > kLookedAt) roll_.motion.seen(over_.id);
        }
    }

    // Keys held while recording: their notes come into the song when they are released, until then they grow here.
    const bool recording = roll_.transport.recording && roll_.track() != nullptr && (roll_.track()->armed || ui.engine().keyboardFocus() == roll_.track()->id);
    for (std::size_t p = 0; p < heldSince_.size(); ++p) {
        const bool down = recording && ui.engine().midi().isKeyDown(static_cast<int>(p));
        if (!down) heldSince_[p] = -1.0;
        else if (heldSince_[p] < 0.0 || heldSince_[p] > roll_.transport.tick) heldSince_[p] = roll_.transport.tick;
    }
    if (moving) requestFrame();
}

void NoteArea::showChange(const NoteChanges& changes) {
    arrow_ = Side::none;
    double left = 0.0, right = 0.0, up = 0.0, down = 0.0;
    bool any = false, visible = false;
    const auto look = [&](const Note& n) {
        const RectF r = painter_.areaOf(roll_.frame().toSong(n.start, roll_.frame().passAt(static_cast<Tick>(roll_.time.start()))), n.length, n.pitch);
        any = true;
        visible = visible || (r.right() > 0.0f && r.x < area().w && r.bottom() > 0.0f && r.y < area().h);
        left = std::max(left, static_cast<double>(-r.right()));
        right = std::max(right, static_cast<double>(r.x - area().w));
        up = std::max(up, static_cast<double>(-r.bottom()));
        down = std::max(down, static_cast<double>(r.y - area().h));
    };
    for (const auto& n : changes.added) look(n);
    for (const auto& n : changes.removed) look(n);
    for (const auto& n : changes.changed) look(n.second);
    if (!any || visible) return;
    const double most = std::max({left, right, up, down});
    arrow_ = most == left ? Side::left : most == right ? Side::right : most == up ? Side::up : Side::down;
    arrowTime_.restart();
    requestFrame();
}

// ----------------------------------------------------------------------------------------- picture
void NoteArea::draw(Canvas& c) {
    const RectF r = area();
    painter_.rows(c, r);
    drawGridLines(c, theme(), roll_, r);
    if (roll_.snapFlash.value() > 0.0f) c.rect({roll_.time.toView(roll_.snapLine) - 0.5f, 0.0f, 1.5f, r.h}, theme().accent.withAlpha(0.8f * roll_.snapFlash.value()));
    drawClipEdges(c, theme(), roll_, r);
    painter_.otherTracks(c, r);
    painter_.notes(c, r);
    painter_.proposal(c, r);
    drawKeysHeld(c);
    drawPreview(c);
    if (gesture_) gesture_->draw(c);
    drawPlayhead(c, theme(), roll_, r);
    if (!arrowTime_.done()) drawArrow(c);
}

void NoteArea::drawPreview(Canvas& c) const {
    if (gesture_ || !inside_ || overPart_) return;
    const Tool tool = ui.editor().rollTool;
    if (over_) {
        // Where a click would cut.
        if (!(tool == Tool::split || (keys_.isAltDown() && over_.zone == Zone::body && (tool == Tool::draw || tool == Tool::select)))) return;
        roll_.visit(pointer_.tick, pointer_.tick + 1.0, [&](const Shown& s) {
            if (s.note->id != over_.id || s.pass != over_.pass) return;
            const Tick exact = static_cast<Tick>(pointer_.tick), line = roll_.snaps(keys_) ? roll_.grid.nearest(roll_.tempo(), exact) : exact;
            const float x = roll_.time.toView(static_cast<double>(line > s.start && line < s.end() ? line : exact));
            const RectF b = painter_.areaOf(s);
            for (float y = b.y - 3.0f; y < b.bottom() + 3.0f; y += 4.0f) c.rect({x - 0.75f, y, 1.5f, 2.5f}, theme().text);
        });
        return;
    }
    if (tool != Tool::draw || keys_.isAnyModifierKeyDown() || !roll_.isFree(pointer_.tick)) return;
    const Tick at = std::max(roll_.frame().start, ui.editor().snap ? roll_.grid.down(roll_.tempo(), static_cast<Tick>(pointer_.tick)) : static_cast<Tick>(pointer_.tick));
    const bool brush = roll_.brush && roll_.stamp == nullptr;
    const Tick length = brush ? roll_.grid.next(roll_.tempo(), at) - at : std::max(edit::kShortest, ui.editor().lastLength);
    const int root = roll_.allowed(pointer_.pitch);
    const gfx::ScopedAlpha faint(c, 0.38f);
    const Color base = theme().track(roll_.colorIndex()).base;
    const auto show = [&](int pitch) { painter_.single(c, painter_.areaOf(at, length, pitch), pitch, ui.editor().lastVelocity, base); };
    if (roll_.stamp == nullptr) return show(root);
    for (const int pitch : chordPitches(*roll_.stamp, root, roll_.song().key)) show(pitch);
}

void NoteArea::drawKeysHeld(Canvas& c) const {
    for (std::size_t p = 0; p < heldSince_.size(); ++p)
        if (heldSince_[p] >= 0.0) painter_.single(c, painter_.areaOf(static_cast<Tick>(heldSince_[p]), std::max<Tick>(1, static_cast<Tick>(roll_.transport.tick - heldSince_[p])), static_cast<int>(p)), static_cast<int>(p), 100, theme().record);
}

void NoteArea::drawArrow(Canvas& c) const {
    const float out = std::min(1.0f, (1.0f - arrowTime_.linear()) * 4.0f), slide = 6.0f * arrowTime_.easeOut();
    const RectF r = area();
    float x = r.cx(), y = r.cy();
    const char* icon = "arrow-left";
    switch (arrow_) {
        case Side::left: x = 24.0f - slide; break;
        case Side::right: x = r.w - 24.0f + slide, icon = "arrow-right"; break;
        case Side::up: y = 24.0f - slide, icon = "arrow-up"; break;
        case Side::down: y = r.h - 24.0f + slide, icon = "arrow-down"; break;
        case Side::none: return;
    }
    c.circle(x, y, 14.0f, theme().accent.withAlpha(0.92f * out));
    c.iconIn(icon, {x - 10.0f, y - 10.0f, 20.0f, 20.0f}, 16.0f, theme().textOnAccent.withAlpha(out));
}

// -------------------------------------------------------------------------------------------- hint
std::string NoteArea::hintText() {
    if (gesture_)
        if (auto text = gesture_->hint(); !text.empty()) return text;
    if (roll_.clip() == nullptr) return {};
    if (overPart_) {
        const Track* track = nullptr;
        if (roll_.song().findClip(overPart_, &track)) return track->name + ui.tr(" · Click to write here", " · 点击切换写入轨");
    }
    const auto k = modNames();
    const Tool tool = ui.editor().rollTool;
    if (over_) {
        const Note* n = roll_.find(over_.id);
        if (n == nullptr) return {};
        const std::string length = lengthText(n->length, roll_.tempo().barLengthAt(static_cast<Tick>(pointer_.tick)), ui.chinese);
        std::string what = roll_.rowName(n->pitch) + (ui.chinese ? " 力度 " : " vel ") + std::to_string(n->velocity) + (ui.chinese ? " 长 " : " len ") + length;
        if (n->chance < 100) what += (ui.chinese ? " 概率 " : " chance ") + std::to_string(n->chance) + "%";
        if (tool == Tool::erase) return what + ui.tr(" · Click deletes", " · 点击删除");
        if (tool == Tool::split) return what + ui.tr(" · Click cuts here", " · 点击在此切开");
        if (tool == Tool::mute) return what + ui.tr(" · Click mutes", " · 点击静音");
        if (over_.zone != Zone::body) return what + (ui.chinese ? " · 拖动改长度 · " + k.shift + " 不吸附" : " · Drag to resize · " + k.shift + " no snap");
        return what + (ui.chinese ? " · 拖动移动 · 边缘改长度 · " + k.alt + " 滚轮改力度" : " · Drag to move · Edge resizes · " + k.alt + "+wheel velocity");
    }
    const std::string where = (ui.chinese ? "空白 " : "Empty ") + roll_.rowName(pointer_.pitch) + " · " + barBeat(roll_.song(), static_cast<Tick>(pointer_.tick));
    if (!roll_.isFree(pointer_.tick)) return where + ui.tr(" · Outside of the clip", " · 在片段外面");
    if (tool == Tool::draw) return where + (ui.chinese ? " · 点击加音符 · 右键删除 · " + k.main + " 拖动框选" : " · Click adds a note · Right-click deletes · " + k.main + "-drag selects");
    if (tool == Tool::select) return where + (ui.chinese ? " · 拖动框选 · 双击加音符 · " + k.alt + " 临时画笔" : " · Drag selects · Double-click adds a note · " + k.alt + " lends the pencil");
    return where;
}

}  // namespace bitlody::ui::roll
