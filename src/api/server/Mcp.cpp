#include "api/server/Mcp.h"

#include "api/server/Protocol.h"
#include "api/server/Text.h"

#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace bitlody::server {

namespace {

// JSON-RPC and MCP error numbers
constexpr int kParseError = -32700, kInvalidRequest = -32600, kUnknownMethod = -32601, kInvalidParams = -32602;
constexpr int kNoResource = -32002, kHeaderMismatch = -32020, kUnsupportedVersion = -32022;

struct Message {
    Json id;
    std::string method;
    Json params = Json::object();
    bool modern = false;
};

HttpAnswer error(int status, const Json& id, int code, const std::string& text, Json data = {}) { return jsonAnswer(status, dump(errorMessage(id, code, text, std::move(data)))); }

HttpAnswer accepted() {
    HttpAnswer a;
    a.status = 202;
    return a;
}

Json complete(const Message& m, Json result, bool lasting = false) { return resultMessage(m.id, std::move(result), m.modern, lasting); }

// "=?base64?...?=" carries names that are not plain ASCII.
std::string headerText(const HttpRequest& r, const char* name) {
    const std::string value = r.header(name);
    static constexpr std::string_view kStart = "=?base64?", kEnd = "?=";
    if (!startsWith(value, kStart) || !endsWith(value, kEnd) || value.size() < kStart.size() + kEnd.size()) return value;
    juce::MemoryOutputStream decoded;
    if (!juce::Base64::convertFromBase64(decoded, toJuce(value.substr(kStart.size(), value.size() - kStart.size() - kEnd.size())))) return value;
    return std::string(static_cast<const char*>(decoded.getData()), decoded.getDataSize());
}

// The checks of the modern protocol, in the order of the reference implementation. Headers repeat what the
// body says, so that proxies need not read it; when they differ something is wrong.
std::optional<HttpAnswer> checkModern(const HttpRequest& r, const Message& m) {
    const Json version = metaValue(m.params, "protocolVersion");
    if (!version.is_string() || !metaValue(m.params, "clientCapabilities").is_object())
        return error(400, m.id, kInvalidParams, "Invalid _meta: io.modelcontextprotocol/protocolVersion must be a string and io.modelcontextprotocol/clientCapabilities an object");
    const std::string wanted = version.get<std::string>();
    const auto mismatch = [&](const char* name, const std::string& expected) -> std::optional<HttpAnswer> {
        const std::string given = headerText(r, name);
        if (given == expected) return std::nullopt;
        if (given.empty()) return error(400, m.id, kHeaderMismatch, std::string("Header mismatch: ") + name + " header is missing");
        return error(400, m.id, kHeaderMismatch, std::string("Header mismatch: ") + name + " header value '" + given + "' does not match body value '" + expected + "'");
    };
    if (!r.header("MCP-Protocol-Version").empty())
        if (auto wrong = mismatch("MCP-Protocol-Version", wanted)) return wrong;
    if (wanted != kModernVersion) return error(400, m.id, kUnsupportedVersion, "Unsupported protocol version: " + wanted, {{"supported", {kModernVersion}}, {"requested", wanted}});
    if (auto wrong = mismatch("MCP-Protocol-Version", wanted)) return wrong;
    if (auto wrong = mismatch("Mcp-Method", m.method)) return wrong;
    const char* named = namedBy(m.method);
    return named ? mismatch("Mcp-Name", textOf(m.params, named)) : std::nullopt;
}

// ------------------------------------------------------------------------------ resources and prompts
Json resources(const Catalog& catalog) {
    Json list = {{{"uri", "bitlody://guide"}, {"name", "guide"}, {"title", "How to work in Bitlody"}, {"mimeType", "text/markdown"}},
                 {{"uri", "bitlody://commands"}, {"name", "commands"}, {"title", "All commands with their parameters"}, {"mimeType", "text/plain"}}};
    if (catalog.find("song_read")) list.push_back({{"uri", "bitlody://song"}, {"name", "song"}, {"title", "The open song"}, {"mimeType", "text/plain"}});
    return list;
}

struct Prompt {
    const char *name, *title, *description, *argument, *argumentHelp;
    bool required;
    const char* text;           // $ stands for the argument
};
constexpr Prompt kPrompts[] = {
    {"compose", "Write a song", "Writes a new piece from a short description", "idea", "What it should be, e.g. \"16 bars of melancholic chiptune in A minor, 100 BPM\"", true,
     "Write this in Bitlody: $\n\nRead the song first. Start a turn with the history tool, then plan tempo, key, sections and tracks in two or three sentences. Write drums, bass, chords and melody with sounds that fit, look at the numbers from analyze, fix what stands out, end the turn, and tell me briefly what you made."},
    {"continue_song", "Continue the song", "Adds the next section to the open song", "section", "What comes next, e.g. \"an 8-bar bridge that calms down\"", false,
     "Continue the song that is open in Bitlody. What I would like next: $\n\nRead the song and the notes of its last section first, keep its key, sounds and way of playing, and make it clear that something new begins. Group your edits in one turn."},
    {"mix_review", "Check the mix", "Listens to levels, balance and masking and suggests changes", "focus", "Something to look at in particular, e.g. \"the chorus sounds muddy\"", false,
     "Check the mix of the song that is open in Bitlody. In particular: $\n\nMeasure before you judge: use analyze on the loudest section, for the master and for single tracks. Name each problem with the track, the frequency range and the number that shows it. Do not change anything yet: prepare the fixes as a proposal, so that I can compare."},
    {"vary_selection", "Vary what is selected", "Makes variations of the selected clip", "direction", "In which direction, e.g. \"busier towards the end\"", false,
     "Make variations of the clip that is selected in Bitlody. Direction: $\n\nRead the song to see the selection, then the notes of the clip. Offer three variations that differ clearly, each as its own proposal with one sentence about what is different, and leave the original as it is."},
};

Json promptList() {
    Json list = Json::array();
    for (const auto& p : kPrompts)
        list.push_back({{"name", p.name}, {"title", p.title}, {"description", p.description}, {"arguments", {{{"name", p.argument}, {"description", p.argumentHelp}, {"required", p.required}}}}});
    return list;
}

HttpAnswer getPrompt(const Message& m) {
    const std::string name = textOf(m.params, "name");
    for (const auto& p : kPrompts) {
        if (name != p.name) continue;
        std::string argument = trimmed(textOf(memberOf(m.params, "arguments"), p.argument)), text = p.text;
        if (argument.empty() && p.required) return error(200, m.id, kInvalidParams, std::string("Missing argument: ") + p.argument);
        if (argument.empty()) argument = "you decide.";
        text.replace(text.find('$'), 1, argument);
        return jsonAnswer(200, dump(complete(m, {{"description", p.description}, {"messages", {{{"role", "user"}, {"content", {{"type", "text"}, {"text", text}}}}}}})));
    }
    return error(200, m.id, kInvalidParams, "Unknown prompt: " + name);
}

// ----------------------------------------------------------------------------------------- commands
std::string cancelKey(const std::string& session, const Json& id) { return session + " " + dump(id); }

// Runs a command and waits for it. `render` makes the "result" member.
HttpAnswer runCommand(const CorePtr& core, const HttpRequest& r, const Message& m, const std::string& command, Json params, std::function<Json(const CommandResult&)> render) {
    const auto call = std::make_shared<Call>();
    const Caller caller = callerOf(r, m.params);
    const std::string client = core->clients.seen(caller, true, nowSeconds());
    // The token may be any text or whole number and has to come back as it was.
    if (const Json token = memberOf(memberOf(m.params, "_meta"), "progressToken"); token.is_string() || token.is_number_integer())
        sendProgress(call, [token](double percent, const std::string& text) {
            Json p = {{"progressToken", token}, {"progress", percent}, {"total", 100}};
            if (!text.empty()) p["message"] = text;
            return Json{{"jsonrpc", "2.0"}, {"method", "notifications/progress"}, {"params", std::move(p)}};
        });
    startCommand(core, call, {client, command, std::move(params), caller.session.empty() ? std::string() : cancelKey(caller.session, m.id), [m, render](const CommandResult& result) { return complete(m, render(result)); }});

    Waiting w;
    w.call = call;
    w.hangUpStops = m.modern;               // older clients cancel with a notification, and may only have lost the connection
    w.patience = core->patience;
    w.stillRunning = [call, m] {
        if (!call->started) {
            call->abandon();                // nobody knows whether it would still be wanted later
            return complete(m, toolResult(makeError("busy", "Bitlody is busy and has not started this. Nothing was changed.", "Try again in a moment."), false));
        }
        const std::string id = std::to_string(call->control->activity.load());
        const float fraction = call->control->fraction;
        CommandOutput out;
        out.text = "This takes longer and goes on" + (fraction < 0.0f ? std::string() : " (" + std::to_string(static_cast<int>(fraction * 100.0f)) + "% done)") + ". Nothing has failed, so do not start it again. Get the result with command_run {\"command\": \"activity_result\", \"params\": {\"id\": " + id + "}}.";
        return complete(m, toolResult(out, false));
    };
    return waitFor(r, std::move(w));
}

HttpAnswer callTool(const CorePtr& core, const HttpRequest& r, const Message& m) {
    const std::string name = textOf(m.params, "name");
    const CommandInfo* command = core->catalog.find(name);
    if (!command) return error(200, m.id, kInvalidParams, "Unknown tool: " + name + ". command_search finds commands by what they do.");
    Json arguments = memberOf(m.params, "arguments");
    if (arguments.is_null()) arguments = Json::object();
    if (!arguments.is_object()) return error(200, m.id, kInvalidParams, "arguments must be an object");
    return runCommand(core, r, m, name, std::move(arguments), [edits = command->kind == "edit"](const CommandResult& result) { return toolResult(result, edits); });
}

HttpAnswer readResource(const CorePtr& core, const HttpRequest& r, const Message& m) {
    const std::string uri = textOf(m.params, "uri");
    const auto contents = [uri](const char* type, const std::string& text) { return Json{{"contents", {{{"uri", uri}, {"mimeType", type}, {"text", text}}}}}; };
    if (uri == "bitlody://guide") return jsonAnswer(200, dump(complete(m, contents("text/markdown", core->catalog.guide), true)));
    if (uri == "bitlody://commands") return jsonAnswer(200, dump(complete(m, contents("text/plain", core->catalog.text()), true)));
    if (uri == "bitlody://song" && core->catalog.find("song_read")) {
        return runCommand(core, r, m, "song_read", Json::object(), [contents, modern = m.modern](const CommandResult& result) {
            Json out = contents("text/plain", !result ? result.error().message : result->text.empty() ? dump(result->data) : result->text);
            if (modern) out.update(Json{{"ttlMs", 0}, {"cacheScope", "private"}});
            return out;
        });
    }
    return error(200, m.id, m.modern ? kInvalidParams : kNoResource, "Resource not found: " + uri, {{"uri", uri}});
}

HttpAnswer initialize(const CorePtr& core, const HttpRequest& r, const Message& m) {
    const Json& info = memberOf(m.params, "clientInfo");
    const std::string name = clientName(textOf(info, "name"), textOf(info, "title"));
    // The session id only serves to find a request that the client wants to cancel, and to know its name
    // when Bitlody has been restarted. Unknown ones are welcome forever.
    const std::string session = randomHex(16) + "." + percentEncoded(name);
    Caller caller = callerOf(r, m.params);
    if (caller.key.empty()) caller.key = session;
    caller.session = session;
    caller.name = name;
    caller.version = textOf(info, "version");
    core->clients.seen(caller, false, nowSeconds());
    auto a = jsonAnswer(200, dump(complete(m, initializeResult(textOf(m.params, "protocolVersion"), core->catalog.instructions))));
    a.headers.emplace_back("Mcp-Session-Id", session);
    return a;
}

HttpAnswer dispatch(const CorePtr& core, const HttpRequest& r, const Message& m) {
    const auto result = [&](Json value, bool lasting) { return jsonAnswer(200, dump(complete(m, std::move(value), lasting))); };
    if (m.modern && m.method == "server/discover") {
        core->clients.seen(callerOf(r, m.params), false, nowSeconds());
        return result(discoverResult(core->catalog.instructions), true);
    }
    if (!m.modern && m.method == "initialize") return initialize(core, r, m);
    if (!m.modern && m.method == "ping") return result(Json::object(), false);
    if (m.method == "tools/call") return callTool(core, r, m);
    if (m.method == "resources/read") return readResource(core, r, m);
    if (m.method == "prompts/get") return getPrompt(m);
    for (const char* list : {"tools/list", "resources/list", "resources/templates/list", "prompts/list"}) {
        if (m.method != list) continue;
        // Everything fits on one page, so no cursor was ever handed out.
        if (!memberOf(m.params, "cursor").is_null()) return error(200, m.id, kInvalidParams, "Invalid cursor");
        if (m.method == "tools/list") return result({{"tools", core->catalog.tools}}, true);
        if (m.method == "resources/list") return result({{"resources", resources(core->catalog)}}, true);
        if (m.method == "prompts/list") return result({{"prompts", promptList()}}, true);
        return result({{"resourceTemplates", Json::array()}}, true);
    }
    return error(m.modern ? 404 : 200, m.id, kUnknownMethod, "Method not found: " + m.method);
}

}  // namespace

Caller callerOf(const HttpRequest& r, const Json& params) {
    Caller c;
    // bitlody-cli tells which of its processes is asking: {"id": "...", "name": "...", "title": "...", "version": "..."}
    if (const std::string header = r.header("Bitlody-Client"); !header.empty()) {
        const Json bridge = nestingDepth(header) > 4 ? Json() : Json::parse(header, nullptr, false);
        c.key = withoutControls(textOf(bridge, "id")).substr(0, 64);
        c.version = textOf(bridge, "version");
        if (const std::string name = textOf(bridge, "name"), title = textOf(bridge, "title"); !name.empty() || !title.empty()) c.name = clientName(name, title);
    }
    if (const Json info = metaValue(params, "clientInfo"); info.is_object()) {
        c.name = clientName(textOf(info, "name"), textOf(info, "title"));
        c.version = textOf(info, "version");
    }
    if (const std::string session = r.header("Mcp-Session-Id"); !session.empty() && session.size() <= 400) {
        c.session = session;
        if (c.key.empty()) c.key = session;
        if (const auto dot = session.find('.'); c.name.empty() && dot != std::string::npos) c.name = shortened(trimmed(withoutControls(percentDecoded(session.substr(dot + 1)))), 60);
    }
    if (c.name.empty())
        if (const std::string agent = r.header("User-Agent"); !agent.empty()) c.name = clientName(agent.substr(0, agent.find_first_of("/ ")), {});
    if (c.name.empty()) c.name = "AI client";
    c.version = shortened(withoutControls(c.version), 40);
    return c;
}

Json toolResult(const CommandResult& result, bool edits) {
    static constexpr std::size_t kMostText = 40000, kMostPicture = 3u << 20;       // more is cut away by clients, in the middle
    Json content = Json::array();
    if (!result) {
        const Error& e = result.error();
        std::string text = edits ? sayingNothingChanged(e.message) : e.message;
        if (!e.hint.empty()) text += "\n" + e.hint;
        content.push_back({{"type", "text"}, {"text", shortened(text, kMostText)}});
        return {{"content", std::move(content)}, {"isError", true}};
    }
    std::string text = !result->text.empty() ? result->text : result->data.empty() ? "ok" : dump(result->data);
    if (text.size() > kMostText) {
        const std::string size = std::to_string(text.size());
        text = "! This answer had " + size + " bytes and was cut after " + std::to_string(kMostText) + ". Ask for less: a range, a limit or a single track.\n" + shortened(text, kMostText);
    }
    std::vector<const CommandImage*> pictures;
    std::size_t bytes = 0;
    for (const auto& image : result->images) {
        bytes += image.bytes.size();
        if (bytes <= kMostPicture) pictures.push_back(&image);
    }
    for (const auto& w : result->warnings) text += "\n! " + w;
    if (pictures.size() < result->images.size()) text += "\n! " + counted(static_cast<std::int64_t>(result->images.size() - pictures.size()), "picture") + " left out, because the answer would be too large. Ask for a smaller one.";
    content.push_back({{"type", "text"}, {"text", text}});
    for (const auto* image : pictures) {
        if (!image->caption.empty()) content.push_back({{"type", "text"}, {"text", image->caption}});
        content.push_back({{"type", "image"}, {"data", base64(image->bytes)}, {"mimeType", image->mimeType}});
    }
    return {{"content", std::move(content)}};
}

Json offlineCache(const Catalog& catalog) {
    Json commands = Json::array();
    for (const auto& c : catalog.commands) commands.push_back({{"name", c.name}, {"kind", c.kind}, {"tool", c.tool}, {"title", c.title}, {"titleZh", c.titleZh}, {"description", c.description}, {"params", c.params}, {"schema", c.schema}});
    return {{"version", BITLODY_VERSION}, {"instructions", catalog.instructions}, {"tools", catalog.tools}, {"resources", resources(catalog)}, {"prompts", promptList()}, {"guide", catalog.guide}, {"commands", std::move(commands)}};
}

HttpAnswer answerMcp(const CorePtr& core, const HttpRequest& r) {
    if (r.method != "POST") {
        auto a = textAnswer(405, "Use POST.\n");
        a.headers.emplace_back("Allow", "POST");
        return a;
    }
    // Forms of other web pages cannot send this type without asking first.
    if (!startsWith(lowerCase(r.header("Content-Type")), "application/json")) return textAnswer(415, "The body has to be application/json.\n");
    const Json none;
    if (nestingDepth(r.body) > kDeepestJson) return error(400, none, kInvalidRequest, "Invalid request: nested too deeply");
    const Json body = Json::parse(r.body, nullptr, false);
    if (body.is_discarded()) return error(400, none, kParseError, "Parse error: this is not valid JSON");
    if (body.is_array()) return error(400, none, kInvalidRequest, "Invalid request: batches are not supported");
    if (textOf(body, "jsonrpc") != "2.0") return error(400, none, kInvalidRequest, "Invalid request: jsonrpc must be \"2.0\"");
    const bool hasId = body.contains("id");
    if (hasId && !body["id"].is_string() && !body["id"].is_number_integer()) return error(400, none, kInvalidRequest, "Invalid request: id must be a string or an integer");
    if (!body.contains("method") && (body.contains("result") || body.contains("error"))) return accepted();     // an answer, but nothing was asked

    Message m;
    if (hasId) m.id = body["id"];
    m.method = textOf(body, "method");
    if (m.method.empty()) return error(400, m.id, kInvalidRequest, "Invalid request: method is missing");
    if (const Json& params = memberOf(body, "params"); params.is_object()) m.params = params;
    else if (!params.is_null()) return error(400, m.id, kInvalidRequest, "Invalid request: params must be an object");
    if (!hasId) {
        if (m.method == "notifications/cancelled") core->calls.abandon(cancelKey(r.header("Mcp-Session-Id"), memberOf(m.params, "requestId")));
        return accepted();
    }

    const std::string version = r.header("MCP-Protocol-Version");
    m.modern = isModern(m.params);
    if (m.modern) {
        if (auto wrong = checkModern(r, m)) return std::move(*wrong);
    } else if (version >= kModernVersion) {        // dates compare like text
        return error(400, m.id, kInvalidParams, "Invalid params: _meta with io.modelcontextprotocol/protocolVersion is missing");
    } else if (!version.empty() && m.method != "initialize" && !isLegacyVersion(version)) {
        return error(400, m.id, kInvalidRequest, "Unsupported protocol version: " + version);
    }
    return dispatch(core, r, m);
}

}  // namespace bitlody::server
