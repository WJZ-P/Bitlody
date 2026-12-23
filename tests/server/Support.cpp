// httplib has to come before windows.h, so it stays the first one here.
#include <httplib.h>

#include "Support.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <stdexcept>
#include <thread>
#include <utility>

namespace bitlody::test {

namespace {

const std::vector<std::uint8_t> kPng = [] {
    juce::MemoryOutputStream out;
    juce::Base64::convertFromBase64(out, "iVBORw0KGgoAAAANSUhEUgAAAAoAAAAKCAIAAAACUFjqAAAAEklEQVR4nGP4z8CAB+GTG8HSALfKY52fTcuYAAAAAElFTkSuQmCC");
    const auto* data = static_cast<const std::uint8_t*>(out.getData());
    return std::vector<std::uint8_t>(data, data + out.getDataSize());
}();

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// On macOS JUCE means a cache folder with the name of the program, which would stay behind.
juce::File temporaryPlace() {
   #if JUCE_WINDOWS
    return juce::File::getSpecialLocation(juce::File::tempDirectory);
   #else
    return juce::File(juce::SystemStats::getEnvironmentVariable("TMPDIR", "/tmp"));
   #endif
}

HttpReply translated(const httplib::Result& r) {
    HttpReply reply;
    if (!r) return reply;
    reply.status = r->status;
    reply.body = r->body;
    reply.type = r->get_header_value("Content-Type");
    for (const auto& [name, value] : r->headers) reply.headers[lower(name)] = value;
    return reply;
}

}  // namespace

std::vector<Json> HttpReply::events() const {
    std::vector<Json> out;
    std::size_t at = 0;
    while ((at = body.find("data: ", at)) != std::string::npos) {
        const auto end = body.find('\n', at);
        out.push_back(Json::parse(body.substr(at + 6, end - at - 6), nullptr, false));
        at = end;
    }
    return out;
}

Json HttpReply::answer() const {
    const auto all = events();
    return all.empty() ? json() : all.back();
}

HttpReply sendHttp(int port, const HttpCall& call) {
    httplib::Client client("127.0.0.1", port);
    client.set_read_timeout(30);
    client.set_tcp_nodelay(true);
    httplib::Request request;
    request.method = call.method;
    request.path = call.path;
    request.body = call.body;
    for (const auto& [name, value] : call.headers)
        if (!value.empty()) request.headers.emplace(name, value);
    std::string received;
    if (call.receive)
        request.content_receiver = [&](const char* data, std::size_t size, std::uint64_t, std::uint64_t) {
            received.append(data, size);
            return call.receive(std::string(data, size));
        };
    auto reply = translated(client.send(request));
    if (call.receive) reply.body = received;
    return reply;
}

std::string sendRaw(int port, const std::string& bytes) {
    juce::StreamingSocket socket;
    if (!socket.connect("127.0.0.1", port, 2000)) return "(no connection)";
    socket.write(bytes.data(), static_cast<int>(bytes.size()));
    std::string out;
    char buffer[4096];
    while (socket.waitUntilReady(true, 1500) == 1) {
        const int n = socket.read(buffer, sizeof(buffer), false);
        if (n <= 0) break;
        out.append(buffer, static_cast<std::size_t>(n));
    }
    return out;
}

namespace {

// Has to go before the statics of JUCE do, so it cannot be a static with a value.
std::unique_ptr<juce::ScopedJuceInitialiser_GUI> gui;

class EndJuce final : public Catch::EventListenerBase {
public:
    using EventListenerBase::EventListenerBase;
    void testRunEnded(const Catch::TestRunStats&) override { gui.reset(); }
};

}  // namespace

CATCH_REGISTER_LISTENER(EndJuce)

void startJuce() {
    if (!gui) gui = std::make_unique<juce::ScopedJuceInitialiser_GUI>();
}

bool pumpUntil(const std::function<bool()>& done, int milliseconds) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(milliseconds);
    while (!done()) {
        if (std::chrono::steady_clock::now() > end) return false;
        juce::MessageManager::getInstance()->runDispatchLoopUntil(2);
    }
    return true;
}

void pump(int milliseconds) {
    pumpUntil([] { return false; }, milliseconds);
}

Pending::~Pending() {
    if (future_.valid()) pumpUntil([this] { return ready(); }, 60000);
}

TempFolder::TempFolder() : folder(temporaryPlace().getChildFile("bitlody-test-" + juce::String::toHexString(juce::Random::getSystemRandom().nextInt64()))) { folder.createDirectory(); }

Json modernMeta(const std::string& client) {
    const std::string prefix = "io.modelcontextprotocol/";
    return {{prefix + "protocolVersion", kVersion}, {prefix + "clientCapabilities", Json::object()}, {prefix + "clientInfo", {{"name", client}, {"version", "1"}}}};
}

App::App(AppOptions options) {
    startJuce();
    SessionOptions s;
    s.settingsDir = options.settingsDir;
    s.openAudioDevice = false;
    session_ = std::make_unique<Session>(std::move(s));
    session_->settings().set("server.patience", options.patience);
    session_->settings().set("ui.language", "en");
    addSongCommands();
    registerAppCommands(session_->commands());
    if (options.prepare) options.prepare(*session_);
    if (options.server) session_->setServer(std::make_shared<ApiServer>(*session_, options.port));
}

App::~App() {
    session_->setServer(nullptr);
    pumpUntil([this] { return running == 0; });     // "slow" reports to this object
    session_.reset();
    pump(5);        // what was posted to the message thread sees that everything is gone
}

Pending App::start(HttpCall call) {
    Headers headers = {{"Authorization", "Bearer " + server().token()}, {"Content-Type", "application/json"}, {"Accept", "application/json, text/event-stream"}};
    for (const auto& h : call.headers) {
        const auto same = std::find_if(headers.begin(), headers.end(), [&](const auto& known) { return lower(known.first) == lower(h.first); });
        if (same != headers.end()) *same = h;
        else headers.push_back(h);
    }
    call.headers = std::move(headers);
    return Pending(std::async(std::launch::async, [port = port(), call = std::move(call)] { return sendHttp(port, call); }));
}

HttpReply App::send(HttpCall call) {
    auto reply = start(std::move(call));
    if (!pumpUntil([&] { return reply.ready(); }, 40000)) FAIL("no answer from the server");
    return reply.get();
}

HttpReply App::modern(const std::string& method, Json params, const std::string& client) {
    Json meta = modernMeta(client);
    if (params.contains("_meta")) meta.update(params["_meta"]);
    Headers headers = {{"MCP-Protocol-Version", kVersion}, {"Mcp-Method", method}};
    if (params.contains("name")) headers.emplace_back("Mcp-Name", params["name"].get<std::string>());
    if (params.contains("uri")) headers.emplace_back("Mcp-Name", params["uri"].get<std::string>());
    params["_meta"] = std::move(meta);
    return post("/mcp", Json{{"jsonrpc", "2.0"}, {"id", 1}, {"method", method}, {"params", std::move(params)}}.dump(), std::move(headers));
}

HttpReply App::legacy(const Json& message, Headers headers) { return post("/mcp", message.dump(), std::move(headers)); }

Json App::tool(const std::string& name, Json arguments, const std::string& client) {
    const auto reply = legacy({{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"}, {"params", {{"name", name}, {"arguments", std::move(arguments)}}}}, {{"User-Agent", client + "/1.0"}});
    INFO(reply.body);
    const Json answer = reply.answer();
    REQUIRE(answer.contains("result"));
    return answer["result"];
}

std::string App::text(const std::string& name, Json arguments, const std::string& client) { return textOf(tool(name, std::move(arguments), client)); }

CommandResult App::ai(const std::string& name, Json params, const std::string& client) {
    CommandResult out = makeError("internal", "no answer");
    bool done = false;
    runForAi(*session_, Actor::ai(client), name, std::move(params), [&](CommandResult r) {
        out = std::move(r);
        done = true;
    });
    REQUIRE(pumpUntil([&] { return done; }));
    return out;
}

CommandResult App::user(const std::string& name, Json params) {
    CommandContext context{*session_, session_->document(), Actor::user()};
    return session_->commands().executeNow(context, name, std::move(params));
}

std::vector<std::string> App::trackNames() {
    std::vector<std::string> names;
    for (const auto& t : song().project().tracks) names.push_back(t->name);
    return names;
}

// ------------------------------------------------------------------------------------- song commands
void App::addSongCommands() {
    const auto add = [](const char* name, const char* title, const char* titleZh, CommandKind kind, std::vector<CommandParam> params, std::function<CommandResult(CommandContext&, const Args&)> run) -> Command {
        Command c;
        c.name = name;
        c.title = title;
        c.titleZh = titleZh;
        c.description = std::string(title) + " in the song. For tests.";
        c.kind = kind;
        c.params = std::move(params);
        c.run = std::move(run);
        return c;
    };
    auto& registry = session_->commands();
    const auto edit = [](CommandContext& context, const std::function<Result<void>(Project&)>& fn) { return context.doc.edit({"part", context.actor}, fn); };

    registry.add(add("song_read", "Read song", "读取歌曲", CommandKind::query, {}, [](CommandContext& context, const Args&) {
        CommandOutput out;
        out.text = "\"" + context.project().name + "\"";
        for (const auto& t : context.project().tracks) out.text += "\n" + t->id.str() + " " + t->name + " " + Json(t->volumeDb).dump() + " dB";
        return CommandResult(out);
    }));
    registry.add(add("track_add", "Add track", "添加轨道", CommandKind::edit, {required("name", schema::text("Name of the new track")), optional("volume", schema::number("Level in dB", -96, 12))}, [edit](CommandContext& context, const Args& args) -> CommandResult {
        TrackId id;
        auto r = edit(context, [&](Project& p) -> Result<void> {
            Track t;
            t.id = id = p.makeId<TrackId>();
            t.name = args.text("name");
            t.volumeDb = args.number("volume");
            p.tracks.push_back(Cow<Track>(std::move(t)));
            return {};
        });
        if (!r) return r.error();
        CommandOutput out(Json{{"track", id.str()}});
        out.text = "Added track " + id.str() + " \"" + args.text("name") + "\"";
        if (args.number("volume") > 6.0) out.warnings.push_back("this is loud");
        return out;
    }));
    registry.add(add("track_rename", "Rename track", "重命名轨道", CommandKind::edit, {required("track", schema::track()), required("name", schema::text("New name"))}, [edit](CommandContext& context, const Args& args) -> CommandResult {
        auto r = edit(context, [&](Project& p) -> Result<void> {
            Track* t = p.editTrack(args.id<TrackId>("track"));
            if (!t) return makeError("not_found", "There is no track " + args.text("track") + ".", "song_read lists the tracks.");
            t->name = args.text("name");
            return {};
        });
        if (!r) return r.error();
        return success({{"track", args.text("track")}});
    }));
    registry.add(add("track_volume", "Change volume", "调整音量", CommandKind::edit, {required("track", schema::track()), required("db", schema::number("Level in dB", -96, 12))}, [edit](CommandContext& context, const Args& args) -> CommandResult {
        auto r = edit(context, [&](Project& p) -> Result<void> {
            Track* t = p.editTrack(args.id<TrackId>("track"));
            if (!t) return makeError("not_found", "There is no track " + args.text("track") + ".");
            t->volumeDb = args.number("db");
            return {};
        });
        if (!r) return r.error();
        return success();
    }));
    registry.add(add("half_done", "Break in the middle", "中途失败", CommandKind::edit, {}, [edit](CommandContext& context, const Args&) -> CommandResult {
        auto r = edit(context, [](Project& p) -> Result<void> { p.name = "broken"; return {}; });
        return r ? makeError("failed", "Something went wrong half-way") : r.error();
    }));
    registry.add(add("throws", "Throw", "抛出异常", CommandKind::query, {}, [](CommandContext&, const Args&) -> CommandResult { throw std::runtime_error("bad luck"); }));
    registry.add(add("picture", "Picture", "图片", CommandKind::query, {}, [](CommandContext&, const Args&) {
        CommandOutput out;
        out.text = "a picture";
        out.images.push_back({"image/png", kPng, "ten by ten"});
        return CommandResult(out);
    }));
    registry.add(add("big", "Long text", "长文本", CommandKind::query, {required("chars", schema::integer("How long", 1, 5000000))}, [](CommandContext&, const Args& args) {
        CommandOutput out;
        for (int i = 0; static_cast<int>(out.text.size()) < args.integer("chars"); ++i) out.text += "第" + std::to_string(i) + "行 ";
        return CommandResult(out);
    }));

    // Works in the background, tells how far it is and stops when nobody wants the result any more.
    Command slow = add("slow", "Slow work", "慢工作", CommandKind::file, {required("ms", schema::integer("Milliseconds", 0, 60000)), optional("fail", schema::boolean("End with an error"))}, {});
    slow.runAsync = [this](CommandContext&, const Args& args, CommandDone done) {
        const auto call = currentCall();
        const int steps = std::max(1, args.integer("ms") / 20);
        const bool fail = args.boolean("fail");
        ++running;
        std::thread([this, call, steps, fail, done = std::move(done)] {
            int step = 0;
            for (; step < steps && !call->cancelled; ++step) {
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
                call->report(static_cast<double>(step + 1) / steps, "step " + std::to_string(step + 1));
            }
            const bool stopped = call->cancelled;
            juce::MessageManager::callAsync([this, stopped, fail, step, done] {
                --running;
                if (stopped) ++cancelled;
                if (stopped) done(makeError("cancelled", "Stopped after " + std::to_string(step) + " steps."));
                else if (fail) done(makeError("failed", "It did not work out."));
                else done(success({{"steps", step}}));
            });
        }).detach();
    };
    registry.add(std::move(slow));
}

}  // namespace bitlody::test
