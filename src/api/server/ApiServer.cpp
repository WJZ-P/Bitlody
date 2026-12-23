// httplib has to come before windows.h, so it stays the first one here.
#include <httplib.h>

#include "api/ApiServer.h"

#include "api/server/Core.h"
#include "api/server/Discovery.h"
#include "api/server/Mcp.h"
#include "api/server/Process.h"
#include "api/server/Rpc.h"
#include "api/server/StatusPage.h"
#include "api/server/Text.h"
#include "api/server/Watcher.h"

#include <juce_events/juce_events.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

namespace bitlody {

using namespace server;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

namespace {

constexpr const char* kAddress = "127.0.0.1";

// ------------------------------------------------------------------------ between httplib and handlers
HttpRequest translated(const httplib::Request& q) {
    HttpRequest r;
    r.method = q.method;
    r.path = q.path;
    r.body = q.body;
    r.header = [&q](const char* name) { return q.get_header_value(name); };
    r.query = [&q](const char* name) { return q.get_param_value(name); };
    r.gone = [&q] { return q.is_connection_closed(); };
    return r;
}

void send(HttpAnswer a, httplib::Response& r) {
    r.status = a.status;
    for (const auto& [name, value] : a.headers) r.set_header(name, value);
    if (!a.stream) {
        if (!a.type.empty()) r.set_content(std::move(a.body), a.type);
        return;
    }
    r.set_chunked_content_provider(
        a.type,
        [stream = std::move(a.stream)](std::size_t, httplib::DataSink& sink) {
            bool alive = true;
            const bool more = stream([&](const std::string& text) { return alive = sink.write(text.data(), text.size()); });
            if (alive && !more) sink.done();
            return alive;
        },
        [dropped = std::move(a.dropped)](bool completed) {
            if (!completed && dropped) dropped();
        });
}

HttpAnswer answered(const CorePtr& core, const HttpRequest& r) {
    if (r.path == "/mcp") return answerMcp(core, r);
    if (r.path == "/rpc") return answerRpc(core, r);
    if (r.method == "GET") {
        if (r.path == "/") return statusPage(*core, r);
        if (r.path == "/events") return answerEvents(core, r);
        if (r.path == "/status") return answerStatus(core, r);
    }
    return textAnswer(404, "Not found. There are /mcp, /rpc, /events, /status and the page at /.\n");
}

std::unique_ptr<httplib::Server> makeServer(const CorePtr& core) {
    auto http = std::make_unique<httplib::Server>();
    // Every open stream keeps a thread; idle connections do not, because they are parked.
    http->new_task_queue = [] { return new httplib::ThreadPool(8, 96); };
    http->set_keep_alive_parking(true);
    http->set_keep_alive_timeout(60);
    http->set_keep_alive_max_count(1000000);
    http->set_tcp_nodelay(true);
    http->set_read_timeout(10);
    http->set_write_timeout(10);
    http->set_payload_max_length(16u << 20);
    // The default lets two programs share a port on every system. On Windows even SO_REUSEADDR does, and
    // only this option keeps the port ours.
    http->set_socket_options([](socket_t s) {
       #ifdef _WIN32
        httplib::set_socket_opt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, 1);
       #else
        httplib::set_socket_opt(s, SOL_SOCKET, SO_REUSEADDR, 1);
       #endif
    });
    http->set_pre_routing_handler([core](const httplib::Request& q, httplib::Response& r) {
        auto refused = refusal(translated(q), core->token);
        if (!refused) return httplib::Server::HandlerResponse::Unhandled;
        send(std::move(*refused), r);
        return httplib::Server::HandlerResponse::Handled;
    });
    const auto handle = [core](const httplib::Request& q, httplib::Response& r) { send(answered(core, translated(q)), r); };
    http->Get(".*", handle);
    http->Post(".*", handle);
    http->Put(".*", handle);
    http->Patch(".*", handle);
    http->Delete(".*", handle);
    http->Options(".*", handle);
    http->set_exception_handler([](const httplib::Request&, httplib::Response& r, std::exception_ptr problem) {
        std::string what = "unknown";
        try {
            std::rethrow_exception(problem);
        } catch (const std::exception& e) {
            what = e.what();
        } catch (...) {
        }
        send(textAnswer(500, "Internal error: " + what + "\n"), r);
    });
    return http;
}

// ----------------------------------------------------------------------------------- files for others
// The token stays the same, because clients that connect over HTTP have it in their configuration.
std::string loadToken(const juce::File& settingsDir) {
    if (settingsDir == juce::File()) return randomHex(24);
    const auto file = settingsDir.getChildFile("api-token");
    const std::string known = trimmed(file.loadFileAsString().toStdString());
    const bool usable = known.size() >= 32 && known.size() <= 200 && known.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ-_.") == std::string::npos;
    if (usable) return known;
    const std::string fresh = randomHex(24);
    writePrivateFile(file, fresh + "\n");
    return fresh;
}

// Is the server that wrote this file still there? A program that accepts the connection but answers too late
// counts as alive.
bool isAlive(const Discovery& d) {
    httplib::Client client(kAddress, d.port);
    client.set_connection_timeout(0, 300000);
    client.set_read_timeout(0, 700000);
    const auto r = client.Get("/status", httplib::Headers{{"Authorization", "Bearer " + d.token}});
    if (!r) return r.error() == httplib::Error::Read;
    return r->status == 200 && textOf(Json::parse(r->body, nullptr, false), "instance") == d.instance;
}

void writeOfflineCache(const juce::File& settingsDir, const Catalog& catalog, const std::string& app) {
    Json cache = offlineCache(catalog);
    cache["app"] = app;
    const std::string text = dump(cache);
    const auto file = settingsDir.getChildFile("mcp-cache.json");
    if (file.loadFileAsString().toStdString() != text) writePrivateFile(file, text);
}

// ------------------------------------------------------------------------------------------- the server
// What the server threads run on: finds a port, tells other programs about it and listens. The threads
// share it with ApiServer, because some of them may end a little later.
class Listener {
public:
    struct State {
        bool running = false;
        int port = 0;
        std::string error, notice;
    };

    Listener(CorePtr c, const juce::File& settings, int port, bool zh, std::function<void()> stateChanged)
        : core(std::move(c)), settingsDir(settings), wanted(port), chinese(zh), changed(std::move(stateChanged)) {
        if (bind(wanted)) enter(boundPort, {});
        else set({false, 0, tr("Port " + std::to_string(wanted) + " is busy. Trying again...", "端口 " + std::to_string(wanted) + " 被占用，正在重试……"), {}});
    }

    // Returns after leave().
    void serve() {
        if (!isBound() && !search()) return;
        if (settingsDir != juce::File()) {
            Discovery d;
            d.port = core->port;
            d.pid = processId();
            d.token = core->token;
            d.instance = core->instance;
            d.version = BITLODY_VERSION;
            d.app = fromJuce(juce::File::getSpecialLocation(juce::File::currentApplicationFile).getFullPathName());
            d.started = nowSeconds();
            writePrivateFile(discoveryFile(settingsDir, d.port), d.toJson().dump(2) + "\n");
            writeOfflineCache(settingsDir, core->catalog, d.app);
        }
        std::thread cleaner([this] { removeDeadFiles(); });     // asks other servers, so it must not hold up this one
        http->listen_after_bind();          // returns after stop(), also when that came first
        cleaner.join();
        if (!leavingWithin(0ms)) set({false, 0, tr("The server has stopped unexpectedly. Start Bitlody again.", "服务器意外停止，请重新启动 Bitlody。"), {}});
    }

    void leave() {
        {
            const std::lock_guard<std::mutex> lock(mutex);
            leaving = true;
            if (http) http->stop();
        }
        wake.notify_all();
    }

    void removeOwnFile() const {
        if (settingsDir == juce::File()) return;
        const auto file = discoveryFile(settingsDir, core->port);
        if (const auto d = readDiscovery(file); d && d->instance == core->instance) file.deleteFile();
    }

    State current() const {
        const std::lock_guard<std::mutex> lock(mutex);
        return state;
    }

private:
    std::string tr(const std::string& english, const std::string& zh) const { return chinese ? zh : english; }

    // A new server object for every try: httplib refuses to go on with one that has failed.
    bool bind(int port) {
        auto fresh = makeServer(core);
        const int bound = port == 0 ? fresh->bind_to_any_port(kAddress) : fresh->bind_to_port(kAddress, port) ? port : -1;
        if (bound <= 0) return false;
        const std::lock_guard<std::mutex> lock(mutex);
        if (leaving) return false;          // leave() did not see this one, so nobody would ever stop it
        http = std::move(fresh);
        boundPort = bound;
        return true;
    }

    bool isBound() const {
        const std::lock_guard<std::mutex> lock(mutex);
        return http != nullptr;
    }

    // Waits; true when the app closes.
    bool leavingWithin(std::chrono::milliseconds time) {
        std::unique_lock<std::mutex> lock(mutex);
        return wake.wait_for(lock, time, [this] { return leaving; });
    }

    // Clients that connect over HTTP know the usual port, so it is worth some patience: after a restart
    // Windows blocks a port until the old connections have ended. Another running Bitlody will not give it
    // up, though.
    bool search() {
        const auto deadline = Clock::now() + 10s;
        const auto other = settingsDir == juce::File() ? std::nullopt : readDiscovery(discoveryFile(settingsDir, wanted));
        const bool ourOwn = other && isAlive(*other);
        while (!ourOwn && Clock::now() < deadline) {
            if (leavingWithin(500ms)) return false;
            if (bind(wanted)) {
                enter(boundPort, {});
                return true;
            }
        }
        for (int port = wanted + 1; port <= std::min(wanted + 50, 65535); ++port) {
            if (leavingWithin(0ms)) return false;
            if (!bind(port)) continue;
            const std::string was = std::to_string(wanted), now = std::to_string(port);
            enter(port, ourOwn ? tr("Another Bitlody uses port " + was + ", so this one listens on " + now + ".", "端口 " + was + " 正被另一个 Bitlody 使用，这一个改用 " + now + "。")
                               : tr("Another program uses port " + was + ", so Bitlody listens on " + now + ". Programs that were given the old address have to be changed; those that use bitlody-cli find it by themselves.",
                                    "端口 " + was + " 被其他程序占用，Bitlody 改用 " + now + "。直接填写旧地址的程序需要修改设置，通过 bitlody-cli 连接的程序会自动找到。"));
            return true;
        }
        set({false, 0, tr("No free port from " + std::to_string(wanted) + " on. AIs cannot connect.", "从 " + std::to_string(wanted) + " 起没有可用的端口，AI 无法连接。"), {}});
        return false;
    }

    // Files of servers that have crashed.
    void removeDeadFiles() {
        if (settingsDir == juce::File()) return;
        for (const auto& d : readDiscoveries(settingsDir)) {
            if (leavingWithin(0ms)) return;
            if (d.port == core->port || isAlive(d)) continue;
            const auto file = discoveryFile(settingsDir, d.port);
            // Not the file of one that has just started on the same port
            if (const auto now = readDiscovery(file); now && now->instance == d.instance) file.deleteFile();
        }
    }

    void enter(int port, const std::string& notice) {
        core->port = port;
        set({true, port, {}, notice});
    }

    void set(State next) {
        {
            const std::lock_guard<std::mutex> lock(mutex);
            state = std::move(next);
        }
        changed();
    }

    const CorePtr core;
    const juce::File settingsDir;
    const int wanted;
    const bool chinese;
    const std::function<void()> changed;    // any thread
    mutable std::mutex mutex;               // guards the four below
    std::condition_variable wake;
    bool leaving = false;
    int boundPort = 0;
    State state;
    std::unique_ptr<httplib::Server> http;
};

}  // namespace

struct ApiServer::Impl {
    Impl(ApiServer& owner, Session& session, int port) : core(std::make_shared<Core>(session)) {
        const juce::File settingsDir = session.options().settingsDir;
        const std::string language = session.settings().get("ui.language", juce::SystemStats::getUserLanguage().startsWithIgnoreCase("zh") ? std::string("zh") : std::string("en"));
        core->token = loadToken(settingsDir);
        // Tells the owner on the message thread, unless it is gone by then. The core itself keeps such a
        // function, so that must not keep the core.
        const auto telling = [&owner, weak = std::weak_ptr<Core>(core)](Signal<> ApiServer::* what) {
            return [&owner, weak, what] {
                juce::MessageManager::callAsync([&owner, weak, what] {
                    if (const auto c = weak.lock(); c && !c->closing) (owner.*what)();
                });
            };
        };
        core->clients.changed = telling(&ApiServer::clientsChanged);
        watcher = std::make_unique<Watcher>(core, core->clients.changed);
        listener = std::make_shared<Listener>(core, settingsDir, port, language != "en", telling(&ApiServer::stateChanged));
        std::promise<void> end;
        ended = end.get_future();
        thread = std::thread([l = listener, end = std::move(end)]() mutable {
            l->serve();
            end.set_value();
        });
    }

    ~Impl() {
        // Nobody may wait for the message thread any more before this waits for the server threads.
        core->closing = true;
        watcher.reset();
        core->calls.closeAll();
        core->events.close();
        listener->leave();
        // A client that has stopped in the middle of a request keeps its thread until the time for that is
        // over. The thread needs nothing of this object, so the app need not wait for it.
        if (ended.wait_for(1s) == std::future_status::ready) thread.join();
        else thread.detach();
        listener->removeOwnFile();
    }

    const CorePtr core;
    std::shared_ptr<Listener> listener;
    std::unique_ptr<Watcher> watcher;       // message thread
    std::future<void> ended;
    std::thread thread;
};

ApiServer::ApiServer(Session& session, int port) : impl_(std::make_unique<Impl>(*this, session, port)) {}
ApiServer::~ApiServer() = default;

bool ApiServer::isRunning() const noexcept { return impl_->listener->current().running; }
int ApiServer::port() const noexcept { return impl_->listener->current().port; }
std::string ApiServer::url() const {
    const int port = impl_->listener->current().port;
    return port == 0 ? std::string() : "http://127.0.0.1:" + std::to_string(port) + "/mcp";
}
std::string ApiServer::error() const { return impl_->listener->current().error; }
std::string ApiServer::notice() const { return impl_->listener->current().notice; }
std::string ApiServer::token() const { return impl_->core->token; }
std::vector<ApiClient> ApiServer::clients() const { return impl_->core->clients.recent(nowSeconds()); }

}  // namespace bitlody
