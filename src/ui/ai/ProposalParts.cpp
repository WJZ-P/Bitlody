#include "ui/ai/ProposalParts.h"

#include "core/Edit.h"

#include <algorithm>
#include <map>
#include <set>
#include <utility>

namespace bitlody::ui::ai {

namespace {

// Which tracks belong together. Every track begins as a group of its own.
class Groups {
public:
    TrackId leaderOf(TrackId t) const {
        for (auto it = leader_.find(t); it != leader_.end(); it = leader_.find(t)) t = it->second;
        return t;
    }
    void join(TrackId a, TrackId b) {
        a = leaderOf(a);
        b = leaderOf(b);
        if (a != b) leader_[b] = a;
    }

private:
    std::map<TrackId, TrackId> leader_;
};

struct Owners {
    TrackId before, after;
    TrackId any() const { return after ? after : before; }
};

template <class Find>
Owners ownersOf(const Project& mine, const Project& proposed, Find find) {
    const Track *was = nullptr, *is = nullptr;
    find(mine, &was);
    find(proposed, &is);
    return {was != nullptr ? was->id : TrackId{}, is != nullptr ? is->id : TrackId{}};
}

Owners ownersOf(const Project& a, const Project& b, ClipId id) { return ownersOf(a, b, [&](const Project& p, const Track** t) { p.findClip(id, t); }); }
Owners ownersOf(const Project& a, const Project& b, DeviceId id) { return ownersOf(a, b, [&](const Project& p, const Track** t) { p.findDevice(id, t); }); }
Owners ownersOf(const Project& a, const Project& b, LaneId id) { return ownersOf(a, b, [&](const Project& p, const Track** t) { p.findLane(id, t); }); }
Owners ownersOf(const Project&, const Project&, TrackId id) { return {id, id}; }

}  // namespace

std::vector<ProposalPart> partsOf(const ProjectDiff& diff, const Project& mine, const Project& proposed) {
    Groups groups;
    const auto joinMoved = [&](const auto& ids) {
        for (const auto id : ids) {
            const Owners o = ownersOf(mine, proposed, id);
            if (o.before && o.after && o.before != o.after) groups.join(o.before, o.after);
        }
    };
    joinMoved(diff.clipsChanged);
    joinMoved(diff.devicesChanged);
    joinMoved(diff.lanesChanged);
    // Clips that share their notes cannot have different ones.
    std::map<std::uint32_t, TrackId> links;
    for (const auto& n : diff.notes) {
        const Track* owner = nullptr;
        const Clip* clip = proposed.findClip(n.clip, &owner);
        if (clip == nullptr || clip->linkGroup == 0) continue;
        if (const auto [it, fresh] = links.emplace(clip->linkGroup, owner->id); !fresh) groups.join(it->second, owner->id);
    }

    std::map<TrackId, ProposalPart> parts;
    const auto partOf = [&](TrackId track) -> ProposalPart& {
        ProposalPart& p = parts[groups.leaderOf(track)];
        if (std::find(p.tracks.begin(), p.tracks.end(), track) == p.tracks.end()) p.tracks.push_back(track);
        return p;
    };
    const auto share = [&](auto ProjectDiff::*list) {
        for (const auto id : diff.*list) {
            const Owners o = ownersOf(mine, proposed, id);
            if (!o.any()) continue;
            (partOf(o.any()).diff.*list).push_back(id);
            if (o.before) partOf(o.before);
        }
    };
    share(&ProjectDiff::tracksAdded);
    share(&ProjectDiff::tracksRemoved);
    share(&ProjectDiff::tracksChanged);
    share(&ProjectDiff::clipsAdded);
    share(&ProjectDiff::clipsRemoved);
    share(&ProjectDiff::clipsChanged);
    share(&ProjectDiff::devicesAdded);
    share(&ProjectDiff::devicesRemoved);
    share(&ProjectDiff::devicesChanged);
    share(&ProjectDiff::lanesAdded);
    share(&ProjectDiff::lanesRemoved);
    share(&ProjectDiff::lanesChanged);
    for (const auto& n : diff.notes)
        if (const Owners o = ownersOf(mine, proposed, n.clip); o.any()) partOf(o.any()).diff.notes.push_back(n);

    std::vector<ProposalPart> out;
    const auto take = [&](const Project& song) {
        const auto one = [&](const Track& t) {
            const auto it = parts.find(groups.leaderOf(t.id));
            if (it == parts.end() || std::find(it->second.tracks.begin(), it->second.tracks.end(), t.id) == it->second.tracks.end()) return;
            it->second.name = t.name;
            it->second.color = t.color;
            out.push_back(std::move(it->second));
            parts.erase(it);
        };
        for (const auto& t : song.tracks) one(*t);
        one(*song.master);
    };
    take(proposed);
    take(mine);                                     // tracks that are to be deleted

    ProposalPart whole;
    whole.diff.tempoChanged = diff.tempoChanged;
    whole.diff.metersChanged = diff.metersChanged;
    whole.diff.keyChanged = diff.keyChanged;
    whole.diff.markersChanged = diff.markersChanged;
    whole.diff.songInfoChanged = diff.songInfoChanged;
    whole.diff.orderChanged = diff.orderChanged && diff.tracksAdded.empty() && diff.tracksRemoved.empty();
    if (!whole.diff.empty()) out.push_back(std::move(whole));
    return out;
}

Result<void> leaveOut(Proposal& proposal, const std::vector<const ProposalPart*>& parts) {
    if (parts.empty()) return {};
    const Project& base = *proposal.base;
    return proposal.doc->edit(EditInfo("Leave out", proposal.author), [&](Project& branch) -> Result<void> {
        for (const ProposalPart* part : parts) {
            if (part->tracks.empty()) {
                branch.tempo = base.tempo;
                branch.meters = base.meters;
                branch.key = base.key;
                branch.swing = base.swing;
                branch.markers = base.markers;
                branch.name = base.name;
                branch.author = base.author;
                branch.notes = base.notes;
                continue;
            }
            for (const TrackId id : part->tracks) {
                if (id == base.master->id) {
                    branch.master = base.master;
                    continue;
                }
                const int was = base.trackIndex(id), is = branch.trackIndex(id);
                if (was < 0) {
                    if (is < 0) continue;
                    if (auto r = edit::removeTracks(branch, {id}, edit::GroupMembers::keep); !r) return r;
                } else if (is >= 0) {
                    branch.tracks[static_cast<std::size_t>(is)] = base.tracks[static_cast<std::size_t>(was)];
                } else {
                    // Back behind the nearest track in front of it that is still there.
                    int place = 0;
                    for (int i = was - 1; i >= 0; --i)
                        if (const int before = branch.trackIndex(base.tracks[static_cast<std::size_t>(i)]->id); before >= 0) {
                            place = before + 1;
                            break;
                        }
                    branch.tracks.insert(branch.tracks.begin() + place, base.tracks[static_cast<std::size_t>(was)]);
                }
            }
        }
        return {};
    });
}

}  // namespace bitlody::ui::ai
