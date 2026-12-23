#pragma once
// A model whose answers are written down beforehand, for tests of the assistant and of the AI panel.
#include "assistant/Assistant.h"
#include "support/Patience.h"

#include <juce_events/juce_events.h>

#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::assistant {

struct Script {
    struct Answer {
        std::vector<std::string> text;      // comes in these pieces
        std::vector<ToolCall> calls;
        std::string thought;
        ModelReply::Stop stop = ModelReply::Stop::done;     // with calls it is always `tools`
        std::optional<Error> error;
        bool hangs = false;                 // says its text and then nothing more
        Usage usage{1000, 0, 0, 100};
    };
    std::deque<Answer> answers;
    std::vector<ModelRequest> requests;     // what it was asked
    bool agent = false;                     // runs the calls itself, as Claude Code does
    int stops = 0;

    Answer& say(std::string text) {
        Answer a;
        a.text.push_back(std::move(text));
        answers.push_back(std::move(a));
        return answers.back();
    }
    Answer& call(const std::string& name, Json input) {
        Answer a;
        a.calls.push_back({"call_" + std::to_string(++calls_), name, std::move(input), {}});
        answers.push_back(std::move(a));
        return answers.back();
    }
    Answer& fail(const std::string& code, const std::string& message = "no") {
        Answer a;
        a.error = makeError(code, message);
        answers.push_back(std::move(a));
        return answers.back();
    }

private:
    int calls_ = 0;
};

class FakeProvider final : public Provider {
public:
    explicit FakeProvider(std::shared_ptr<Script> script) : script_(std::move(script)) {}
    ~FakeProvider() override { stop(); }
    bool isAgent() const override { return script_->agent; }

    void start(ModelRequest request, ModelEvents events) override {
        alive_ = std::make_shared<bool>(true);
        events_ = std::move(events);
        script_->requests.push_back(std::move(request));
        Script::Answer a;
        if (script_->answers.empty()) a.text = {"(nothing left to say)"};
        else {
            a = std::move(script_->answers.front());
            script_->answers.pop_front();
        }
        const auto answer = std::make_shared<Script::Answer>(std::move(a));
        later([this, answer] {
            if (answer->error) {
                events_.onDone(*answer->error);
                return;
            }
            if (!answer->thought.empty()) events_.onThought(answer->thought);
            for (const auto& piece : answer->text) events_.onText(piece);
            if (!answer->text.empty()) events_.onTextEnds();
            if (answer->hangs) return;
            for (const auto& c : answer->calls) events_.onCall(c.name);
            if (script_->agent && !answer->calls.empty()) runNext(answer, 0);
            else finish(*answer);
        });
    }
    void stop() override {
        if (alive_) ++script_->stops;
        alive_.reset();
    }

private:
    void later(std::function<void()> fn) {
        juce::MessageManager::callAsync([alive = std::weak_ptr<bool>(alive_), fn = std::move(fn)] {
            if (alive.lock()) fn();
        });
    }
    void runNext(const std::shared_ptr<Script::Answer>& answer, std::size_t index) {
        if (index == answer->calls.size()) {
            answer->calls.clear();
            finish(*answer);
            return;
        }
        script_->requests.back().runTool(answer->calls[index], [this, answer, index, alive = std::weak_ptr<bool>(alive_)](const ToolAnswer& a) {
            if (!alive.lock()) return;
            answers.push_back(a);
            later([this, answer, index] { runNext(answer, index + 1); });
        });
    }
    void finish(const Script::Answer& a) {
        ModelReply r;
        std::string text;
        for (const auto& piece : a.text) text += piece;
        if (!text.empty()) r.content.push_back({{"type", "text"}, {"text", text}});
        for (const auto& c : a.calls) r.content.push_back({{"type", "tool_use"}, {"id", c.id}, {"name", c.name}, {"input", c.input}});
        r.stop = a.calls.empty() ? a.stop : ModelReply::Stop::tools;
        r.usage = a.usage;
        r.model = "claude-opus-5-6";
        r.session = "session-1";
        alive_.reset();
        const auto done = events_.onDone;
        done(std::move(r));
    }

public:
    std::vector<ToolAnswer> answers;        // to the calls of an agent

private:
    std::shared_ptr<Script> script_;
    std::shared_ptr<bool> alive_;
    ModelEvents events_;
};

inline AssistantOptions withScript(const std::shared_ptr<Script>& script) {
    AssistantOptions o;
    o.secrets = memorySecrets();
    o.makeProvider = [script] { return std::make_unique<FakeProvider>(script); };
    o.findProgram = [](const std::function<bool()>&) { return ClaudeProgram(); };
    return o;
}

// Lets messages and timers run until something is true.
inline bool waitUntil(const std::function<bool()>& there, int milliseconds = 8000) {
    const auto end = juce::Time::getMillisecondCounter() + static_cast<juce::uint32>(milliseconds * bitlody::testing::slowness());
    while (!there() && juce::Time::getMillisecondCounter() < end) juce::MessageManager::getInstance()->runDispatchLoopUntil(5);
    return there();
}

}  // namespace bitlody::assistant
