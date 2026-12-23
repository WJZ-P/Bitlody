#include "ui/SongWatch.h"

#include "ui/UiContext.h"

#include <algorithm>
#include <utility>

namespace bitlody::ui {

SongWatch::SongWatch(UiContext& context) : ui_(context) {
    connections_.push_back(context.session.document().changed.connect([this](const DocumentChange& change) {
        ui_.requestFrame();
        if (change.kind == DocumentChange::Kind::load || !change.before) {
            glows_.clear();
            songChanged(change, nullptr);
            return;
        }
        const ProjectDiff diff = diffProjects(*change.before, *change.after);
        if (change.actor.isAi() && !diff.empty()) {
            for (auto it = glows_.begin(); it != glows_.end();) it = ui_.now - it->second > kGlowSeconds ? glows_.erase(it) : std::next(it);
            for (const auto k : keysOf(diff, *change.before, *change.after)) glows_[k] = ui_.now;
        }
        songChanged(change, &diff);
    }));
    connections_.push_back(context.session.proposals().changed.connect([this](const Proposal&) {
        ui_.requestFrame();
        proposalChanged();
    }));
}

float SongWatch::glow(std::uint64_t k) const {
    const auto it = glows_.find(k);
    if (it == glows_.end()) return 0.0f;
    const double age = ui_.now - it->second;
    if (age >= kGlowSeconds) return 0.0f;
    ui_.requestFrame();
    const auto left = static_cast<float>(1.0 - std::max(0.0, age) / kGlowSeconds);
    return left * left * (3.0f - 2.0f * left);              // stays bright for a moment, then leaves softly
}

std::vector<std::uint64_t> SongWatch::keysOf(const ProjectDiff& diff, const Project& before, const Project& after) {
    std::vector<std::uint64_t> keys;
    const auto add = [&](const auto& ids) { for (const auto id : ids) keys.push_back(key(id)); };
    const auto addOwner = [&](const auto& ids, auto find) {
        for (const auto id : ids) {
            const Track* owner = nullptr;
            if (find(after, id, &owner) || find(before, id, &owner))
                if (owner) keys.push_back(key(owner->id));
        }
    };
    const auto clipOf = [](const Project& p, ClipId id, const Track** owner) { return p.findClip(id, owner) != nullptr; };
    const auto deviceOf = [](const Project& p, DeviceId id, const Track** owner) { return p.findDevice(id, owner) != nullptr; };
    const auto laneOf = [](const Project& p, LaneId id, const Track** owner) { return p.findLane(id, owner) != nullptr; };

    for (const auto* list : {&diff.tracksAdded, &diff.tracksRemoved, &diff.tracksChanged}) add(*list);
    for (const auto* list : {&diff.clipsAdded, &diff.clipsRemoved, &diff.clipsChanged}) { add(*list); addOwner(*list, clipOf); }
    for (const auto* list : {&diff.devicesAdded, &diff.devicesRemoved, &diff.devicesChanged}) { add(*list); addOwner(*list, deviceOf); }
    for (const auto* list : {&diff.lanesAdded, &diff.lanesRemoved, &diff.lanesChanged}) { add(*list); addOwner(*list, laneOf); }
    for (const auto& n : diff.notes) {
        keys.push_back(key(n.clip));
        addOwner(std::vector<ClipId>{n.clip}, clipOf);
        for (const auto& note : n.added) keys.push_back(key(note.id));
        for (const auto& note : n.removed) keys.push_back(key(note.id));
        for (const auto& change : n.changed) keys.push_back(key(change.second.id));
    }
    for (const auto id : diff.clipsAdded)                   // notes of a new clip are not listed one by one
        if (const Clip* clip = after.findClip(id))
            for (const auto& note : clip->midi->notes) keys.push_back(key(note.id));
    return keys;
}

// ---------------------------------------------------------------------------------------- proposals
const Proposal* SongWatch::proposal() const { return ui_.session.proposals().pending(); }

void SongWatch::refreshProposal() {
    const Proposal* p = proposal();
    const ProjectPtr mine = p ? ui_.doc().snapshot() : nullptr, theirs = p ? p->doc->snapshot() : nullptr;
    if (mine == mine_ && theirs == theirs_) return;
    mine_ = mine;
    theirs_ = theirs;
    proposed_.reset();
    diff_ = {};
    touched_.clear();
    if (!p) return;
    auto merged = mergeProjects(*p->base, *mine, *theirs);
    proposed_ = merged ? std::make_shared<const Project>(std::move(*merged)) : theirs;
    diff_ = diffProjects(*mine, *proposed_);
    for (const auto k : keysOf(diff_, *mine, *proposed_)) touched_[k] = true;
}

const Project* SongWatch::proposed() {
    refreshProposal();
    return proposed_.get();
}

const ProjectDiff& SongWatch::proposalDiff() {
    refreshProposal();
    return diff_;
}

const NoteChanges* SongWatch::proposedNotes(ClipId clip) {
    refreshProposal();
    const auto it = std::find_if(diff_.notes.begin(), diff_.notes.end(), [&](const NoteChanges& n) { return n.clip == clip; });
    return it == diff_.notes.end() ? nullptr : &*it;
}

}  // namespace bitlody::ui
