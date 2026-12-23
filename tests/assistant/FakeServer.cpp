// httplib has to come before windows.h, so it stays the first one here.
#include <httplib.h>

#include "assistant/FakeServer.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <deque>
#include <mutex>
#include <thread>

namespace bitlody::assistant {

struct FakeServer::Impl {
    httplib::Server server;
    std::thread thread;
    int port = 0;
    std::atomic<bool> closing{false};
    mutable std::mutex mutex;
    std::deque<Reply> replies;
    std::vector<Asked> asked;
    std::function<Reply(const Asked&)> decide;

    void answer(const httplib::Request& request, httplib::Response& response) {
        Reply r;
        {
            const std::lock_guard<std::mutex> lock(mutex);
            Asked a{request.method, request.path, request.body, {}};
            for (const auto& [name, value] : request.headers) a.headers.emplace_back(name, value);
            if (decide) r = decide(a);
            else if (!replies.empty()) r = replies.front();
            if (replies.size() > 1) replies.pop_front();
            asked.push_back(std::move(a));
        }
        response.status = r.status;
        for (const auto& [name, value] : r.headers) response.set_header(name, value);
        const auto sent = std::make_shared<std::size_t>(0);
        response.set_chunked_content_provider(r.type, [this, r, sent](std::size_t, httplib::DataSink& sink) {
            static constexpr std::size_t kPiece = 37;           // cuts events, lines and characters anywhere
            if (*sent < r.body.size()) {
                const std::size_t n = std::min(kPiece, r.body.size() - *sent);
                const bool written = sink.write(r.body.data() + *sent, n);
                *sent += n;
                return written;
            }
            if (r.breaks) return false;
            if (r.hangs && !closing) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                return sink.is_writable();
            }
            sink.done();
            return true;
        });
    }
};

FakeServer::FakeServer() : impl_(std::make_unique<Impl>()) {
    const auto handler = [this](const httplib::Request& q, httplib::Response& r) { impl_->answer(q, r); };
    impl_->server.Get(".*", handler);
    impl_->server.Post(".*", handler);
    impl_->port = impl_->server.bind_to_any_port("127.0.0.1");
    impl_->thread = std::thread([this] { impl_->server.listen_after_bind(); });
    impl_->server.wait_until_ready();
}

FakeServer::~FakeServer() {
    impl_->closing = true;
    impl_->server.stop();
    impl_->thread.join();
}

std::string FakeServer::address() const { return "http://127.0.0.1:" + std::to_string(impl_->port); }

void FakeServer::then(Reply reply) {
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->replies.push_back(std::move(reply));
}

void FakeServer::always(std::function<Reply(const Asked&)> fn) {
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->decide = std::move(fn);
}

std::vector<FakeServer::Asked> FakeServer::asked() const {
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->asked;
}

std::string FakeServer::Asked::header(const std::string& name) const {
    for (const auto& [key, value] : headers)
        if (std::equal(key.begin(), key.end(), name.begin(), name.end(), [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); })) return value;
    return {};
}

std::string claudeEvents(const std::vector<Json>& events) {
    std::string out;
    for (const auto& e : events) out += "event: " + e.at("type").get<std::string>() + "\ndata: " + e.dump() + "\n\n";
    return out;
}

std::string openAiEvents(const std::vector<Json>& chunks) {
    std::string out;
    for (const auto& c : chunks) out += "data: " + c.dump() + "\n\n";
    return out + "data: [DONE]\n\n";
}

Json claudeStart(const std::string& model) {
    return {{"type", "message_start"}, {"message", {{"id", "msg_1"}, {"model", model}, {"content", Json::array()}, {"usage", {{"input_tokens", 12}, {"cache_read_input_tokens", 3000}, {"cache_creation_input_tokens", 40}, {"output_tokens", 1}}}}}};
}

std::vector<Json> claudeText(int index, const std::vector<std::string>& pieces) {
    std::vector<Json> out;
    out.push_back({{"type", "content_block_start"}, {"index", index}, {"content_block", {{"type", "text"}, {"text", ""}}}});
    for (const auto& p : pieces) out.push_back({{"type", "content_block_delta"}, {"index", index}, {"delta", {{"type", "text_delta"}, {"text", p}}}});
    out.push_back({{"type", "content_block_stop"}, {"index", index}});
    return out;
}

std::vector<Json> claudeCall(int index, const std::string& id, const std::string& name, const std::vector<std::string>& pieces) {
    std::vector<Json> out;
    out.push_back({{"type", "content_block_start"}, {"index", index}, {"content_block", {{"type", "tool_use"}, {"id", id}, {"name", name}, {"input", Json::object()}}}});
    for (const auto& p : pieces) out.push_back({{"type", "content_block_delta"}, {"index", index}, {"delta", {{"type", "input_json_delta"}, {"partial_json", p}}}});
    out.push_back({{"type", "content_block_stop"}, {"index", index}});
    return out;
}

std::vector<Json> claudeEnd(const std::string& reason) {
    std::vector<Json> out;
    out.push_back({{"type", "message_delta"}, {"delta", {{"stop_reason", reason}}}, {"usage", {{"output_tokens", 77}}}});
    out.push_back({{"type", "message_stop"}});
    return out;
}

}  // namespace bitlody::assistant
