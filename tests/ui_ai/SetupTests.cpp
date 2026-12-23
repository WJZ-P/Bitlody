// Choosing who answers, on a computer that is made up.
#include "Rig.h"

#include <algorithm>

using namespace bitlody;
using namespace bitlody::testing;
using assistant::Service;

namespace {

assistant::AssistantOptions withProgram(bool installed) {
    assistant::AssistantOptions o;
    o.findProgram = [installed](const std::function<bool()>&) {
        assistant::ClaudeProgram p;
        if (!installed) return p;
        p.path = "/opt/tools/claude";
        p.version = "2.1.308";
        return p;
    };
    return o;
}

// A click on the title of a service, unless it is open already.
void open(Rig& r, const std::string& service) {
    r.run(0.4);
    const std::string id = "ai.setup.service." + service;
    if (r.where(id).h > 60.0f) return;
    const RectF card = r.where(id);
    r.input->click(card.cx(), card.y + 24.0f);
    r.run(0.5);
    REQUIRE(r.where(id).h > 60.0f);
}

}  // namespace

TEST_CASE("a Claude Code that is installed is used with one click") {
    Rig r(nullptr, 316, 900, withProgram(true));
    REQUIRE(r.sees("ai.setup"));
    r.assistant().lookForClaude();
    REQUIRE(r.until([&] { return r.assistant().claude().found(); }));
    open(r, "code");
    REQUIRE(r.sees("ai.setup.code.use"));
    r.click("ai.setup.code.use");
    r.run(0.3);
    CHECK(r.assistant().setup().service == Service::claudeCode);
    CHECK(r.sees("ai.composer"));
    CHECK_FALSE(r.sees("ai.setup"));
    CHECK(r.get<TextArea>("ai.input").hasFocus());

    // And back, to choose somebody else.
    r.click("ai.setup.open");
    r.run(0.3);
    REQUIRE(r.sees("ai.setup.back"));
    r.click("ai.setup.back");
    r.run(0.3);
    CHECK(r.sees("ai.composer"));
}

TEST_CASE("without the program the page says so and can look again") {
    Rig r(nullptr, 316, 900, withProgram(false));
    r.assistant().lookForClaude();
    REQUIRE(r.until([&] { return !r.assistant().isLooking(); }));
    open(r, "code");
    CHECK_FALSE(r.sees("ai.setup.code.use"));
    r.click("ai.setup.code.install");
    CHECK(r.pages.back().rfind("https://", 0) == 0);
    r.click("ai.setup.code.again");
    CHECK(r.until([&] { return !r.assistant().isLooking(); }));
    CHECK_FALSE(r.assistant().claude().found());
}

TEST_CASE("a key that cannot be checked is not taken") {
    Rig r(nullptr);
    open(r, "key");
    CHECK_FALSE(r.get<Button>("ai.setup.key.use").isEnabled());
    r.click("ai.setup.key.other");
    r.run(0.4);
    REQUIRE(r.sees("ai.setup.key.address"));
    r.click("ai.setup.key.address");
    r.type("http://127.0.0.1:1");                           // nobody listens there
    r.click("ai.setup.key");
    r.type("not-a-real-key");
    REQUIRE(r.get<Button>("ai.setup.key.use").isEnabled());
    r.click("ai.setup.key.use");
    REQUIRE(r.until([&] { return r.get<Button>("ai.setup.key.use").isEnabled(); }, 20000));
    CHECK(r.sees("ai.setup"));
    CHECK_FALSE(r.assistant().hasKey(Service::claudeKey));
    CHECK_FALSE(r.assistant().isReady());
    CHECK(r.get<TextField>("ai.setup.key").text() == "not-a-real-key");     // to correct it
}

TEST_CASE("another server needs an address and a model") {
    Rig r(nullptr);
    open(r, "other");
    CHECK_FALSE(r.get<Button>("ai.setup.other.use").isEnabled());
    r.click("ai.setup.other.known");
    CHECK(r.menu().size() == 5);
    r.choose("LM Studio");
    CHECK(r.get<TextField>("ai.setup.other.address").text() == "http://localhost:1234/v1");
    CHECK_FALSE(r.get<Button>("ai.setup.other.use").isEnabled());
    auto& address = r.get<TextField>("ai.setup.other.address");
    address.replaceAll("http://127.0.0.1:1/v1");
    r.click("ai.setup.other.model");
    r.type("small-model");
    REQUIRE(r.get<Button>("ai.setup.other.use").isEnabled());
    r.click("ai.setup.other.use");
    REQUIRE(r.until([&] { return r.get<Button>("ai.setup.other.use").isEnabled(); }, 20000));
    CHECK(r.sees("ai.setup"));                              // the server is not there
    CHECK(r.assistant().setup().service == Service::none);
}

TEST_CASE("the setup of every other AI program can be copied") {
    Rig r(nullptr, 316, 1400);
    r.run(0.3);
    for (const char* client : {"claude", "claude-desktop", "codex", "gemini", "cursor", "vscode"}) {
        INFO(client);
        const std::string id = std::string("ai.setup.copy.") + client;
        REQUIRE(r.sees(id));
        r.copied.clear();
        r.click(id);
        CHECK(r.copied.size() > 10);
    }
}
