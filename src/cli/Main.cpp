// bitlody-cli: Bitlody from the terminal and from scripts, and the connection for AI programs.
//
//     bitlody-cli call track_add --name Bass
//     bitlody-cli call notes_write '{"clip": "c4", "text": "..."}'
//     bitlody-cli mcp                             what AI programs start; see Bridge.h
//
// It starts in a moment and has no window of its own: everything happens in the running desktop app.
#include "cli/Bridge.h"
#include "cli/Console.h"
#include "cli/Http.h"
#include "cli/Server.h"
#include "cli/Setup.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::cli {

using server::Discovery;

namespace {

std::string textOf(const Json& object, const char* key) {
    if (!object.is_object()) return {};
    const auto it = object.find(key);
    return it != object.end() && it->is_string() ? it->get<std::string>() : std::string();
}
Json memberOf(const Json& object, const char* key) {
    if (!object.is_object()) return {};
    const auto it = object.find(key);
    return it == object.end() ? Json() : *it;
}
std::string dump(const Json& value, int indent = -1) { return value.dump(indent, ' ', false, Json::error_handler_t::replace); }
juce::String toJuce(const std::string& text) { return juce::String::fromUTF8(text.c_str()); }

int failed(const Error& e, int code) {
    complain(e.message + (e.hint.empty() ? "" : "\n" + e.hint));
    return code;
}
int wrongUsage(const std::string& what) {
    complain(what + "\n" + tr("bitlody-cli --help shows what there is.", "运行 bitlody-cli --help 查看用法。"));
    return kWrongUsage;
}

std::string helpText() {
    return tr(
        "bitlody-cli controls the running Bitlody.\n"
        "\n"
        "  bitlody-cli call <command> [parameters]   run a command\n"
        "  bitlody-cli list [words]                  all commands, or those with these words\n"
        "  bitlody-cli describe <command>            what a command does and its parameters\n"
        "  bitlody-cli status                        version, open song, audio, who is connected\n"
        "  bitlody-cli events [types]                what happens in Bitlody, one line of JSON each,\n"
        "                                            e.g. \"events song transport\"\n"
        "  bitlody-cli guide                         how AIs work in Bitlody\n"
        "  bitlody-cli setup [program] [--write]     connect an AI program: claude, codex, gemini,\n"
        "                                            cursor, vscode, claude-desktop\n"
        "  bitlody-cli mcp                           MCP server for AI programs (they start it)\n"
        "\n"
        "Parameters of \"call\" are one of:\n"
        "  --name Bass --level -6                    one by one\n"
        "  '{\"name\": \"Bass\", \"level\": -6}'           as JSON\n"
        "  --file params.json                        JSON from a file\n"
        "  -                                         JSON from the standard input\n"
        "PowerShell removes quotation marks from JSON: use one of the other ways there.\n"
        "\n"
        "Options, in front of the command after \"call\":\n"
        "  --json                                    the complete answer as one line of JSON\n"
        "  --save <file>                             write the picture in the answer to this file\n"
        "  --port <n>                                talk to the Bitlody on this port\n"
        "  --settings-dir <folder>                   talk to the Bitlody with this settings folder\n"
        "  --no-launch                               fail when Bitlody is closed instead of starting it\n"
        "  --headless                                start Bitlody without a window\n"
        "\n"
        "Exit codes: 0 done, 1 the command has failed, 2 wrong usage, 3 Bitlody cannot be reached.",
        "bitlody-cli 用来控制正在运行的 Bitlody。\n"
        "\n"
        "  bitlody-cli call <命令> [参数]            运行一个命令\n"
        "  bitlody-cli list [关键词]                 列出全部命令，或包含关键词的命令\n"
        "  bitlody-cli describe <命令>               命令的作用和参数\n"
        "  bitlody-cli status                        版本、打开的歌曲、音频、已连接的程序\n"
        "  bitlody-cli events [类型]                 实时输出发生的事，每行一个 JSON，\n"
        "                                            例如 events song transport\n"
        "  bitlody-cli guide                         AI 使用指南\n"
        "  bitlody-cli setup [程序] [--write]        连接 AI 程序：claude、codex、gemini、\n"
        "                                            cursor、vscode、claude-desktop\n"
        "  bitlody-cli mcp                           供 AI 程序启动的 MCP 服务\n"
        "\n"
        "call 的参数可以这样写：\n"
        "  --name Bass --level -6                    逐个给出\n"
        "  '{\"name\": \"Bass\", \"level\": -6}'           JSON\n"
        "  --file params.json                        从文件读取 JSON\n"
        "  -                                         从标准输入读取 JSON\n"
        "PowerShell 会去掉 JSON 里的引号，请在那里使用其他写法。\n"
        "\n"
        "选项写在 call 之后、命令名之前：\n"
        "  --json                                    以一行 JSON 输出完整结果\n"
        "  --save <文件>                             把结果里的图片存为文件\n"
        "  --port <n>                                连接这个端口上的 Bitlody\n"
        "  --settings-dir <文件夹>                   连接使用这个设置文件夹的 Bitlody\n"
        "  --no-launch                               Bitlody 没有运行时直接报错，不启动它\n"
        "  --headless                                启动时不显示窗口\n"
        "\n"
        "退出码：0 完成，1 命令失败，2 用法错误，3 无法连接 Bitlody。");
}

// ------------------------------------------------------------------------------------- arguments
struct Arguments {
    Options options = optionsFromEnvironment();
    bool json = false, write = false;
    std::string save;
    std::vector<std::string> rest;      // the verb and what belongs to it
    std::string problem;
};

// Options may stand anywhere, but behind "call <command>" everything belongs to the command.
Arguments read(std::vector<std::string> all) {
    Arguments out;
    for (std::size_t i = 0; i < all.size() && out.problem.empty(); ++i) {
        const std::string& a = all[i];
        const auto next = [&]() -> std::string {
            if (i + 1 < all.size()) return all[++i];
            out.problem = a + tr(" needs a value.", " 需要一个值。");
            return {};
        };
        if (out.rest.size() >= 2 && out.rest[0] == "call") out.rest.push_back(a);
        else if (a == "--json") out.json = true;
        else if (a == "--save") out.save = next();
        else if (a == "--no-launch") out.options.launch = false;
        else if (a == "--headless") out.options.headless = true;
        else if (a == "--port") {
            const std::string text = next();
            out.options.port = toJuce(text).getIntValue();
            if (out.problem.empty() && (text.find_first_not_of("0123456789") != std::string::npos || out.options.port < 1 || out.options.port > 65535)) out.problem = "--port " + text + tr(" is no port.", " 不是端口号。");
        } else if (a == "--settings-dir") {
            const std::string text = next();
            if (text.empty()) continue;
            out.options.settingsDir = juce::File::getCurrentWorkingDirectory().getChildFile(toJuce(text));
            out.options.ownSettingsDir = true;
        } else out.rest.push_back(a);
    }
    return out;
}

// What the command expects under this name; null when it is not known.
Json schemaOf(const Json& cache, const std::string& command, const std::string& param) {
    for (const auto& c : memberOf(cache, "commands"))
        if (textOf(c, "name") == command) return memberOf(memberOf(memberOf(c, "schema"), "properties"), param.c_str());
    return {};
}

// "-6" is a number, unless the command wants a text there: a track may be called "808".
Json valueOf(const std::string& text, const Json& schema) {
    const bool structured = !text.empty() && (text[0] == '{' || text[0] == '[' || text[0] == '"');
    const bool anything = schema.is_object() && textOf(schema, "type").empty();
    if (!structured && !anything) return text;          // the app turns "-6" into a number where one belongs
    Json value = Json::parse(text, nullptr, false);
    return value.is_discarded() ? Json(text) : value;
}

Result<Json> object(const std::string& text) {
    Json value = Json::parse(text, nullptr, false);
    if (!value.is_object()) return makeError("invalid_params", tr("The parameters are no JSON object: ", "参数不是 JSON 对象：") + text.substr(0, 200), tr("Write them like {\"name\": \"Bass\"}, or as --name Bass.", "请写成 {\"name\": \"Bass\"} 或 --name Bass。"));
    return value;
}

// `words` are the arguments behind "call <command>".
Result<Json> paramsFrom(const std::vector<std::string>& words, const std::string& command, const Json& cache) {
    if (words.empty()) return Json(Json::object());
    if (words[0] == "-") return object(readAll());
    if (words[0] == "--file" && words.size() == 2) {
        const auto file = juce::File::getCurrentWorkingDirectory().getChildFile(toJuce(words[1]));
        if (!file.existsAsFile()) return makeError("not_found", tr("There is no file ", "没有这个文件：") + file.getFullPathName().toStdString() + ".");
        return object(file.loadFileAsString().toStdString());
    }
    if (words[0].compare(0, 1, "{") == 0 && words.size() == 1) return object(words[0]);

    Json params = Json::object();
    for (std::size_t i = 0; i < words.size(); ++i) {
        if (words[i].compare(0, 2, "--") != 0 || words[i].size() < 3) return makeError("invalid_params", words[i] + tr(" stands alone. Parameters look like --name Bass.", " 前面缺少参数名。参数要写成 --name Bass。"), words[i].compare(0, 1, "{") == 0 ? tr("JSON has to be one argument, in quotation marks.", "JSON 必须放在引号里，作为一个参数。") : "");
        std::string name = words[i].substr(2), value;
        const auto equals = name.find('=');
        const bool hasNext = i + 1 < words.size() && words[i + 1].compare(0, 2, "--") != 0;
        std::optional<std::string> given;
        if (equals != std::string::npos) {
            given = name.substr(equals + 1);
            name.resize(equals);
        } else if (hasNext) {
            given = words[++i];
        }
        std::replace(name.begin(), name.end(), '-', '_');
        params[name] = given ? valueOf(*given, schemaOf(cache, command, name)) : Json(true);       // "--solo" alone switches it on
    }
    return params;
}

// ------------------------------------------------------------------------------------- the commands
struct Answer {
    Json result;                        // of the JSON-RPC message
    std::optional<Error> error;
    int code = kOk;
};

Answer run(const Discovery& to, const std::string& command, const Json& params) {
    Outgoing q;
    q.method = "POST";
    q.path = "/rpc";
    q.body = dump({{"jsonrpc", "2.0"}, {"id", 1}, {"method", command}, {"params", params}});
    q.headers = {{"Accept", "application/json, text/event-stream"}, {"User-Agent", "bitlody-cli/" BITLODY_VERSION}};
    Json message;
    q.onEvent = [&](const std::string&, const std::string& data) {
        message = Json::parse(data, nullptr, false);
        if (textOf(message, "method") != "progress") return true;
        const Json p = memberOf(message, "params"), percent = memberOf(p, "percent");
        showProgress((percent.is_number() ? std::to_string(static_cast<int>(std::lround(percent.get<double>()))) + "% " : "") + textOf(p, "message"));
        return true;
    };
    const Reply reply = request(to, q);
    if (reply.status == 0) return {{}, makeError("not_reachable", reply.sent ? tr("The connection was lost before the answer came, so it may or may not have happened.", "还没收到结果连接就断开了，命令可能已经执行，也可能没有。") : tr("Bitlody does not answer.", "Bitlody 没有响应。")), kNotReachable};
    if (!reply.isStream()) message = Json::parse(reply.body, nullptr, false);
    if (const Json e = memberOf(message, "error"); e.is_object()) return {{}, makeError(textOf(memberOf(e, "data"), "code"), textOf(e, "message"), textOf(memberOf(e, "data"), "hint")), kFailed};
    if (const Json result = memberOf(message, "result"); result.is_object()) return {result, std::nullopt, kOk};
    return {{}, makeError("not_reachable", tr("Unexpected answer: ", "意外的回复：") + reply.body.substr(0, 300)), kNotReachable};
}

// Writes the pictures of an answer: "mix.png", "mix-2.png"...
bool save(const Json& images, const std::string& path) {
    const auto first = juce::File::getCurrentWorkingDirectory().getChildFile(toJuce(path));
    int number = 0;
    for (const auto& image : images) {
        const auto file = ++number == 1 ? first : first.getSiblingFile(first.getFileNameWithoutExtension() + "-" + juce::String(number) + first.getFileExtension());
        juce::MemoryOutputStream bytes;
        if (!juce::Base64::convertFromBase64(bytes, toJuce(textOf(image, "data"))) || !file.replaceWithData(bytes.getData(), bytes.getDataSize())) {
            complain(tr("Cannot write ", "无法写入 ") + file.getFullPathName().toStdString());
            return false;
        }
        complain(tr("Saved ", "已保存 ") + file.getFullPathName().toStdString());
    }
    return true;
}

int call(const Arguments& a) {
    if (a.rest.size() < 2) return wrongUsage(tr("Which command? bitlody-cli list shows them.", "请给出命令名，bitlody-cli list 可列出全部命令。"));
    const std::string& command = a.rest[1];
    const auto params = paramsFrom({a.rest.begin() + 2, a.rest.end()}, command, readCache(a.options));
    if (!params) return failed(params.error(), kWrongUsage);
    const auto to = findOrStart(a.options);
    if (!to) return failed(to.error(), kNotReachable);
    const Answer answer = run(*to, command, *params);
    if (answer.error) {
        if (a.json) print(dump({{"error", {{"code", answer.error->code}, {"message", answer.error->message}, {"hint", answer.error->hint}}}}));
        else failed(*answer.error, answer.code);
        return answer.code;
    }
    const Json images = memberOf(answer.result, "images"), data = memberOf(answer.result, "data");
    if (!images.empty() && !a.save.empty() && !save(images, a.save)) return kFailed;
    if (a.json) {
        print(dump(answer.result));
        return kOk;
    }
    const std::string text = textOf(answer.result, "text");
    print(!text.empty() ? text : data.empty() ? "ok" : dump(data, 2));
    for (const auto& w : memberOf(answer.result, "warnings")) complain("! " + (w.is_string() ? w.get<std::string>() : dump(w)));
    if (!images.empty() && a.save.empty()) complain(tr("! The answer has a picture. Get it with: bitlody-cli call --save picture.png ", "! 结果里有图片，可以这样保存：bitlody-cli call --save picture.png ") + command);
    return kOk;
}

// Every start of Bitlody writes down its commands, so this also works while it is closed.
Result<Json> commandsOf(const Options& options) {
    const Json cache = memberOf(readCache(options), "commands");
    if (cache.is_array()) return cache;
    return makeError("not_running", tr("Bitlody has not run yet on this computer, so its commands are not known.", "这台电脑上还没有运行过 Bitlody，所以还不知道有哪些命令。"), tr("Start it once.", "请先启动一次。"));
}

int list(const Arguments& a) {
    const auto commands = commandsOf(a.options);
    if (!commands) return failed(commands.error(), kNotReachable);
    Json found = Json::array();
    std::string text;
    for (const auto& c : *commands) {
        const auto all = toJuce(textOf(c, "name") + " " + textOf(c, "title") + " " + textOf(c, "titleZh") + " " + textOf(c, "description"));
        if (!std::all_of(a.rest.begin() + 1, a.rest.end(), [&](const std::string& word) { return all.containsIgnoreCase(toJuce(word)); })) continue;
        found.push_back(c);
        const std::string name = textOf(c, "name");
        text += (text.empty() ? "" : "\n") + name + std::string(name.size() < 24 ? 24 - name.size() : 1, ' ') + tr(textOf(c, "title").c_str(), textOf(c, "titleZh").c_str());
    }
    if (a.json) print(dump(found));
    else if (text.empty()) complain(tr("No command matches.", "没有匹配的命令。"));
    else print(text);
    return found.empty() ? kFailed : kOk;
}

int describe(const Arguments& a) {
    if (a.rest.size() != 2) return wrongUsage(tr("Name one command.", "请给出一个命令名。"));
    const auto commands = commandsOf(a.options);
    if (!commands) return failed(commands.error(), kNotReachable);
    std::string similar;
    for (const auto& c : *commands) {
        if (textOf(c, "name") == a.rest[1]) {
            const std::string params = textOf(c, "params");
            print(a.json ? dump(c) : textOf(c, "name") + " [" + textOf(c, "kind") + "] " + textOf(c, "description") + "\n" + (params.empty() ? tr("  (no parameters)", "  （没有参数）") : params.substr(0, params.find_last_not_of('\n') + 1)));
            return kOk;
        }
        if (toJuce(textOf(c, "name")).containsIgnoreCase(toJuce(a.rest[1]))) similar += (similar.empty() ? "" : ", ") + textOf(c, "name");
    }
    return failed(makeError("unknown_command", tr("There is no command ", "没有这个命令：") + a.rest[1] + ".", similar.empty() ? "" : tr("Did you mean ", "你是不是要找 ") + similar + "?"), kFailed);
}

int status(const Arguments& a) {
    const auto to = findServer(a.options);
    if (!to) {
        if (a.json) print(dump({{"running", false}}));
        else complain(tr("Bitlody is not running.", "Bitlody 没有运行。"));
        return kNotReachable;
    }
    const Answer answer = run(*to, "app_status", Json::object());
    if (answer.error) return failed(*answer.error, answer.code);
    print(a.json ? dump(memberOf(answer.result, "data")) : textOf(answer.result, "text"));
    if (a.json || a.options.port > 0) return kOk;
    std::string others;
    for (const auto& d : server::readDiscoveries(a.options.settingsDir))
        if (d.instance != to->instance && isAlive(d)) others += (others.empty() ? "" : ", ") + std::to_string(d.port);
    if (!others.empty()) print(tr("also running: port ", "同时运行的还有：端口 ") + others + tr(" (choose it with --port)", "（用 --port 选择）"));
    return kOk;
}

int events(const Arguments& a) {
    const auto to = findServer(a.options);
    if (!to) return failed(makeError("not_running", tr("Bitlody is not running.", "Bitlody 没有运行。")), kNotReachable);
    Outgoing q;
    q.path = "/events";
    for (std::size_t i = 1; i < a.rest.size(); ++i) q.path += (i == 1 ? "?types=" : ",") + juce::URL::addEscapeChars(toJuce(a.rest[i]), true).toStdString();
    q.headers = {{"Accept", "text/event-stream"}};
    q.onEvent = [](const std::string& type, const std::string& data) {
        Json line = {{"event", type}};
        if (const Json content = Json::parse(data, nullptr, false); content.is_object()) line.update(content);
        print(dump(line));
        return outputIsOpen();
    };
    const Reply reply = request(*to, q);
    if (reply.isStream()) return kOk;           // it lasts until Bitlody is closed
    return failed(makeError("not_reachable", reply.status == 0 ? tr("Bitlody does not answer.", "Bitlody 没有响应。") : reply.body), kNotReachable);
}

int guide(const Arguments& a) {
    const std::string text = textOf(readCache(a.options), "guide");
    if (text.empty()) return failed(makeError("not_running", tr("Bitlody has not run yet on this computer, so there is no guide.", "这台电脑上还没有运行过 Bitlody，所以还没有指南。"), tr("Start it once.", "请先启动一次。")), kNotReachable);
    print(text.substr(0, text.find_last_not_of('\n') + 1));
    return kOk;
}

int start(const std::vector<std::string>& words) {
    const Arguments a = read(words);
    // The language of Bitlody, or else of the computer.
    const Json settings = Json::parse(a.options.settingsDir.getChildFile("settings.json").loadFileAsString().toStdString(), nullptr, false);
    const std::string language = textOf(settings, "ui.language");
    speakChinese(language.empty() ? juce::SystemStats::getUserLanguage().startsWithIgnoreCase("zh") : language.compare(0, 2, "zh") == 0);

    if (!a.problem.empty()) return wrongUsage(a.problem);
    const std::string verb = a.rest.empty() ? std::string("--help") : a.rest[0];
    if (verb == "--help" || verb == "-h" || verb == "help") {
        print(helpText());
        return a.rest.empty() ? kWrongUsage : kOk;
    }
    if (verb == "--version" || verb == "version") {
        print("bitlody-cli " BITLODY_VERSION);
        return kOk;
    }
    if (verb == "mcp") return a.rest.size() == 1 ? runBridge(a.options) : wrongUsage(tr("mcp takes no parameters.", "mcp 不需要参数。"));
    if (verb == "call") return call(a);
    if (verb == "list") return list(a);
    if (verb == "describe") return describe(a);
    if (verb == "status") return status(a);
    if (verb == "events") return events(a);
    if (verb == "guide") return guide(a);
    if (verb == "setup") {
        std::vector<std::string> rest(a.rest.begin() + 1, a.rest.end());
        if (a.json) rest.push_back("--json");
        return runSetup(rest);
    }
    return wrongUsage(tr("There is no ", "没有这个功能：") + verb + ".");
}

}  // namespace
}  // namespace bitlody::cli

int main(int argc, char** argv) {
    bitlody::cli::prepareConsole();
    return bitlody::cli::start(bitlody::cli::argumentsOf(argc, argv));
}
