// httplib has to come before windows.h, so it stays the first one here.
#include <httplib.h>

#include "cli/Http.h"

#include <algorithm>
#include <cstddef>
#include <mutex>

namespace bitlody::cli {

struct Exchange::Impl {
    std::mutex mutex;
    httplib::Client* client = nullptr;      // while run() is at work
    bool stopped = false;
};

Exchange::Exchange() : impl_(std::make_unique<Impl>()) {}
Exchange::~Exchange() = default;

void Exchange::stop() {
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->stopped = true;
    if (impl_->client) impl_->client->stop();
}

Reply Exchange::run(const server::Discovery& to, const Outgoing& what) {
    // Never through a proxy: httplib ignores HTTP_PROXY, which many programs do not for 127.0.0.1.
    httplib::Client client("127.0.0.1", to.port);
    client.set_tcp_nodelay(true);
    client.set_connection_timeout(what.connectMs / 1000, (what.connectMs % 1000) * 1000);
    client.set_read_timeout(what.readMs / 1000, (what.readMs % 1000) * 1000);
    client.set_write_timeout(10);
    // send() forgets a stop() that came before it, but it calls this in time to be told again.
    client.set_socket_options([&](socket_t) {
        bool stopped = false;
        {
            const std::lock_guard<std::mutex> lock(impl_->mutex);
            stopped = impl_->stopped;
        }
        if (stopped) client.stop();
    });

    Reply reply;
    httplib::Request q;
    q.method = what.method;
    q.path = what.path;
    q.body = what.body;
    q.set_header("Authorization", "Bearer " + to.token);
    if (!what.body.empty()) q.set_header("Content-Type", "application/json");
    for (const auto& [name, value] : what.headers) q.set_header(name, value);
    q.response_handler = [&](const httplib::Response& r) {
        reply.status = r.status;
        reply.type = r.get_header_value("Content-Type");
        reply.session = r.get_header_value("Mcp-Session-Id");
        return true;
    };
    q.content_receiver = [&](const char* data, std::size_t size, std::size_t, std::size_t) {
        reply.body.append(data, size);
        if (!what.onEvent || !reply.isStream()) return true;
        // Bitlody writes "event: <type>" at most once and "data: <one line of JSON>".
        std::size_t start = 0;
        for (std::size_t end; (end = reply.body.find("\n\n", start)) != std::string::npos; start = end + 2) {
            std::string type, content;
            for (std::size_t line = start; line < end;) {
                const std::size_t next = std::min(reply.body.find('\n', line), end);
                if (reply.body.compare(line, 7, "event: ") == 0) type = reply.body.substr(line + 7, next - line - 7);
                else if (reply.body.compare(line, 6, "data: ") == 0) content = reply.body.substr(line + 6, next - line - 6);
                line = next + 1;
            }
            if (!content.empty() && !what.onEvent(type, content)) return false;
        }
        reply.body.erase(0, start);
        return true;
    };
    {
        const std::lock_guard<std::mutex> lock(impl_->mutex);
        if (impl_->stopped) {
            reply.problem = "stopped";
            return reply;
        }
        impl_->client = &client;
    }
    httplib::Response response;
    auto error = httplib::Error::Success;
    const bool ok = client.send(q, response, error);
    {
        const std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->client = nullptr;
    }
    reply.sent = ok || (error != httplib::Error::Connection && error != httplib::Error::ConnectionTimeout);
    if (!ok) {
        reply.problem = httplib::to_string(error);
        reply.status = 0;               // whatever has come is not all of it
    }
    return reply;
}

}  // namespace bitlody::cli
