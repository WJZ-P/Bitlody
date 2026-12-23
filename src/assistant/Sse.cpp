#include "assistant/Sse.h"

#include <utility>

namespace bitlody::assistant {

void SseParser::feed(std::string_view bytes, const std::function<void(const SseEvent&)>& found) {
    for (const char c : bytes) {
        if (c == '\n' && std::exchange(afterCr_, false)) continue;
        afterCr_ = c == '\r';
        if (c != '\n' && c != '\r') {
            rest_ += c;
            continue;
        }
        const std::string complete = std::exchange(rest_, {});
        line(complete, found);
    }
}

void SseParser::line(std::string_view text, const std::function<void(const SseEvent&)>& found) {
    if (text.empty()) {                     // the end of an event
        const SseEvent event = std::exchange(event_, {});
        if (std::exchange(hasData_, false)) found(event);
        return;
    }
    const auto colon = text.find(':');
    if (colon == 0) return;                 // a comment that keeps the connection alive
    const std::string_view field = text.substr(0, colon);
    std::string_view value = colon == std::string_view::npos ? std::string_view() : text.substr(colon + 1);
    if (!value.empty() && value.front() == ' ') value.remove_prefix(1);
    if (field == "event") {
        event_.name = std::string(value);
    } else if (field == "data") {
        if (hasData_) event_.data += '\n';
        event_.data += value;
        hasData_ = true;
    }
}

}  // namespace bitlody::assistant
