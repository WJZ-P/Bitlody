#pragma once
// Any server that speaks the "chat completions" protocol: OpenAI, OpenRouter, DeepSeek and many more, and models
// on this computer through Ollama ("http://localhost:11434/v1") or LM Studio ("http://localhost:1234/v1").
#include "assistant/Chat.h"
#include "assistant/HttpCall.h"
#include "assistant/Sse.h"

#include <juce_events/juce_events.h>

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace bitlody::assistant {

// Translates a conversation. Pictures go into a message of their own, because answers of tools can only be text.
Json openAiMessages(const std::string& system, const Json& messages, bool pictures);

Error openAiError(int status, const std::string& body);

class OpenAiProvider final : public Provider, private juce::Timer {
public:
    // `address` up to and including "/v1". The key may be empty for servers that need none.
    OpenAiProvider(std::string address, std::string key) : address_(std::move(address)), key_(std::move(key)) {}
    ~OpenAiProvider() override { stop(); }
    void start(ModelRequest request, ModelEvents events) override;
    void stop() override;
    Json bodyOf(const ModelRequest& request) const;
    double patience = 1.5;                  // seconds before the first repetition

private:
    struct Call { std::string id, name, arguments; };
    void send();
    void add(const Json& chunk);
    void ended();
    void finish(Result<ModelReply> result);
    void timerCallback() override;

    const std::string address_, key_;
    ModelRequest request_;
    ModelEvents events_;
    std::unique_ptr<HttpCall> call_;
    HttpHead head_;
    std::string body_;
    SseParser parser_;
    std::string text_, stop_, model_;
    std::map<int, Call> calls_;
    Usage usage_;
    std::string problem_;                   // an error in the middle of the stream
    bool ended_ = false;                    // "[DONE]" or a reason to stop has come
    bool pictures_ = true;                  // until the server refuses them
    int attempts_ = 0;
};

// The names of the models a server has, to choose from.
std::unique_ptr<HttpCall> listOpenAiModels(const std::string& address, const std::string& key, std::function<void(Result<std::vector<std::string>>)> done);

}  // namespace bitlody::assistant
