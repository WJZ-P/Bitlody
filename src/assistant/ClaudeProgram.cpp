#include "assistant/ClaudeProgram.h"

#include "assistant/Text.h"

#include <juce_core/juce_core.h>

namespace bitlody::assistant {

namespace {

constexpr const char* kMark = "bitlody-path:";

std::string variable(const char* name) { return fromJuce(juce::SystemStats::getEnvironmentVariable(name, {})); }

bool isProgram(const std::string& path) {
    const juce::File file = juce::File::createFileWithoutCheckingPath(toJuce(path));
    return juce::File::isAbsolutePath(toJuce(path)) && file.existsAsFile();
}

// "2.1.308 (Claude Code)" -> "2.1.308". Something else with this name does not count.
std::string versionIn(const std::string& output) {
    const std::string text = trimmed(output);
    const auto name = text.find("(Claude Code)");
    if (name == std::string::npos) return {};
    const auto line = text.rfind('\n', name);
    return trimmed(text.substr(line == std::string::npos ? 0 : line + 1, name - (line == std::string::npos ? 0 : line + 1)));
}

#if JUCE_WINDOWS
std::string inSearchPath() {
    const auto folders = juce::StringArray::fromTokens(toJuce(variable("PATH")), ";", "\"");
    for (const char* name : {"claude.exe", "claude.cmd"})
        for (const auto& folder : folders) {
            const juce::String clean = folder.unquoted().trim();
            if (juce::File::isAbsolutePath(clean) && juce::File(clean).getChildFile(name).existsAsFile()) return fromJuce(juce::File(clean).getChildFile(name).getFullPathName());
        }
    return {};
}
#endif

}  // namespace

ProgramStart ClaudeProgram::start(std::vector<std::string> arguments, const std::string& input) const {
    ProgramStart s;
    if (!searchPath.empty()) s.environment.emplace_back("PATH", searchPath);
    if (shell.empty()) {
        s.program = path;
        s.arguments = std::move(arguments);
        s.input = input;
        return s;
    }
    // The input goes directly to claude: scripts that the shell runs first must not swallow it.
    s.program = shell;
    s.arguments = {"-ilc", "p=\"$1\"; shift; claude \"$@\" < \"$p\"", "claude", input.empty() ? "/dev/null" : input};
    s.arguments.insert(s.arguments.end(), arguments.begin(), arguments.end());
    return s;
}

std::vector<std::string> usualPlaces(const std::string& home) {
    std::vector<std::string> out;
   #if JUCE_WINDOWS
    const juce::File base(toJuce(home));
    for (const char* place : {".local/bin/claude.exe", "AppData/Roaming/npm/claude.cmd", "AppData/Local/Microsoft/WinGet/Links/claude.exe", "scoop/shims/claude.exe", ".bun/bin/claude.exe", "AppData/Local/Volta/bin/claude.exe", "AppData/Local/pnpm/claude.cmd"})
        out.push_back(fromJuce(base.getChildFile(place).getFullPathName()));
   #else
    for (const char* place : {"/.local/bin", "/.claude/local", "/.bun/bin", "/.volta/bin", "/.npm-global/bin", "/bin"}) out.push_back(home + place + "/claude");
    for (const char* place : {"/opt/homebrew/bin", "/usr/local/bin", "/usr/bin"}) out.push_back(std::string(place) + "/claude");
   #endif
    return out;
}

ClaudeProgram askShell(const std::string& shell, const std::vector<std::pair<std::string, std::string>>& environment, const std::function<bool()>& stopped) {
    ClaudeProgram found;
    ProgramStart ask;
    ask.program = shell;
    ask.arguments = {"-ilc", std::string("printf '\\n") + kMark + "%s\\n' \"$PATH\"; command -v claude; true"};
    ask.environment = environment;
    static constexpr int kPatience = 8000;
    const auto output = outputOf(ask, kPatience, stopped);
    if (!output) return found;
    // What the user's own scripts print comes before the mark.
    const auto mark = output->rfind(kMark);
    if (mark == std::string::npos) return found;
    const std::string rest = output->substr(mark + std::string(kMark).size());
    const auto end = rest.find('\n');
    found.searchPath = trimmed(rest.substr(0, end));
    const std::string answer = end == std::string::npos ? std::string() : firstLine(rest.substr(end + 1), 1000);
    if (isProgram(answer)) found.path = answer;
    else if (!answer.empty()) found.shell = shell;          // "claude" for a function, "alias claude=..." for an alias
    return found;
}

ClaudeProgram findClaude(const std::function<bool()>& stopped) {
    const std::string home = fromJuce(juce::File::getSpecialLocation(juce::File::userHomeDirectory).getFullPathName());
    ClaudeProgram found;
   #if JUCE_WINDOWS
    found.path = inSearchPath();
   #else
    const std::string shell = variable("SHELL");
    if (endsWith(shell, "/zsh") || endsWith(shell, "/bash")) found = askShell(shell, {}, stopped);
   #endif
    if (!found.found())
        for (const auto& place : usualPlaces(home))
            if (isProgram(place)) {
                found.path = place;
                break;
            }
    if (!found.found()) return found;
    static constexpr int kPatience = 15000;
    const auto output = outputOf(found.start({"--version"}, {}), kPatience, stopped);
    found.version = output ? versionIn(*output) : std::string();
    if (found.version.empty()) return {};
    return found;
}

}  // namespace bitlody::assistant
