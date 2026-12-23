#include "ui/pianoroll/Stroke.h"

#include "core/TempoMap.h"
#include "ui/pianoroll/Roll.h"

#include <algorithm>
#include <utility>

namespace bitlody::ui::roll {

namespace {
bool sameNotes(const std::vector<Note>& a, const std::vector<Note>& b) noexcept {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const Note& x, const Note& y) {
        return x.id == y.id && x.pitch == y.pitch && x.velocity == y.velocity && x.chance == y.chance && x.muted == y.muted && x.start == y.start && x.length == y.length;
    });
}
bool sameControls(const std::vector<ControlPoint>& a, const std::vector<ControlPoint>& b) noexcept {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const ControlPoint& x, const ControlPoint& y) { return x.pos == y.pos && x.kind == y.kind && x.value == y.value; });
}
}  // namespace

Stroke::Stroke(Roll& roll, std::string label, Kind kind)
    : roll_(roll), label_(std::move(label)), kind_(kind), song_(roll.ui.doc().snapshot()), clip_(song_->findClip(roll.clipId())), id_(roll.clipId()) {
    static const Clip kNothing;                 // cannot happen: gestures begin on notes
    if (clip_ == nullptr) clip_ = &kNothing;
    frame_ = ClipFrame(*clip_);
}

const Note* Stroke::find(NoteId id) const noexcept {
    for (const auto& n : notes())
        if (n.id == id) return &n;
    return nullptr;
}

NoteId Stroke::newId(std::size_t n) {
    while (ids_.size() <= n) ids_.push_back(now_->makeId<NoteId>());
    return ids_[n];
}

bool Stroke::apply(const Change& change) {
    Document& doc = roll_.ui.doc();
    if (doc.project().findClip(id_) == nullptr) {
        abandon();
        return false;
    }
    if (!open_) {
        doc.beginGroup(EditInfo(label_));
        open_ = true;
        roll_.stroke = this;
    }
    applying_ = true;
    const bool ok = doc.edit(EditInfo(label_), [&](Project& p) -> Result<void> {
        now_ = &p;
        MidiContent content = *clip_->midi;
        placed_ = change(content);
        std::sort(placed_.begin(), placed_.end());
        std::sort(content.notes.begin(), content.notes.end(), noteOrder);
        Clip* clip = p.editClip(id_);
        if (clip == nullptr) return makeError("not_found", "The clip is gone.");
        clip->length = lengthFor(p, content);
        return edit::setMidiContent(p, id_, std::move(content));
    }).ok();
    now_ = nullptr;
    applying_ = false;
    return ok;
}

Tick Stroke::lengthFor(const Project& project, const MidiContent& content) const {
    if (frame_.loops) return clip_->length;
    Tick needed = clip_->end();
    for (const auto& n : content.notes)
        if (std::binary_search(placed_.begin(), placed_.end(), n.id)) needed = std::max(needed, frame_.origin + n.end());
    if (needed == clip_->end()) return clip_->length;
    const TempoMap tempo(project);
    const int bar = tempo.barIndexAt(needed - 1);
    Tick end = tempo.barStart(bar + 1);
    const Track* track = nullptr;
    project.findClip(id_, &track);
    if (track != nullptr)
        for (const auto& c : track->clips)
            if (c->id != id_ && c->start >= clip_->end()) end = std::min(end, c->start);
    return std::max(clip_->length, end - clip_->start);
}

void Stroke::commit() {
    if (!open_) return;
    Document& doc = roll_.ui.doc();
    const Clip* now = doc.project().findClip(id_);
    if (now == nullptr) return abandon();
    MidiContent tidy = *now->midi;
    pushAside(tidy, placed_);
    if (!sameNotes(tidy.notes, now->midi->notes)) {
        apply([&](MidiContent& m) {
            m = tidy;
            return placed_;
        });
        now = doc.project().findClip(id_);
    }
    // Back where it began: leave no trace in the history either.
    if (now != nullptr && now->length == clip_->length && sameNotes(now->midi->notes, notes()) && sameControls(now->midi->controls, clip_->midi->controls)) return cancel();
    close();
    doc.endGroup();
}

void Stroke::close() noexcept {
    open_ = false;
    if (roll_.stroke == this) roll_.stroke = nullptr;
}

void Stroke::cancel() {
    if (!open_) return;
    Document& doc = roll_.ui.doc();
    if (!foreign_) {
        applying_ = true;                       // tells the panel that the way back is no undo
        doc.cancelGroup();
        applying_ = false;
        close();
        return;
    }
    // Something else has been changed in the meantime and must stay: put back only what this gesture did.
    apply([](MidiContent&) { return std::vector<NoteId>{}; });
    close();
    doc.endGroup();
}

void Stroke::abandon() {
    if (!open_) return;
    close();
    if (roll_.ui.doc().inGroup()) roll_.ui.doc().endGroup();
}

void pushAside(MidiContent& content, const std::vector<NoteId>& placed) {
    if (placed.empty()) return;
    const auto isPlaced = [&](const Note& n) { return std::binary_search(placed.begin(), placed.end(), n.id); };
    // Pitch by pitch, by start; of those that start together the one that stays comes first.
    std::vector<Note*> order;
    order.reserve(content.notes.size());
    for (auto& n : content.notes) order.push_back(&n);
    std::sort(order.begin(), order.end(), [&](const Note* a, const Note* b) {
        if (a->pitch != b->pitch) return a->pitch < b->pitch;
        if (a->start != b->start) return a->start < b->start;
        const bool pa = isPlaced(*a), pb = isPlaced(*b);
        return pa != pb ? pa : a->id.value > b->id.value;
    });
    std::vector<NoteId> gone;
    for (std::size_t i = 0; i < order.size(); ++i) {
        Note& note = *order[i];
        const bool own = isPlaced(note);
        std::size_t k = i + 1;
        for (; k < order.size() && own && order[k]->pitch == note.pitch && order[k]->start == note.start; ++k) gone.push_back(order[k]->id);
        for (std::size_t j = k; j < order.size() && order[j]->pitch == note.pitch && order[j]->start < note.end(); ++j) {
            if (order[j]->start == note.start || (!own && !isPlaced(*order[j]))) continue;
            note.length = order[j]->start - note.start;
            break;
        }
        i = k - 1;
    }
    if (gone.empty()) return;
    std::sort(gone.begin(), gone.end());
    content.notes.erase(std::remove_if(content.notes.begin(), content.notes.end(), [&](const Note& n) { return std::binary_search(gone.begin(), gone.end(), n.id); }), content.notes.end());
}

}  // namespace bitlody::ui::roll
