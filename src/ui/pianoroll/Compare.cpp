#include "ui/pianoroll/Compare.h"

#include "core/Diff.h"
#include "ui/SongWatch.h"

#include <algorithm>
#include <optional>
#include <utility>

namespace bitlody::ui::roll {

void Compare::toggle(Tick from) {
    if (isAfter()) {
        revert();
    } else {
        apply();
        if (!isAfter()) return;                         // there is nothing to hear
    }
    active_ = true;
    started_ = ui_.engine().transport().playing;
    if (!started_) ui_.engine().playFrom(from);
    ui_.requestFrame();
}

void Compare::apply() {
    const Project* proposed = ui_.watch->proposed();
    if (proposed == nullptr || ui_.doc().inGroup()) return;
    proposal_ = ui_.watch->proposal()->id;
    const Project after = *proposed;                    // a copy: the edit makes the watch work it out anew
    before_ = ui_.doc().snapshot();
    ui_.doc().beginGroup(EditInfo(ui_.tr("Listen to proposal", "试听建议"), Actor::system()));
    switching_ = true;
    (void)ui_.doc().edit(EditInfo(ui_.tr("Listen to proposal", "试听建议"), Actor::system()), [&](Project& p) -> Result<void> {
        p = after;
        return {};
    });
    switching_ = false;
    applied_ = ui_.doc().snapshot();
}

void Compare::revert() {
    if (!isAfter()) return;
    Document& doc = ui_.doc();
    const ProjectPtr now = doc.snapshot(), applied = std::exchange(applied_, nullptr), before = std::exchange(before_, nullptr);
    switching_ = true;
    std::optional<Project> kept;
    if (now != applied)                                 // somebody has worked on in the meantime: take out only the proposal
        if (auto merged = mergeProjects(*applied, *now, *before)) kept = std::move(*merged);
    doc.cancelGroup();
    if (kept) (void)doc.edit(EditInfo(ui_.tr("Edit while listening", "试听时的编辑")), [&](Project& p) -> Result<void> {
        p = std::move(*kept);
        return {};
    });
    switching_ = false;
}

void Compare::end() {
    if (!active_ && !isAfter()) return;
    revert();
    active_ = false;
    ui_.requestFrame();
}

void Compare::decided() {
    const auto& all = ui_.session.proposals().all();
    const bool accepted = std::any_of(all.begin(), all.end(), [this](const auto& p) { return p->id == proposal_ && p->state == Proposal::State::accepted; });
    if (isAfter() && accepted) {
        // It was accepted while it was in the song only for listening: now it goes in for good, as a step of its own.
        const ProjectPtr now = ui_.doc().snapshot();
        applied_ = before_ = nullptr;
        switching_ = true;
        ui_.doc().cancelGroup();
        (void)ui_.doc().edit(EditInfo(ui_.tr("Accept proposal", "接受建议")), [&](Project& p) -> Result<void> {
            p = *now;
            return {};
        });
        switching_ = false;
    }
    end();
}

void Compare::abandon() noexcept {
    applied_ = before_ = nullptr;
    active_ = false;
}

void Compare::tick() {
    if (!active_) return;
    const bool playing = ui_.engine().transport().playing;
    if (started_ && !playing) end();
    started_ = started_ || playing;
    if (active_ && ui_.watch->proposal() == nullptr) decided();
}

}  // namespace bitlody::ui::roll
