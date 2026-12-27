// POST /rpc for scripts, GET /events, and the page for people.
#include "Support.h"

#include "engine/Engine.h"

#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

using namespace bitlody;
using namespace bitlody::test;

namespace {

bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

// What arrives on GET /events, readable while it is still open.
struct Listener {
    std::mutex mutex;
    std::string text;
    std::atomic<bool> stop{false};

    std::vector<std::pair<std::string, Json>> all() {
        const std::lock_guard<std::mutex> lock(mutex);
        std::vector<std::pair<std::string, Json>> out;
        std::size_t at = 0, end;
        while ((end = text.find("\n\n", at)) != std::string::npos) {
            const std::string event = text.substr(at, end - at);
            at = end + 2;
            const auto line = event.find("\ndata: ");
            if (event.rfind("event: ", 0) == 0 && line != std::string::npos) out.emplace_back(event.substr(7, line - 7), Json::parse(event.substr(line + 7), nullptr, false));
        }
        return out;
    }
    std::vector<Json> of(const std::string& type) {
        std::vector<Json> out;
        for (auto& [t, data] : all())
            if (t == type) out.push_back(std::move(data));
        return out;
    }
};

std::pair<std::shared_ptr<Listener>, Pending> listen(App& app, const std::string& types = {}) {
    auto listener = std::make_shared<Listener>();
    HttpCall call;
    call.method = "GET";
    call.path = "/events" + (types.empty() ? "" : "?types=" + types);
    call.receive = [listener](const std::string& chunk) {
        const std::lock_guard<std::mutex> lock(listener->mutex);
        listener->text += chunk;
        return !listener->stop.load();
    };
    return {listener, app.start(std::move(call))};
}

}  // namespace

TEST_CASE("Rpc: a command as a method", "[rpc]") {
    App app;
    const auto r = app.post("/rpc", R"({"jsonrpc":"2.0","id":1,"method":"track_add","params":{"name":"Bass","volume":7}})", {{"User-Agent", "my-script/1.0"}, {"Accept", "*/*"}});
    CHECK(r.status == 200);
    CHECK(r.type == "application/json");
    const std::string id = app.song().project().tracks[0]->id.str();
    CHECK(r.body == R"({"jsonrpc":"2.0","id":1,"result":{"data":{"track":")" + id + R"("},"text":"Added track )" + id + R"( \"Bass\"","warnings":["this is loud"]}})");
    CHECK(app.song().history().back().actor == Actor::ai("my-script"));
    const Json image = app.post("/rpc", R"({"jsonrpc":"2.0","id":"x","method":"picture"})").json();
    CHECK(image["id"] == "x");
    CHECK(image["result"]["images"][0]["mimeType"] == "image/png");
    CHECK(image["result"]["images"][0]["data"].get<std::string>().rfind("iVBORw0KGgo", 0) == 0);
}

TEST_CASE("Rpc: errors", "[rpc]") {
    App app;
    const auto code = [&](const std::string& body) {
        const auto r = app.post("/rpc", body);
        INFO(body << " -> " << r.status << " " << r.body);
        const Json answer = r.json();
        REQUIRE(answer.is_object());
        REQUIRE(answer.contains("error"));
        CHECK(answer.contains("id"));
        return answer["error"]["code"].get<int>();
    };
    CHECK(code(R"({"jsonrpc":"2.0","id":1,"method":"nope"})") == -32601);
    CHECK(code(R"({"jsonrpc":"2.0","id":1,"method":"track_add"})") == -32602);
    CHECK(code(R"({"jsonrpc":"2.0","id":1,"method":"track_add","params":["Bass"]})") == -32602);
    CHECK(code(R"({"jsonrpc":"2.0","id":1,"method":"half_done"})") == -32000);
    CHECK(code(R"({"jsonrpc":"2.0","id":1})") == -32600);
    CHECK(code(R"({"id":1,"method":"song_read"})") == -32600);
    CHECK(code(R"({"jsonrpc":"2.0","id":{},"method":"song_read"})") == -32600);
    CHECK(code("[]") == -32600);
    CHECK(code("7") == -32600);
    CHECK(code("{") == -32700);
    const Json hint = app.post("/rpc", R"({"jsonrpc":"2.0","id":1,"method":"track_rename","params":{"track":"t9","name":"x"}})").json()["error"]["data"];
    CHECK(hint["code"] == "not_found");
    CHECK(hint["hint"] == "song_read lists the tracks.");
    CHECK(app.get("/rpc").status == 405);
    CHECK(app.post("/rpc", "{}", {{"Content-Type", "text/plain"}}).status == 415);
    CHECK(app.song().history().empty());
}

TEST_CASE("Rpc: lists and notifications", "[rpc]") {
    App app;
    const auto batch = app.post("/rpc", R"([{"jsonrpc":"2.0","id":1,"method":"track_add","params":{"name":"A"}},{"jsonrpc":"2.0","method":"track_add","params":{"name":"B"}},5,{"jsonrpc":"2.0","id":2,"method":"nope"}])");
    CHECK(batch.status == 200);
    const Json answers = batch.json();
    REQUIRE(answers.size() == 3);               // the second one wants no answer
    CHECK(answers[0]["result"]["data"].contains("track"));
    CHECK(answers[1]["id"].is_null());
    CHECK(answers[2]["error"]["code"] == -32601);
    CHECK(app.trackNames() == std::vector<std::string>{"A", "B"});

    const auto silent = app.post("/rpc", R"({"jsonrpc":"2.0","method":"track_add","params":{"name":"C"}})");
    CHECK(silent.status == 202);
    CHECK(silent.body.empty());
    REQUIRE(pumpUntil([&] { return app.trackNames().size() == 3; }));
    CHECK(app.post("/rpc", R"([{"jsonrpc":"2.0","method":"track_add","params":{"name":"D"}}])").status == 202);
    CHECK(app.trackNames().size() == 4);
}

TEST_CASE("Rpc: progress for those who can read it", "[rpc]") {
    App app;
    const std::string body = R"({"jsonrpc":"2.0","id":9,"method":"slow","params":{"ms":900}})";
    const auto stream = app.post("/rpc", body);
    CHECK(stream.type == "text/event-stream");
    const auto events = stream.events();
    REQUIRE(events.size() >= 3);
    CHECK(events[0]["method"] == "progress");
    CHECK(events[0]["params"]["percent"].get<double>() > 0.0);
    CHECK(events.back()["result"]["data"]["steps"] == 45);
    CHECK(app.post("/rpc", body, {{"Accept", "application/json"}}).json()["result"]["data"]["steps"] == 45);
}

TEST_CASE("Events: what happens, as it happens", "[events]") {
    App app;
    auto [listener, reply] = listen(app);
    REQUIRE(pumpUntil([&, l = listener] { return !l->of("hello").empty(); }));
    const Json hello = listener->all().front().second;
    CHECK(hello["app"] == "Bitlody");
    CHECK(hello["song"]["modified"] == false);
    CHECK(hello["transport"]["playing"] == false);

    // Several edits in a row become one event
    REQUIRE(app.user("track_add", {{"name", "Bass"}}));
    REQUIRE(app.user("track_add", {{"name", "Lead"}}));
    REQUIRE(pumpUntil([&, l = listener] { return !l->of("song").empty(); }));
    const Json song = listener->of("song").back();
    INFO(song.dump());
    CHECK(song["kind"] == "edit");
    CHECK(song["by"] == "user");
    CHECK(song["label"] == "Add track");
    CHECK(song["changes"]["tracksAdded"].size() == 2);
    CHECK(contains(song["summary"], "track"));
    CHECK(song["revision"] == app.song().revision());

    REQUIRE(app.ai("track_volume", {{"track", app.song().project().tracks[0]->id.str()}, {"db", -3}}));
    REQUIRE(pumpUntil([&, l = listener] { return l->of("song").size() == 2 && l->of("activity").size() >= 2; }));
    CHECK(listener->of("song").back()["by"] == "Claude");
    CHECK(listener->of("activity").front()["running"] == true);
    CHECK(listener->of("activity").back()["running"] == false);
    CHECK(listener->of("activity").back()["ok"] == true);
    REQUIRE(app.user("edit_undo"));
    REQUIRE(pumpUntil([&, l = listener] { return l->of("song").size() == 3; }));
    CHECK(listener->of("song").back()["kind"] == "undo");

    REQUIRE(app.ai("proposal", {{"action", "begin"}, {"title", "Idea"}}));
    REQUIRE(pumpUntil([&, l = listener] { return !l->of("proposal").empty(); }));
    CHECK(listener->of("proposal").back()["state"] == "drafting");
    app.session().engine().play();
    REQUIRE(pumpUntil([&, l = listener] { return !l->of("transport").empty(); }));
    app.session().newSong();
    REQUIRE(pumpUntil([&, l = listener] { return !l->of("song").empty() && l->of("song").back()["kind"] == "load"; }));

    app.session().setServer(nullptr);           // the stream ends properly
    REQUIRE(pumpUntil([&, r = &reply] { return r->ready(); }));
    CHECK(reply.get().status == 200);
}

TEST_CASE("Events: only what was asked for", "[events]") {
    App app;
    auto [listener, reply] = listen(app, "hello,activity");
    REQUIRE(pumpUntil([&, l = listener] { return !l->of("hello").empty(); }));
    REQUIRE(app.ai("track_add", {{"name", "Bass"}}));
    REQUIRE(pumpUntil([&, l = listener] { return l->of("activity").size() >= 2; }));
    pump(250);
    CHECK(listener->of("song").empty());
    CHECK(listener->of("transport").empty());
    listener->stop = true;
    REQUIRE(app.ai("song_read"));               // the next event tells the server that nobody listens
    REQUIRE(pumpUntil([&, r = &reply] { return r->ready(); }));
}

TEST_CASE("Events: not too many listeners", "[events]") {
    App app;
    std::vector<std::shared_ptr<Listener>> listeners;
    std::vector<Pending> replies;
    for (int i = 0; i < 16; ++i) {
        auto [listener, reply] = listen(app);
        listeners.push_back(listener);
        replies.push_back(std::move(reply));
    }
    REQUIRE(pumpUntil([&] { return std::all_of(listeners.begin(), listeners.end(), [](const auto& l) { return !l->of("hello").empty(); }); }));
    CHECK(app.get("/events").status == 503);
    CHECK(app.text("song_read").find('"') != std::string::npos);        // calls still get through
    app.session().setServer(nullptr);
    REQUIRE(pumpUntil([&] { return std::all_of(replies.begin(), replies.end(), [](const Pending& p) { return p.ready(); }); }));
}

TEST_CASE("Page: in the language of the browser, without secrets", "[page]") {
    AppOptions options;
    options.prepare = [](Session& s) {
        Command c;
        c.name = "nasty";
        c.title = "<script>alert(1)</script>";
        c.titleZh = "\"><img src=x>";
        c.description = "Has \"quotes\" & <tags>.";
        c.run = [](CommandContext&, const Args&) { return success(); };
        s.commands().add(std::move(c));
    };
    App app(options);
    const auto english = app.get("/", {{"Accept-Language", "en-US,en;q=0.9"}}), chinese = app.get("/", {{"Accept-Language", "zh-TW,zh;q=0.9,en;q=0.8"}});
    CHECK(english.status == 200);
    CHECK(english.type == "text/html; charset=utf-8");
    CHECK(contains(english.body, "Connect an AI"));
    CHECK(contains(english.body, "<html lang=\"en\">"));
    CHECK(contains(chinese.body, "连接 AI"));
    CHECK(contains(chinese.body, "<html lang=\"zh-CN\">"));
    CHECK(contains(app.get("/?lang=zh", {{"Accept-Language", "en"}}).body, "连接 AI"));
    CHECK(contains(app.get("/?lang=<script>").body, "Connect an AI"));
    for (const auto* page : {&english.body, &chinese.body}) {
        CHECK(contains(*page, "<code>track_add</code>"));
        CHECK(contains(*page, "<code>history</code>"));
        CHECK(contains(*page, "<link rel=\"icon\" href=\"data:image/png;base64,iVBORw0KGgo"));
        CHECK(contains(*page, "background-image:url(data:image/png;base64,iVBORw0KGgo"));
        CHECK(contains(*page, "127.0.0.1:" + std::to_string(app.port())));
        CHECK_FALSE(contains(*page, app.server().token()));
        CHECK_FALSE(contains(*page, "alert(1)</script>"));
        CHECK_FALSE(contains(*page, "<img"));
    }
    // Only the page's own script and style may run, and other pages cannot frame it
    const std::string policy = english.headers.at("content-security-policy");
    const auto at = policy.find("nonce-") + 6;
    const std::string nonce = policy.substr(at, policy.find('\'', at) - at);
    CHECK(nonce.size() == 24);
    CHECK(contains(english.body, "<script nonce=\"" + nonce + "\">"));
    CHECK(contains(policy, "default-src 'none'"));
    CHECK(contains(policy, "img-src data:;"));
    CHECK(contains(policy, "frame-ancestors 'none'"));
    CHECK(chinese.headers.at("content-security-policy") != policy);
    CHECK(english.body.size() < 200000);
    // It opens without a token, everything else does not
    CHECK(app.get("/", {{"Authorization", ""}}).status == 200);
    CHECK(app.get("/status", {{"Authorization", ""}}).status == 401);
    CHECK(app.get("/nope").status == 404);
}
