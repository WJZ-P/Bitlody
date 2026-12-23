#pragma once
// One request on its way from a server thread to the message thread and back. The server thread waits in
// take(), the message thread answers with finish(). Neither side ever waits for the other's work while it
// holds the lock, so a busy or closing app cannot deadlock with the server.
#include "api/ApiServer.h"
#include "core/Json.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::server {

class Call {
public:
    // Builds the answer. Runs on the server thread, because encoding pictures takes a while.
    using Reply = std::function<Json()>;

    // What the command itself sees of its caller.
    const std::shared_ptr<CallControl> control = std::make_shared<CallControl>();
    std::atomic<bool> started{false};       // the message thread has got to it
    Reply closing;                          // the answer when the app closes first. Set before the call is added to a CallList

    // ---- Any thread
    void notify(Json message);              // sent before the answer, in this order
    bool finish(Reply reply);               // the first one counts; false when nobody waits for it any more
    void abandon();                         // the caller has lost interest: no answer, and the command should stop
    bool abandoned() const noexcept { return abandoned_; }

    // ---- Server thread
    struct Ready {
        std::deque<Json> messages;
        std::optional<Reply> reply;
    };
    Ready take(std::chrono::milliseconds longest);      // returns as soon as there is something, or after abandon()
    // Stops waiting. False when the answer has just arrived: take() it. Afterwards finish() returns false.
    bool leave();

private:
    std::mutex mutex_;
    std::condition_variable changed_;
    std::deque<Json> messages_;
    std::optional<Reply> reply_;
    bool finished_ = false, left_ = false;
    std::atomic<bool> abandoned_{false};
};

// All calls that a server thread waits for: to end them when the app closes, and to find the one a client
// wants to cancel.
class CallList {
public:
    void add(const std::shared_ptr<Call>& call, std::string key);
    void abandon(const std::string& key);
    void closeAll();

private:
    std::mutex mutex_;
    std::vector<std::pair<std::string, std::weak_ptr<Call>>> calls_;
};

}  // namespace bitlody::server
