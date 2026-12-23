// A proposal can be accepted in parts. What belongs together stays together.
#include "Rig.h"
#include "ui/ai/ProposalParts.h"

#include <algorithm>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

std::vector<std::string> namesOf(const std::vector<ProposalPart>& parts) {
    std::vector<std::string> out;
    for (const auto& p : parts) out.push_back(p.tracks.empty() ? "(song)" : p.name);
    return out;
}

struct Branch {
    explicit Branch(Rig& r) : rig(r), proposal(r.session->proposals().begin("Ideas", Actor::ai("Tester"))) {}
    void run(const std::string& command, Json params) {
        CommandResult result = makeError("timeout", "no answer");
        rig.session->runAs(proposal.author, proposal.id, command, std::move(params), [&](CommandResult x) { result = std::move(x); });
        INFO(command << ": " << (result.ok() ? std::string() : result.error().message));
        REQUIRE(result.ok());
    }
    std::vector<ProposalPart> parts() const { return partsOf(diffProjects(rig.song(), proposal.doc->project()), rig.song(), proposal.doc->project()); }
    Rig& rig;
    Proposal& proposal;
};

}  // namespace

TEST_CASE("every track is a part of its own, and the song itself is one") {
    Rig r(nullptr);
    makeSong(r);
    Branch b(r);
    b.run("track_set", {{"track", "Bass"}, {"volume", "-6dB"}});
    b.run("track_add", {{"name", "Strings"}});
    b.run("track_set", {{"track", "Drums"}, {"pan", "20L"}});
    b.run("tempo_set", {{"bpm", 140}});
    const auto parts = b.parts();
    CHECK(namesOf(parts) == std::vector<std::string>{"Drums", "Bass", "Strings", "(song)"});
    CHECK(parts[1].diff.tracksChanged.size() == 1);
    CHECK(parts[3].diff.tempoChanged);
    CHECK_FALSE(parts[0].diff.tempoChanged);
}

TEST_CASE("a clip that moves ties both tracks together") {
    Rig r(nullptr);
    makeSong(r);
    Branch b(r);
    b.run("clip_move", {{"clip", r.clip("Bass line").str()}, {"track", "Keys"}, {"to", "9:1"}});
    b.run("track_set", {{"track", "Drums"}, {"pan", "20L"}});
    const auto parts = b.parts();
    REQUIRE(parts.size() == 2);
    CHECK(parts[1].tracks.size() == 2);
}

TEST_CASE("what is left out stays as it is in the song") {
    Rig r(nullptr);
    makeSong(r);
    r.command("track_add", {{"name", "Old"}});
    Branch b(r);
    b.run("track_set", {{"track", "Bass"}, {"volume", "-6dB"}});
    b.run("track_add", {{"name", "Strings"}});
    b.run("track_remove", {{"track", "Old"}});
    b.run("tempo_set", {{"bpm", 140}});
    const auto parts = b.parts();
    CHECK(namesOf(parts) == std::vector<std::string>{"Bass", "Strings", "Old", "(song)"});

    const auto without = [&](const std::string& name) {
        const auto it = std::find_if(parts.begin(), parts.end(), [&](const ProposalPart& p) { return (p.tracks.empty() ? "(song)" : p.name) == name; });
        REQUIRE(it != parts.end());
        REQUIRE(leaveOut(b.proposal, {&*it}));
        return namesOf(b.parts());
    };
    CHECK(without("Strings") == std::vector<std::string>{"Bass", "Old", "(song)"});
    CHECK(without("Old") == std::vector<std::string>{"Bass", "(song)"});
    CHECK(b.proposal.doc->project().tracks.size() == r.song().tracks.size());
    CHECK(without("(song)") == std::vector<std::string>{"Bass"});
    REQUIRE(r.session->proposals().accept(b.proposal.id));
    CHECK(r.song().tracks.size() == 4);
    CHECK(r.song().findTrack(r.track("Bass"))->volumeDb < -5.9);
    CHECK(r.song().tempo.front().bpm != 140.0);
}
