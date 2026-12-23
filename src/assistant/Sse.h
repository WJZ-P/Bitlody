#pragma once
// Takes a stream of server-sent events apart: "event: ping\ndata: {...}\n\n".
#include <functional>
#include <string>
#include <string_view>

namespace bitlody::assistant {

struct SseEvent {
    std::string name;                       // often empty; then the data says what it is
    std::string data;
};

class SseParser {
public:
    // The bytes may be cut anywhere. Calls `found` for every event that is complete now.
    void feed(std::string_view bytes, const std::function<void(const SseEvent&)>& found);

private:
    void line(std::string_view text, const std::function<void(const SseEvent&)>& found);
    std::string rest_;                      // the line that has not ended yet
    SseEvent event_;
    bool hasData_ = false;
    bool afterCr_ = false;                  // "\r\n" is one end of a line, also when it comes in two pieces
};

}  // namespace bitlody::assistant
