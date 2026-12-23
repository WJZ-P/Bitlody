// Answers of the AI as they are read in the panel: without marks, broken into lines, with links that can be clicked.
#include "Rig.h"
#include "ui/ai/Markdown.h"

#include <string>
#include <vector>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

using Lines = std::vector<std::string>;

MarkdownText shown(const std::string& text, float width = 400.0f) {
    MarkdownText m;
    m.layOut(resources().text, text, width);
    return m;
}
Lines linesOf(const std::string& text, float width = 400.0f) { return shown(text, width).lines(); }

}  // namespace

TEST_CASE("marks disappear, and what only looks like one stays") {
    CHECK(linesOf("The bass is **too loud** here.") == Lines{"The bass is too loud here."});
    CHECK(linesOf("*maybe* and _maybe_") == Lines{"maybe and maybe"});
    CHECK(linesOf("Run `track_add` now") == Lines{"Run track_add now"});
    CHECK(linesOf("snake_case_name and 2 * 3 * 4") == Lines{"snake_case_name and 2 * 3 * 4"});
    CHECK(linesOf("2 ** 3 ** 4") == Lines{"2 ** 3 ** 4"});
    CHECK(linesOf("\\*not a mark\\*") == Lines{"*not a mark*"});
    CHECK(linesOf("**低音**太响了") == Lines{"低音太响了"});
}

TEST_CASE("an answer that is still coming in already looks right") {
    CHECK(linesOf("I made it **much lou") == Lines{"I made it much lou"});
    CHECK(linesOf("Call `notes_wr") == Lines{"Call notes_wr"});
    CHECK(linesOf("See [the guide](https://exam") == Lines{"See [the guide](https://exam"});
    CHECK(linesOf("```\nkick x...") == Lines{"kick x..."});
    CHECK(linesOf("").empty());
    // The same text again costs nothing and changes nothing.
    MarkdownText m;
    m.layOut(resources().text, "one", 100.0f);
    const float height = m.height();
    m.layOut(resources().text, "one", 100.0f);
    CHECK(m.height() == height);
    CHECK(m.lines() == Lines{"one"});
}

TEST_CASE("paragraphs, lists, headings, quotes, tables and code") {
    CHECK(linesOf("## Mix\nFine.") == Lines{"Mix", "Fine."});
    CHECK(linesOf("- one\n- two\n  - deeper") == Lines{"one", "two", "deeper"});
    CHECK(linesOf("1. one\n2. two") == Lines{"1.one", "2.two"});
    CHECK(linesOf("> said") == Lines{"said"});
    CHECK(linesOf("a\n\n---\n\nb") == Lines{"a", "b"});
    CHECK(linesOf("| Track | Level |\n|---|---:|\n| Bass | -3 dB |") == Lines{"Track  ·  Level", "Bass  ·  -3 dB"});
    CHECK(linesOf("```text\n**kick** x...\n\tsnare\n```\ndone") == Lines{"**kick** x...", " snare", "done"});
    CHECK(linesOf("```\nKick   x...x...\nSn 鼓  ....x...\n```") == Lines{"Kick   x...x...", "Sn 鼓  ....x..."});
    CHECK(linesOf("```\n" + std::string(90, '.') + "\n```", 120.0f).size() > 1);           // no room for columns: wrapped like other code
    CHECK(shown("a\n\nb").height() > shown("a\nb").height());
    CHECK(shown("a\r\nb").lines() == Lines{"a", "b"});
}

TEST_CASE("lines end where the language allows it") {
    const std::string english = "This sentence is quite a bit longer than the narrow column it has to fit into.";
    const auto m = shown(english, 120.0f);
    CHECK(m.width() <= 120.0f);
    REQUIRE(m.lines().size() > 3);
    std::string joined;
    for (const auto& l : m.lines()) {
        CHECK(l.front() != ' ');
        CHECK(l.back() != ' ');
        joined += (joined.empty() ? "" : " ") + l;
    }
    CHECK(joined == english);

    // A comma or a full stop never begins a line, an opening quote never ends one.
    const auto zh = shown("低音线太满了，留一点空间，让底鼓更清楚。副歌里可以再加一层“和声”，这样会更有力量。", 118.0f);
    CHECK(zh.width() <= 118.0f + 13.0f);
    for (const auto& l : zh.lines()) {
        CHECK(l.rfind("，", 0) != 0);
        CHECK(l.rfind("。", 0) != 0);
        CHECK_FALSE((l.size() > 3 && l.substr(l.size() - 3) == "“"));
    }
    // A word that is wider than the column is cut.
    CHECK(shown(std::string(200, 'x'), 100.0f).width() <= 100.0f);
}

TEST_CASE("links lead to the web and nowhere else") {
    const auto m = shown("See [the guide](https://example.com/a) or https://example.org/b.");
    CHECK(m.lines() == Lines{"See the guide or https://example.org/b."});
    const float y = m.height() / 2.0f;
    CHECK(m.linkAt(2.0f, y) == -1);
    const float see = resources().text.measure(gfx::fonts::body, "See ");
    REQUIRE(m.linkAt(see + 5.0f, y) == 0);
    CHECK(m.address(0) == "https://example.com/a");
    CHECK(m.address(1) == "https://example.org/b");
    CHECK(m.linkAt(m.width() - 1.0f, y) == -1);         // the full stop
    CHECK(m.linkAt(see + 5.0f, y + 100.0f) == -1);

    const auto bad = shown("[click](file:///etc/passwd) [me](javascript:alert)");
    CHECK(bad.lines() == Lines{"click me"});
    for (float x = 0.0f; x < bad.width(); x += 2.0f) CHECK(bad.linkAt(x, 5.0f) == -1);
}

TEST_CASE("nothing an AI may write breaks the layout") {
    for (const char* text : {"*", "**", "***", "****", "_", "`", "``", "```", "[", "[]", "[](", "[]()", "#", "# ", "|", "||", "|||", ">", "-", "- ", "1.", "1. ", "\\", "http://", "https://", "\xC3", "\xE4\xBD", "\t\t", "\n\n\n", "a\n```", "```\n```", "~~~", "* * *"}) {
        INFO(text);
        for (const float width : {0.0f, 1.0f, 30.0f, 300.0f}) {
            const auto m = shown(text, width);
            CHECK(m.height() >= 0.0f);
            CHECK(m.linkAt(1.0f, 1.0f) == -1);
        }
    }
}
