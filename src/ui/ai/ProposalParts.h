#pragma once
// The parts of a proposal that can be accepted on their own: usually its tracks. Tracks that depend on each other, because
// a clip or a device moves from one to the other, are one part, or something would get lost on the way.
#include "api/Session.h"
#include "core/Diff.h"
#include "core/Model.h"

#include <string>
#include <vector>

namespace bitlody::ui::ai {

struct ProposalPart {
    std::vector<TrackId> tracks;            // empty: the song itself, such as tempo and markers
    std::string name;                       // of the first track
    int color = 0;
    ProjectDiff diff;                       // only what belongs to this part
};

// In the order of the tracks. `diff` leads from `mine` to `proposed`.
std::vector<ProposalPart> partsOf(const ProjectDiff& diff, const Project& mine, const Project& proposed);

// Takes these parts out of the branch of the proposal again, so that accepting it leaves them as they are in the song.
Result<void> leaveOut(Proposal& proposal, const std::vector<const ProposalPart*>& parts);

}  // namespace bitlody::ui::ai
