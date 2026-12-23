#include "ui/arrange/Effects.h"

#include <algorithm>
#include <utility>

namespace bitlody::ui::arrange {

namespace {

constexpr std::size_t kMostRemains = 120;           // when a whole song is cleared nobody counts them
constexpr std::size_t kMostPointers = 24;

int colorOf(const Clip& clip, const Track& track) noexcept { return clip.color >= 0 ? clip.color : track.color; }

}  // namespace

bool Effects::Light::step(double dt, bool still) {
    bool moving = outline.step(dt);
    moving |= hit.step(dt);
    moving |= appears.step(dt);
    if (still) {
        gapLeft.snap(0.0f);
        gapRight.snap(0.0f);
        dx.snap(0.0f);
        dy.snap(0.0f);
        appears.finish();
    }
    for (Spring* s : {&gapLeft, &gapRight, &dx, &dy}) moving |= s->step(dt);
    return moving;
}

void Effects::clear() {
    lights_.clear();
    marks_.clear();
    remains_.clear();
    dust_.clear();
    moved_.clear();
    pointers_.clear();
}

void Effects::mark(ClipId id) {
    Progress run(0.60f, false);
    if (ui_.reducedMotion) run.finish();
    marks_.insert_or_assign(id, run);
}

void Effects::songChanged(const DocumentChange& change, const ProjectDiff* diff, bool byHand) {
    if (diff == nullptr) {
        clear();
        return;
    }
    const bool ai = change.actor.isAi(), history = change.kind == DocumentChange::Kind::undo || change.kind == DocumentChange::Kind::redo;
    if (byHand && !ai) return;
    pointers_.clear();
    const Color light = ai ? ui_.theme->ai : ui_.theme->text;
    const auto point = [&](const Project& p, ClipId id) {
        const Track* owner = nullptr;
        const Clip* c = p.findClip(id, &owner);
        if (c != nullptr && (history || ai) && pointers_.size() < kMostPointers) pointers_.push_back({owner->id, c->start, c->end(), ai ? ui_.theme->ai : ui_.theme->accent});
    };

    for (const ClipId id : diff->clipsAdded) {
        const Track* owner = nullptr;
        const Clip* c = change.after->findClip(id, &owner);
        if (c == nullptr) continue;
        Light& l = lights_[id];
        l.appears.restart();
        dust_.push_back({id, true, owner->id, c->start, c->length, ai ? -1 : colorOf(*c, *owner)});
        if (ai) mark(id);
        point(*change.after, id);
    }
    for (const ClipId id : diff->clipsRemoved) {
        const Track* owner = nullptr;
        const Clip* c = change.before->findClip(id, &owner);
        if (c == nullptr) continue;
        marks_.erase(id);
        lights_.erase(id);
        const auto node = std::find_if(owner->clips.begin(), owner->clips.end(), [&](const auto& k) { return k->id == id; });
        if (remains_.size() < kMostRemains && !ui_.reducedMotion) remains_.push_back({*node, owner->id, colorOf(*c, *owner), Progress(0.18f, false)});
        dust_.push_back({id, false, owner->id, c->start, c->length, colorOf(*c, *owner)});
        point(*change.before, id);
    }
    const auto touched = [&](ClipId id) {
        if (ai) mark(id);
        if (history || ai) flash(id, light);
        point(*change.after, id);
    };
    for (const ClipId id : diff->clipsChanged) {
        touched(id);
        const Track *from = nullptr, *to = nullptr;
        const Clip *was = change.before->findClip(id, &from), *is = change.after->findClip(id, &to);
        if (was != nullptr && is != nullptr && (was->start != is->start || from->id != to->id) && moved_.size() < kMostRemains) moved_.push_back({id, from->id, was->start});
    }
    for (const auto& n : diff->notes) touched(n.clip);
    if (!pointers_.empty()) pointerRun_.restart();
    ui_.requestFrame();
}

void Effects::flash(ClipId id, Color color) {
    Light& l = lights_[id];
    l.color = color;
    l.outline.trigger();
    ui_.requestFrame();
}

void Effects::hit(ClipId id) {
    lights_[id].hit.trigger();
    ui_.requestFrame();
}

void Effects::split(ClipId left, ClipId right) {
    if (ui_.reducedMotion) return;
    lights_[left].gapRight.snap(2.5f);
    lights_[left].gapRight.set(0.0f);
    lights_[right].gapLeft.snap(2.5f);
    lights_[right].gapLeft.set(0.0f);
    lights_[right].appears.finish();                // it was there before, only as a part of the other one
    dust_.erase(std::remove_if(dust_.begin(), dust_.end(), [&](const Dust& d) { return d.clip == right; }), dust_.end());
    ui_.requestFrame();
}

void Effects::glide(ClipId id, float fromX, float fromY) {
    if (ui_.reducedMotion || (fromX == 0.0f && fromY == 0.0f)) return;
    Light& l = lights_[id];
    l.dx.snap(fromX);
    l.dx.set(0.0f);
    l.dy.snap(fromY);
    l.dy.set(0.0f);
    ui_.requestFrame();
}

void Effects::snapped(Tick at) {
    if (at == snapAt_ && snap_.value() > 0.0f) return;
    snapAt_ = at;
    snap_.trigger();
    ui_.requestFrame();
}

void Effects::tick(double dt) {
    bool moving = snap_.step(dt);
    for (auto it = lights_.begin(); it != lights_.end();) {
        if (it->second.step(dt, ui_.reducedMotion)) {
            moving = true;
            ++it;
        } else {
            it = lights_.erase(it);
        }
    }
    for (auto& [id, run] : marks_) moving |= run.step(dt);
    for (auto& r : remains_) moving |= r.gone.step(dt);
    remains_.erase(std::remove_if(remains_.begin(), remains_.end(), [](const Remains& r) { return r.gone.done(); }), remains_.end());
    if (!pointers_.empty()) {
        moving = true;
        if (!pointerRun_.step(dt)) pointers_.clear();
        pointerTime_ = 1.0f - pointerRun_.linear() * pointerRun_.linear();
    }
    if (moving) ui_.requestFrame();
}

ClipEffect Effects::of(ClipId id) const {
    ClipEffect e;
    if (const auto it = marks_.find(id); it != marks_.end()) {
        e.marked = true;
        e.run = it->second.linear();
    }
    const auto it = lights_.find(id);
    if (it == lights_.end()) return e;
    const Light& l = it->second;
    e.missing = 1.0f - l.appears.easeOut();
    e.outline = l.outline;
    e.outlineColor = l.color;
    e.hit = l.hit;
    e.gapLeft = l.gapLeft;
    e.gapRight = l.gapRight;
    e.dx = l.dx;
    e.dy = l.dy;
    return e;
}

}  // namespace bitlody::ui::arrange
