#pragma once
// HTTP as the request handlers see it. They do not know cpp-httplib: that header is large, and on Windows it
// has to be included before windows.h, so only ApiServer.cpp includes it and translates.
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bitlody::server {

struct HttpRequest {
    std::string method, path, body;
    std::function<std::string(const char* name)> header;        // "" when missing
    std::function<std::string(const char* name)> query;         // "?lang=zh"; "" when missing
    std::function<bool()> gone;                                 // the client has hung up
};

struct HttpAnswer {
    using Write = std::function<bool(const std::string& text)>; // false when the client is gone

    int status = 200;
    std::string type, body;
    std::vector<std::pair<std::string, std::string>> headers;
    // Instead of `body`, for answers that take a while: called again and again until it returns false. Every
    // call has to come back within about 200 ms, or closing the app takes that long.
    std::function<bool(const Write& write)> stream;
    std::function<void()> dropped;                              // the client left before the stream had ended
};

HttpAnswer textAnswer(int status, std::string text);
HttpAnswer jsonAnswer(int status, std::string json);

// The checks every request has to pass before it is looked at. Browsers happily send requests from any web
// page to 127.0.0.1, and every program on this computer can: the first is stopped by Host and Origin, the
// second by the token. Nothing = the request may go on.
std::optional<HttpAnswer> refusal(const HttpRequest& request, const std::string& token);

bool acceptsStream(const HttpRequest& request);                 // understands server-sent events
std::string streamEvent(std::string_view data, std::string_view type = {});     // one server-sent event

}  // namespace bitlody::server
