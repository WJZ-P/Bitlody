#include "api/server/Call.h"

#include <algorithm>

namespace bitlody::server {

void Call::notify(Json message) {
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (finished_ || left_) return;
        messages_.push_back(std::move(message));
    }
    changed_.notify_all();
}

bool Call::finish(Reply reply) {
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (left_) return false;
        if (finished_) return true;
        finished_ = true;
        reply_ = std::move(reply);
    }
    changed_.notify_all();
    return true;
}

void Call::abandon() {
    {
        const std::lock_guard<std::mutex> lock(mutex_);     // not between the check and the wait in take()
        abandoned_ = true;
        control->cancelled = true;
    }
    changed_.notify_all();
}

Call::Ready Call::take(std::chrono::milliseconds longest) {
    Ready ready;
    std::unique_lock<std::mutex> lock(mutex_);
    changed_.wait_for(lock, longest, [&] { return reply_.has_value() || !messages_.empty() || abandoned_; });
    ready.messages.swap(messages_);
    ready.reply.swap(reply_);
    return ready;
}

bool Call::leave() {
    const std::lock_guard<std::mutex> lock(mutex_);
    if (reply_) return false;
    left_ = true;
    return true;
}

void CallList::add(const std::shared_ptr<Call>& call, std::string key) {
    const std::lock_guard<std::mutex> lock(mutex_);
    calls_.erase(std::remove_if(calls_.begin(), calls_.end(), [](const auto& c) { return c.second.expired(); }), calls_.end());
    calls_.emplace_back(std::move(key), call);
}

void CallList::abandon(const std::string& key) {
    std::vector<std::shared_ptr<Call>> found;
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& [k, weak] : calls_)
            if (k == key)
                if (auto call = weak.lock()) found.push_back(std::move(call));
    }
    for (const auto& call : found) call->abandon();
}

void CallList::closeAll() {
    std::vector<std::shared_ptr<Call>> live;
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& [k, weak] : calls_)
            if (auto call = weak.lock()) live.push_back(std::move(call));
    }
    for (const auto& call : live) {
        call->control->cancelled = true;        // a command that still runs may stop
        call->finish(call->closing);
    }
}

}  // namespace bitlody::server
