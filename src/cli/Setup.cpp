#include "cli/Setup.h"

#include "api/server/ClientSetup.h"
#include "api/server/Discovery.h"
#include "cli/Console.h"
#include "core/Result.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string_view>
#include <utility>

namespace bitlody::cli {

using server::ClientSetup;

namespace {

std::string pathOf(const juce::File& f) { return f.getFullPathName().toStdString(); }

std::string trimmed(std::string_view text) {
    const auto first = text.find_first_not_of(" \t\r\n"), last = text.find_last_not_of(" \t\r\n");
    return first == std::string_view::npos ? std::string() : std::string(text.substr(first, last - first + 1));
}

// The blanks in front of the first line that has some, so that the file keeps its looks.
std::pair<int, char> indentOf(const std::string& text) {
    for (std::size_t at = text.find('\n'); at != std::string::npos; at = text.find('\n', at + 1)) {
        if (at + 1 >= text.size()) break;
        const char c = text[at + 1];
        if (c != ' ' && c != '\t') continue;
        const auto end = text.find_first_not_of(c, at + 1);
        return {static_cast<int>((end == std::string::npos ? text.size() : end) - at - 1), c};
    }
    return {2, ' '};
}

// The text of the file with Bitlody in it; empty when it is there already.
Result<std::string> withEntry(const std::string& before, const ClientSetup& s) {
    Json all = trimmed(before).empty() ? Json(Json::object()) : Json::parse(before, nullptr, false);
    if (!all.is_object()) return makeError("not_plain", tr("it has comments or a mistake, so only you can change it", "文件含有注释或格式错误，只能由你手动修改"));
    Json& servers = all["mcpServers"];
    if (servers.is_null()) servers = Json::object();
    if (!servers.is_object()) return makeError("not_plain", tr("\"mcpServers\" is no object", "“mcpServers”不是对象"));
    Json& entry = servers["bitlody"];
    if (entry == s.entry) return std::string();
    // What the user has added to the entry stays, such as a list of allowed tools.
    if (entry.is_object()) entry.update(s.entry);
    else entry = s.entry;
    const auto [width, blank] = indentOf(before);
    return all.dump(width, blank, false, Json::error_handler_t::replace) + "\n";
}

std::vector<std::string> linesOf(const std::string& text) {
    std::vector<std::string> lines;
    for (std::size_t at = 0; at < text.size();) {
        const auto end = std::min(text.find('\n', at), text.size());
        lines.push_back(text.substr(at, end - at));
        if (!lines.back().empty() && lines.back().back() == '\r') lines.back().pop_back();
        at = end + 1;
    }
    return lines;
}

// "[ mcp_servers . "bitlody" ]  # mine" -> "[mcp_servers.bitlody]"
std::string bare(const std::string& line) {
    std::string t = line.substr(0, line.find('#'));
    t.erase(std::remove_if(t.begin(), t.end(), [](char c) { return c == ' ' || c == '\t' || c == '"' || c == '\''; }), t.end());
    return t;
}
std::string keyOf(const std::string& line) { return bare(line.substr(0, line.find('='))); }
bool isTable(const std::string& line) { return bare(line).compare(0, 1, "[") == 0; }

// The same for TOML. Only our own table is touched, and there only what is missing or wrong.
Result<std::string> withTable(const std::string& before, const ClientSetup& s) {
    std::vector<std::string> lines = linesOf(before);
    const std::vector<std::string> wanted = linesOf(s.text);        // the first line is the name of the table
    const auto otherWay = [] { return makeError("not_plain", tr("Bitlody is set up there in another way", "其中已用另一种写法设置了 Bitlody")); };
    const auto start = std::find_if(lines.begin(), lines.end(), [&](const std::string& line) { return bare(line) == wanted.front(); });
    if (start == lines.end()) {
        // A second definition of the same name would make the file invalid.
        std::string table;
        for (const auto& line : lines) {
            if (isTable(line)) table = bare(line);
            else if ((table.empty() && keyOf(line).compare(0, 19, "mcp_servers.bitlody") == 0) || (table == "[mcp_servers]" && keyOf(line).compare(0, 7, "bitlody") == 0)) return otherWay();
        }
        while (!lines.empty() && trimmed(lines.back()).empty()) lines.pop_back();
        if (!lines.empty()) lines.emplace_back();
        lines.insert(lines.end(), wanted.begin(), wanted.end());
    } else {
        const auto first = start - lines.begin() + 1;
        bool changed = false;
        for (std::size_t i = 1; i < wanted.size(); ++i) {
            auto end = std::find_if(lines.begin() + first, lines.end(), isTable);
            while (end != lines.begin() + first && trimmed(*(end - 1)).empty()) --end;      // the blank line before the next table
            const auto same = std::find_if(lines.begin() + first, end, [&](const std::string& line) { return keyOf(line) == keyOf(wanted[i]); });
            if (same == end) {
                lines.insert(end, wanted[i]);
                changed = true;
            } else if (const std::string key = keyOf(wanted[i]); bare(*same) != bare(wanted[i]) && (key == "command" || key == "args")) {
                if (std::count(same->begin(), same->end(), '[') != std::count(same->begin(), same->end(), ']') || same->find("\"\"\"") != std::string::npos) return otherWay();     // goes on in the next line
                *same = wanted[i];
                changed = true;
            }
        }
        if (!changed) return std::string();
    }
    std::string out;
    for (const auto& line : lines) out += line + "\n";
    return out;
}

Result<void> apply(const ClientSetup& s, const juce::File& link) {
    const juce::File file = link.getLinkedTarget();         // some people keep their settings elsewhere and link to them
    const std::string before = file.loadFileAsString().toStdString();
    const auto after = s.toml ? withTable(before, s) : withEntry(before, s);
    if (!after) return after.error();
    if (after->empty()) {
        print(tr("Already set up: ", "已经设置好了：") + pathOf(file));
        return {};
    }
    juce::File backup;
    if (file.existsAsFile()) {
        backup = file.getSiblingFile(file.getFileName() + ".before-bitlody-" + juce::Time::getCurrentTime().formatted("%Y%m%d-%H%M%S"));
        if (!file.copyFileTo(backup)) return makeError("no_backup", tr("no backup could be made", "无法创建备份"));
    }
    const bool windowsLines = before.find("\r\n") != std::string::npos;
    const std::string text = windowsLines ? juce::String::fromUTF8(after->c_str()).replace("\n", "\r\n").toStdString() : *after;
    if (!server::writePrivateFile(file, text)) return makeError("not_written", tr("it cannot be written", "文件无法写入"));
    print(tr("Changed ", "已修改 ") + pathOf(file) + (backup == juce::File() ? "" : tr("\nThe file as it was: ", "\n修改前的文件：") + pathOf(backup)));
    return {};
}

int applyAll(const ClientSetup& s) {
    std::vector<juce::File> files;
    for (const auto& f : s.files)
        if (f.getParentDirectory().isDirectory()) files.push_back(f);
    if (files.empty()) files.push_back(s.files.front());
    int code = kOk;
    for (const auto& f : files) {
        const auto r = apply(s, f);
        if (r) continue;
        complain(tr("Not changed: ", "没有修改：") + pathOf(f) + ": " + r.error().message + tr(". Add this:\n", "。请手动加入：\n") + trimmed(s.text));
        code = kFailed;
    }
    if (code == kOk) print(s.id == "claude" || s.id == "gemini" || s.id == "vscode" ? tr("Start it again to use Bitlody.", "重新启动后即可使用 Bitlody。") : tr(s.note.c_str(), s.noteZh.c_str()));
    return code;
}

void describe(const ClientSetup& s) {
    if (!s.command.empty()) {
        print(tr("Run this in a terminal:\n", "在终端里运行：\n") + "  " + s.command);
    } else {
        std::vector<std::string> names;
        for (const auto& f : s.files) names.push_back(pathOf(f));
        std::string files;
        for (const auto& n : names) files += (files.empty() ? "" : tr("\n  or ", "\n  或 ")) + n;
        print(tr("Add this to\n  ", "把下面的内容加入\n  ") + files + "\n\n" + trimmed(s.text));
    }
    print("\n" + tr(s.note.c_str(), s.noteZh.c_str()));
    print(tr("\nTo have it done for you: bitlody-cli setup ", "\n让本程序代劳：bitlody-cli setup ") + s.id + " --write");
}

}  // namespace

int runSetup(const std::vector<std::string>& arguments) {
    std::string client;
    bool write = false, json = false;
    auto home = juce::File::getSpecialLocation(juce::File::userHomeDirectory);
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const std::string& a = arguments[i];
        if (a == "--write") write = true;
        else if (a == "--json") json = true;
        else if (a == "--home" && i + 1 < arguments.size()) home = juce::File::getCurrentWorkingDirectory().getChildFile(juce::String::fromUTF8(arguments[++i].c_str()));
        else if (client.empty() && !a.empty() && a[0] != '-') client = a;
        else {
            complain(tr("setup does not know ", "setup 不认识 ") + a);
            return kWrongUsage;
        }
    }
    const auto self = juce::File::getSpecialLocation(juce::File::currentExecutableFile);
    if (client.empty()) {
        if (write) {
            complain(tr("Say which program: bitlody-cli setup <program> --write", "请指明程序：bitlody-cli setup <程序> --write"));
            return kWrongUsage;
        }
        if (!json) print(tr("bitlody-cli setup <program>, one of:", "bitlody-cli setup <程序>，可选："));
        Json all = Json::array();
        for (const auto& id : server::clientIds()) {
            const auto s = server::clientSetup(id, self, home);
            if (!s) continue;
            const bool there = std::any_of(s->files.begin(), s->files.end(), [](const juce::File& f) { return f.exists(); });
            all.push_back({{"id", id}, {"title", s->title}, {"found", there}});
            if (!json) print("  " + id + std::string(id.size() < 16 ? 16 - id.size() : 1, ' ') + s->title + (there ? tr("  (found on this computer)", "  （本机已安装）") : ""));
        }
        if (json) print(all.dump());
        return kOk;
    }
    const auto s = server::clientSetup(client, self, home);
    if (!s) {
        std::string known;
        for (const auto& id : server::clientIds()) known += (known.empty() ? "" : ", ") + id;
        complain(tr("There is no setup for ", "没有这个程序的设置：") + client + tr(". Known are ", "。可选：") + known + ".");
        return kWrongUsage;
    }
    if (pathOf(self).find("/Volumes/") == 0 || pathOf(self).find("/AppTranslocation/") != std::string::npos)
        complain(tr("! Move Bitlody into the folder Applications first: it will not be found at this place later.", "! 请先把 Bitlody 移到“应用程序”文件夹，否则以后会找不到它。"));
    if (write) return applyAll(*s);
    if (!json) {
        describe(*s);
        return kOk;
    }
    std::vector<std::string> files;
    for (const auto& f : s->files) files.push_back(pathOf(f));
    print(Json{{"id", s->id}, {"title", s->title}, {"command", s->command}, {"files", files}, {"text", s->text}, {"note", s->note}}.dump());
    return kOk;
}

}  // namespace bitlody::cli
