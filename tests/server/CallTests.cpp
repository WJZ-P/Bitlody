// Calls that take long, come in crowds, are cancelled, or run while the app closes.
#include "Support.h"
#include "support/Patience.h"

#include <algorithm>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

using namespace bitlody;
using namespace bitlody::test;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

namespace {

int millisecondsSince(Clock::time_point start) { return static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count()); }

HttpCall slowCall(int ms, Json meta = Json::object(), bool modern = true) {
    HttpCall call;
    Json params = {{"name", "slow"}, {"arguments", {{"ms", ms}}}};
    if (modern) {
        Json full = modernMeta();
        if (meta.is_object()) full.update(meta);
        params["_meta"] = full;
        call.headers = {{"MCP-Protocol-Version", kVersion}, {"Mcp-Method", "tools/call"}, {"Mcp-Name", "slow"}};
    } else if (!meta.empty()) {
        params["_meta"] = meta;
    }
    call.body = Json{{"jsonrpc", "2.0"}, {"id", 4}, {"method", "tools/call"}, {"params", params}}.dump();
    return call;
}

bool allReady(const std::vector<Pending>& replies) {
    return std::all_of(replies.begin(), replies.end(), [](const Pending& p) { return p.ready(); });
}

}  // namespace

TEST_CASE("Calls: progress arrives while the command runs", "[calls]") {
    App app;
    const auto reply = app.send(slowCall(1000, {{"progressToken", "p1"}}));
    CHECK(reply.status == 200);
    CHECK(reply.type == "text/event-stream");
    CHECK(reply.headers.at("x-accel-buffering") == "no");
    const auto events = reply.events();
    REQUIRE(events.size() >= 3);
    CHECK(static_cast<double>(events.size()) <= 8.0 * bitlody::testing::slowness());     // at most five a second
    double last = 0.0;
    for (std::size_t i = 0; i + 1 < events.size(); ++i) {
        CHECK(events[i]["method"] == "notifications/progress");
        CHECK(events[i]["params"]["progressToken"] == "p1");
        CHECK(events[i]["params"]["total"] == 100);
        CHECK(events[i]["params"]["message"].get<std::string>().rfind("step ", 0) == 0);
        CHECK(events[i]["params"]["progress"].get<double>() > last);
        last = events[i]["params"]["progress"].get<double>();
    }
    CHECK(events.back()["id"] == 4);
    CHECK(events.back()["result"]["content"][0]["text"] == R"({"steps":50})");
}

TEST_CASE("Calls: a stream only when it is needed and understood", "[calls]") {
    App app;
    CHECK(app.send(slowCall(20)).type == "application/json");                       // fast enough
    CHECK(app.send(slowCall(600)).type == "text/event-stream");                     // slow, without a progress token
    CHECK(app.send(slowCall(600)).events().size() == 1);
    auto plain = slowCall(600, {{"progressToken", 7}});
    plain.headers.emplace_back("Accept", "application/json");
    const auto reply = app.send(plain);
    CHECK(reply.type == "application/json");
    CHECK(reply.json()["result"]["content"][0]["text"] == R"({"steps":30})");
    const auto failed = app.tool("slow", {{"ms", 400}, {"fail", true}});
    CHECK(failed["isError"] == true);
    CHECK(textOf(failed) == "It did not work out.");
}

TEST_CASE("Calls: hanging up cancels a modern call", "[calls]") {
    App app;
    auto call = slowCall(20000, {{"progressToken", 1}});
    call.receive = [](const std::string&) { return false; };        // leaves at the first sign of life
    const auto start = Clock::now();
    auto reply = app.start(call);
    REQUIRE(pumpUntil([&] { return app.cancelled == 1; }));
    CHECK(static_cast<double>(millisecondsSince(start)) < 3000.0 * bitlody::testing::slowness());
    CHECK(app.session().activity().latest()->ok == false);
    pumpUntil([&] { return reply.ready(); });
}

TEST_CASE("Calls: a legacy call is cancelled by a notification", "[calls]") {
    App app;
    const std::string session = app.post("/mcp", R"({"jsonrpc":"2.0","id":0,"method":"initialize","params":{"protocolVersion":"2025-11-25","capabilities":{},"clientInfo":{"name":"a","version":"1"}}})").headers.at("mcp-session-id");
    const std::string other = app.post("/mcp", R"({"jsonrpc":"2.0","id":0,"method":"initialize","params":{"protocolVersion":"2025-11-25","capabilities":{},"clientInfo":{"name":"b","version":"1"}}})").headers.at("mcp-session-id");
    auto call = slowCall(20000, {}, false), second = call;
    call.headers = {{"Mcp-Session-Id", session}};
    second.headers = {{"Mcp-Session-Id", other}};
    auto reply = app.start(call), kept = app.start(second);
    REQUIRE(pumpUntil([&] { return app.running == 2; }));
    pump(300);
    // The same request id in another session, and an unknown one, change nothing
    CHECK(app.post("/mcp", R"({"jsonrpc":"2.0","method":"notifications/cancelled","params":{"requestId":5}})", {{"Mcp-Session-Id", session}}).status == 202);
    CHECK(app.running == 2);
    CHECK(app.post("/mcp", R"({"jsonrpc":"2.0","method":"notifications/cancelled","params":{"requestId":4,"reason":"user"}})", {{"Mcp-Session-Id", session}}).status == 202);
    REQUIRE(pumpUntil([&] { return app.cancelled == 1 && reply.ready(); }));
    CHECK(reply.get().events().empty());        // no answer after a cancel
    CHECK(app.running == 1);
    CHECK_FALSE(kept.ready());
    app.session().setServer(nullptr);
    REQUIRE(pumpUntil([&] { return kept.ready(); }));
}

TEST_CASE("Calls: what takes too long is fetched later", "[calls]") {
    AppOptions options;
    options.patience = 0.5;
    App app(options);
    const std::string told = app.text("slow", {{"ms", 1500}});
    INFO(told);
    CHECK(told.find("goes on (") != std::string::npos);
    CHECK(told.find("% done)") != std::string::npos);
    const auto at = told.find("\"id\": ");
    REQUIRE(at != std::string::npos);
    const int id = std::stoi(told.substr(at + 6));
    CHECK(app.running == 1);                    // it was not stopped
    CHECK(activityProgress(app.session(), static_cast<std::uint64_t>(id)) > 0.1 / bitlody::testing::slowness());

    SECTION("asked before it is done") {
        const auto early = app.ai("activity_result", {{"id", id}, {"wait", 0}});
        REQUIRE(early);
        CHECK(early->data["running"] == true);
        CHECK(early->text.find("Still running") == 0);
        const auto result = app.ai("activity_result", {{"id", id}, {"wait", 10}});
        REQUIRE(result);
        CHECK(result->data["steps"] == 75);
        const auto again = app.ai("activity_result", {{"id", id}});
        REQUIRE(again);
        CHECK(again->text.find("no longer kept") != std::string::npos);
    }
    SECTION("asked long after") {
        REQUIRE(pumpUntil([&] { return app.running == 0; }));
        pump(50);
        CHECK(activityProgress(app.session(), static_cast<std::uint64_t>(id)) < 0.0);
        const std::string result = app.text("command_run", {{"command", "activity_result"}, {"params", {{"id", id}}}});
        CHECK(result == R"({"steps":75})");
    }
    SECTION("stopped") {
        REQUIRE(app.ai("activity_cancel", {{"id", id}}));
        REQUIRE(pumpUntil([&] { return app.cancelled == 1; }));
        const auto result = app.ai("activity_result", {{"id", id}});
        REQUIRE_FALSE(result);
        CHECK(result.error().message.find("Stopped after") != std::string::npos);
        CHECK_FALSE(app.ai("activity_cancel", {{"id", id}}));
    }
    CHECK_FALSE(app.ai("activity_result", {{"id", 999999}}));
}

TEST_CASE("Calls: the user stops an AI, and the AI is told", "[calls]") {
    App app;
    auto reply = app.start(slowCall(20000));
    REQUIRE(pumpUntil([&] { return app.running == 1; }));
    pump(400);
    const auto id = app.session().activity().latest()->id;
    REQUIRE(app.user("activity_cancel", {{"id", id}}));
    REQUIRE(pumpUntil([&] { return reply.ready(); }));
    const Json result = reply.get().answer()["result"];
    CHECK(result["isError"] == true);
    CHECK(textOf(result).find("Stopped after") != std::string::npos);
}

TEST_CASE("Calls: a busy app says so instead of doing it later", "[calls]") {
    AppOptions options;
    options.patience = 0.3;
    App app(options);
    auto reply = app.start({"POST", "/rpc", R"({"jsonrpc":"2.0","id":1,"method":"track_add","params":{"name":"rpc waits"}})", {}, {}});
    HttpCall call = slowCall(0, {}, false);
    call.body = R"({"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"track_add","arguments":{"name":"late"}}})";
    auto late = app.start(call);
    std::this_thread::sleep_for(1s);            // the message thread is stuck
    REQUIRE(late.ready());
    const Json result = late.get().answer()["result"];
    CHECK(result["isError"] == true);
    CHECK(textOf(result).find("has not started this. Nothing was changed.") != std::string::npos);
    REQUIRE(pumpUntil([&] { return reply.ready(); }));
    CHECK(app.trackNames() == std::vector<std::string>{"rpc waits"});       // scripts wait as long as it takes; the AI's call was dropped
}

TEST_CASE("Calls: fifty at the same time", "[calls]") {
    App app;
    std::vector<Pending> replies;
    for (int i = 0; i < 50; ++i) {
        if (i % 5 == 0) {
            replies.push_back(app.start(slowCall(300 + i * 4)));
            continue;
        }
        HttpCall call;
        call.body = Json{{"jsonrpc", "2.0"}, {"id", i}, {"method", "tools/call"}, {"params", {{"name", "track_add"}, {"arguments", {{"name", "T" + std::to_string(i)}}}}}}.dump();
        replies.push_back(app.start(call));
    }
    REQUIRE(pumpUntil([&] { return allReady(replies); }, 20000));
    for (int i = 0; i < 50; ++i) {
        const auto reply = replies[static_cast<std::size_t>(i)].get();
        INFO(i << ": " << reply.status << " " << reply.body);
        CHECK(reply.status == 200);
        const Json answer = reply.answer();
        CHECK(answer["id"] == (i % 5 == 0 ? 4 : i));        // everybody gets his own answer
        if (i % 5 != 0) CHECK(textOf(answer["result"]).find("\"T" + std::to_string(i) + "\"") != std::string::npos);
        CHECK_FALSE(answer["result"].contains("isError"));
    }
    CHECK(app.trackNames().size() == 40);
}

TEST_CASE("Closing while calls are running", "[calls][shutdown]") {
    App app;
    std::vector<Pending> replies;
    for (int i = 0; i < 6; ++i) replies.push_back(app.start(slowCall(30000, {}, i % 2 == 0)));
    replies.push_back(app.start({"GET", "/events", {}, {{"Accept", "text/event-stream"}}, {}}));
    replies.push_back(app.start({"POST", "/rpc", R"({"jsonrpc":"2.0","id":1,"method":"slow","params":{"ms":30000}})", {}, {}}));
    REQUIRE(pumpUntil([&] { return app.running == 7; }));
    pump(400);
    const auto start = Clock::now();
    app.session().setServer(nullptr);           // on the message thread, as at the end of the program
    CHECK(static_cast<double>(millisecondsSince(start)) < 1500.0 * bitlody::testing::slowness());
    REQUIRE(pumpUntil([&] { return allReady(replies); }, 3000));
    for (std::size_t i = 0; i < 6; ++i) {
        const auto events = replies[i].get().events();
        if (events.empty()) continue;           // cut off before the last word, which clients take as a lost connection
        CHECK(events.back()["result"]["isError"] == true);
        CHECK(textOf(events.back()["result"]).find("closing") != std::string::npos);
    }
    CHECK(app.running <= 7);
    REQUIRE(pumpUntil([&] { return app.running == 0; }));
}

TEST_CASE("Closing with calls that have not begun", "[calls][shutdown]") {
    App app;
    std::vector<Pending> replies;
    for (int i = 0; i < 20; ++i) replies.push_back(app.start({"POST", "/rpc", R"({"jsonrpc":"2.0","id":1,"method":"track_add","params":{"name":"x"}})", {}, {}}));
    std::this_thread::sleep_for(200ms);         // they wait for the message thread, which now closes the server
    app.session().setServer(nullptr);
    REQUIRE(pumpUntil([&] { return allReady(replies); }, 3000));
    for (auto& r : replies) {
        const auto reply = r.get();
        if (reply.body.empty()) continue;       // it came while the doors were closing: a bare error, or no answer at all
        CAPTURE(reply.status, reply.body);
        // Under load a queued RPC can already have switched to server-sent events.
        const auto answer = reply.answer();
        REQUIRE(answer.is_object());
        CHECK(answer.at("error").at("message").get<std::string>().find("closing") != std::string::npos);
    }
    CHECK(app.trackNames().empty());
}

TEST_CASE("Closing while somebody dawdles", "[calls][shutdown]") {
    App app;
    const std::string head = "POST /rpc HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Type: application/json\r\nAuthorization: Bearer " + app.server().token() + "\r\n";
    juce::StreamingSocket silent, inTheHead, inTheBody;
    for (auto* s : {&silent, &inTheHead, &inTheBody}) REQUIRE(s->connect("127.0.0.1", app.port(), 2000));
    inTheHead.write(head.data(), static_cast<int>(head.size()));
    const std::string more = head + "Content-Length: 1000\r\n\r\n{\"jsonrpc\"";
    inTheBody.write(more.data(), static_cast<int>(more.size()));
    pump(300);
    const auto start = Clock::now();
    app.session().setServer(nullptr);
    CHECK(static_cast<double>(millisecondsSince(start)) < 1500.0 * bitlody::testing::slowness());
}

TEST_CASE("Starting and stopping again and again", "[calls][shutdown]") {
    App app;
    for (int i = 0; i < 60; ++i) {
        app.session().setServer(nullptr);
        app.session().setServer(std::make_shared<ApiServer>(app.session(), 0));
        if (i % 10 == 0) CHECK(app.get("/status").status == 200);
    }
    CHECK(app.server().isRunning());
}
