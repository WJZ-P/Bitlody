#pragma once
// Claude Code, the program that many people have installed already: it brings its own account, so no key is needed.
// It runs without a window for one turn, reaches the tools of Bitlody through ToolEndpoint and nothing else on the
// computer, and remembers the conversation itself.
#include "assistant/Chat.h"
#include "assistant/ClaudeProgram.h"
#include "assistant/ToolEndpoint.h"

#include <juce_core/juce_core.h>

#include <memory>
#include <string>
#include <vector>

namespace bitlody::assistant {

class ClaudeCodeProvider final : public Provider {
public:
    // `folder`: where it works and where the files for one turn are kept.
    ClaudeCodeProvider(ClaudeProgram program, juce::File folder) : program_(std::move(program)), folder_(std::move(folder)) {}
    ~ClaudeCodeProvider() override { stop(); }
    // Only the last message of the request is sent, and in short what this session has not heard before.
    void start(ModelRequest request, ModelEvents events) override;
    void stop() override;
    bool isAgent() const override { return true; }

    // The files that hold what it is told besides the request.
    struct Files { juce::File tools, settings, system; };
    static std::vector<std::string> argumentsFor(const ModelRequest& request, const std::string& newSession, const Files& files);
    static std::string promptFor(const ModelRequest& request);

private:
    void line(const std::string& text);
    void ended(int exitCode, const std::string& errors);
    void finish(Result<ModelReply> result);
    void clearFiles();

    const ClaudeProgram program_;
    const juce::File folder_;
    ModelRequest request_;
    ModelEvents events_;
    std::unique_ptr<ToolEndpoint> endpoint_;
    std::unique_ptr<ChildProgram> child_;
    std::vector<juce::File> files_;
    ModelReply reply_;
    bool withKey_ = false, finished_ = false, streaming_ = false;
};

}  // namespace bitlody::assistant
