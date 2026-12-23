#pragma once
// What all server threads share, how they get a command to run on the message thread, and how its answer
// gets back to the client. Everything here lives as long as somebody holds the shared pointer: a request or
// a callback can end later than the server object.
#include "api/Session.h"
#include "api/server/Call.h"
#include "api/server/Catalog.h"
#include "api/server/Clients.h"
#include "api/server/Events.h"
#include "api/server/Http.h"

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace bitlody::server {

struct Core {
    explicit Core(Session& s);

    Session* const session;                 // message thread only, and only while `closing` is false
    std::atomic<bool> closing{false};
    std::atomic<int> port{0};
    const Catalog catalog;
    const std::string instance;             // tells this start of the program from all others
    std::string token;                      // set before the first request
    std::chrono::milliseconds patience;     // how long an AI waits for an answer; setting "server.patience", in seconds
    CallList calls;
    ClientTable clients;
    EventHub events;
    std::function<void(EventStream&)> greet;    // sends the present state to a new listener; message thread
};
using CorePtr = std::shared_ptr<Core>;

struct Request {
    std::string client;                     // its name in the activity list and the history
    std::string command;
    Json params;
    std::string key;                        // finds the call when the client wants to cancel it; may be empty
    std::function<Json(const CommandResult&)> render;       // makes the answer, on the thread that waits for the call
};
// Runs a command for a client on the message thread. When nobody waits for the call any more, the result is
// kept for "activity_result".
void startCommand(const CorePtr& core, const std::shared_ptr<Call>& call, Request request);

// Sends `report()` calls of the command as messages: at most five a second and only when the value rises.
void sendProgress(const std::shared_ptr<Call>& call, std::function<Json(double percent, const std::string& text)> message);

struct Waiting {
    std::shared_ptr<Call> call;
    bool hangUpStops = false;               // a closed connection means that the command should stop
    std::optional<std::chrono::milliseconds> patience;
    std::function<Json()> stillRunning;     // the answer when patience is over
};
// Waits for the answer: plain JSON when it comes at once, otherwise a stream of events with the answer as
// the last one, if the client understands that.
HttpAnswer waitFor(const HttpRequest& request, Waiting waiting);

}  // namespace bitlody::server
