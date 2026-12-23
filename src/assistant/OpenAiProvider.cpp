#include "assistant/OpenAiProvider.h"

#include <algorithm>
#include <cstdlib>
#include <string_view>
#include <utility>

namespace bitlody::assistant {

namespace {

constexpr int kMostAttempts = 4;

std::string joinedAddress(std::string base, const char* path) {
    base = trimmed(base);
    while (endsWith(base, "/")) base.pop_back();
    // People also copy the whole address of the endpoint.
    static constexpr std::string_view kEndpoint = "/chat/completions";
    if (endsWith(base, kEndpoint)) base.resize(base.size() - kEndpoint.size());
    if (base.find("://") == std::string::npos) base = (startsWith(base, "localhost") || startsWith(base, "127.") || startsWith(base, "192.168.") ? "http://" : "https://") + base;
    return base + path;
}

HttpHeaders headersFor(const std::string& key) {
    HttpHeaders h = {{"Content-Type", "application/json"}};
    if (!key.empty()) h.emplace_back("Authorization", "Bearer " + key);
    return h;
}

std::string dataUrl(const Json& image) {
    const Json& source = memberOf(image, "source");
    return "data:" + textOf(source, "media_type") + ";base64," + textOf(source, "data");
}

bool hasPictures(const Json& messages) {
    for (const auto& m : messages)
        for (const auto& block : memberOf(m, "content"))
            for (const auto& part : memberOf(block, "content"))
                if (textOf(part, "type") == "image") return true;
    return false;
}

}  // namespace

Json openAiMessages(const std::string& system, const Json& messages, bool pictures) {
    Json out = Json::array();
    out.push_back({{"role", "system"}, {"content", system}});
    for (const auto& m : messages) {
        std::string text;
        const auto addText = [&](const std::string& more) { text += (text.empty() || more.empty() ? "" : "\n\n") + more; };
        if (textOf(m, "role") == "assistant") {
            Json calls = Json::array();
            for (const auto& block : memberOf(m, "content")) {
                if (textOf(block, "type") == "text") addText(textOf(block, "text"));
                if (textOf(block, "type") == "tool_use")
                    calls.push_back({{"id", textOf(block, "id")}, {"type", "function"}, {"function", {{"name", textOf(block, "name")}, {"arguments", dump(memberOf(block, "input"))}}}});
            }
            if (text.empty() && calls.empty()) continue;
            Json said = {{"role", "assistant"}, {"content", text.empty() ? Json() : Json(text)}};
            if (!calls.empty()) said["tool_calls"] = std::move(calls);
            out.push_back(std::move(said));
            continue;
        }
        Json shown = Json::array();             // pictures from tools
        for (const auto& block : memberOf(m, "content")) {
            const std::string type = textOf(block, "type");
            if (type == "text") addText(textOf(block, "text"));
            if (type != "tool_result") continue;
            std::string answer;
            for (const auto& part : memberOf(block, "content")) {
                if (textOf(part, "type") == "text") answer += (answer.empty() ? "" : "\n") + textOf(part, "text");
                else if (textOf(part, "type") == "image" && pictures) shown.push_back({{"type", "image_url"}, {"image_url", {{"url", dataUrl(part)}}}});
                else answer += "\n(There is a picture here that you cannot see.)";
            }
            out.push_back({{"role", "tool"}, {"tool_call_id", textOf(block, "tool_use_id")}, {"content", answer.empty() ? "ok" : answer}});
        }
        if (!shown.empty()) {
            shown.insert(shown.begin(), Json{{"type", "text"}, {"text", "The pictures from the tools above:"}});
            out.push_back({{"role", "user"}, {"content", std::move(shown)}});
        }
        if (text.empty()) continue;
        // Some models insist that both sides take turns, but after a stopped answer the user speaks twice.
        Json& before = out.back();
        if (textOf(before, "role") == "user" && before["content"].is_string()) before["content"] = before["content"].get<std::string>() + "\n\n" + text;
        else out.push_back({{"role", "user"}, {"content", text}});
    }
    return out;
}

Error openAiError(int status, const std::string& body) {
    if (status == 0) return makeError("offline", "There is no connection to the server.");
    const Json answer = parseJson(body);
    const Json& e = memberOf(answer, "error");
    std::string text = e.is_string() ? e.get<std::string>() : textOf(e, "message");
    if (text.empty()) text = textOf(answer, "message");
    const std::string code = textOf(e, "code"), type = textOf(e, "type");
    if (text.empty()) text = "HTTP " + std::to_string(status) + (body.empty() ? "" : ": " + firstLine(body, 200));
    if (status == 401) return makeError("bad_key", text);
    if (status == 402 || code == "insufficient_quota" || type == "insufficient_quota") return makeError("no_credit", text);
    if (code == "context_length_exceeded" || status == 413) return makeError("too_long", text);
    if (status == 403) return makeError("not_allowed", text);
    if (status == 404 || code == "model_not_found") return makeError("no_model", text);
    if (status == 429) return makeError("limit", text);
    if (status == 408 || status == 504) return makeError("timeout", text);
    if (status >= 500) return makeError("busy", text);
    return makeError("bad_request", text);
}

Json OpenAiProvider::bodyOf(const ModelRequest& r) const {
    Json tools = Json::array();
    for (const auto& t : r.tools)
        tools.push_back({{"type", "function"}, {"function", {{"name", textOf(t, "name")}, {"description", textOf(t, "description")}, {"parameters", memberOf(t, "input_schema")}}}});
    Json body = {{"model", r.model}, {"stream", true}, {"stream_options", {{"include_usage", true}}}, {"messages", openAiMessages(r.system, r.messages, pictures_)}};
    if (!tools.empty()) body["tools"] = std::move(tools);
    return body;
}

void OpenAiProvider::start(ModelRequest request, ModelEvents events) {
    stop();
    request_ = std::move(request);
    events_ = std::move(events);
    attempts_ = 0;
    send();
}

void OpenAiProvider::stop() {
    stopTimer();
    call_.reset();
}

void OpenAiProvider::timerCallback() {
    stopTimer();
    send();
}

void OpenAiProvider::send() {
    ++attempts_;
    head_ = {};
    body_.clear();
    parser_ = {};
    text_.clear();
    stop_.clear();
    model_ = request_.model;
    calls_.clear();
    usage_ = {};
    problem_.clear();
    ended_ = false;

    HttpRequest h;
    h.url = joinedAddress(address_, "/chat/completions");
    h.headers = headersFor(key_);
    h.body = dump(bodyOf(request_));
    h.longestSilenceMs = 300000;            // a model on this computer may have to be loaded first
    HttpCall::Listener listener;
    listener.onHead = [this](const HttpHead& head) { head_ = head; };
    listener.onData = [this](const std::string& piece) {
        // Some servers ignore "stream" and answer in one go.
        if (head_.status != 200 || head_.header("content-type").find("json") != std::string::npos) {
            body_ += piece;
            return;
        }
        parser_.feed(piece, [this](const SseEvent& e) {
            if (e.data == "[DONE]") ended_ = true;
            else add(parseJson(e.data));
        });
    };
    listener.onEnd = [this] { ended(); };
    call_ = std::make_unique<HttpCall>(std::move(h), std::move(listener));
}

void OpenAiProvider::add(const Json& chunk) {
    if (const Json& e = memberOf(chunk, "error"); !e.is_null()) problem_ = e.is_string() ? e.get<std::string>() : textOf(e, "message");
    if (const std::string model = textOf(chunk, "model"); !model.empty()) model_ = model;
    if (const Json& u = memberOf(chunk, "usage"); u.is_object()) {
        const std::int64_t cached = countOf(memberOf(u, "prompt_tokens_details"), "cached_tokens");
        usage_.input = countOf(u, "prompt_tokens") - cached;
        usage_.cacheRead = cached;
        usage_.output = countOf(u, "completion_tokens");
    }
    const Json& choices = memberOf(chunk, "choices");
    if (!choices.is_array() || choices.empty()) return;
    const Json& choice = choices[0];
    const Json& delta = choice.contains("delta") ? memberOf(choice, "delta") : memberOf(choice, "message");
    if (const std::string more = textOf(delta, "content"); !more.empty()) {
        text_ += more;
        if (events_.onText) events_.onText(more);
    }
    for (const char* key : {"reasoning_content", "reasoning"})
        if (const std::string more = textOf(delta, key); !more.empty()) {
            if (events_.onThought) events_.onThought(more);
            break;
        }
    int position = 0;
    for (const auto& part : memberOf(delta, "tool_calls")) {
        const int index = static_cast<int>(numberOf(part, "index", position++));
        const bool isNew = calls_.find(index) == calls_.end();
        Call& call = calls_[index];
        if (const std::string id = textOf(part, "id"); !id.empty()) call.id = id;
        const Json& function = memberOf(part, "function");
        call.name += textOf(function, "name");
        const Json& arguments = memberOf(function, "arguments");
        call.arguments += arguments.is_object() ? dump(arguments) : textOf(function, "arguments");
        if (isNew && events_.onCall) events_.onCall(call.name);
    }
    if (const std::string reason = textOf(choice, "finish_reason"); !reason.empty()) {
        stop_ = reason;
        ended_ = true;
    }
}

void OpenAiProvider::ended() {
    if (head_.status == 200 && !body_.empty()) {
        add(parseJson(body_));
        ended_ = ended_ || !text_.empty() || !calls_.empty();
    }
    if (head_.status != 200 || !ended_ || !problem_.empty()) {
        const Error error = head_.status != 200 ? openAiError(head_.status, body_)
                            : !problem_.empty() ? makeError("busy", problem_)
                                                : makeError("offline", "The connection was lost before the answer was complete.");
        if (error.code == "bad_request" && pictures_ && hasPictures(request_.messages)) {
            pictures_ = false;              // most likely a model that cannot see
            send();
            return;
        }
        const double told = std::max(0.0, std::atof(head_.header("retry-after").c_str()));
        const bool repeat = error.code == "busy" || error.code == "limit" || error.code == "timeout" || (error.code == "offline" && head_.status != 0);
        if (repeat && attempts_ < kMostAttempts && told <= 45.0) {
            const double wait = told > 0.0 ? told : patience * static_cast<double>(1 << (attempts_ - 1));
            startTimer(std::max(1, static_cast<int>(wait * 1000.0)));
            if (events_.onRetry) events_.onRetry(wait, error);
            return;
        }
        finish(error);
        return;
    }

    ModelReply reply;
    if (!trimmed(text_).empty()) reply.content.push_back({{"type", "text"}, {"text", text_}});
    for (const auto& [index, call] : calls_) {
        Json input = trimmed(call.arguments).empty() ? Json::object() : parseJson(call.arguments);
        if (!input.is_object()) input = {{"INVALID_JSON", call.arguments}};
        reply.content.push_back({{"type", "tool_use"}, {"id", call.id.empty() ? "call_" + randomHex(8) : call.id}, {"name", call.name}, {"input", std::move(input)}});
    }
    using Stop = ModelReply::Stop;
    reply.stop = !calls_.empty() ? Stop::tools : stop_ == "length" ? Stop::length : stop_ == "content_filter" ? Stop::refused : Stop::done;
    reply.usage = usage_;
    reply.model = model_;
    if (!text_.empty() && events_.onTextEnds) events_.onTextEnds();
    finish(std::move(reply));
}

void OpenAiProvider::finish(Result<ModelReply> result) {
    const auto done = events_.onDone;       // it may start the next request or delete this object
    if (done) done(std::move(result));
}

std::unique_ptr<HttpCall> listOpenAiModels(const std::string& address, const std::string& key, std::function<void(Result<std::vector<std::string>>)> done) {
    HttpRequest h;
    h.method = "GET";
    h.url = joinedAddress(address, "/models");
    h.headers = headersFor(key);
    h.longestSilenceMs = 15000;
    const auto status = std::make_shared<int>(0);
    const auto body = std::make_shared<std::string>();
    HttpCall::Listener listener;
    listener.onHead = [status](const HttpHead& head) { *status = head.status; };
    listener.onData = [body](const std::string& piece) { *body += piece; };
    listener.onEnd = [status, body, done = std::move(done)] {
        if (*status != 200) {
            done(openAiError(*status, *body));
            return;
        }
        std::vector<std::string> names;
        const Json answer = parseJson(*body);
        for (const auto& m : memberOf(answer, "data"))
            if (std::string id = textOf(m, "id"); !id.empty()) names.push_back(std::move(id));
        std::sort(names.begin(), names.end());
        done(std::move(names));
    };
    return std::make_unique<HttpCall>(std::move(h), std::move(listener));
}

}  // namespace bitlody::assistant
