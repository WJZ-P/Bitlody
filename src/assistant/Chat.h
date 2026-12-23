#pragma once
// The words that the assistant and the providers of language models share.
//
// Messages are kept in the form of the Claude API: {"role": "user" | "assistant", "content": [blocks]} with blocks of
// the types "text", "image", "tool_use", "tool_result" and what a model adds for itself ("thinking"). A list of
// messages only ever grows at its end: that keeps the prompt cache warm, and models refuse their own thinking when
// something before it has changed. Providers with another protocol translate it when they send it.
#include "assistant/Text.h"
#include "core/Json.h"
#include "core/Result.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>

namespace bitlody::assistant {

struct Usage {
    std::int64_t input = 0;                 // tokens that were neither read from nor written to the cache
    std::int64_t cacheRead = 0, cacheWrite = 0;
    std::int64_t output = 0;

    std::int64_t total() const noexcept { return input + cacheRead + cacheWrite + output; }
    Usage& operator+=(const Usage& o) noexcept {
        input += o.input;
        cacheRead += o.cacheRead;
        cacheWrite += o.cacheWrite;
        output += o.output;
        return *this;
    }
};

struct ToolCall {
    std::string id, name;
    Json input = Json::object();
    std::string unreadable;                 // what came instead, when the model has not written valid JSON
};

struct ToolAnswer {
    Json content = Json::array();           // blocks of the types "text" and "image"
    bool failed = false;

    static ToolAnswer of(const std::string& text, bool isFailure = false) {
        ToolAnswer a;
        a.content.push_back({{"type", "text"}, {"text", text}});
        a.failed = isFailure;
        return a;
    }
};
using ToolDone = std::function<void(ToolAnswer)>;

struct ModelRequest {
    std::string model, effort;              // effort: "low" "medium" "high"; empty = leave it to the model
    std::string system;
    Json tools = Json::array();             // {"name", "description", "input_schema"}, always in the same order
    Json messages = Json::array();
    // For providers that remember the conversation and run the tools themselves:
    std::string session;                    // ModelReply::session of the last turn; empty = a new conversation
    std::size_t heard = 0;                  // how many of the messages that session knows already
    std::function<void(ToolCall, ToolDone)> runTool;        // message thread
};

struct ModelReply {
    enum class Stop {
        done,
        tools,                              // wants the calls in `content` to be run
        length,                             // the longest possible answer was not enough
        full,                               // the conversation has become too long for the model
        refused,                            // `why` may say more
        paused                              // send the same conversation again to go on
    };
    Json content = Json::array();           // blocks for the history
    Stop stop = Stop::done;
    std::string why;
    Usage usage;
    std::string model;                      // the one that has answered; may be another than was asked
    double dollars = -1.0;                  // when the provider says so itself; negative: work it out from the usage
    bool included = false;                  // part of a subscription: costs nothing extra
    std::string session;
    bool thinkingRejected = false;          // the thinking of earlier turns must not be sent any more
};

// Codes of errors, so that the interface can say what to do about them:
//   no_key  bad_key  no_credit  not_allowed  no_model  too_long  limit  busy  offline  timeout  bad_request
//   not_signed_in  no_program  old_program  failed
// `message` is what the server or the program said; it may be in any language.

// What happens while an answer is being made. All on the message thread, and nothing after Provider::stop().
struct ModelEvents {
    std::function<void(const std::string&)> onText;         // the next piece of the answer
    std::function<void()> onTextEnds;                       // a paragraph of its own begins with the next piece
    std::function<void(const std::string&)> onThought;      // the next piece of what the model says about its thinking
    std::function<void(const std::string& tool)> onCall;    // it begins to write a call, which can take a while
    std::function<void(double seconds, const Error&)> onRetry;      // asks again after a while; what has come of this answer is void
    std::function<void(Result<ModelReply>)> onDone;         // last
};

// Somebody who answers. One request at a time.
class Provider {
public:
    virtual ~Provider() = default;          // stops
    virtual void start(ModelRequest request, ModelEvents events) = 0;
    virtual void stop() = 0;
    // Runs the tools itself through ModelRequest::runTool, and remembers the conversation.
    virtual bool isAgent() const { return false; }
};

}  // namespace bitlody::assistant
