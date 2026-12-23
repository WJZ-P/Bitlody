#include "ui/audioclip/WaveView.h"

#include "engine/Engine.h"
#include "ui/Particles.h"
#include "ui/SongWatch.h"
#include "ui/controls/Control.h"
#include "ui/controls/Scroll.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace bitlody::ui::audioclip {

namespace fonts = gfx::fonts;

namespace {

constexpr float kHandle = 7.0f;                                 // of the fades
constexpr float kEdge = 20.0f;                                  // dragging here scrolls
constexpr double kShortestFade = 1.0;                           // ticks

}  // namespace

std::string timeText(double seconds, int decimals) {
    const bool negative = seconds < 0.0;
    const double scale = std::pow(10.0, decimals);
    double t = std::round(std::abs(seconds) * scale) / scale;
    const int minutes = static_cast<int>(t / 60.0);
    t = std::max(0.0, t - minutes * 60.0);
    char buffer[48];
    std::snprintf(buffer, sizeof buffer, "%s%d:%0*.*f", negative ? "-" : "", minutes, decimals > 0 ? decimals + 3 : 2, decimals, t);
    return buffer;
}

std::string gainText(double db) {
    if (db <= kSilenceDb) return "-\xE2\x88\x9E dB";
    return (db > 0.0 ? "+" : "") + edit::numberText(db, 1) + " dB";
}

WaveView::WaveView(UiContext& context, AudioModel& model) : View(context), model_(model) { id = "audio.wave"; }

// ------------------------------------------------------------------------------------------ geometry
WaveView::Shown WaveView::target() const {
    const Clip& c = *model_.clip();
    const ClipTime& t = model_.time();
    Shown s;
    s.begin = t.begin();
    s.end = t.end();
    s.fadeIn = c.audio.fadeIn > 0 ? t.placeAt(static_cast<double>(c.start + c.audio.fadeIn)) - s.begin : 0.0;
    s.fadeOut = c.audio.fadeOut > 0 ? s.end - t.placeAt(static_cast<double>(c.end() - c.audio.fadeOut)) : 0.0;
    s.gainDb = static_cast<float>(c.audio.gainDb);
    return s;
}

WaveView::Shown WaveView::shown() const {
    Shown s = target();
    s.begin += begin_.value();
    s.end = std::max(s.begin, s.end + end_.value());
    s.fadeIn = std::max(0.0, s.fadeIn + fadeIn_.value());
    s.fadeOut = std::max(0.0, s.fadeOut + fadeOut_.value());
    s.gainDb += gain_.value();
    return s;
}

WaveView::Shape WaveView::shapeOf(const Shown& s) const {
    const WaveAxis& axis = model_.axis;
    Shape shape;
    shape.left = axis.xOf(s.begin);
    shape.right = std::max(shape.left + 2.0f, axis.xOf(s.end));
    const float width = shape.right - shape.left;
    shape.bar = std::clamp(width / 5.0f, 1.5f, 5.0f);
    shape.tiny = width < 44.0f || waves().h < 40.0f;
    const float inner = shape.bar + kHandle / 2.0f + 2.0f;
    shape.fadeInX = std::min(shape.left + std::max(inner, axis.xOf(s.begin + s.fadeIn) - shape.left), shape.right - inner);
    shape.fadeOutX = std::max(shape.right - std::max(inner, shape.right - axis.xOf(s.end - s.fadeOut)), shape.left + inner);
    // In the middle of what is visible of the clip, so that it is always at hand.
    const float from = std::max(shape.left, 0.0f), to = std::min(shape.right, area().w);
    shape.gainX = to - from > 60.0f ? (from + to) / 2.0f : (shape.left + shape.right) / 2.0f;
    return shape;
}

std::vector<RectF> WaveView::lanes() const {
    const RectF r = waves();
    const bool two = model_.picture.channels() > 1 && r.h >= 110.0f;
    if (!two) return {{r.x, r.y + 6.0f, r.w, r.h - 14.0f}};
    const float h = (r.h - 18.0f) / 2.0f;
    return {{r.x, r.y + 6.0f, r.w, h}, {r.x, r.y + 10.0f + h, r.w, h}};
}

RectF WaveView::windowArea() const {
    if (model_.clip() == nullptr) return {};
    const Shape s = shapeOf(target());
    const float left = std::clamp(s.left, 0.0f, area().w), right = std::clamp(s.right, left, area().w);
    return {left, strip().y, right - left, kStrip + waves().h};
}

RectF WaveView::selectionArea() const {
    if (model_.clip() == nullptr || model_.selection.empty()) return {};
    const float left = std::clamp(xOf(model_.selection.start), 0.0f, area().w), right = std::clamp(xOf(model_.selection.end), left, area().w);
    return {left, waves().y, right - left, waves().h};
}

WaveView::Grip WaveView::gripAt(float x, float y) const {
    if (model_.clip() == nullptr || !area().contains(x, y)) return Grip::none;
    if (y < kRuler) return Grip::ruler;
    const Shape s = shapeOf(target());
    const RectF w = waves();
    if (!s.tiny && y >= w.y) {
        const float top = w.y + 6.0f + kHandle / 2.0f;
        const auto over = [&](float cx, float cy, float halfW, float halfH) { return std::abs(x - cx) <= halfW && std::abs(y - cy) <= halfH; };
        if (over(s.fadeInX, top, 6.0f, 6.0f)) return Grip::fadeIn;
        if (over(s.fadeOutX, top, 6.0f, 6.0f)) return Grip::fadeOut;
        if (over(s.gainX, w.bottom() - 5.0f, 11.0f, 6.0f)) return Grip::gain;
    }
    // The ends reach further inwards than outwards. In a tiny clip the middle belongs to the title.
    const float inner = std::min(8.0f, (s.right - s.left) / 3.0f), outer = 5.0f;
    if (y < w.bottom() && x >= s.left - outer && x <= s.left + inner) return Grip::start;
    if (y < w.bottom() && x >= s.right - inner && x <= s.right + outer) return Grip::end;
    if (y < w.y) return x > s.left && x < s.right ? Grip::slip : Grip::wave;
    if (!model_.selection.empty() && y < w.bottom()) {
        if (std::abs(x - xOf(model_.selection.start)) <= 4.0f) return Grip::rangeStart;
        if (std::abs(x - xOf(model_.selection.end)) <= 4.0f) return Grip::rangeEnd;
    }
    return Grip::wave;
}

// ------------------------------------------------------------------------------------------- changes
void WaveView::clipChanged() {
    for (Spring* s : {&begin_, &end_, &fadeIn_, &fadeOut_, &gain_}) s->snap(0.0f);
    cutGlow_.clear();
    cut_ = -1;
    over_ = Grip::none;
    if (!ui.reducedMotion) appear_.restart();
    if (model_.clip() != nullptr) last_ = target();
    requestFrame();
}

void WaveView::resized() {
    model_.axis.setWidth(area().w);
    requestFrame();
}

void WaveView::songChanged(const DocumentChange& change) {
    if (model_.clip() == nullptr) {
        end();
        return;
    }
    if (applying_) {                                            // follows the hand
        for (Spring* s : {&begin_, &end_, &fadeIn_, &fadeOut_, &gain_}) s->snap(0.0f);
        last_ = target();
        return;
    }
    // Somebody else has changed the song: what the mouse began with is not true any more.
    if (drag_.active() && change.kind == DocumentChange::Kind::edit) finish();
    if (change.kind == DocumentChange::Kind::undo || change.kind == DocumentChange::Kind::redo) undone_.trigger();
    const Shown now = target();
    const bool wasTurned = change.before && change.before->findClip(model_.clip()->id) != nullptr && change.before->findClip(model_.clip()->id)->audio.reversed != model_.clip()->audio.reversed;
    const auto glide = [&](Spring& s, double from, double to) {
        s.snap(ui.reducedMotion || wasTurned ? 0.0f : static_cast<float>(from - to));
        s.set(0.0f);
    };
    if (wasTurned && !ui.reducedMotion) turn_.restart();
    glide(begin_, last_.begin, now.begin);
    glide(end_, last_.end, now.end);
    glide(fadeIn_, last_.fadeIn, now.fadeIn);
    glide(fadeOut_, last_.fadeOut, now.fadeOut);
    glide(gain_, static_cast<double>(last_.gainDb), static_cast<double>(now.gainDb));
    requestFrame();
}

void WaveView::zoomBy(double factor) {
    float x = area().w / 2.0f;
    if (const auto at = model_.playhead())
        if (const float head = model_.axis.xOf(model_.time().placeAt(*at)); head > 0.0f && head < area().w) x = head;
    model_.axis.zoomBy(factor, x);
    requestFrame();
}

void WaveView::tick(double dt) {
    if (model_.clip() == nullptr) return;
    const auto animate = [&](auto& a) { if (a.step(dt)) requestFrame(); };
    handles_.set(isHovered() || drag_.active() ? 1.0f : 0.0f);
    lift_.set(over_ == Grip::slip || held_ == Grip::slip ? 1.0f : 0.0f);
    for (Spring* s : {&begin_, &end_, &fadeIn_, &fadeOut_, &gain_, &handles_, &lift_}) {
        if (ui.reducedMotion) s->snap(s->target());
        animate(*s);
    }
    for (Progress* p : {&appear_, &turn_, &ripple_}) animate(*p);
    animate(undone_);
    animate(snap_);
    last_ = shown();
    const ClipTime& time = model_.time();
    const double perUnit = std::abs(time.tickAt(model_.axis.start() + model_.axis.targetScale()) - time.tickAt(model_.axis.start()));
    grid_.update(ui.editor(), perUnit > 0.0 ? 1.0 / perUnit : 1.0);
    scrollAtEdge(dt);

    // Cuts light up when the playhead reaches them.
    const auto& cuts = model_.cuts();
    cutGlow_.resize(cuts.size(), 0.0f);
    for (float& g : cutGlow_)
        if (g > 0.0f) {
            g = std::max(0.0f, g - static_cast<float>(dt) / 0.3f);
            requestFrame();
        }
    const bool playing = ui.engine().transport().playing || model_.audition.isPlaying();
    const auto head = model_.playhead();
    const double place = head ? time.placeAt(*head) : 0.0;
    if (playing && head && model_.showsCuts && place > heard_ && place - heard_ < 0.5)
        for (std::size_t i = 0; i < cuts.size(); ++i)
            if (const double at = time.filePlace(cuts[i]); at > heard_ && at <= place) {
                cutGlow_[i] = 1.0f;
                if (ui.particles != nullptr && !ui.reducedMotion && model_.axis.xOf(at) > 0.0f && model_.axis.xOf(at) < area().w) {
                    const auto p = ui.particles->getLocalPoint(this, juce::Point<float>(model_.axis.xOf(at), waves().y + 4.0f));
                    ui.particles->sparkle(p.x, p.y, theme().accent, 4);
                }
            }
    heard_ = place;
    if (playing) requestFrame();
}

// -------------------------------------------------------------------------------------------- mouse
void WaveView::hover(Grip grip) {
    if (grip != over_) requestFrame();
    over_ = grip;
    cut_ = -1;
    if (model_.showsCuts && (grip == Grip::wave || grip == Grip::cut)) {
        const auto& cuts = model_.cuts();
        for (std::size_t i = 0; i < cuts.size(); ++i)
            if (std::abs(model_.axis.xOf(model_.time().filePlace(cuts[i])) - mouseX_) <= 4.0f && mouseY_ < waves().bottom()) {
                cut_ = static_cast<int>(i);
                over_ = Grip::cut;
            }
    }
    updateCursor();
}

void WaveView::updateCursor() {
    using C = juce::MouseCursor;
    const Grip grip = held_ != Grip::none ? held_ : over_;
    switch (grip) {
        case Grip::start:
        case Grip::end:
        case Grip::fadeIn:
        case Grip::fadeOut:
        case Grip::rangeStart:
        case Grip::rangeEnd:
        case Grip::cut: setMouseCursor(C::LeftRightResizeCursor); break;
        case Grip::slip: setMouseCursor(held_ == Grip::slip ? C::DraggingHandCursor : C::LeftRightResizeCursor); break;
        case Grip::gain: setMouseCursor(C::UpDownResizeCursor); break;
        case Grip::ruler:
        case Grip::wave:
        case Grip::none: setMouseCursor(C::NormalCursor); break;
    }
}

void WaveView::mouseMove(const juce::MouseEvent& e) {
    mouseX_ = mouseX(e);
    mouseY_ = mouseY(e);
    hover(gripAt(mouseX_, mouseY_));
    requestFrame();
}

void WaveView::mouseExit(const juce::MouseEvent& e) {
    View::mouseExit(e);
    mouseX_ = -1.0f;
    if (!drag_.active()) hover(Grip::none);
}

void WaveView::mouseDown(const juce::MouseEvent& e) {
    Control::finishTyping(ui);
    if (auto* panel = dynamic_cast<View*>(getParentComponent())) panel->takeFocus();
    View::mouseDown(e);
    if (drag_.active() || model_.clip() == nullptr) return;
    mouseX_ = mouseX(e);
    mouseY_ = mouseY(e);
    hover(gripAt(mouseX_, mouseY_));
    if (e.mods.isMiddleButtonDown()) {
        begin(e, Grip::none);
        panning_ = true;
        setMouseCursor(juce::MouseCursor::DraggingHandCursor);
        return;
    }
    if (e.mods.isPopupMenu()) {
        const auto call = onMenu;
        if (call) call(mouseX_, mouseY_);
        return;
    }
    Grip grip = over_;
    const bool inWaves = mouseY_ >= waves().y && mouseY_ < waves().bottom();
    if (inWaves && e.mods.isCommandDown() && e.mods.isAltDown()) {
        grip = Grip::slip;
        byContent_ = true;
    } else if (inWaves && e.mods.isCommandDown() && e.mods.isShiftDown()) {
        grip = Grip::gain;
    }
    begin(e, grip);
    if (grip == Grip::ruler) locate(mouseX_);
    if (grip == Grip::wave && e.mods.isShiftDown() && !model_.selection.empty()) {          // goes on with the selection
        const double at = model_.time().tickAt(model_.axis.placeAt(mouseX_));
        const bool nearStart = std::abs(at - static_cast<double>(rangeBefore_.start)) < std::abs(at - static_cast<double>(rangeBefore_.end));
        held_ = nearStart ? Grip::rangeStart : Grip::rangeEnd;
        dragRange();
    }
}

void WaveView::begin(const juce::MouseEvent& e, Grip grip) {
    drag_.begin(e);
    held_ = grip;
    moved_ = false;
    timeBefore_ = model_.time();
    trackBefore_ = *model_.track();
    clipBefore_ = *model_.clip();
    rangeBefore_ = model_.selection;
    viewBefore_ = model_.axis.targetStart();
    const double place = pressed_ = model_.axis.placeAt(mouseX_);
    const ClipTime& t = *timeBefore_;
    const double held = grip == Grip::start || grip == Grip::slip ? t.begin() : grip == Grip::end ? t.end() : place;
    grab_ = held - place;
    if (grip == Grip::fadeIn && clipBefore_.audio.fadeIn > 0) grab_ = t.placeAt(static_cast<double>(clipBefore_.start + clipBefore_.audio.fadeIn)) - place;
    if (grip == Grip::fadeOut && clipBefore_.audio.fadeOut > 0) grab_ = t.placeAt(static_cast<double>(clipBefore_.end() - clipBefore_.audio.fadeOut)) - place;
    if ((grip == Grip::wave || grip == Grip::slip) && !ui.reducedMotion) {
        rippleX_ = mouseX_;
        rippleY_ = mouseY_;
        ripple_.restart();
    }
    updateCursor();
}

void WaveView::mouseDrag(const juce::MouseEvent& e) {
    View::mouseDrag(e);
    if (!drag_.active()) return;
    if (e.mods.isRightButtonDown() && held_ != Grip::none) {    // the other button takes it back
        cancelDrag();
        return;
    }
    mouseX_ = mouseX(e);
    mouseY_ = mouseY(e);
    if (held_ == Grip::ruler) {
        drag_.update(e);
        locate(mouseX_);
        return;
    }
    if (drag_.update(e)) follow();
}

void WaveView::follow() {
    if (model_.clip() == nullptr) return;
    moved_ = true;
    if (panning_) {
        model_.axis.scrollTo(viewBefore_ - static_cast<double>(drag_.dx()) * model_.axis.targetScale(), false);
        requestFrame();
        return;
    }
    switch (held_) {
        case Grip::start: dragEdge(edit::Edge::start); break;
        case Grip::end: dragEdge(edit::Edge::end); break;
        case Grip::slip: dragSlip(); break;
        case Grip::fadeIn: dragFade(true); break;
        case Grip::fadeOut: dragFade(false); break;
        case Grip::gain: dragGain(); break;
        case Grip::wave:
        case Grip::rangeStart:
        case Grip::rangeEnd: dragRange(); break;
        case Grip::cut: dragCut(); break;
        case Grip::ruler:
        case Grip::none: break;
    }
    requestFrame();
}

void WaveView::mouseUp(const juce::MouseEvent& e) {
    View::mouseUp(e);
    if (!drag_.active()) return;
    const Grip grip = held_;
    const bool dragged = drag_.finish(e);
    if (dragged) follow();
    if (!dragged && !moved_ && !panning_ && grip == Grip::wave && e.getNumberOfClicks() < 2) {
        model_.selection = {};
        locate(mouseX_);
    }
    finish();
    hover(area().contains(mouseX_, mouseY_) ? gripAt(mouseX_, mouseY_) : Grip::none);
}

void WaveView::finish() {
    model_.gesture.end();
    if (moved_ && (held_ == Grip::start || held_ == Grip::end || held_ == Grip::slip)) undone_.trigger(0.5f);       // a short flash of the frame: it has let go
    end();
}

void WaveView::end() {
    if (drag_.active() || held_ != Grip::none) {
        if (ui.overlay != nullptr) ui.overlay->hideValue();
        requestFrame();
    }
    drag_.cancel();
    held_ = Grip::none;
    byContent_ = panning_ = false;
    line_.reset();
    trackBefore_.reset();
    timeBefore_.reset();
    updateCursor();
}

bool WaveView::cancelDrag() {
    if (!drag_.active()) return false;
    const bool edited = model_.gesture.isOpen();
    if (held_ == Grip::wave || held_ == Grip::rangeStart || held_ == Grip::rangeEnd) model_.selection = rangeBefore_;
    if (byContent_) model_.axis.scrollTo(viewBefore_, false);
    end();                                                      // first, so that the way back glides
    if (edited) model_.gesture.cancel();
    model_.refresh();
    requestFrame();
    return true;
}

void WaveView::mouseDoubleClick(const juce::MouseEvent& e) {
    if (model_.clip() == nullptr || e.mods.isPopupMenu()) return;
    const float x = mouseX(e), y = mouseY(e);
    end();
    edit::ClipChanges changes;
    switch (gripAt(x, y)) {
        case Grip::fadeIn:
            if (model_.clip()->audio.fadeIn == 0) break;        // undo should never seem to do nothing
            changes.fadeIn = 0;
            model_.changeNow(ui.tr("Remove fade in", "移除淡入"), changes);
            break;
        case Grip::fadeOut:
            if (model_.clip()->audio.fadeOut == 0) break;
            changes.fadeOut = 0;
            model_.changeNow(ui.tr("Remove fade out", "移除淡出"), changes);
            break;
        case Grip::gain:
            if (model_.clip()->audio.gainDb == 0.0) break;
            changes.gainDb = 0.0;
            model_.changeNow(ui.tr("Clip gain", "片段增益"), changes);
            break;
        case Grip::slip:
        case Grip::start:
        case Grip::end: {
            const double air = (model_.time().end() - model_.time().begin()) * 0.02;
            model_.axis.show(model_.time().begin() - air, model_.time().end() + air);
            break;
        }
        case Grip::wave:
        case Grip::rangeStart:
        case Grip::rangeEnd:
            if (model_.showsCuts) model_.toggleCut(model_.axis.placeAt(x), 5.0 * model_.axis.perUnit());
            else model_.selection = {model_.clip()->start, model_.clip()->end()};
            break;
        case Grip::ruler:
        case Grip::cut:
        case Grip::none: break;
    }
    requestFrame();
}

void WaveView::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    if (model_.clip() == nullptr) return;
    requestFrame();
    if (e.mods.isAltDown()) {
        if (wheel.isInertial || drag_.active()) return;
        edit::ClipChanges changes;
        const double step = e.mods.isShiftDown() ? 0.1 : 0.5;
        changes.gainDb = std::round((model_.clip()->audio.gainDb + static_cast<double>(wheelNotches(wheel)) * step) * 100.0) / 100.0;
        const auto id = model_.clip()->id;
        // Turning the wheel for a while is one step for undo.
        ui.edit(ui.tr("Clip gain", "片段增益"), "audio.gain." + id.str(), [&](Project& p) { (void)edit::setClips(p, {id}, changes).ok(); });
        return;
    }
    const float turned = std::abs(wheel.deltaX) > std::abs(wheel.deltaY) ? wheel.deltaX : wheel.deltaY;
    if (e.mods.isCommandDown()) {
        const double factor = std::pow(1.15, static_cast<double>(wheelNotches(wheel)));
        if (e.mods.isShiftDown()) model_.setZoomY(static_cast<float>(model_.zoomY() * factor));
        else model_.axis.zoomBy(factor, mouseX(e));
        return;
    }
    model_.axis.scrollBy(-static_cast<double>(wheelDistance(turned, wheel)), !wheel.isSmooth);      // there is only one way to go
    if (drag_.dragging()) follow();
}

void WaveView::mouseMagnify(const juce::MouseEvent& e, float factor) {
    if (model_.clip() == nullptr || factor <= 0.0f) return;
    model_.axis.zoomBy(static_cast<double>(factor), mouseX(e));
    model_.axis.finish();
    requestFrame();
}

void WaveView::modifierKeysChanged(const juce::ModifierKeys&) { requestFrame(); }

// ----------------------------------------------------------------------------------------- dragging
// Where something lands when it is let go here: on a line of the song, or where a sound begins or the file ends.
// Shift does the opposite of what the snap switch says.
Tick WaveView::snapped(double place, bool toClip) const {
    const ClipTime& t = timeBefore_ ? *timeBefore_ : model_.time();
    const double tick = t.tickAt(place);
    const auto exact = static_cast<Tick>(std::llround(std::max(0.0, tick)));
    if (ui.editor().snap == drag_.mods().isShiftDown()) return exact;
    double best = 8.0 * model_.axis.perUnit();
    std::optional<Tick> found;
    const auto offer = [&](double at) {
        if (std::abs(at - place) >= best) return;
        best = std::abs(at - place);
        found = static_cast<Tick>(std::llround(std::max(0.0, t.tickAt(at))));
    };
    if (model_.showsCuts)
        for (const double c : model_.cuts()) offer(t.filePlace(c));
    offer(0.0);
    offer(t.seconds());
    if (toClip) {
        offer(t.begin());
        offer(t.end());
    }
    if (found) return *found;
    return grid_.lineAt(model_.tempo(), tick).value_or(exact);
}

void WaveView::showValue(RectF at, const std::string& text) {
    if (ui.overlay != nullptr) ui.overlay->showValue(*this, at, text);
}

// Every step begins with the track as it was: a clip that was pulled over its neighbour gives it back on the way back.
void WaveView::dragEdge(edit::Edge edge) {
    const double place = model_.axis.placeAt(drag_.x()) + grab_;
    const Tick at = snapped(place, false);
    const bool start = edge == edit::Edge::start;
    if (line_ != at && at != static_cast<Tick>(std::llround(std::max(0.0, timeBefore_->tickAt(place))))) snap_.trigger();
    line_ = at;
    applying_ = true;
    model_.edit(start ? ui.tr("Move clip start", "移动片段起点") : ui.tr("Move clip end", "移动片段终点"), [&](Project& p, ClipId id) -> Result<void> {
        if (Track* track = p.editTrack(trackBefore_->id)) *track = *trackBefore_;
        const auto moved = edit::resizeClip(p, id, edge, at);
        return moved ? Result<void>() : Result<void>(moved.error());
    });
    applying_ = false;
    if (model_.clip() == nullptr) return;
    const float x = model_.axis.xOf(start ? model_.time().begin() : model_.time().end());
    showValue({x - 4.0f, strip().y, 8.0f, kStrip}, valueText());
}

void WaveView::dragSlip() {
    const ClipTime& t = *timeBefore_;
    const double fine = drag_.mods().isShiftDown() ? 0.1 : 1.0, scale = model_.axis.targetScale();
    double begin = byContent_ ? t.begin() - static_cast<double>(drag_.dx()) * scale * fine : model_.axis.placeAt(drag_.x()) + grab_;
    if (!byContent_ && fine < 1.0) begin = t.begin() + static_cast<double>(drag_.dx()) * scale * fine;
    const double length = t.end() - t.begin(), most = std::max(0.0, t.seconds() - length);
    // A window that is longer than the recording can still be moved: silence comes in at its end.
    begin = std::clamp(begin, 0.0, most > 0.0 ? most : std::max(0.0, t.seconds() - 0.01));
    if (model_.showsCuts && fine == 1.0 && ui.editor().snap)
        for (const double c : model_.cuts())
            if (std::abs(t.filePlace(c) - begin) < 6.0 * scale) begin = t.filePlace(c);
    applying_ = true;
    model_.edit(ui.tr("Slip clip", "滑移片段"), [&](Project& p, ClipId id) -> Result<void> {
        if (Clip* c = p.editClip(id)) c->audio.offsetSeconds = t.offsetFor(begin);
        return {};
    });
    applying_ = false;
    if (byContent_) model_.axis.scrollTo(viewBefore_ + (begin - t.begin()), false);         // the wave follows the hand, the clip stays
    const Shape s = shapeOf(target());
    showValue({std::clamp((s.left + s.right) / 2.0f, 20.0f, area().w - 20.0f) - 4.0f, strip().y, 8.0f, kStrip}, valueText());
}

void WaveView::dragFade(bool in) {
    const Clip& before = clipBefore_;
    const Tick at = snapped(model_.axis.placeAt(drag_.x()) + grab_, false);
    const double ticks = static_cast<double>(in ? at - before.start : before.end() - at);
    const Tick length = ticks < kShortestFade ? 0 : std::min<Tick>(static_cast<Tick>(ticks), before.length);
    edit::ClipChanges changes;
    (in ? changes.fadeIn : changes.fadeOut) = length;
    (in ? changes.fadeOut : changes.fadeIn) = in ? before.audio.fadeOut : before.audio.fadeIn;      // it gives way only as far as it has to
    if (in) changes.fadeOut = std::min<Tick>(*changes.fadeOut, before.length - length);
    else changes.fadeIn = std::min<Tick>(*changes.fadeIn, before.length - length);
    applying_ = true;
    model_.change(in ? ui.tr("Fade in", "淡入") : ui.tr("Fade out", "淡出"), changes);
    applying_ = false;
    const Shape s = shapeOf(target());
    showValue({(in ? s.fadeInX : s.fadeOutX) - 4.0f, waves().y + 4.0f, 8.0f, 12.0f}, valueText());
}

void WaveView::dragGain() {
    const bool fine = drag_.mods().isShiftDown() && over_ == Grip::gain;                    // with Mod+Shift the key belongs to the grip
    const double steps = -static_cast<double>(drag_.dy()), db = clipBefore_.audio.gainDb + steps * (fine ? 0.02 : 0.2);
    edit::ClipChanges changes;
    changes.gainDb = fine ? std::round(db * 100.0) / 100.0 : std::round(db * 10.0) / 10.0;
    applying_ = true;
    model_.change(ui.tr("Clip gain", "片段增益"), changes);
    applying_ = false;
    const Shape s = shapeOf(target());
    showValue({s.gainX - 6.0f, waves().bottom() - 9.0f, 12.0f, 8.0f}, valueText());
}

void WaveView::dragRange() {
    const Tick at = std::clamp(snapped(model_.axis.placeAt(drag_.x()), true), model_.clip()->start, model_.clip()->end());
    const Tick fixed = held_ == Grip::rangeStart ? rangeBefore_.end : held_ == Grip::rangeEnd ? rangeBefore_.start : std::clamp(snapped(pressed_, true), model_.clip()->start, model_.clip()->end());
    model_.selection = {std::min(at, fixed), std::max(at, fixed)};
    if (const RectF r = selectionArea(); !model_.selection.empty()) showValue({r.x, r.y, r.w, 14.0f}, valueText());
    requestFrame();
}

void WaveView::dragCut() {
    const auto& cuts = model_.cuts();
    if (cut_ < 0 || cut_ >= static_cast<int>(cuts.size())) return;
    const double place = std::clamp(model_.axis.placeAt(drag_.x()), model_.time().begin(), std::min(model_.time().end(), model_.time().seconds()));
    cut_ = model_.moveCut(cut_, place);
    showValue({drag_.x() - 4.0f, waves().y, 8.0f, 12.0f}, timeText(model_.time().filePlace(place), 3));
}

void WaveView::locate(float x) {
    const double tick = model_.time().tickAt(model_.axis.placeAt(std::clamp(x, 0.0f, area().w)));
    ui.engine().setPosition(static_cast<Tick>(std::llround(std::max(0.0, tick))));
    model_.audition.stop();
    requestFrame();
}

void WaveView::scrollAtEdge(double dt) {
    if (!drag_.dragging() || panning_ || byContent_ || held_ == Grip::none || held_ == Grip::gain) return;
    const float x = drag_.x(), right = area().w;
    const float depth = x < kEdge ? (kEdge - x) / kEdge : x > right - kEdge ? (x - (right - kEdge)) / kEdge : 0.0f;
    if (depth <= 0.0f) return;
    const double before = model_.axis.targetStart(), speed = 60.0 + 840.0 * std::min(1.0f, depth * 0.5f);
    model_.axis.scrollBy((x < kEdge ? -speed : speed) * std::min(dt, 0.05), false);
    if (model_.axis.targetStart() != before) {
        follow();
        requestFrame();
    }
}

}  // namespace bitlody::ui::audioclip
