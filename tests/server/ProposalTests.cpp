// Proposals: edits go to a branch, the user decides.
#include "Support.h"

#include <string>
#include <vector>

using namespace bitlody;
using namespace bitlody::test;

namespace {
CommandResult proposal(App& app, Json params, const std::string& client = "Claude") { return app.ai("proposal", std::move(params), client); }
bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
}  // namespace

TEST_CASE("Proposal: from the first edit to the decision", "[proposal]") {
    App app;
    REQUIRE(app.user("track_add", {{"name", "Bass"}}));
    const auto begun = proposal(app, {{"action", "begin"}, {"title", "Two more voices"}, {"note", "It sounds empty."}});
    REQUIRE(begun);
    const std::string id = begun->data["id"];
    REQUIRE(app.ai("track_add", {{"name", "Lead"}}));
    REQUIRE(app.ai("track_add", {{"name", "Pad"}}));
    CHECK(app.trackNames() == std::vector<std::string>{"Bass"});                                    // the song is untouched
    CHECK(contains(app.ai("song_read")->text, "Pad"));                                              // but the AI reads its own version
    CHECK_FALSE(contains(app.ai("song_read", {}, "Codex")->text, "Pad"));
    REQUIRE(app.ai("track_add", {{"name", "Codex was here"}}, "Codex"));                            // others go on with the song
    CHECK(app.trackNames().size() == 2);
    CHECK(app.session().proposals().find(id)->note == "It sounds empty.");

    CHECK_FALSE(proposal(app, {{"action", "begin"}, {"title", "Another"}}));                        // one at a time
    const auto submitted = proposal(app, {{"action", "submit"}});
    REQUIRE(submitted);
    CHECK(submitted->data["state"] == "ready");
    CHECK(app.session().proposals().pending()->id == id);
    REQUIRE(app.ai("track_add", {{"name", "Direct"}}));                                             // edits change the song again
    CHECK(app.trackNames().back() == "Direct");

    SECTION("accepted") {
        REQUIRE(app.user("track_volume", {{"track", app.song().project().tracks[0]->id.str()}, {"db", -8}}));
        REQUIRE(app.user("proposal_accept"));
        CHECK(app.trackNames().size() == 5);
        CHECK(app.song().project().tracks[0]->volumeDb == -8.0);        // what the user did meanwhile stays
        const auto read = app.ai("song_read");
        REQUIRE_FALSE(read->warnings.empty());
        std::string all;
        for (const auto& w : read->warnings) all += w;
        CHECK(contains(all, "accepted your proposal " + id));
        CHECK_FALSE(app.user("proposal_accept"));
        CHECK_FALSE(proposal(app, {{"action", "reopen"}, {"id", id}}));
        REQUIRE(app.user("edit_undo"));                                 // one step
        CHECK(app.trackNames().size() == 3);
    }
    SECTION("rejected") {
        REQUIRE(app.user("proposal_reject", {{"id", id}}));
        CHECK(app.trackNames().size() == 3);
        CHECK(contains(app.ai("song_read")->warnings.back(), "rejected your proposal"));
        const auto status = proposal(app, Json::object());
        REQUIRE(status);
        CHECK(status->data["proposals"][0]["state"] == "rejected");
    }
    SECTION("more work after feedback") {
        REQUIRE(proposal(app, {{"action", "reopen"}, {"id", id}}));
        REQUIRE(app.ai("track_add", {{"name", "Third"}}));
        CHECK(app.trackNames().size() == 3);
        REQUIRE(proposal(app, {{"action", "submit"}, {"title", "Three more voices"}}));
        CHECK(app.session().proposals().find(id)->title == "Three more voices");
        REQUIRE(app.user("proposal_accept"));
        CHECK(app.trackNames().size() == 6);
    }
}

TEST_CASE("Proposal: decided while the AI is still working on it", "[proposal]") {
    App app;
    REQUIRE(proposal(app, {{"action", "begin"}, {"title", "Lead"}}));
    REQUIRE(app.ai("track_add", {{"name", "Lead"}}));
    REQUIRE(app.user("proposal_reject"));
    const auto next = app.ai("track_add", {{"name", "Second lead"}});
    REQUIRE_FALSE(next);                        // it would have landed in the song by surprise
    CHECK(next.error().code == "interrupted");
    CHECK(contains(next.error().message, "rejected your proposal"));
    CHECK(app.trackNames().empty());
    CHECK(app.ai("track_add", {{"name", "Second lead"}}));
    CHECK(app.trackNames().size() == 1);
}

TEST_CASE("Proposal: undo and turns inside", "[proposal]") {
    App app;
    REQUIRE(app.user("track_add", {{"name", "Mine"}}));
    REQUIRE(proposal(app, {{"action", "begin"}, {"title", "Voices"}}));
    CHECK_FALSE(proposal(app, {{"action", "submit"}}));                 // nothing in it yet
    REQUIRE(app.ai("track_add", {{"name", "A"}}));
    REQUIRE(app.ai("track_add", {{"name", "B"}}));
    int told = 0;
    const auto connection = app.session().proposals().changed.connect([&](const Proposal&) { ++told; });
    REQUIRE(app.ai("history", {{"action", "undo"}}));
    CHECK(told == 1);                           // the preview follows
    CHECK_FALSE(contains(app.ai("song_read")->text, " B "));
    CHECK(contains(app.ai("song_read")->text, " A "));
    CHECK(app.song().history().size() == 1);
    CHECK_FALSE(app.ai("history", {{"action", "revert"}, {"id", "h7"}}));
    REQUIRE(proposal(app, {{"action", "withdraw"}}));
    CHECK(app.ai("song_read")->warnings.empty());                       // its own decision is no news
    REQUIRE(app.ai("track_add", {{"name", "Direct"}}));
    CHECK(app.trackNames() == std::vector<std::string>{"Mine", "Direct"});
}

TEST_CASE("Proposal: whose it is", "[proposal]") {
    App app;
    CHECK_FALSE(proposal(app, {{"action", "submit"}}));
    CHECK_FALSE(proposal(app, {{"action", "begin"}}));                  // needs a title
    CHECK_FALSE(app.user("proposal", {{"action", "begin"}, {"title", "x"}}));
    const auto mine = proposal(app, {{"action", "begin"}, {"title", "Mine"}});
    REQUIRE(mine);
    const std::string id = mine->data["id"];
    CHECK_FALSE(proposal(app, {{"action", "withdraw"}, {"id", id}}, "Codex"));
    CHECK_FALSE(proposal(app, {{"action", "submit"}, {"id", "p99"}}));
    REQUIRE(proposal(app, {{"action", "begin"}, {"title", "Also"}}, "Codex"));       // both can work at the same time
    REQUIRE(app.ai("track_add", {{"name", "From Codex"}}, "Codex"));
    REQUIRE(app.ai("track_add", {{"name", "From Claude"}}));
    CHECK(app.session().proposals().find(id)->doc->project().tracks.size() == 1);
    const auto status = proposal(app, Json::object());
    CHECK(contains(status->text, "\"Also\" by Codex"));
    CHECK(status->data["open"] == id);

    // Another song ends them all
    app.session().newSong();
    CHECK(proposal(app, Json::object())->data["proposals"].empty());
    REQUIRE(app.ai("song_read"));
    REQUIRE(app.ai("track_add", {{"name", "New"}}));
    CHECK(app.trackNames() == std::vector<std::string>{"New"});
}
