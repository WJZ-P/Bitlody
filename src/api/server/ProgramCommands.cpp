#include "api/ApiServer.h"
#include "api/server/Catalog.h"
#include "api/server/ClientSetup.h"
#include "api/server/Commands.h"
#include "api/server/Text.h"
#include "engine/Engine.h"

#include <cmath>

namespace bitlody::server {

namespace {

CommandResult appStatus(CommandContext& context, const Args&) {
    Session& s = context.session;
    const Document& song = s.document();
    const Engine& engine = s.engine();
    const std::string audioError = engine.audioError();
    const auto file = s.songFile();
    const std::string path = file == juce::File() ? std::string() : fromJuce(file.getFullPathName().replaceCharacter('\\', '/'));

    std::string text = std::string("Bitlody ") + BITLODY_VERSION + (s.ui.screenshot ? "" : " without a window");
    text += "\nsong: \"" + song.project().name + "\" rev " + std::to_string(song.revision()) + (song.isModified() ? ", unsaved changes" : ", saved") + (path.empty() ? ", no file yet" : ", " + path);
    text += "\naudio: " + (audioError.empty() ? juce::String(engine.sampleRate(), 0).toStdString() + " Hz, " + std::to_string(engine.blockSize()) + " samples, " + juce::String(engine.latencyMs(), 1).toStdString() + " ms, load " + std::to_string(static_cast<int>(std::lround(engine.cpuLoad() * 100.0))) + "%, " + counted(engine.dropouts(), "dropout") : audioError);
    Json clients = Json::array(), server;
    if (const ApiServer* api = s.server()) {
        text += "\nserver: " + (api->isRunning() ? api->url() : "not running, " + api->error()) + (api->notice().empty() ? "" : " (" + api->notice() + ")") + "\nconnected:";
        for (const auto& c : api->clients()) {
            text += (clients.empty() ? " " : ", ") + c.name + (c.version.empty() ? "" : " " + c.version) + " (" + counted(c.calls, "call") + ")";
            clients.push_back({{"name", c.name}, {"version", c.version}, {"calls", c.calls}, {"connectedAt", c.connectedAt}, {"lastSeen", c.lastSeen}});
        }
        if (clients.empty()) text += " nobody";
        server = {{"running", api->isRunning()}, {"port", api->port()}, {"url", api->url()}, {"error", api->error()}, {"notice", api->notice()}};
    }
    return answer(std::move(text), {{"version", BITLODY_VERSION},
                                    {"window", static_cast<bool>(s.ui.screenshot)},
                                    {"song", {{"name", song.project().name}, {"path", path.empty() ? Json() : Json(path)}, {"revision", song.revision()}, {"modified", song.isModified()}}},
                                    {"audio", {{"error", audioError}, {"sampleRate", engine.sampleRate()}, {"blockSize", engine.blockSize()}, {"latencyMs", roundTo(engine.latencyMs(), 2)}, {"load", roundTo(engine.cpuLoad(), 3)}, {"dropouts", engine.dropouts()}}},
                                    {"server", std::move(server)},
                                    {"clients", std::move(clients)}});
}

CommandResult appQuit(CommandContext& context, const Args& args) {
    Session& s = context.session;
    if (!s.ui.requestQuit) return makeError("not_supported", "This program cannot be closed by a command.");
    // With a window the user is asked about unsaved changes; without one nobody could answer.
    if (!s.ui.screenshot && s.document().isModified() && !args.boolean("discard"))
        return makeError("unsaved_changes", "The open song has unsaved changes. Bitlody keeps running.", "Save it first with song_save, or repeat with \"discard\": true.");
    s.ui.requestQuit();
    return answer(s.ui.screenshot && s.document().isModified() ? "ok the user is asked about the unsaved changes first" : "ok closing");
}

// ---------------------------------------------------------------------------------------- settings
bool isSecret(const std::string& key) {
    const std::string k = lowerCase(key);
    for (const char* word : {"token", "secret", "password", "apikey", "api_key", "credential"})
        if (k.find(word) != std::string::npos) return true;
    return endsWith(k, "key");
}

Json shown(const std::string& key, const Json& value) { return isSecret(key) && !value.is_null() && value != "" ? Json("(hidden)") : value; }

CommandResult settingsGet(CommandContext& context, const Args& args) {
    const Json& all = context.session.settings().all();
    if (const std::string key = args.text("key"); !key.empty()) {
        const auto it = all.find(key);
        const Json value = it == all.end() ? Json() : shown(key, *it);
        return answer(key + " = " + (value.is_null() ? "(not set: the default applies)" : dump(value)), {{"key", key}, {"value", value}});
    }
    std::string text;
    Json values = Json::object();
    for (auto it = all.begin(); it != all.end(); ++it) {
        values[it.key()] = shown(it.key(), it.value());
        text += it.key() + " = " + shortened(dump(values[it.key()]), 200) + "\n";
    }
    return answer(text.empty() ? "Nothing has been changed yet: all settings have their defaults." : trimmed(text), {{"settings", std::move(values)}});
}

CommandResult settingsSet(CommandContext& context, const Args& args) {
    const std::string key = args.text("key");
    const bool readable = !key.empty() && key.size() <= 100 && key.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-") == std::string::npos;
    if (!readable) return makeError("invalid_params", "key: \"" + key + "\" is no name of a setting.", "Names look like \"ui.theme\". settings_get lists those that are set.");
    // A secret must not end up in the settings through an AI, and so in its transcript.
    if (isSecret(key)) return makeError("not_allowed", "Keys and passwords are entered in the settings of the app, not through commands.");
    context.session.settings().set(key, args["value"]);
    return answer("ok " + key + " = " + dump(args["value"]), {{"key", key}, {"value", args["value"]}});
}

// -------------------------------------------------------------------------------------------- help
CommandResult guide(CommandContext&, const Args&) {
    return answer(trimmed(readGuide().all), {{"format", "markdown"}});
}

CommandResult clientSetupCommand(CommandContext& context, const Args& args) {
    const auto cli = cliNextTo(juce::File::getSpecialLocation(juce::File::currentExecutableFile));
    const auto home = juce::File::getSpecialLocation(juce::File::userHomeDirectory);
    const std::string wanted = args.text("client");
    std::string text;
    Json clients = Json::array();
    for (const auto& id : clientIds()) {
        if (!wanted.empty() && id != wanted) continue;
        const auto s = clientSetup(id, cli, home);
        if (!s) continue;
        std::vector<std::string> files;
        for (const auto& f : s->files) files.push_back(fromJuce(f.getFullPathName()));
        text += s->title + ": " + (s->command.empty() ? "add this to " + joined(files, " or ") + "\n" + s->text : "run\n" + s->command + "\n") + s->note + "\n\n";
        clients.push_back({{"id", s->id}, {"title", s->title}, {"command", s->command}, {"files", files}, {"text", s->text}, {"note", s->note}, {"noteZh", s->noteZh}});
    }
    const ApiServer* api = context.session.server();
    CommandOutput out(Json{{"clients", std::move(clients)}, {"program", fromJuce(cli.getFullPathName())}, {"url", api ? Json(api->url()) : Json()}});
    out.text = trimmed(text);
    if (!cli.existsAsFile()) out.warnings.push_back("bitlody-cli is not at " + fromJuce(cli.getFullPathName()) + ", so this will not work before it is copied there.");
    return out;
}

}  // namespace

void addProgramCommands(CommandRegistry& registry) {
    const auto add = [&](const char* name, const char* title, const char* titleZh, const char* description, CommandKind kind, std::vector<CommandParam> params, CommandResult (*run)(CommandContext&, const Args&)) {
        Command c;
        c.name = name;
        c.title = title;
        c.titleZh = titleZh;
        c.description = description;
        c.kind = kind;
        c.advanced = true;
        c.params = std::move(params);
        c.run = run;
        registry.add(std::move(c));
    };
    add("app_status", "Status", "状态", "Version, open song, audio device, server and connected AIs.", CommandKind::query, {}, appStatus);
    add("app_quit", "Quit", "退出", "Closes Bitlody. The user is asked about unsaved changes.", CommandKind::control, {optional("discard", schema::boolean("Without a window: throw away unsaved changes. Only when the user agrees"))}, appQuit);
    add("settings_get", "Read settings", "读取设置", "Shows the settings the user has changed, or one of them.", CommandKind::query, {optional("key", schema::text("e.g. \"ui.theme\""))}, settingsGet);
    add("settings_set", "Change setting", "修改设置", "Changes a setting of the app: ui.theme, ui.language (\"en\", \"zh\" or \"zh-Hant\"), ui.zoom (0.5 to 3), ui.reducedMotion, server.port and others. null brings back the default. Only when the user asks for it.", CommandKind::control,
        {required("key", schema::text("e.g. \"ui.theme\"")), optional("value", schema::raw("The new value; missing or null: the default"))}, settingsSet);
    add("guide", "Guide for AIs", "AI 使用指南", "How to work in Bitlody: the way of working, how notes are written, positions and units, good manners towards the user.", CommandKind::query, {}, guide);
    add("client_setup", "Connect an AI", "连接 AI", "How to connect an AI program to Bitlody: the command to run or the text to add to its configuration.", CommandKind::query, {optional("client", schema::oneOf(clientIds(), "Only this program"))}, clientSetupCommand);
}

}  // namespace bitlody::server
