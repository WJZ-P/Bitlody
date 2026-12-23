// Claude and OpenAI-compatible servers, played by a server on this computer.
#include "assistant/AnthropicProvider.h"
#include "assistant/FakeServer.h"
#include "assistant/Fakes.h"
#include "assistant/OpenAiProvider.h"

#include <catch_amalgamated.hpp>

using namespace bitlody;
using namespace bitlody::assistant;

namespace {

using Events = std::vector<Json>;

Events joined(std::vector<Events> parts) {
    Events all;
    for (auto& p : parts) all.insert(all.end(), p.begin(), p.end());
    return all;
}

// What a provider has told.
struct Heard {
    std::string text, thought;
    std::vector<std::string> calls;
    std::vector<Error> retries;
    std::optional<Result<ModelReply>> result;

    ModelEvents events() {
        ModelEvents e;
        e.onText = [this](const std::string& more) { text += more; };
        e.onThought = [this](const std::string& more) { thought += more; };
        e.onCall = [this](const std::string& name) { calls.push_back(name); };
        e.onRetry = [this](double, const Error& error) {
            retries.push_back(error);
            text.clear();
        };
        e.onDone = [this](Result<ModelReply> r) { result = std::move(r); };
        return e;
    }
    bool wait() { return waitUntil([this] { return result.has_value(); }); }
};

ModelRequest question(const std::string& text, const std::string& model = "claude-opus-5-6") {
    ModelRequest r;
    r.model = model;
    r.effort = "medium";
    r.system = "You are helpful.";
    r.tools.push_back({{"name", "song_read"}, {"description", "Reads."}, {"input_schema", {{"type", "object"}, {"properties", Json::object()}}}});
    r.messages.push_back({{"role", "user"}, {"content", Json::array({Json{{"type", "text"}, {"text", text}}})}});
    return r;
}

}  // namespace

TEST_CASE("Claude: an answer with thinking, text and a call") {
    juce::ScopedJuceInitialiser_GUI init;
    FakeServer server;
    Events thinking;
    thinking.push_back({{"type", "content_block_start"}, {"index", 0}, {"content_block", {{"type", "thinking"}, {"thinking", ""}, {"signature", ""}}}});
    thinking.push_back({{"type", "content_block_delta"}, {"index", 0}, {"delta", {{"type", "thinking_delta"}, {"thinking", "先看看歌曲。"}}}});
    thinking.push_back({{"type", "content_block_delta"}, {"index", 0}, {"delta", {{"type", "signature_delta"}, {"signature", "abc"}}}});
    thinking.push_back({{"type", "content_block_stop"}, {"index", 0}});
    thinking.push_back({{"type", "ping"}});
    server.then({200, "text/event-stream", claudeEvents(joined({{claudeStart()}, thinking, claudeText(1, {"我来", "看一下。"}), claudeCall(2, "toolu_1", "song_read", {"{\"level\":", " \"short\"}"}), claudeCall(3, "toolu_2", "song_read", {}), claudeEnd("tool_use")})), {}});
    AnthropicProvider provider("sk-test", server.address());
    Heard heard;
    provider.start(question("你好"), heard.events());
    REQUIRE(heard.wait());
    REQUIRE(heard.result->ok());
    const ModelReply& reply = **heard.result;
    CHECK(heard.text == "我来看一下。");
    CHECK(heard.thought.find("先看看歌曲。") == 0);
    CHECK(heard.calls.size() == 2);
    CHECK(reply.stop == ModelReply::Stop::tools);
    REQUIRE(reply.content.size() == 4);
    CHECK(reply.content[0].at("signature") == "abc");
    CHECK(reply.content[2].at("input").at("level") == "short");
    CHECK(reply.content[3].at("input").empty());
    CHECK(reply.usage.input == 12);
    CHECK(reply.usage.cacheRead == 3000);
    CHECK(reply.usage.cacheWrite == 40);
    CHECK(reply.usage.output == 77);

    const auto asked = server.asked().front();
    CHECK(asked.path == "/v1/messages");
    CHECK(asked.header("x-api-key") == "sk-test");
    CHECK(asked.header("anthropic-version") == "2026-10-21");
    const Json body = asked.json();
    CHECK(body.at("model") == "claude-opus-5-6");
    CHECK(body.at("stream") == true);
    CHECK(body.at("thinking").at("type") == "adaptive");
    CHECK(body.at("output_config").at("effort") == "medium");
    CHECK(body.at("system")[0].at("cache_control").at("type") == "ephemeral");
    CHECK(body.at("cache_control").at("type") == "ephemeral");
    for (const char* gone : {"temperature", "top_p", "tool_choice", "fallbacks"}) CHECK_FALSE(body.contains(gone));   // the last one: not for gateways
}

TEST_CASE("Claude: what only the real server understands") {
    AnthropicProvider provider("k");
    const Json body = provider.bodyOf(question("Hi"));
    CHECK(body.at("fallbacks") == "default");
    CHECK(body.at("tools")[0].at("eager_input_streaming") == true);
    CHECK_FALSE(provider.bodyOf(question("Hi", "claude-haiku-5-5")).contains("fallbacks"));
    // The beginning of a request is the same every time, or the cache would be useless.
    const std::string a = dump(provider.bodyOf(question("One"))), b = dump(provider.bodyOf(question("Two")));
    CHECK(a.substr(0, a.find("\"messages\"")) == b.substr(0, b.find("\"messages\"")));
}

TEST_CASE("Claude: a busy server is asked again, a wrong key is not") {
    juce::ScopedJuceInitialiser_GUI init;
    FakeServer server;
    AnthropicProvider provider("sk-test", server.address() + "/v1/");      // both forms of the address work
    provider.patience = 0.01;
    Heard heard;

    SECTION("overloaded, then broken off, then fine") {
        server.then({529, "application/json", R"({"type":"error","error":{"type":"overloaded_error","message":"Overloaded"},"request_id":"req_1"})", {}});
        server.then({200, "text/event-stream", claudeEvents(joined({{claudeStart()}, claudeText(0, {"Hal"})})), {}, false, true});
        server.then({200, "text/event-stream", claudeEvents(joined({{claudeStart()}, claudeText(0, {"Hello"}), claudeEnd("end_turn")})), {}});
        provider.start(question("Hi"), heard.events());
        REQUIRE(heard.wait());
        REQUIRE(heard.result->ok());
        CHECK(heard.text == "Hello");
        REQUIRE(heard.retries.size() == 2);
        CHECK(heard.retries[0].code == "busy");
        CHECK(heard.retries[0].message == "Overloaded (req_1)");
        CHECK(heard.retries[1].code == "offline");
        CHECK(server.asked().size() == 3);
        CHECK(server.asked()[0].path == "/v1/messages");
    }
    SECTION("an error in the middle of the stream") {
        Events broken = joined({{claudeStart()}, claudeText(0, {"Hal"})});
        broken.push_back({{"type", "error"}, {"error", {{"type", "overloaded_error"}, {"message", "Overloaded"}}}});
        server.then({200, "text/event-stream", claudeEvents(broken), {}});
        provider.start(question("Hi"), heard.events());
        REQUIRE(heard.wait());
        CHECK_FALSE(heard.result->ok());
        CHECK(heard.result->error().code == "busy");
        CHECK(server.asked().size() == 4);
    }
    SECTION("a wrong key") {
        server.then({401, "application/json", R"({"type":"error","error":{"type":"authentication_error","message":"invalid x-api-key"}})", {}});
        provider.start(question("Hi"), heard.events());
        REQUIRE(heard.wait());
        CHECK(heard.result->error().code == "bad_key");
        CHECK(heard.retries.empty());
    }
    SECTION("the server says how long to wait") {
        server.then({429, "application/json", R"({"type":"error","error":{"type":"rate_limit_error","message":"Slow down"}})", {{"retry-after", "3600"}}});
        provider.start(question("Hi"), heard.events());
        REQUIRE(heard.wait());
        CHECK(heard.result->error().code == "limit");
        CHECK(server.asked().size() == 1);                      // nobody waits for an hour
    }
}

TEST_CASE("Claude: thinking that is no longer valid is left out") {
    juce::ScopedJuceInitialiser_GUI init;
    FakeServer server;
    server.then({400, "application/json", R"({"type":"error","error":{"type":"invalid_request_error","message":"whatever it says"}})", {}});
    server.then({200, "text/event-stream", claudeEvents(joined({{claudeStart()}, claudeText(0, {"Hi"}), claudeEnd("end_turn")})), {}});
    AnthropicProvider provider("k", server.address());
    ModelRequest q = question("One");
    q.messages.push_back({{"role", "assistant"}, {"content", Json::array({Json{{"type", "thinking"}, {"thinking", ""}, {"signature", "x"}}, Json{{"type", "text"}, {"text", "Two"}}})}});
    q.messages.push_back(q.messages[0]);
    Heard heard;
    provider.start(q, heard.events());
    REQUIRE(heard.wait());
    REQUIRE(heard.result->ok());
    CHECK((*heard.result)->thinkingRejected);
    REQUIRE(server.asked().size() == 2);
    CHECK(server.asked()[0].json().at("messages")[1].at("content").size() == 2);
    CHECK(server.asked()[1].json().at("messages")[1].at("content").size() == 1);
}

TEST_CASE("Claude: when another model takes over, the first one's calls are void") {
    ModelEvents none;
    ClaudeReply reply(none);
    reply.add(claudeStart("claude-opus-5-5"));
    for (const auto& e : joined({claudeText(0, {"I will"}), claudeCall(1, "a", "song_read", {"{}"}), {{{"type", "content_block_start"}, {"index", 2}, {"content_block", {{"type", "fallback"}}}}}, claudeText(3, {"go on"}), claudeCall(4, "b", "song_read", {"{}"}), claudeEnd("tool_use")})) reply.add(e);
    CHECK(reply.isComplete());
    const ModelReply r = reply.take();
    REQUIRE(r.content.size() == 4);
    CHECK(r.content[0].at("text") == "I will");
    CHECK(r.content[1].at("type") == "fallback");
    CHECK(r.content[3].at("id") == "b");
}

TEST_CASE("Claude: unreadable parameters are kept as they are") {
    ModelEvents none;
    ClaudeReply reply(none);
    reply.add(claudeStart());
    for (const auto& e : joined({claudeCall(0, "a", "notes_write", {"{\"notes\": \"C4"}), claudeEnd("tool_use")})) reply.add(e);
    CHECK(reply.take().content[0].at("input").at("INVALID_JSON") == "{\"notes\": \"C4");
}

TEST_CASE("an answer can be stopped at any time without waiting") {
    juce::ScopedJuceInitialiser_GUI init;
    FakeServer server;
    server.then({200, "text/event-stream", claudeEvents(joined({{claudeStart()}, claudeText(0, {"Hello"})})), {}, true});
    AnthropicProvider provider("k", server.address());
    Heard heard;
    provider.start(question("Hi"), heard.events());
    REQUIRE(waitUntil([&] { return heard.text == "Hello"; }));
    const auto before = juce::Time::getMillisecondCounter();
    provider.stop();
    CHECK(juce::Time::getMillisecondCounter() - before < 1000);
    juce::MessageManager::getInstance()->runDispatchLoopUntil(50);
    CHECK_FALSE(heard.result.has_value());
    // Also before the connection exists.
    for (int i = 0; i < 20; ++i) {
        provider.start(question("Hi"), heard.events());
        provider.stop();
    }
    CHECK_FALSE(heard.result.has_value());
}

TEST_CASE("the network functions of the system stream as well") {
    juce::ScopedJuceInitialiser_GUI init;
    FakeServer server;
    server.then({200, "text/event-stream", "data: one\n\ndata: två\n\n", {{"x-test", "yes"}}, true});
    HttpRequest q;
    q.url = server.address() + "/stream";
    q.headers = {{"Content-Type", "application/json"}, {"x-api-key", "k"}};
    q.body = "{\"a\":\"ü\"}";
    q.route = HttpRequest::Route::system;
    HttpHead head;
    std::string body;
    HttpCall::Listener listener;
    listener.onHead = [&](const HttpHead& h) { head = h; };
    listener.onData = [&](const std::string& piece) { body += piece; };
    {
        HttpCall call(q, std::move(listener));
        CHECK(waitUntil([&] { return body == "data: one\n\ndata: två\n\n"; }));      // although the connection stays open
        CHECK(head.status == 200);
        CHECK(head.header("X-Test") == "yes");
    }
    REQUIRE(server.asked().size() == 1);
    CHECK(server.asked()[0].method == "POST");
    CHECK(server.asked()[0].body == q.body);
    CHECK(server.asked()[0].header("x-api-key") == "k");
}

TEST_CASE("no server at all") {
    juce::ScopedJuceInitialiser_GUI init;
    std::string address;
    {
        FakeServer gone;
        address = gone.address();
    }
    AnthropicProvider provider("k", address);
    provider.patience = 0.01;
    Heard heard;
    provider.start(question("Hi"), heard.events());
    REQUIRE(heard.wait());
    CHECK(heard.result->error().code == "offline");
}

TEST_CASE("a key is tried before it is kept") {
    juce::ScopedJuceInitialiser_GUI init;
    FakeServer server;
    server.then({401, "application/json", R"({"error":{"type":"authentication_error","message":"no"}})", {}});
    server.then({200, "application/json", R"({"data":[]})", {}});
    SessionOptions o;
    o.openAudioDevice = o.startServer = false;
    auto session = createSession(o);
    AssistantOptions options;
    options.secrets = memorySecrets();
    Assistant ai(*session, options);
    Setup s = ai.setup();
    s.claudeAddress = server.address();
    ai.configure(s);
    CHECK_FALSE(ai.isReady());

    std::optional<Result<void>> result;
    ai.useKey(Service::claudeKey, " wrong ", [&](Result<void> r) { result = std::move(r); });
    REQUIRE(waitUntil([&] { return result.has_value(); }));
    CHECK(result->error().code == "bad_key");
    CHECK_FALSE(ai.isReady());
    result.reset();
    ai.useKey(Service::claudeKey, " right\n", [&](Result<void> r) { result = std::move(r); });
    REQUIRE(waitUntil([&] { return result.has_value(); }));
    CHECK(result->ok());
    CHECK(ai.isReady());
    CHECK(server.asked().back().header("x-api-key") == "right");
    CHECK(server.asked().back().method == "GET");
    CHECK(dump(session->settings().all()).find("right") == std::string::npos);      // never in the settings
    // The key is only for this server.
    s = ai.setup();
    s.claudeAddress = "https://somewhere.else";
    ai.configure(s);
    CHECK_FALSE(ai.isReady());
}

TEST_CASE("OpenAI-compatible: text, a call in pieces, usage") {
    juce::ScopedJuceInitialiser_GUI init;
    FakeServer server;
    const auto delta = [](Json d, Json reason = {}) { return Json{{"model", "qwen3"}, {"choices", Json::array({Json{{"index", 0}, {"delta", std::move(d)}, {"finish_reason", std::move(reason)}}})}}; };
    const auto part = [](int index, Json function, const char* id = nullptr) {
        Json call = {{"index", index}, {"function", std::move(function)}};
        if (id) call["id"] = id;
        return Json{{"tool_calls", Json::array({call})}};
    };
    server.then({200, "text/event-stream", openAiEvents({delta({{"reasoning_content", "Hm."}}), delta({{"content", "Let me "}}), delta({{"content", "look."}}), delta(part(0, {{"name", "song_read"}, {"arguments", ""}}, "call_a")),
                                                                    delta(part(0, {{"arguments", "{\"level\":"}})), delta(part(0, {{"arguments", "\"short\"}"}})), delta(Json::object(), "tool_calls"),
                                                                    Json{{"choices", Json::array()}, {"usage", {{"prompt_tokens", 100}, {"completion_tokens", 20}, {"prompt_tokens_details", {{"cached_tokens", 60}}}}}}}), {}});
    OpenAiProvider provider(server.address() + "/v1", "");
    Heard heard;
    provider.start(question("Hi", "qwen3"), heard.events());
    REQUIRE(heard.wait());
    REQUIRE(heard.result->ok());
    const ModelReply& r = **heard.result;
    CHECK(heard.text == "Let me look.");
    CHECK(heard.thought == "Hm.");
    CHECK(r.stop == ModelReply::Stop::tools);
    REQUIRE(r.content.size() == 2);
    CHECK(r.content[1].at("id") == "call_a");
    CHECK(r.content[1].at("input").at("level") == "short");
    CHECK(r.usage.input == 40);
    CHECK(r.usage.cacheRead == 60);
    const auto asked = server.asked().front();
    CHECK(asked.path == "/v1/chat/completions");
    CHECK(asked.header("Authorization").empty());
    CHECK(asked.json().at("tools")[0].at("function").at("name") == "song_read");
    CHECK(asked.json().at("messages")[0].at("role") == "system");
}

TEST_CASE("OpenAI-compatible: pictures, and servers that cannot take them") {
    juce::ScopedJuceInitialiser_GUI init;
    ModelRequest q = question("Look", "llama");
    q.messages.push_back({{"role", "assistant"}, {"content", Json::array({Json{{"type", "tool_use"}, {"id", "1"}, {"name", "look"}, {"input", Json::object()}}})}});
    Json result = {{"type", "tool_result"}, {"tool_use_id", "1"}, {"content", Json::array()}};
    result["content"].push_back({{"type", "text"}, {"text", "Here"}});
    result["content"].push_back({{"type", "image"}, {"source", {{"type", "base64"}, {"media_type", "image/png"}, {"data", "AAAA"}}}});
    q.messages.push_back({{"role", "user"}, {"content", Json::array({result, Json{{"type", "text"}, {"text", "And?"}}})}});

    const Json with = openAiMessages("S", q.messages, true);
    REQUIRE(with.size() == 6);
    CHECK(with[2].at("content").is_null());
    CHECK(with[2].at("tool_calls")[0].at("function").at("arguments") == "{}");
    CHECK(with[3].at("role") == "tool");
    CHECK(with[4].at("content")[1].at("image_url").at("url") == "data:image/png;base64,AAAA");
    CHECK(with[5].at("content") == "And?");

    FakeServer server;
    server.then({400, "application/json", R"({"error":{"message":"image input is not supported"}})", {}});
    server.then({200, "application/json", R"({"choices":[{"message":{"role":"assistant","content":"Nice"},"finish_reason":"stop"}]})", {}});     // no stream either
    OpenAiProvider provider(server.address(), "key");
    Heard heard;
    provider.start(q, heard.events());
    REQUIRE(heard.wait());
    REQUIRE(heard.result->ok());
    CHECK(heard.text == "Nice");
    CHECK(dump(server.asked()[1].json()).find("image_url") == std::string::npos);
    CHECK(server.asked()[1].header("Authorization") == "Bearer key");
}

TEST_CASE("OpenAI-compatible: the list of models") {
    juce::ScopedJuceInitialiser_GUI init;
    FakeServer server;
    server.then({200, "application/json", R"({"data":[{"id":"zeta"},{"id":"alpha:7b"},{"x":1}]})", {}});
    std::vector<std::string> names;
    const auto call = listOpenAiModels(server.address() + "/v1", "", [&](const Result<std::vector<std::string>>& r) { names = r ? *r : std::vector<std::string>{r.error().message}; });
    REQUIRE(waitUntil([&] { return !names.empty(); }));
    CHECK(names == std::vector<std::string>{"alpha:7b", "zeta"});
}
