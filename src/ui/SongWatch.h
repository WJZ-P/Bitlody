#pragma once
// What the panels want to know about the song beyond its present state: what the last change did and who
// made it, what an AI has just touched, and what a pending AI proposal would change. There is one for the
// whole window (UiContext::watch), so that this is worked out once and looks the same everywhere.
#include "core/Diff.h"
#include "core/Document.h"
#include "core/Signal.h"

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace bitlody { struct Proposal; }

namespace bitlody::ui {

struct UiContext;

class SongWatch {
public:
    explicit SongWatch(UiContext& context);

    // After every change of the song, together with what is different: new objects can assemble, deleted ones
    // crumble, values glide. The diff is null when another song was opened: show it without animations.
    // Everything that Document::changed tells comes here as well, so connect to only one of them.
    Signal<const DocumentChange&, const ProjectDiff*> songChanged;

    // ---- AI at work: 1 right after an AI has changed something, 0 about a second later. Asks for the next
    // frame while it fades, so draw() can simply use it. A clip glows with its notes, a track with all it contains.
    template <char Prefix>
    float aiGlow(Id<Prefix> id) const { return glows_.empty() ? 0.0f : glow(key(id)); }

    // ---- The pending proposal (ProposalStore::pending()). Null and empty when there is none.
    const Proposal* proposal() const;
    const Project* proposed();                              // the song as it would be after accepting
    const ProjectDiff& proposalDiff();                      // from the song as it is to proposed()
    const NoteChanges* proposedNotes(ClipId clip);          // for a clip that exists now
    template <char Prefix>
    bool isProposed(Id<Prefix> id) { return proposed() != nullptr && touched_.count(key(id)) > 0; }     // added, removed or changed by it
    Signal<> proposalChanged;                               // begun, extended, accepted, rejected

    static constexpr double kGlowSeconds = 1.2;

private:
    template <char Prefix>
    static std::uint64_t key(Id<Prefix> id) noexcept { return (static_cast<std::uint64_t>(static_cast<unsigned char>(Prefix)) << 32) | id.value; }
    float glow(std::uint64_t key) const;
    void refreshProposal();
    // All objects a diff talks about, with the clips and tracks they are in.
    static std::vector<std::uint64_t> keysOf(const ProjectDiff& diff, const Project& before, const Project& after);

    UiContext& ui_;
    std::unordered_map<std::uint64_t, double> glows_;       // object -> when an AI touched it
    ProjectPtr mine_, theirs_, proposed_;
    ProjectDiff diff_;
    std::unordered_map<std::uint64_t, bool> touched_;
    std::vector<Connection> connections_;
};

}  // namespace bitlody::ui
