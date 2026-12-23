#pragma once
// What happens in the app, for programs that follow it: GET /events. The message thread publishes, every
// connected program has its own queue, and a slow one loses old events instead of holding up the app.
#include "core/Json.h"

#include <chrono>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace bitlody::server {

class EventStream {
public:
    explicit EventStream(std::vector<std::string> types) : types_(std::move(types)) {}

    bool wants(const std::string& type) const;          // no types given = everything
    void push(const std::string& type, const std::string& text);
    void close();
    // Everything that has gathered, waiting up to `longest` for the first one. False at the end.
    bool take(std::string& out, std::chrono::milliseconds longest);

private:
    static constexpr std::size_t kMost = 500;
    const std::vector<std::string> types_;
    std::mutex mutex_;
    std::condition_variable changed_;
    std::deque<std::string> waiting_;
    bool closed_ = false;
};

class EventHub {
public:
    static constexpr std::size_t kMostStreams = 16;     // each one keeps a server thread busy

    std::shared_ptr<EventStream> open(std::vector<std::string> types);      // null when there are too many
    void publish(const std::string& type, const Json& data);
    bool isWanted(const std::string& type) const;       // somebody listens; otherwise collecting the data is wasted
    void close();

private:
    mutable std::mutex mutex_;
    std::vector<std::weak_ptr<EventStream>> streams_;
    bool closed_ = false;
};

}  // namespace bitlody::server
