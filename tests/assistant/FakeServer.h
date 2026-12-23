#pragma once
// A server on this computer that answers with what a test has prepared, and remembers what it was asked. Nothing in
// these tests talks to a real service. httplib stays inside the .cpp file.
#include "core/Json.h"

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::assistant {

class FakeServer {
public:
    struct Reply {
        int status = 200;
        std::string type = "text/event-stream";
        std::string body;                   // sent in small pieces
        std::vector<std::pair<std::string, std::string>> headers;
        bool hangs = false;                 // keeps the connection open after the body
        bool breaks = false;                // cuts the connection after the body
    };
    struct Asked {
        std::string method, path, body;
        std::vector<std::pair<std::string, std::string>> headers;
        std::string header(const std::string& name) const;
        Json json() const { return Json::parse(body); }
    };

    FakeServer();
    ~FakeServer();
    std::string address() const;            // "http://127.0.0.1:50123"
    void then(Reply reply);                 // the answer to the next request; the last one is repeated
    void always(std::function<Reply(const Asked&)> fn);        // decides by what is asked; runs on a thread of the server
    std::vector<Asked> asked() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Events the way the servers write them.
std::string claudeEvents(const std::vector<Json>& events);
std::string openAiEvents(const std::vector<Json>& chunks);
Json claudeStart(const std::string& model = "claude-opus-5-6");
std::vector<Json> claudeText(int index, const std::vector<std::string>& pieces);
std::vector<Json> claudeCall(int index, const std::string& id, const std::string& name, const std::vector<std::string>& pieces);
std::vector<Json> claudeEnd(const std::string& reason);

}  // namespace bitlody::assistant
