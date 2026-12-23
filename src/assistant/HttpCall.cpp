// httplib has to come before windows.h, so it stays the first one here.
#include <httplib.h>

#include "assistant/HttpCall.h"

#include "assistant/Text.h"

#include <chrono>
#include <condition_variable>
#include <mutex>

namespace bitlody::assistant {

std::string HttpHead::header(const std::string& name) const {
    const std::string wanted = lowerCase(name);
    for (const auto& [key, value] : headers)
        if (lowerCase(key) == wanted) return value;
    return {};
}

namespace {

// Collects bytes and hands them on whenever an event is complete.
class Pieces {
public:
    explicit Pieces(std::function<void(std::string)> send) : send_(std::move(send)) {}
    ~Pieces() { flush(); }
    void add(char c) {
        if (c != '\r') {
            const bool emptyLine = c == '\n' && lineStart_;
            lineStart_ = c == '\n';
            text_ += c;
            if (emptyLine || text_.size() >= kLargest) flush();
        }
    }

private:
    void flush() {
        if (!text_.empty()) send_(std::exchange(text_, {}));
    }
    static constexpr std::size_t kLargest = 16384;
    std::function<void(std::string)> send_;
    std::string text_;
    bool lineStart_ = true;
};

struct Address {
    std::string origin, path;               // "http://127.0.0.1:11434", "/v1/models?limit=5"
};
Address split(const std::string& url) {
    const auto host = url.find("://");
    const auto path = url.find('/', host == std::string::npos ? 0 : host + 3);
    return path == std::string::npos ? Address{url, "/"} : Address{url.substr(0, path), url.substr(path)};
}

}  // namespace

// What the thread and the owner share: the owner has to reach the connection to end it.
struct HttpCall::Transfer : std::enable_shared_from_this<HttpCall::Transfer> {
    HttpRequest request;
    Listener listener;                      // message thread only
    std::mutex mutex;
    std::unique_ptr<juce::WebInputStream> stream;
    std::unique_ptr<httplib::Client> client;
    std::condition_variable over;
    bool stopped = false, ended = false;

    // Repeats itself, because a client that is told to stop just before it starts forgets about it.
    void stop() {
        std::unique_lock<std::mutex> lock(mutex);
        stopped = true;
        while (!ended) {
            if (stream) stream->cancel();
            if (client) client->stop();
            over.wait_for(lock, std::chrono::milliseconds(20));
        }
    }

    void run(const Background& thread) {
        const bool direct = request.route == HttpRequest::Route::direct || (request.route == HttpRequest::Route::automatic && startsWith(lowerCase(request.url), "http://"));
        // The listener may delete the call, so what it is a part of has to live until it returns.
        const auto self = shared_from_this();
        HttpHead head;
        const auto begins = [&] { thread.post([self, head] { if (self->listener.onHead) self->listener.onHead(head); }); };
        {
            Pieces pieces([&](std::string piece) { thread.post([self, piece = std::move(piece)] { if (self->listener.onData) self->listener.onData(piece); }); });
            if (direct) askDirectly(head, begins, pieces);
            else askSystem(head, begins, pieces);
        }
        if (head.status == 0) begins();
        thread.post([self] { if (self->listener.onEnd) self->listener.onEnd(); });
        const std::lock_guard<std::mutex> lock(mutex);
        ended = true;
        over.notify_all();
    }

    void askSystem(HttpHead& head, const std::function<void()>& begins, Pieces& pieces) {
        juce::URL url(toJuce(request.url));
        if (request.method != "GET") url = url.withPOSTData(juce::MemoryBlock(request.body.data(), request.body.size()));
        juce::String headers;
        for (const auto& [name, value] : request.headers) headers << toJuce(name + ": " + value) << "\r\n";
        {
            const std::lock_guard<std::mutex> lock(mutex);
            if (stopped) return;
            stream = std::make_unique<juce::WebInputStream>(url, false);
        }
        stream->withExtraHeaders(headers).withCustomRequestCommand(toJuce(request.method)).withConnectionTimeout(request.longestSilenceMs);
        if (!stream->connect(nullptr) || stream->isError()) return;
        head.status = stream->getStatusCode();
        const auto names = stream->getResponseHeaders();
        for (const auto& name : names.getAllKeys()) head.headers.emplace_back(fromJuce(name), fromJuce(names[name]));
        if (head.status == 0) return;
        begins();
        // One byte at a time: a larger read returns only when it is completely filled, so events would come late.
        char c = 0;
        while (stream->read(&c, 1) == 1) pieces.add(c);
    }

    void askDirectly(HttpHead& head, const std::function<void()>& begins, Pieces& pieces) {
        const Address address = split(request.url);
        {
            const std::lock_guard<std::mutex> lock(mutex);
            if (stopped) return;
            client = std::make_unique<httplib::Client>(address.origin);
        }
        if (!client->is_valid()) return;
        const auto silence = std::chrono::milliseconds(request.longestSilenceMs);
        client->set_connection_timeout(std::chrono::seconds(10));
        client->set_read_timeout(silence);
        client->set_write_timeout(silence);
        httplib::Request q;
        q.method = request.method;
        q.path = address.path;
        for (const auto& [name, value] : request.headers) q.headers.emplace(name, value);
        q.body = request.body;
        q.response_handler = [&](const httplib::Response& r) {
            head.status = r.status;
            for (const auto& [name, value] : r.headers) head.headers.emplace_back(name, value);
            begins();
            return true;
        };
        q.content_receiver = [&](const char* data, std::size_t length, std::size_t, std::size_t) {
            for (std::size_t i = 0; i < length; ++i) pieces.add(data[i]);
            return true;
        };
        httplib::Response response;
        auto error = httplib::Error::Success;
        client->send(q, response, error);
    }
};

HttpCall::HttpCall(HttpRequest request, Listener listener) : transfer_(std::make_shared<Transfer>()) {
    transfer_->request = std::move(request);
    transfer_->listener = std::move(listener);
    thread_.start([transfer = transfer_](const Background& me) { transfer->run(me); }, [transfer = transfer_] { transfer->stop(); });
}

HttpCall::~HttpCall() = default;

}  // namespace bitlody::assistant
