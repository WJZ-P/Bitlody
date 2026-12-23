#pragma once
// How each AI program is told about Bitlody. All of them start `bitlody-cli mcp`, which finds the running
// app by itself, so neither port nor token appear in their configuration.
// Used by the command "client_setup" and by `bitlody-cli setup`. Header only, like Discovery.h.
#include "core/Json.h"

#include <juce_core/juce_core.h>

#include <optional>
#include <string>
#include <vector>

namespace bitlody::server {

struct ClientSetup {
    std::string id, title;                  // "claude", "Claude Code"
    std::string command;                    // what to type into a terminal; empty: the file has to be edited
    std::vector<juce::File> files;          // where its configuration lives. More than one: all that exist
    bool toml = false;                      // otherwise JSON with the entry in "mcpServers"
    Json entry;                             // JSON: the value of "bitlody"
    std::string text;                       // what to add to the file, as text
    std::string note, noteZh;
};

inline const std::vector<std::string>& clientIds() {
    static const std::vector<std::string> ids = {"claude", "codex", "gemini", "cursor", "vscode", "claude-desktop"};
    return ids;
}

// The program next to the desktop app. `running` is the file of either of them.
inline juce::File cliNextTo(const juce::File& running) {
   #if JUCE_WINDOWS
    return running.getSiblingFile("bitlody-cli.exe");
   #else
    return running.getSiblingFile("bitlody-cli");
   #endif
}

inline std::optional<ClientSetup> clientSetup(const std::string& id, const juce::File& cli, const juce::File& home) {
    const std::string program = cli.getFullPathName().toStdString();
    const std::string quoted = program.find(' ') == std::string::npos ? program : "\"" + program + "\"";
    ClientSetup s;
    s.id = id;
    s.entry = {{"command", program}, {"args", {"mcp"}}};
    if (id == "claude") {
        s.title = "Claude Code";
        s.command = "claude mcp add --scope user bitlody -- " + quoted + " mcp";
        s.files = {home.getChildFile(".claude.json")};
        s.entry = {{"type", "stdio"}, {"command", program}, {"args", {"mcp"}}, {"env", Json::object()}};
        s.note = "Then type /mcp in Claude Code to see whether it is connected.";
        s.noteZh = "然后在 Claude Code 里输入 /mcp 查看是否已连接。";
    } else if (id == "codex") {
        s.title = "Codex";
        s.command = "codex mcp add bitlody -- " + quoted + " mcp";
        s.files = {home.getChildFile(".codex/config.toml")};
        s.toml = true;
        // JSON strings are valid TOML strings. Rendering a song takes longer than the 60 s that are usual.
        s.text = "[mcp_servers.bitlody]\ncommand = " + Json(program).dump() + "\nargs = [\"mcp\"]\nstartup_timeout_sec = 30\ntool_timeout_sec = 300\n";
        s.note = "Start Codex again afterwards.";
        s.noteZh = "之后请重新启动 Codex。";
    } else if (id == "gemini") {
        s.title = "Gemini CLI";
        s.command = "gemini mcp add -s user bitlody " + quoted + " mcp";
        s.files = {home.getChildFile(".gemini/settings.json")};
        s.note = "Gemini CLI shows the server as disabled until the folder you work in is trusted.";
        s.noteZh = "在信任当前文件夹之前，Gemini CLI 会把它显示为已停用。";
    } else if (id == "cursor") {
        s.title = "Cursor";
        s.files = {home.getChildFile(".cursor/mcp.json")};
        s.entry = {{"type", "stdio"}, {"command", program}, {"args", {"mcp"}}};
        s.note = "Then switch it on in Cursor under Settings > MCP.";
        s.noteZh = "然后在 Cursor 的 Settings > MCP 里启用它。";
    } else if (id == "vscode") {
        s.title = "VS Code (Copilot)";
        s.files = {home.getChildFile(".copilot/mcp-config.json")};
        s.entry = {{"type", "stdio"}, {"command", program}, {"args", {"mcp"}}, {"tools", {"*"}}};
        s.note = "Older versions of VS Code do not read this file. For them run: code --add-mcp with {\"name\":\"bitlody\",\"command\":...,\"args\":[\"mcp\"]}.";
        s.noteZh = "旧版 VS Code 不读取这个文件，请改用 code --add-mcp。";
    } else if (id == "claude-desktop") {
        s.title = "Claude Desktop";
       #if JUCE_WINDOWS
        // The installer from the web and the one from the store read different copies.
        const auto roaming = home.getChildFile("AppData/Roaming/Claude"), local = home.getChildFile("AppData/Local");
        s.files = {roaming.getChildFile("claude_desktop_config.json"), local.getChildFile("Claude-Data/Claude_pzs8sxrjxfjjc/claude_desktop_config.json"),
                   local.getChildFile("Packages/Claude_pzs8sxrjxfjjc/LocalCache/Roaming/Claude/claude_desktop_config.json")};
       #elif JUCE_MAC
        s.files = {home.getChildFile("Library/Application Support/Claude/claude_desktop_config.json")};
       #else
        s.files = {home.getChildFile(".config/Claude/claude_desktop_config.json")};
       #endif
        s.note = "Quit Claude completely (on Windows from the tray icon) and start it again.";
        s.noteZh = "请完全退出 Claude（Windows 上从托盘图标退出）再重新打开。";
    } else {
        return std::nullopt;
    }
    if (!s.toml) s.text = Json{{"mcpServers", {{"bitlody", s.entry}}}}.dump(2) + "\n";
    return s;
}

}  // namespace bitlody::server
