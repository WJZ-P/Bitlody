#include "api/server/Rpc.h"

#include "api/server/Mcp.h"
#include "api/server/Process.h"
#include "api/server/Text.h"

#include <juce_events/juce_events.h>

#include <optional>
#include <utility>
#include <vector>

namespace bitlody::server {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

namespace {

Json failure(const Json& id, int code, const std::string& message, Json data = {}) {
    Json e = {{"code", code}, {"message", message}};
    if (!data.is_null()) e["data"] = std::move(data);
    return {{"jsonrpc", "2.0"}, {"id", id}, {"error", std::move(e)}};
}

Json render(const Json& id, const CommandResult& result) {
    if (!result) {
        const Error& e = result.error();
        const int code = e.code == "unknown_command" ? -32601 : e.code == "invalid_params" || e.code == "out_of_range" ? -32602 : -32000;
        return failure(id, code, e.message, {{"code", e.code}, {"hint", e.hint}});
    }
    Json out = {{"data", result->data}};
    if (!result->text.empty()) out["text"] = result->text;
    for (const auto& image : result->images) out["images"].push_back({{"mimeType", image.mimeType}, {"data", base64(image.bytes)}, {"caption", image.caption}});
    if (!result->warnings.empty()) out["warnings"] = result->warnings;
    return {{"jsonrpc", "2.0"}, {"id", id}, {"result", std::move(out)}};
}

// What is wrong with a request; null when it can run.
Json problem(const Json& request) {
    if (!request.is_object()) return failure(nullptr, -32600, "Invalid request: expected an object");
    const Json& id = memberOf(request, "id");
    if (!id.is_null() && !id.is_string() && !id.is_number()) return failure(nullptr, -32600, "Invalid request: id must be a string or a number");
    if (textOf(request, "jsonrpc") != "2.0") return failure(id, -32600, "Invalid request: jsonrpc must be \"2.0\"");
    if (textOf(request, "method").empty()) return failure(id, -32600, "Invalid request: method is missing");
    if (const Json& params = memberOf(request, "params"); !params.is_null() && !params.is_object()) return failure(id, -32602, "params must be an object");
    return {};
}

std::shared_ptr<Call> start(const CorePtr& core, const HttpRequest& r, const Json& request, bool progress) {
    const auto call = std::make_shared<Call>();
    if (progress)
        sendProgress(call, [](double percent, const std::string& text) { return Json{{"jsonrpc", "2.0"}, {"method", "progress"}, {"params", {{"percent", percent}, {"message", text}}}}; });
    startCommand(core, call, {core->clients.seen(callerOf(r, {}), true, nowSeconds()), textOf(request, "method"), memberOf(request, "params"), {}, [id = memberOf(request, "id")](const CommandResult& result) { return render(id, result); }});
    return call;
}

}  // namespace

HttpAnswer answerRpc(const CorePtr& core, const HttpRequest& r) {
    if (r.method != "POST") {
        auto a = textAnswer(405, "Use POST.\n");
        a.headers.emplace_back("Allow", "POST");
        return a;
    }
    if (!startsWith(lowerCase(r.header("Content-Type")), "application/json")) return textAnswer(415, "The body has to be application/json.\n");
    if (nestingDepth(r.body) > kDeepestJson) return jsonAnswer(400, dump(failure(nullptr, -32600, "Invalid request: nested too deeply")));
    const Json body = Json::parse(r.body, nullptr, false);
    if (body.is_discarded()) return jsonAnswer(400, dump(failure(nullptr, -32700, "Parse error: this is not valid JSON")));

    if (!body.is_array()) {
        if (const Json wrong = problem(body); !wrong.is_null()) return jsonAnswer(200, dump(wrong));
        const bool answered = body.contains("id");      // without an id nobody wants to know
        Waiting w;
        w.call = start(core, r, body, answered && acceptsStream(r));
        w.hangUpStops = true;
        if (answered) return waitFor(r, std::move(w));
        HttpAnswer a;
        a.status = 202;
        return a;
    }

    if (body.empty()) return jsonAnswer(200, dump(failure(nullptr, -32600, "Invalid request: the list is empty")));
    Json answers = Json::array();
    for (const auto& request : body) {
        Json answer = problem(request);
        if (answer.is_null()) {
            const auto call = start(core, r, request, false);
            for (std::optional<Call::Reply> reply; !reply;) {
                reply = call->take(100ms).reply;
                if (reply) answer = (*reply)();
                else if (r.gone()) return textAnswer(202, {});      // the command that runs may finish, the rest is not started
            }
            if (!request.contains("id")) continue;
        }
        answers.push_back(std::move(answer));
    }
    if (answers.empty()) return textAnswer(202, {});
    return jsonAnswer(200, dump(answers));
}

HttpAnswer answerStatus(const CorePtr& core, const HttpRequest& r) {
    const Caller caller = callerOf(r, {});
    if (!r.query("bye").empty()) core->clients.left(caller.key);
    else if (!caller.key.empty()) core->clients.seen(caller, false, nowSeconds());
    return jsonAnswer(200, dump({{"app", "Bitlody"}, {"version", BITLODY_VERSION}, {"instance", core->instance}, {"pid", processId()}, {"port", core->port.load()}}));
}

HttpAnswer answerEvents(const CorePtr& core, const HttpRequest& r) {
    std::vector<std::string> types;
    std::string type;
    for (const char c : r.query("types") + ",") {
        if (c != ',') type += c;
        else if (!type.empty()) types.push_back(std::exchange(type, {}));
    }
    const auto stream = core->events.open(std::move(types));
    if (!stream) return textAnswer(503, "Too many programs follow the events already.\n");
    juce::MessageManager::callAsync([core, stream] {
        if (!core->closing && core->greet) core->greet(*stream);
    });
    HttpAnswer a;
    a.type = "text/event-stream";
    a.headers = {{"Cache-Control", "no-cache"}, {"X-Accel-Buffering", "no"}};
    a.stream = [stream, last = Clock::now()](const HttpAnswer::Write& write) mutable {
        std::string out;
        const bool more = stream->take(out, 200ms);
        if (out.empty() && Clock::now() - last > 15s) out = ":\n\n";
        if (out.empty()) return more;
        last = Clock::now();
        return write(out) && more;
    };
    return a;
}

}  // namespace bitlody::server
