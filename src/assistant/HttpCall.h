#pragma once
// One HTTP request whose answer is read while it arrives. It works on a thread of its own and reports on the
// message thread; deleting it ends the connection, and nothing is reported any more.
//
// https goes through the network functions of the system, so the proxy and the certificates of the computer
// apply. Plain http is for models that run on this computer or next to it, and goes there directly.
#include "assistant/Background.h"

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::assistant {

using HttpHeaders = std::vector<std::pair<std::string, std::string>>;

struct HttpRequest {
    std::string method = "POST";
    std::string url;
    HttpHeaders headers;
    std::string body;                       // JSON
    int longestSilenceMs = 120000;          // gives up after this long without a byte
    enum class Route { automatic, system, direct } route = Route::automatic;
};

struct HttpHead {
    int status = 0;                         // 0: no connection
    HttpHeaders headers;
    std::string header(const std::string& name) const;      // any case; empty when missing
};

class HttpCall {
public:
    struct Listener {
        std::function<void(const HttpHead&)> onHead;        // the answer begins
        std::function<void(const std::string&)> onData;     // the next piece of it. Pieces end after an empty line, so events come whole
        std::function<void()> onEnd;                        // the last call. The body may be cut off: nobody can tell
    };
    HttpCall(HttpRequest request, Listener listener);
    ~HttpCall();
    HttpCall(const HttpCall&) = delete;
    HttpCall& operator=(const HttpCall&) = delete;

private:
    struct Transfer;
    std::shared_ptr<Transfer> transfer_;
    Background thread_;
};

}  // namespace bitlody::assistant
