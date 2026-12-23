#include "assistant/AnthropicProvider.h"

#include "assistant/Models.h"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace bitlody::assistant {

namespace {

constexpr const char* kVersion = "2026-10-21";
constexpr const char* kFallbackBeta = "server-side-fallback-2026-07-01";
constexpr int kLongestAnswer = 64000;               // with room for the thinking, which counts too
constexpr int kMostAttempts = 4;

bool isThinking(const Json& block) {
    const std::string type = textOf(block, "type");
    return type == "thinking" || type == "redacted_thinking";
}

bool hasThinking(const Json& messages) {
    for (const auto& m : messages)
        for (const auto& block : memberOf(m, "content"))
            if (isThinking(block)) return true;
    return false;
}

HttpHeaders headersFor(const std::string& key, bool official) {
    HttpHeaders h = {{"Content-Type", "application/json"}, {"anthropic-version", kVersion}, {"x-api-key", key}};
    if (!official) h.emplace_back("Authorization", "Bearer " + key);        // what most gateways look at
    return h;
}

std::string joinedAddress(const std::string& address, const char* path) {
    std::string base = address;
    while (endsWith(base, "/")) base.pop_back();
    if (endsWith(base, "/v1")) base.resize(base.size() - 3);                // people copy either form
    return base + path;
}

// Seconds the server wants us to wait, 0 when it does not say.
double waitOf(const HttpHead& head) { return std::max(0.0, std::atof(head.header("retry-after").c_str())); }

bool canRepeat(const Error& e) { return e.code == "busy" || e.code == "limit" || e.code == "offline" || e.code == "timeout"; }

}  // namespace

// ------------------------------------------------------------------------------------------- errors
Error claudeError(int status, const std::string& body) {
    if (status == 0) return makeError("offline", "There is no connection to the server.");
    const Json answer = parseJson(body);
    const Json& e = memberOf(answer, "error");
    std::string type = textOf(e, "type"), text = textOf(e, "message");
    const std::string detail = textOf(memberOf(e, "details"), "error_code");
    if (text.empty()) text = "HTTP " + std::to_string(status) + (body.empty() ? "" : ": " + firstLine(body, 200));
    if (const std::string id = textOf(answer, "request_id"); !id.empty()) text += " (" + id + ")";

    const auto is = [&](const char* name) { return type == name; };
    if (is("authentication_error") || status == 401) return makeError("bad_key", text);
    if (is("billing_error") || status == 402 || detail == "enforced_spend_limit_reached") return makeError("no_credit", text);
    if (is("permission_error") || status == 403) return makeError("not_allowed", text);
    if (is("not_found_error") || status == 404) return makeError("no_model", text);
    if (is("request_too_large") || status == 413) return makeError("too_long", text);
    if (is("rate_limit_error") || status == 429) return makeError("limit", text);
    if (is("timeout_error") || status == 504 || status == 408) return makeError("timeout", text);
    if (is("overloaded_error") || is("api_error") || status >= 500) return makeError("busy", text);
    return makeError("bad_request", text);
}

// --------------------------------------------------------------------------------- reading an answer
void ClaudeReply::add(const Json& event) {
    const std::string type = textOf(event, "type");
    const auto readUsage = [this](const Json& u) {
        if (!u.is_object()) return;
        // The numbers are totals so far; an event may leave out those that have not changed.
        usage_.input = static_cast<std::int64_t>(numberOf(u, "input_tokens", static_cast<double>(usage_.input)));
        usage_.cacheRead = static_cast<std::int64_t>(numberOf(u, "cache_read_input_tokens", static_cast<double>(usage_.cacheRead)));
        usage_.cacheWrite = static_cast<std::int64_t>(numberOf(u, "cache_creation_input_tokens", static_cast<double>(usage_.cacheWrite)));
        usage_.output = static_cast<std::int64_t>(numberOf(u, "output_tokens", static_cast<double>(usage_.output)));
    };

    if (type == "message_start") {
        const Json& message = memberOf(event, "message");
        model_ = textOf(message, "model");
        readUsage(memberOf(message, "usage"));
    } else if (type == "content_block_start") {
        Block block;
        block.json = memberOf(event, "content_block");
        const std::string kind = textOf(block.json, "type");
        if (kind == "text") block.text = textOf(block.json, "text");
        if (kind == "thinking") {
            block.text = textOf(block.json, "thinking");
            block.signature = textOf(block.json, "signature");
        }
        if (kind == "tool_use" && events_.onCall) events_.onCall(textOf(block.json, "name"));
        const bool speaks = kind == "text" && !block.text.empty();
        const std::string beginning = block.text;
        blocks_[countOf(event, "index")] = std::move(block);
        if (speaks && events_.onText) events_.onText(beginning);
    } else if (type == "content_block_delta") {
        const auto it = blocks_.find(countOf(event, "index"));
        if (it == blocks_.end()) return;
        const Json& delta = memberOf(event, "delta");
        const std::string kind = textOf(delta, "type");
        if (kind == "text_delta") {
            const std::string more = textOf(delta, "text");
            it->second.text += more;
            if (!more.empty() && events_.onText) events_.onText(more);
        } else if (kind == "thinking_delta") {
            const std::string more = textOf(delta, "thinking");
            it->second.text += more;
            if (!more.empty() && events_.onThought) events_.onThought(more);
        } else if (kind == "signature_delta") {
            it->second.signature += textOf(delta, "signature");
        } else if (kind == "input_json_delta") {
            it->second.text += textOf(delta, "partial_json");
        }
    } else if (type == "content_block_stop") {
        const auto it = blocks_.find(countOf(event, "index"));
        if (it == blocks_.end()) return;
        const std::string kind = textOf(it->second.json, "type");
        if (kind == "text" && events_.onTextEnds) events_.onTextEnds();
        if (kind == "thinking" && !it->second.text.empty() && events_.onThought) events_.onThought("\n");
    } else if (type == "message_delta") {
        const Json& delta = memberOf(event, "delta");
        if (const std::string reason = textOf(delta, "stop_reason"); !reason.empty()) stop_ = reason;
        if (const std::string why = textOf(memberOf(delta, "stop_details"), "explanation"); !why.empty()) why_ = why;
        readUsage(memberOf(event, "usage"));
    } else if (type == "message_stop") {
        complete_ = true;
    } else if (type == "error") {
        error_ = claudeError(200, dump(event));
    }
}

ModelReply ClaudeReply::take() {
    ModelReply r;
    r.usage = usage_;
    r.model = model_;
    r.why = why_;
    using Stop = ModelReply::Stop;
    r.stop = stop_ == "tool_use" ? Stop::tools : stop_ == "max_tokens" ? Stop::length : stop_ == "model_context_window_exceeded" ? Stop::full
             : stop_ == "refusal" ? Stop::refused : stop_ == "pause_turn" ? Stop::paused : Stop::done;

    for (auto& [index, block] : blocks_) {
        const std::string kind = textOf(block.json, "type");
        if (kind == "text") {
            if (block.text.empty()) continue;               // the API does not take empty ones back
            block.json["text"] = block.text;
        } else if (kind == "thinking") {
            block.json["thinking"] = block.text;            // also when it is empty: the signature counts
            block.json["signature"] = block.signature;
        } else if (kind == "tool_use" && !block.text.empty()) {
            Json input = parseJson(block.text);
            if (input.is_object()) block.json["input"] = std::move(input);
            else block.json["input"] = {{"INVALID_JSON", block.text}};
        }
        r.content.push_back(std::move(block.json));
    }
    // Where another model has taken over in the middle, what the first one was thinking and calling is void.
    std::size_t boundary = 0;
    for (std::size_t i = 0; i < r.content.size(); ++i)
        if (textOf(r.content[i], "type") == "fallback") boundary = i;
    for (std::size_t i = boundary; i-- > 0;)
        if (isThinking(r.content[i]) || textOf(r.content[i], "type") == "tool_use") r.content.erase(i);
    return r;
}

// ------------------------------------------------------------------------------------------ provider
AnthropicProvider::AnthropicProvider(std::string key, std::string address)
    : key_(std::move(key)), address_(address.empty() ? kAnthropicAddress : std::move(address)), official_(startsWith(address_, kAnthropicAddress)) {}

Json AnthropicProvider::bodyOf(const ModelRequest& r) const {
    const Json lasting = {{"type", "ephemeral"}};
    Json tools = Json::array();
    for (const auto& tool : r.tools) {
        tools.push_back(tool);
        if (official_) tools.back()["eager_input_streaming"] = true;        // long lists of notes come as they are written
    }
    Json messages = r.messages;
    if (withoutThinking_) {
        for (auto& m : messages) {
            Json kept = Json::array();
            for (const auto& block : memberOf(m, "content"))
                if (!isThinking(block)) kept.push_back(block);
            m["content"] = std::move(kept);
        }
    }
    // The first mark covers the tools and the instructions, which are the same for every song. The second one moves
    // along with the end of the conversation.
    Json body = {
        {"model", r.model},
        {"max_tokens", kLongestAnswer},
        {"stream", true},
        {"system", Json::array({Json{{"type", "text"}, {"text", r.system}, {"cache_control", lasting}}})},
        {"tools", std::move(tools)},
        {"messages", std::move(messages)},
        {"cache_control", lasting},
        {"thinking", {{"type", "adaptive"}, {"display", "summarized"}}},
    };
    if (!r.effort.empty()) body["output_config"] = {{"effort", r.effort}};
    const ModelInfo* model = findModel(r.model);
    if (official_ && model && model->fallback) body["fallbacks"] = "default";
    return body;
}

void AnthropicProvider::start(ModelRequest request, ModelEvents events) {
    stop();
    request_ = std::move(request);
    events_ = std::move(events);
    attempts_ = 0;
    withoutThinking_ = false;
    send();
}

void AnthropicProvider::stop() {
    stopTimer();
    call_.reset();
    reply_.reset();
}

void AnthropicProvider::send() {
    ++attempts_;
    head_ = {};
    body_.clear();
    parser_ = {};
    reply_ = std::make_unique<ClaudeReply>(events_);

    HttpRequest h;
    h.url = joinedAddress(address_, "/v1/messages");
    h.headers = headersFor(key_, official_);
    const Json body = bodyOf(request_);
    if (body.contains("fallbacks")) h.headers.emplace_back("anthropic-beta", kFallbackBeta);
    h.body = dump(body);
    HttpCall::Listener listener;
    listener.onHead = [this](const HttpHead& head) { head_ = head; };
    listener.onData = [this](const std::string& piece) {
        if (head_.status != 200) {
            body_ += piece;
            return;
        }
        parser_.feed(piece, [this](const SseEvent& e) { reply_->add(parseJson(e.data)); });
    };
    listener.onEnd = [this] { ended(); };
    call_ = std::make_unique<HttpCall>(std::move(h), std::move(listener));
}

void AnthropicProvider::ended() {
    if (head_.status == 200 && reply_->isComplete()) {
        ModelReply reply = reply_->take();
        reply.thinkingRejected = withoutThinking_;
        finish(std::move(reply));
        return;
    }
    Error error = head_.status != 200 ? claudeError(head_.status, body_)
                  : reply_->error()   ? *reply_->error()
                                      : makeError("offline", "The connection was lost before the answer was complete.");
    // A conversation whose beginning has changed since then makes its own thinking invalid. It goes on without.
    if (head_.status == 400 && !withoutThinking_ && hasThinking(request_.messages)) {
        withoutThinking_ = true;
        send();
        return;
    }
    if (canRepeat(error) && tryAgain(error, waitOf(head_))) return;
    finish(std::move(error));
}

bool AnthropicProvider::tryAgain(const Error& error, double wait) {
    static constexpr double kLongestWait = 45.0;
    if (attempts_ >= kMostAttempts || wait > kLongestWait) return false;
    if (wait <= 0.0) wait = patience * static_cast<double>(1 << (attempts_ - 1)) * (1.0 + 0.25 * juce::Random::getSystemRandom().nextDouble());
    call_.reset();
    startTimer(std::max(1, static_cast<int>(wait * 1000.0)));
    if (events_.onRetry) events_.onRetry(wait, error);
    return true;
}

void AnthropicProvider::timerCallback() {
    stopTimer();
    send();
}

void AnthropicProvider::finish(Result<ModelReply> result) {
    const auto done = events_.onDone;       // it may start the next request or delete this object
    if (done) done(std::move(result));
}

std::unique_ptr<HttpCall> checkClaudeKey(const std::string& key, const std::string& address, std::function<void(Result<void>)> done) {
    const std::string base = address.empty() ? kAnthropicAddress : address;
    HttpRequest h;
    h.method = "GET";
    h.url = joinedAddress(base, "/v1/models?limit=1");
    h.headers = headersFor(key, startsWith(base, kAnthropicAddress));
    h.longestSilenceMs = 20000;
    const auto status = std::make_shared<int>(0);
    const auto body = std::make_shared<std::string>();
    HttpCall::Listener listener;
    listener.onHead = [status](const HttpHead& head) { *status = head.status; };
    listener.onData = [body](const std::string& piece) { *body += piece; };
    listener.onEnd = [status, body, done = std::move(done)] {
        if (*status == 200) done({});
        else done(claudeError(*status, *body));
    };
    return std::make_unique<HttpCall>(std::move(h), std::move(listener));
}

}  // namespace bitlody::assistant
