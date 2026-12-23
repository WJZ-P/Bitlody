// What the panel offers to ask.
#include "Rig.h"
#include "ui/ai/Suggestions.h"

#include <algorithm>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

std::vector<std::string> labels(Rig& r, const assistant::Conversation& c = {}, std::size_t most = 4) {
    std::vector<std::string> out;
    for (const auto& s : suggestionsFor(r.song(), r.ui.editor(), c, most)) {
        CHECK_FALSE(s.label.zh.empty());
        CHECK_FALSE(s.text.en.empty());
        CHECK_FALSE(s.text.zh.empty());
        CHECK(r.ui.gfx.icons.has(s.icon));
        out.push_back(s.label.en);
    }
    return out;
}

bool has(const std::vector<std::string>& list, const std::string& text) { return std::find(list.begin(), list.end(), text) != list.end(); }

}  // namespace

TEST_CASE("suggestions fit what is there") {
    Rig r(nullptr);
    CHECK(has(labels(r), "Start with a beat"));             // nothing yet

    makeSong(r);
    r.ui.editor().clip = {};
    r.ui.editor().track = {};
    auto now = labels(r);
    CHECK(has(now, "Add drums"));                           // the track is called so, but there is no drum machine on it
    CHECK_FALSE(has(now, "Add a bass line"));

    r.ui.editor().clip = r.clip("Bass line");
    now = labels(r);
    CHECK(has(now, "Vary the second half"));
    CHECK(now.size() <= 4);
    CHECK(labels(r, {}, 1).size() == 1);

    r.ui.editor().clip = {};
    r.ui.editor().track = r.track("Keys");
    CHECK(has(labels(r), "Bring it forward"));
}

TEST_CASE("what was asked already is not suggested again") {
    Rig r(nullptr);
    const auto first = suggestionsFor(r.song(), r.ui.editor(), {}, 4);
    REQUIRE_FALSE(first.empty());
    assistant::Conversation c;
    c.entries.resize(1);
    c.entries[0].kind = assistant::Entry::Kind::user;
    c.entries[0].text = first[0].text.en;
    CHECK_FALSE(has(labels(r, c), first[0].label.en));
}

TEST_CASE("after an answer they go on from there") {
    Rig r(nullptr);
    assistant::Conversation c;
    c.entries.resize(2);
    c.entries[1].kind = assistant::Entry::Kind::reply;
    c.turns.resize(1);
    c.entries[1].text = "The bass is too loud. Shall I turn it down?";
    CHECK(has(labels(r, c), "Go ahead"));                   // it has only talked, so other things may come next as well
    CHECK(has(labels(r, c), "Start with a beat"));
    c.entries[1].text = "The bass is too loud.";
    CHECK_FALSE(has(labels(r, c), "Go ahead"));
    c.turns[0].edits = 3;
    CHECK(has(labels(r, c), "Another version"));
    CHECK_FALSE(has(labels(r, c), "Start with a beat"));
    c.turns[0].reverted = true;
    CHECK(has(labels(r, c), "Another idea"));
    c.entries[1].kind = assistant::Entry::Kind::notice;     // what helps now is on the notice
    CHECK(labels(r, c).empty());
}
