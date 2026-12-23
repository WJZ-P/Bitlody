// httplib has to come before windows.h, so it stays the first one here.
#include <httplib.h>

#include "assistant/ToolEndpoint.h"

#include "api/server/Protocol.h"

#include <juce_events/juce_events.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>

namespace bitlody::assistant {

namespace {

constexpr const char* kJson = "application/json";

struct Waiting {
    std::optional<ToolAnswer> answer;
};

Json mcpAnswer(const ToolAnswer& a) {
    Json content = Json::array();
    for (const auto& block : a.content) {
        if (textOf(block, "type") == "image") content.push_back({{"type", "image"}, {"data", textOf(memberOf(block, "source"), "data")}, {"mimeType", textOf(memberOf(block, "source"), "media_type")}});
        else content.push_back(block);
    }
    Json result = {{"content", std::move(content)}};
    if (a.failed) result["isError"] = true;
    return result;
}

}  // namespace

struct ToolEndpoint::Shared {
    httplib::Server server;
    std::thread thread;
    int port = 0;
    const std::string token = randomHex(24);
    Json tools = Json::array();
    std::function<void(ToolCall, ToolDone)> runTool;        // message thread

    std::mutex mutex;
    std::condition_variable changed;
    bool closing = false;

    // Keeps the connection busy until the answer is there: clients give up on one that is silent for a minute, and
    // the user may take longer to answer a question.
    void call(const std::weak_ptr<Shared>& self, const Json& id, bool modern, ToolCall what, httplib::Response& response) {
        const auto waiting = std::make_shared<Waiting>();
        juce::MessageManager::callAsync([self, waiting, what = std::move(what)] {
            const auto alive = self.lock();
            if (!alive) return;
            const auto run = alive->runTool;                // a copy: the call may end this endpoint
            if (!run) return;
            run(what, [self, waiting](ToolAnswer answer) {
                const auto still = self.lock();
                if (!still) return;
                const std::lock_guard<std::mutex> lock(still->mutex);
                waiting->answer = std::move(answer);
                still->changed.notify_all();
            });
        });
        response.set_chunked_content_provider("text/event-stream", [this, waiting, id, modern](std::size_t, httplib::DataSink& sink) {
            std::string text;
            bool last = false;
            {
                std::unique_lock<std::mutex> lock(mutex);
                changed.wait_for(lock, std::chrono::seconds(5), [&] { return waiting->answer.has_value() || closing; });
                if (closing) return false;
                last = waiting->answer.has_value();
                text = last ? "data: " + dump(server::resultMessage(id, mcpAnswer(*waiting->answer), modern)) + "\n\n" : ": still at work\n\n";
            }
            if (!sink.write(text.data(), text.size())) return false;
            if (last) sink.done();
            return true;
        });
    }

    void answer(const std::weak_ptr<Shared>& self, const httplib::Request& request, httplib::Response& response) {
        const auto send = [&](int status, const Json& body) {
            response.status = status;
            response.set_content(dump(body), kJson);
        };
        const Json message = parseJson(request.body);
        const std::string method = textOf(message, "method");
        const Json& id = memberOf(message, "id");
        const Json& params = memberOf(message, "params");
        const bool modern = server::isModern(params);
        const auto result = [&](Json value, bool lasting = false) { send(200, server::resultMessage(id, std::move(value), modern, lasting)); };
        if (method.empty()) return send(400, server::errorMessage(id, -32600, "Invalid request"));
        if (id.is_null()) {                 // a notification
            response.status = 202;
            return;
        }
        if (method == "initialize") return result(server::initializeResult(textOf(params, "protocolVersion"), {}));
        if (method == "server/discover") return result(server::discoverResult({}), true);
        if (method == "ping") return result(Json::object());
        if (method == "tools/list") return result({{"tools", tools}}, true);
        if (method == "resources/list") return result({{"resources", Json::array()}}, true);
        if (method == "resources/templates/list") return result({{"resourceTemplates", Json::array()}}, true);
        if (method == "prompts/list") return result({{"prompts", Json::array()}}, true);
        if (method != "tools/call") return send(200, server::errorMessage(id, -32601, "Method not found: " + method));
        ToolCall what;
        what.id = dump(id);
        what.name = textOf(params, "name");
        if (const Json& input = memberOf(params, "arguments"); input.is_object()) what.input = input;
        call(self, id, modern, std::move(what), response);
    }
};

ToolEndpoint::ToolEndpoint(const Json& tools, std::function<void(ToolCall, ToolDone)> runTool) : shared_(std::make_shared<Shared>()) {
    shared_->runTool = std::move(runTool);
    for (const auto& t : tools) shared_->tools.push_back({{"name", textOf(t, "name")}, {"description", textOf(t, "description")}, {"inputSchema", memberOf(t, "input_schema")}});

    // The server is a part of what the handlers use, so they must not keep it alive.
    const std::weak_ptr<Shared> weak = shared_;
    Shared* const s = shared_.get();
    s->server.set_pre_routing_handler([s](const httplib::Request& request, httplib::Response& response) {
        if (request.path != "/mcp") {
            response.status = 404;
            return httplib::Server::HandlerResponse::Handled;
        }
        if (request.get_header_value("Authorization") != "Bearer " + s->token) {
            response.status = 401;
            return httplib::Server::HandlerResponse::Handled;
        }
        if (request.method != "POST") {
            response.status = 405;
            return httplib::Server::HandlerResponse::Handled;
        }
        return httplib::Server::HandlerResponse::Unhandled;
    });
    s->server.Post("/mcp", [s, weak](const httplib::Request& request, httplib::Response& response) { s->answer(weak, request, response); });
    s->port = s->server.bind_to_any_port("127.0.0.1");
    if (s->port <= 0) return;
    s->thread = std::thread([s] { s->server.listen_after_bind(); });
    s->server.wait_until_ready();
}

ToolEndpoint::~ToolEndpoint() {
    {
        const std::lock_guard<std::mutex> lock(shared_->mutex);
        shared_->closing = true;
    }
    shared_->changed.notify_all();
    shared_->server.stop();
    if (shared_->thread.joinable()) shared_->thread.join();
    shared_->runTool = nullptr;
}

bool ToolEndpoint::isRunning() const noexcept { return shared_->port > 0; }
std::string ToolEndpoint::url() const { return "http://127.0.0.1:" + std::to_string(shared_->port) + "/mcp"; }
const std::string& ToolEndpoint::token() const noexcept { return shared_->token; }

Json ToolEndpoint::configuration() const {
    return {{"mcpServers", {{kName, {{"type", "http"}, {"url", url()}, {"headers", {{"Authorization", "Bearer " + shared_->token}}}}}}}};
}

}  // namespace bitlody::assistant
