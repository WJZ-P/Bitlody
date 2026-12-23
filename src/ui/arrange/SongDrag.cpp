#include "ui/arrange/SongDrag.h"

#include "core/Diff.h"

#include <memory>
#include <utility>

namespace bitlody::ui::arrange {

int SongDrag::writing_ = 0;

namespace {

struct Counted {
    explicit Counted(int& n) : n_(n) { ++n_; }
    ~Counted() { --n_; }
    Counted(const Counted&) = delete;
    Counted& operator=(const Counted&) = delete;
private:
    int& n_;
};

}  // namespace

SongDrag::SongDrag(UiContext& ui, std::string label) : ui_(ui), label_(std::move(label)), start_(ui.doc().snapshot()), before_(start_), mine_(start_) {
    ui_.doc().beginGroup(EditInfo(label_));
}

SongDrag::~SongDrag() { cancel(); }

void SongDrag::takeInForeignChanges() {
    const ProjectPtr now = ui_.doc().snapshot();
    if (now == mine_) return;
    if (auto merged = mergeProjects(*mine_, *before_, *now)) before_ = std::make_shared<const Project>(std::move(*merged));
    mine_ = now;
}

bool SongDrag::apply(const Step& fn) {
    const Counted writing(writing_);
    Document& doc = ui_.doc();
    takeInForeignChanges();
    // A command that fails cancels all groups, also this one.
    if (!doc.inGroup()) doc.beginGroup(EditInfo(label_));
    const auto done = doc.edit(EditInfo(label_), [&](Project& p) -> Result<void> {
        Project next = *before_;
        carrySessionState(p, next);
        next.nextId = before_->nextId;              // the same new objects get the same ids in every step
        if (auto r = fn(next); !r) return r;
        p = std::move(next);
        return {};
    });
    mine_ = doc.snapshot();
    return done.ok();
}

bool SongDrag::step(Step fn) {
    if (over_ || !apply(fn)) return false;
    last_ = std::move(fn);
    return true;
}

void SongDrag::rest() {
    if (over_ || (last_ == nullptr && mine_ == before_)) return;
    apply([](Project&) -> Result<void> { return {}; });
    last_ = nullptr;
}

void SongDrag::finish(const std::string& label) {
    if (over_) return;
    Document& doc = ui_.doc();
    const bool lost = !doc.inGroup(), renamed = !label.empty() && label != label_;
    if (last_ != nullptr && (lost || renamed)) {
        // Once more from the start, now in a group with the right name.
        const Step again = last_;
        if (!lost) {
            const Counted writing(writing_);
            doc.cancelGroup();
            mine_ = doc.snapshot();
        }
        if (renamed) label_ = label;
        apply(again);
    }
    if (last_ == nullptr || diffProjects(*before_, doc.project()).empty()) {
        goBack();                                   // nothing happened: no step for undo
    } else {
        const Counted writing(writing_);
        doc.endGroup();
    }
    over_ = true;
}

void SongDrag::cancel() {
    if (!over_) goBack();
    over_ = true;
}

void SongDrag::goBack() {
    takeInForeignChanges();
    Document& doc = ui_.doc();
    if (before_ != start_ && !diffProjects(*start_, *before_).empty()) {
        rest();
        const Counted writing(writing_);
        doc.endGroup();
        return;
    }
    const Counted writing(writing_);
    if (doc.inGroup()) doc.cancelGroup();
}

}  // namespace bitlody::ui::arrange
