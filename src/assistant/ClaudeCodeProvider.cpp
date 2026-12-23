#include "assistant/ClaudeCodeProvider.h"

#include "api/server/Discovery.h"

#include <algorithm>
#include <utility>

namespace bitlody::assistant {

namespace {

const std::string kPrefix = std::string("mcp__") + ToolEndpoint::kName + "__";

std::string newSessionId() { return fromJuce(juce::Uuid().toDashedString()); }

// Bitlody must be reachable even when everything else goes through a proxy.
std::string withoutProxyForThisComputer() {
    std::string list = fromJuce(juce::SystemStats::getEnvironmentVariable("NO_PROXY", {}));
    if (list.find("127.0.0.1") == std::string::npos) list += (list.empty() ? "" : ",") + std::string("127.0.0.1,localhost");
    return list;
}

std::string textIn(const Json& message) {
    std::string text;
    for (const auto& block : memberOf(message, "content"))
        if (textOf(block, "type") == "text") text += (text.empty() ? "" : "\n\n") + textOf(block, "text");
    return text;
}

// What the program says instead of an answer, sorted into the usual codes.
Error problemIn(const std::string& text, int status) {
    const std::string lower = lowerCase(text);
    const auto has = [&](const char* part) { return lower.find(part) != std::string::npos; };
    const std::string message = text.empty() ? "Claude Code has ended without an answer." : firstLine(text, 600);
    if (has("/login") || has("not logged in") || has("oauth token has expired") || status == 401) return makeError("not_signed_in", message);
    if (status == 402 || has("credit balance")) return makeError("no_credit", message);
    if (status == 429 || has("usage limit") || has("limit reached") || has("hit your limit")) return makeError("limit", message);
    if (status == 404) return makeError("no_model", message);
    if (status == 529 || status >= 500) return makeError("busy", message);
    if (has("prompt is too long")) return makeError("too_long", message);
    if (has("unknown option")) return makeError("old_program", message);
    if (has("connection error") || has("unable to connect") || has("enotfound") || has("econnrefused")) return makeError("offline", message);
    return makeError("failed", message);
}

}  // namespace

std::vector<std::string> ClaudeCodeProvider::argumentsFor(const ModelRequest& r, const std::string& newSession, const Files& files) {
    std::vector<std::string> a = {"-p", "--output-format", "stream-json", "--verbose", "--include-partial-messages",
                                  // Only the tools of Bitlody: no terminal, no files, no servers that are set up for other work.
                                  "--tools", "", "--mcp-config", fromJuce(files.tools.getFullPathName()), "--strict-mcp-config", "--allowedTools", std::string("mcp__") + ToolEndpoint::kName,
                                  "--disable-slash-commands", "--settings", fromJuce(files.settings.getFullPathName()), "--system-prompt-file", fromJuce(files.system.getFullPathName())};
    if (!r.model.empty()) a.insert(a.end(), {"--model", r.model});
    if (!r.effort.empty()) a.insert(a.end(), {"--effort", r.effort});
    if (r.session.empty()) a.insert(a.end(), {"--session-id", newSession});
    else a.insert(a.end(), {"--resume", r.session});
    return a;
}

std::string ClaudeCodeProvider::promptFor(const ModelRequest& r) {
    if (r.messages.empty()) return {};
    const std::string wish = textIn(r.messages.back());
    // What was said to somebody else, for example before the user has chosen Claude Code.
    static constexpr std::size_t kMost = 12000;
    std::string before;
    for (std::size_t i = r.messages.size() - 1; i-- > std::min(r.heard, r.messages.size() - 1);) {
        const std::string text = textIn(r.messages[i]);
        if (text.empty()) continue;
        const std::string part = (textOf(r.messages[i], "role") == "user" ? "User: " : "You: ") + text + "\n\n";
        if (before.size() + part.size() > kMost) break;
        before = part + before;
    }
    return before.empty() ? wish : "<earlier_in_this_conversation>\n" + before + "</earlier_in_this_conversation>\n\n" + wish;
}

void ClaudeCodeProvider::start(ModelRequest request, ModelEvents events) {
    stop();
    request_ = std::move(request);
    events_ = std::move(events);
    reply_ = {};
    reply_.session = request_.session.empty() ? newSessionId() : request_.session;
    withKey_ = finished_ = streaming_ = false;

    endpoint_ = std::make_unique<ToolEndpoint>(request_.tools, request_.runTool);
    const std::string name = "turn-" + randomHex(6);
    const auto file = [&](const char* ending) { return folder_.getChildFile(toJuce(name + ending)); };
    const Files files{file("-tools.json"), file("-settings.json"), file("-instructions.txt")};
    const juce::File prompt = file("-prompt.txt");
    files_ = {files.tools, files.settings, files.system, prompt};
    // The user's own instructions and sign-in count here too, but not what they have automated for writing programs.
    const Json settings = {{"disableAllHooks", true}};
    const bool ready = endpoint_->isRunning() && server::writePrivateFile(files.tools, dump(endpoint_->configuration())) && server::writePrivateFile(files.settings, dump(settings))
                       && server::writePrivateFile(files.system, request_.system) && server::writePrivateFile(prompt, promptFor(request_));

    ProgramStart s = program_.start(argumentsFor(request_, reply_.session, files), fromJuce(prompt.getFullPathName()));
    s.folder = fromJuce(folder_.getFullPathName());
    s.environment.emplace_back("CLAUDECODE", "");           // set when Bitlody was started from a terminal in Claude Code
    s.environment.emplace_back("CLAUDE_CODE_ENTRYPOINT", "");
    s.environment.emplace_back("MCP_TOOL_TIMEOUT", "3600000");
    s.environment.emplace_back("ENABLE_TOOL_SEARCH", "false");      // all tools are at hand at once
    s.environment.emplace_back("NO_PROXY", withoutProxyForThisComputer());
    if (!ready) s.program.clear();          // reported like a program that does not start
    ChildProgram::Listener listener;
    listener.onLine = [this](const std::string& text) { line(text); };
    listener.onEnd = [this](int code, const std::string& errors) { ended(code, errors); };
    child_ = std::make_unique<ChildProgram>(std::move(s), std::move(listener));
}

void ClaudeCodeProvider::stop() {
    child_.reset();
    endpoint_.reset();
    clearFiles();
}

void ClaudeCodeProvider::clearFiles() {
    for (const auto& f : files_) f.deleteFile();
    files_.clear();
}

void ClaudeCodeProvider::line(const std::string& text) {
    if (finished_ || text.empty() || text.front() != '{') return;      // scripts of the shell may print something, too
    const Json message = parseJson(text);
    const std::string type = textOf(message, "type");
    if (type == "system" && textOf(message, "subtype") == "init") {
        if (const std::string session = textOf(message, "session_id"); !session.empty()) reply_.session = session;
        reply_.model = textOf(message, "model");
        const std::string source = textOf(message, "apiKeySource");
        withKey_ = !source.empty() && source != "none";
        for (const auto& server : memberOf(message, "mcp_servers"))
            if (textOf(server, "name") == ToolEndpoint::kName && textOf(server, "status") == "failed") {
                const auto useless = std::move(child_);         // ends with this function
                finish(makeError("failed", "Claude Code could not reach the tools of Bitlody."));
                return;
            }
    } else if (type == "system" && textOf(message, "subtype") == "api_retry") {
        if (events_.onRetry) events_.onRetry(numberOf(message, "retry_delay_ms") / 1000.0, problemIn(textOf(message, "error"), static_cast<int>(numberOf(message, "error_status"))));
    } else if (type == "stream_event") {
        if (!memberOf(message, "parent_tool_use_id").is_null()) return;
        const Json& event = memberOf(message, "event");
        const std::string kind = textOf(event, "type");
        const Json &block = memberOf(event, "content_block"), &delta = memberOf(event, "delta");
        if (kind == "content_block_start" && textOf(block, "type") == "tool_use" && events_.onCall) {
            const std::string tool = textOf(block, "name");
            events_.onCall(startsWith(tool, kPrefix) ? tool.substr(kPrefix.size()) : tool);
        } else if (kind == "content_block_delta" && textOf(delta, "type") == "text_delta") {
            streaming_ = true;
            if (events_.onText) events_.onText(textOf(delta, "text"));
        } else if (kind == "content_block_delta" && textOf(delta, "type") == "thinking_delta") {
            if (const std::string thought = textOf(delta, "thinking"); !thought.empty() && events_.onThought) events_.onThought(thought);
        } else if (kind == "content_block_stop" && std::exchange(streaming_, false) && events_.onTextEnds) {
            events_.onTextEnds();
        }
    } else if (type == "assistant") {
        // Answers of the program itself ("Not logged in") carry this model; the result says it again.
        const Json& said = memberOf(message, "message");
        if (textOf(said, "model") == "<synthetic>" || !memberOf(message, "parent_tool_use_id").is_null()) return;
        for (const auto& block : memberOf(said, "content"))
            if (textOf(block, "type") == "text" && !trimmed(textOf(block, "text")).empty()) reply_.content.push_back({{"type", "text"}, {"text", textOf(block, "text")}});
    } else if (type == "result") {
        const Json& u = memberOf(message, "usage");
        reply_.usage = {countOf(u, "input_tokens"), countOf(u, "cache_read_input_tokens"), countOf(u, "cache_creation_input_tokens"), countOf(u, "output_tokens")};
        reply_.dollars = numberOf(message, "total_cost_usd", -1.0);
        reply_.included = !withKey_;
        if (memberOf(message, "is_error") == Json(true)) {
            std::string why = textOf(message, "result");
            for (const auto& e : memberOf(message, "errors"))
                if (why.empty() && e.is_string()) why = e.get<std::string>();
            finish(problemIn(why, static_cast<int>(numberOf(message, "api_error_status"))));
            return;
        }
        if (textOf(message, "stop_reason") == "refusal") reply_.stop = ModelReply::Stop::refused;
        finish(std::move(reply_));
    }
}

void ClaudeCodeProvider::ended(int exitCode, const std::string& errors) {
    if (finished_) {
        endpoint_.reset();
        clearFiles();
        return;
    }
    // Sessions are cleaned up after some weeks, and they do not move to another computer with the song.
    if (!request_.session.empty() && lowerCase(errors).find("no conversation found") != std::string::npos) {
        ModelRequest again = std::move(request_);
        again.session.clear();
        again.heard = 0;
        start(std::move(again), std::move(events_));
        return;
    }
    if (exitCode < 0) finish(makeError("no_program", errors.empty() ? "Claude Code could not be started." : errors));
    else finish(problemIn(errors, 0));
}

void ClaudeCodeProvider::finish(Result<ModelReply> result) {
    finished_ = true;
    const auto done = events_.onDone;       // it may start the next turn or delete this object
    if (done) done(std::move(result));
}

}  // namespace bitlody::assistant
