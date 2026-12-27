#include "ui/pianoroll/NoteMotion.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <utility>

namespace bitlody::ui::roll {

namespace {
constexpr std::size_t kMostDying = 400;         // more at once would not be seen anyway
constexpr std::size_t kMostAnimated = 3000;     // changes of more notes than this happen at once
}  // namespace

const NoteMotion::Item* NoteMotion::find(NoteId id) const noexcept {
    const auto it = std::lower_bound(items_.begin(), items_.end(), id, [](const Item& a, NoteId b) { return a.id < b; });
    return it != items_.end() && it->id == id ? &*it : nullptr;
}

NoteMotion::Item& NoteMotion::item(NoteId id) {
    auto it = std::lower_bound(items_.begin(), items_.end(), id, [](const Item& a, NoteId b) { return a.id < b; });
    if (it == items_.end() || it->id != id) {
        Item fresh;
        fresh.id = id;
        it = items_.insert(it, fresh);
    }
    return *it;
}

NoteMotion::Look NoteMotion::look(NoteId id, int pass) const noexcept {
    Look out;
    if (items_.empty()) return out;
    const Item* i = find(id);
    if (i == nullptr) return out;
    const float rest = rest_.value();
    out.start = i->start * rest;
    out.length = i->length * rest;
    out.pitch = i->pitch * rest;
    out.born = i->born.easeOut();
    out.flash = i->flash;
    out.hit = i->pass == pass ? i->hit.value() : 0.0f;
    out.mark = i->mark;
    out.ai = i->ai.done() ? 0.0f : 1.0f - i->ai.linear();
    out.unseen = i->unseen;
    return out;
}

// Those that are still on their way continue from where they are, so that all share one spring.
void NoteMotion::rebase() {
    if (glides_ && rest_.value() == 1.0f) return;
    const float rest = glides_ ? rest_.value() : 0.0f;
    for (auto& i : items_) {
        i.start *= rest;
        i.length *= rest;
        i.pitch *= rest;
    }
    rest_.snap(1.0f);
    rest_.set(0.0f);
    glides_ = true;
}

void NoteMotion::glide(NoteId id, double start, float pitch, double length) {
    rebase();
    Item& i = item(id);
    i.start += start;
    i.pitch += pitch;
    i.length += length;
}

void NoteMotion::makeRoom(const NoteChanges& changes) {
    std::vector<Item> all = std::move(items_);
    const auto known = all.size();
    all.reserve(known + changes.changed.size() + changes.added.size());
    const auto add = [&all](NoteId id) {
        Item fresh;
        fresh.id = id;
        all.push_back(fresh);
    };
    for (const auto& c : changes.changed) add(c.second.id);
    for (const auto& n : changes.added) add(n.id);
    // Stable, so that of two with the same id the one that was there before comes first and stays.
    std::stable_sort(all.begin(), all.end(), [](const Item& a, const Item& b) { return a.id < b.id; });
    all.erase(std::unique(all.begin(), all.end(), [](const Item& a, const Item& b) { return a.id == b.id; }), all.end());
    items_ = std::move(all);
}

void NoteMotion::change(const NoteChanges& changes, bool history, bool ai) {
    if (changes.changed.size() + changes.added.size() + changes.removed.size() > kMostAnimated) return;
    makeRoom(changes);
    for (const auto& [before, after] : changes.changed) {
        glide(after.id, static_cast<double>(before.start - after.start), static_cast<float>(before.pitch) - static_cast<float>(after.pitch), static_cast<double>(before.length - after.length));
        if (history) item(after.id).mark.trigger();
    }
    for (const auto& n : changes.added) {
        born(n.id);
        if (history) item(n.id).mark.trigger();
    }
    for (const auto& n : changes.removed) die(n);
    if (!ai) return;
    const auto touch = [this](NoteId id) {
        Item& i = item(id);
        i.ai.restart();
        unseen_ += i.unseen ? 0 : 1;
        i.unseen = true;
    };
    for (const auto& n : changes.added) touch(n.id);
    for (const auto& c : changes.changed) touch(c.second.id);
}

void NoteMotion::flash(NoteId id) { item(id).flash.trigger(); }

void NoteMotion::hit(NoteId id, int pass) {
    Item& i = item(id);
    i.pass = pass;
    i.hit.trigger();
}

void NoteMotion::born(NoteId id) {
    // Undo during the release: restore one solid note, not two overlapping animations.
    if (std::erase_if(dying_, [id](const Dying& d) { return d.note.id == id; }) != 0) item(id).born.finish();
    else item(id).born.restart();
}

void NoteMotion::die(const Note& note) {
    if (dying_.size() >= kMostDying) return;
    const auto seed = static_cast<std::uint32_t>(juce::Time::getHighResolutionTicks()) ^ note.id.value * 2654435761u;
    dying_.push_back({note, seed});
}

void NoteMotion::seen(NoteId id) {
    const auto it = std::lower_bound(items_.begin(), items_.end(), id, [](const Item& a, NoteId b) { return a.id < b; });
    if (it == items_.end() || it->id != id || !it->unseen) return;
    it->unseen = false;
    --unseen_;
}

void NoteMotion::clear() {
    items_.clear();
    dying_.clear();
    rest_.snap(0.0f);
    glides_ = false;
    unseen_ = 0;
}

bool NoteMotion::step(double dt, bool reducedMotion) {
    if (items_.empty() && dying_.empty()) return false;
    bool moving = false;
    if (reducedMotion) {
        rest_.snap(0.0f);
        dying_.clear();
    }
    if (glides_) {
        rest_.step(dt);
        glides_ = rest_.moving();
        moving = true;
        if (!glides_) {
            for (auto& i : items_) {
                i.start = i.length = 0.0;
                i.pitch = 0.0f;
            }
        }
    }
    for (auto& i : items_) {
        if (reducedMotion) i.born.finish();
        moving |= i.born.step(dt);
        moving |= i.ai.step(dt);
        moving |= i.flash.step(dt);
        moving |= i.hit.step(dt);
        moving |= i.mark.step(dt);
    }
    items_.erase(std::remove_if(items_.begin(), items_.end(), [](const Item& i) { return i.still(); }), items_.end());
    for (auto& d : dying_) moving |= d.progress.step(dt);
    dying_.erase(std::remove_if(dying_.begin(), dying_.end(), [](const Dying& d) { return d.progress.done(); }), dying_.end());
    return moving || !dying_.empty();
}

}  // namespace bitlody::ui::roll
