#include "api/server/Events.h"

#include "api/server/Http.h"
#include "api/server/Text.h"

#include <algorithm>

namespace bitlody::server {

bool EventStream::wants(const std::string& type) const { return types_.empty() || std::find(types_.begin(), types_.end(), type) != types_.end(); }

void EventStream::push(const std::string& type, const std::string& text) {
    if (!wants(type)) return;
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (closed_) return;
        if (waiting_.size() >= kMost) waiting_.pop_front();
        waiting_.push_back(text);
    }
    changed_.notify_all();
}

void EventStream::close() {
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        closed_ = true;
    }
    changed_.notify_all();
}

bool EventStream::take(std::string& out, std::chrono::milliseconds longest) {
    std::unique_lock<std::mutex> lock(mutex_);
    changed_.wait_for(lock, longest, [&] { return closed_ || !waiting_.empty(); });
    for (const auto& text : waiting_) out += text;
    waiting_.clear();
    return !closed_;
}

std::shared_ptr<EventStream> EventHub::open(std::vector<std::string> types) {
    const std::lock_guard<std::mutex> lock(mutex_);
    streams_.erase(std::remove_if(streams_.begin(), streams_.end(), [](const auto& s) { return s.expired(); }), streams_.end());
    if (closed_ || streams_.size() >= kMostStreams) return nullptr;
    auto stream = std::make_shared<EventStream>(std::move(types));
    streams_.push_back(stream);
    return stream;
}

void EventHub::publish(const std::string& type, const Json& data) {
    const std::string text = streamEvent(dump(data), type);
    const std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& weak : streams_)
        if (const auto stream = weak.lock()) stream->push(type, text);
}

bool EventHub::isWanted(const std::string& type) const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return std::any_of(streams_.begin(), streams_.end(), [&](const auto& weak) {
        const auto stream = weak.lock();
        return stream && stream->wants(type);
    });
}

void EventHub::close() {
    const std::lock_guard<std::mutex> lock(mutex_);
    closed_ = true;
    for (const auto& weak : streams_)
        if (const auto stream = weak.lock()) stream->close();
}

}  // namespace bitlody::server
