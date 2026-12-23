#pragma once
// Claude through the Messages API, with the user's own key.
#include "assistant/Chat.h"
#include "assistant/HttpCall.h"
#include "assistant/Sse.h"

#include <juce_events/juce_events.h>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>

namespace bitlody::assistant {

inline constexpr const char* kAnthropicAddress = "https://api.anthropic.com";

// Puts an answer together from the events of a stream.
class ClaudeReply {
public:
    explicit ClaudeReply(const ModelEvents& events) : events_(events) {}
    void add(const Json& event);
    bool isComplete() const noexcept { return complete_; }  // the end has come, nothing is missing
    bool hasContent() const noexcept { return !blocks_.empty(); }
    const Error* error() const noexcept { return error_ ? &*error_ : nullptr; }    // the server gave up in the middle
    ModelReply take();

private:
    struct Block {
        Json json;
        std::string text;                   // of text and thinking blocks, or the JSON of a call, as far as it has come
        std::string signature;
    };
    const ModelEvents& events_;
    std::map<std::int64_t, Block> blocks_;
    std::string stop_, why_, model_;
    Usage usage_;
    std::optional<Error> error_;
    bool complete_ = false;
};

// What a server answered instead of doing what was asked. `status` 0: there was no answer at all.
Error claudeError(int status, const std::string& body);

class AnthropicProvider final : public Provider, private juce::Timer {
public:
    // `address`: another one than kAnthropicAddress for a gateway that speaks the same protocol.
    AnthropicProvider(std::string key, std::string address = kAnthropicAddress);
    ~AnthropicProvider() override { stop(); }
    void start(ModelRequest request, ModelEvents events) override;
    void stop() override;

    // The body of a request, public for the tests.
    Json bodyOf(const ModelRequest& request) const;
    // Seconds before a request is repeated for the first time; tests do not want to wait.
    double patience = 1.5;

private:
    void send();
    void ended();
    bool tryAgain(const Error& error, double wait);
    void finish(Result<ModelReply> result);
    void timerCallback() override;

    const std::string key_, address_;
    const bool official_;
    ModelRequest request_;
    ModelEvents events_;
    std::unique_ptr<HttpCall> call_;
    HttpHead head_;
    std::string body_;                      // of an answer that is no stream
    SseParser parser_;
    std::unique_ptr<ClaudeReply> reply_;
    int attempts_ = 0;
    bool withoutThinking_ = false;
};

// Asks the server whether a key is good. Costs nothing.
std::unique_ptr<HttpCall> checkClaudeKey(const std::string& key, const std::string& address, std::function<void(Result<void>)> done);

}  // namespace bitlody::assistant
