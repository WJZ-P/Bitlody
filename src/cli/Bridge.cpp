#include "cli/Bridge.h"

#include "api/server/Protocol.h"
#include "cli/Console.h"
#include "cli/Http.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace bitlody::cli {

using namespace server;
using namespace std::chrono_literals;

namespace {

constexpr int kNotRunning = -32000;

std::string dump(const Json& value) { return value.dump(-1, ' ', false, Json::error_handler_t::replace); }
std::string textOf(const Json& object, const char* key) {
    if (!object.is_object()) return {};
    const auto it = object.find(key);
    return it != object.end() && it->is_string() ? it->get<std::string>() : std::string();
}
Json memberOf(const Json& object, const char* key) {
    if (!object.is_object()) return {};
    const auto it = object.find(key);
    return it == object.end() ? Json() : *it;
}

// Headers are ASCII. Other names travel in a form of their own.
std::string forHeader(const std::string& name) {
    if (!name.empty() && std::all_of(name.begin(), name.end(), [](char c) { return c > ' ' && c < 0x7F; })) return name;
    return "=?base64?" + juce::Base64::toBase64(name.data(), name.size()).toStdString() + "?=";
}

std::string percentEncoded(const std::string& text) { return juce::URL::addEscapeChars(juce::String::fromUTF8(text.c_str()), false).toStdString(); }

struct Message {
    std::string line;                   // as it came; passed on without a change
    Json id;                            // null for notifications
    std::string method;
    Json params;
    bool modern = false;
    std::uint64_t number = 0;           // clients should not use an id twice, but this one is surely unique
};

struct Running {
    std::string id;
    bool modern;
    std::shared_ptr<Exchange> exchange;
};

class Bridge {
public:
    explicit Bridge(const Options& options) : options_(options), key_(juce::Uuid().toString().toStdString()) {}

    void run() {
        std::thread([this] { stayKnown(); }).detach();
        std::string line;
        while (readLine(line)) {
            const Json all = Json::parse(line, nullptr, false);
            if (all.is_discarded()) {
                if (!line.empty()) complain("bitlody-cli: ignored a line that is not JSON");
                continue;
            }
            // Clients of the version 2025-03-26 may send several messages in one list.
            if (!all.is_array()) take(all, std::move(line));
            else for (const auto& one : all) take(one, dump(one));
        }
        leave();
    }

private:
    void take(const Json& json, std::string line) {
        Message m;
        m.line = std::move(line);
        m.id = memberOf(json, "id");
        m.method = textOf(json, "method");
        m.params = memberOf(json, "params");
        m.modern = isModern(m.params);
        if (m.method.empty()) return;           // the answer to a question that was never asked
        if (m.id.is_null()) {
            if (m.method == "notifications/cancelled") cancel(m);
            return;                             // the app needs no other notification
        }
        if (!m.id.is_string() && !m.id.is_number()) return;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            static constexpr std::size_t kMost = 64;
            idle_.wait(lock, [this] { return running_.size() < kMost; });
            if (const Json info = m.modern ? metaValue(m.params, "clientInfo") : m.method == "initialize" ? memberOf(m.params, "clientInfo") : Json(); info.is_object()) client_ = info;
            m.number = ++requests_;
            running_[m.number] = {dump(m.id), m.modern, std::make_shared<Exchange>()};
        }
        std::thread([this, m = std::move(m)] {
            const std::string answer = answerTo(m);
            if (!answer.empty() && isWanted(m)) print(answer);
            if (!outputIsOpen()) std::_Exit(kOk);
            {
                const std::lock_guard<std::mutex> lock(mutex_);     // last, because leave() waits for it
                running_.erase(m.number);
            }
            idle_.notify_all();
        }).detach();
    }

    // False when the request was cancelled: then the client expects no answer.
    bool isWanted(const Message& m) {
        const std::lock_guard<std::mutex> lock(mutex_);
        return running_.count(m.number) > 0;
    }

    // Modern calls are cancelled by hanging up, older ones by a message to the app, which then ends the
    // answer without a result.
    void cancel(const Message& m) {
        const std::string id = dump(memberOf(m.params, "requestId"));
        std::vector<Running> found;
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            for (auto it = running_.begin(); it != running_.end();) {
                if (it->second.id != id) {
                    ++it;
                    continue;
                }
                found.push_back(std::move(it->second));
                it = running_.erase(it);
            }
        }
        idle_.notify_all();
        if (found.empty()) return;
        std::thread([this, m, found = std::move(found), app = known()] {
            const bool older = std::any_of(found.begin(), found.end(), [](const Running& r) { return !r.modern; });
            if (older && app) request(*app, outgoing(m));
            for (const auto& r : found) r.exchange->stop();
        }).detach();
    }

    // The client has closed the input, so it is gone or wants us to go. It kills us soon, but a script that
    // has piped its requests into this program waits for the answers.
    void leave() {
        {
            std::unique_lock<std::mutex> lock(mutex_);
            idle_.wait_for(lock, 10s, [this] { return running_.empty() || !outputIsOpen(); });
        }
        if (const auto app = known()) {
            Outgoing bye = outgoing({});
            bye.method = "GET";
            bye.path = "/status?bye=1";
            bye.connectMs = bye.readMs = 150;
            request(*app, bye);
        }
        std::_Exit(kOk);        // other threads may still wait for the app
    }

    // Tells the app from time to time that this client is still there.
    void stayKnown() {
        for (;;) {
            std::this_thread::sleep_for(60s);
            const auto app = known();
            if (!app) continue;
            Outgoing hello = outgoing({});
            hello.method = "GET";
            hello.path = "/status";
            hello.readMs = 2000;
            request(*app, hello);
        }
    }

    // ---------------------------------------------------------------------------- which app
    std::optional<Discovery> known() {
        const std::lock_guard<std::mutex> lock(mutex_);
        return app_;
    }
    void forget(const Discovery& app) {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (app_ && app_->instance == app.instance) app_.reset();
    }

    // The app this client has talked to before, as long as it runs: with two windows of Bitlody open it must
    // not change the song under the hands of the AI. Otherwise any other one.
    Result<Discovery> app(bool start) {
        if (const auto same = known()) {
            const auto now = readDiscovery(discoveryFile(options_.settingsDir, same->port));
            if (now && now->instance == same->instance) return *same;
            forget(*same);
        }
        const std::lock_guard<std::mutex> one(starting_);       // the others find what the first one has started
        Options options = options_;
        options.launch = options.launch && start;
        auto found = findOrStart(options);
        if (found) {
            const std::lock_guard<std::mutex> lock(mutex_);
            app_ = *found;
        }
        return found;
    }

    // ------------------------------------------------------------------------------ requests
    Outgoing outgoing(const Message& m) {
        Outgoing q;
        q.method = "POST";
        q.path = "/mcp";
        q.body = m.line;
        const std::lock_guard<std::mutex> lock(mutex_);
        const Json who = {{"id", key_}, {"name", client_.is_object() ? textOf(client_, "name") : "bitlody-cli"}, {"title", textOf(client_, "title")}, {"version", textOf(client_, "version")}};
        q.headers = {{"Accept", "application/json, text/event-stream"}, {"Bitlody-Client", who.dump(-1, ' ', true, Json::error_handler_t::replace)}};
        if (m.modern) {
            q.headers.emplace_back("MCP-Protocol-Version", forHeader(textOf(memberOf(m.params, "_meta"), (std::string(kMetaPrefix) + "protocolVersion").c_str())));
            q.headers.emplace_back("Mcp-Method", forHeader(m.method));
            if (const char* named = namedBy(m.method)) q.headers.emplace_back("Mcp-Name", forHeader(textOf(m.params, named)));
        } else if (m.method != "initialize") {
            if (!version_.empty()) q.headers.emplace_back("MCP-Protocol-Version", version_);
            if (!session_.empty()) q.headers.emplace_back("Mcp-Session-Id", session_);
        }
        return q;
    }

    // One line for the client; empty when everything has been sent already.
    std::string answerTo(const Message& m) {
        std::shared_ptr<Exchange> exchange;
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            const auto it = running_.find(m.number);
            if (it == running_.end()) return {};        // cancelled before it began
            exchange = it->second.exchange;
        }
        // Clients ask for the tools only once, so before the very first start there is no way around the app.
        const bool needsApp = m.method == "tools/call" || m.method == "resources/read" || m.method == "prompts/get" || (m.method == "tools/list" && readCache(options_).is_null());
        Reply reply;
        for (int attempt = 0; attempt < 3; ++attempt) {
            const auto to = app(needsApp);
            if (!to) {
                if (const Json offline = offlineAnswer(m); !offline.is_null()) return dump(offline);
                return failure(m, to.error().message + " " + to.error().hint);
            }
            bool answered = false;
            Outgoing q = outgoing(m);
            q.onEvent = [&](const std::string&, const std::string& data) {
                if (!isWanted(m)) return false;
                print(data);
                // The last message is the answer itself.
                answered = answered || !Json::parse(data, nullptr, false).contains("method");
                return outputIsOpen();
            };
            reply = exchange->run(*to, q);
            if (answered) return {};
            // Nobody was there, or somebody who does not know our token: a crash has left the file behind.
            if (reply.sent && reply.status != 401) break;
            forget(*to);
        }
        if (reply.status == 0) return failure(m, reply.sent ? "The connection to Bitlody was lost before it answered, so this may or may not have happened. Read the song before you try again." : "Bitlody does not answer. Start it and try again.");
        if (reply.isStream()) return {};                // ended without an answer: it was cancelled
        Json answer = Json::parse(reply.body, nullptr, false);
        if (!answer.is_object()) return failure(m, "Bitlody refused this (" + std::to_string(reply.status) + "): " + juce::String::fromUTF8(reply.body.c_str()).trim().toStdString());
        if (!answer.contains("id")) answer["id"] = m.id;        // or the client would wait forever
        if (m.method == "initialize" && answer.contains("result")) remember(textOf(answer["result"], "protocolVersion"), reply.session);
        return dump(answer);
    }

    void remember(const std::string& version, const std::string& session) {
        const std::lock_guard<std::mutex> lock(mutex_);
        version_ = version;
        session_ = session;
    }

    // What went wrong, in the form that reaches the AI: clients show errors of the protocol to nobody.
    static std::string failure(const Message& m, const std::string& why) {
        if (m.method != "tools/call") return dump(errorMessage(m.id, kNotRunning, why));
        return dump(resultMessage(m.id, {{"content", {{{"type", "text"}, {"text", why}}}}, {"isError", true}}, m.modern));
    }

    // Without the app: what the last one has left behind. Null when that is not enough.
    Json offlineAnswer(const Message& m) {
        const Json cache = readCache(options_);
        const std::string instructions = cache.is_null() ? "Bitlody, the music studio of the user, is closed. The first tool call opens it." : textOf(cache, "instructions");
        if (m.modern && m.method == "server/discover") return resultMessage(m.id, discoverResult(instructions), true, true);
        if (!m.modern && m.method == "ping") return resultMessage(m.id, Json::object(), false);
        if (!m.modern && m.method == "initialize") {
            Json result = initializeResult(textOf(m.params, "protocolVersion"), instructions);
            std::string name = textOf(memberOf(m.params, "clientInfo"), "title");
            if (name.empty()) name = textOf(memberOf(m.params, "clientInfo"), "name");
            // The app takes any session it does not know. The part behind the dot is the name of the client.
            remember(textOf(result, "protocolVersion"), key_ + "." + percentEncoded(name));
            return resultMessage(m.id, std::move(result), false);
        }
        if (cache.is_null()) return {};
        for (const auto& [method, key] : {std::pair{"tools/list", "tools"}, std::pair{"resources/list", "resources"}, std::pair{"prompts/list", "prompts"}})
            if (m.method == method && memberOf(cache, key).is_array()) return resultMessage(m.id, {{key, cache[key]}}, m.modern, true);
        if (m.method == "resources/templates/list") return resultMessage(m.id, {{"resourceTemplates", Json::array()}}, m.modern, true);
        return {};
    }

    const Options options_;
    const std::string key_;                     // tells this process from other clients of the same name
    std::mutex starting_;
    std::mutex mutex_;                          // guards everything below
    std::condition_variable idle_;
    std::uint64_t requests_ = 0;
    std::map<std::uint64_t, Running> running_;
    std::optional<Discovery> app_;
    std::string version_, session_;             // of older clients, from "initialize"
    Json client_;                               // its clientInfo
};

}  // namespace

int runBridge(const Options& options) {
    // Never destroyed: its threads run until the program ends, and that happens in run().
    (new Bridge(options))->run();
    return kOk;
}

}  // namespace bitlody::cli
