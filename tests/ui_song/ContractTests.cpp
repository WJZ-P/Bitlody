// What no single module can check for itself: everything that a button, a menu or a shortcut asks for exists and
// accepts what it gets, and everything a person can see is there in both languages.
#include "api/Session.h"
#include "devices/Device.h"
#include "gfx/Canvas.h"
#include "ui/overlay/Shortcuts.h"

#include <juce_events/juce_events.h>

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <cctype>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace bitlody;
using namespace bitlody::ui;

namespace {

std::unique_ptr<Session> quietSession() {
    SessionOptions o;
    o.openAudioDevice = false;
    o.startServer = false;
    return createSession(o);
}

bool isWordChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; }

// The string literals in one argument of a call. `at` is behind the opening bracket.
std::vector<std::string> literalsInArgument(const std::string& code, std::size_t at, int argument) {
    std::vector<std::string> found;
    int depth = 0, index = 0;
    for (; at < code.size(); ++at) {
        const char c = code[at];
        if (c == '"') {
            std::string text;
            for (++at; at < code.size() && code[at] != '"'; ++at) {
                if (code[at] == '\\') ++at;
                text += code[at];
            }
            if (index == argument && depth == 0) found.push_back(text);
        } else if (c == '(' || c == '{' || c == '[') {
            ++depth;
        } else if (c == ')' || c == '}' || c == ']') {
            if (--depth < 0) break;
        } else if (c == ',' && depth == 0 && ++index > argument) {
            break;
        }
    }
    return found;
}

struct Use { std::string name, where; };

// Names given to a function anywhere in the interface: `ui.run("track_add", ...)`.
std::vector<Use> usesOf(const std::string& function, int argument) {
    std::vector<Use> uses;
    for (const char* folder : {"/src/ui", "/src/app"}) {
        const juce::File root(juce::String::fromUTF8(BITLODY_SOURCE_DIR) + folder);
        for (const auto& file : root.findChildFiles(juce::File::findFiles, true, "*.cpp;*.h")) {
            const auto path = file.getRelativePathFrom(root).replaceCharacter('\\', '/');
            if (path.startsWith("concept/") || path.startsWith("gallery/")) continue;      // drawings, never clicked
            // Comments may quote anything.
            std::string code;
            for (const auto& line : juce::StringArray::fromLines(file.loadFileAsString())) code += line.trimStart().startsWith("//") ? "\n" : line.toStdString() + "\n";
            for (std::size_t at = code.find(function + "("); at != std::string::npos; at = code.find(function + "(", at + 1)) {
                if (at > 0 && isWordChar(code[at - 1])) continue;
                const auto line = 1 + std::count(code.begin(), code.begin() + static_cast<std::ptrdiff_t>(at), '\n');
                for (const auto& name : literalsInArgument(code, at + function.size() + 1, argument))
                    uses.push_back({name, path.toStdString() + ":" + std::to_string(line)});
            }
        }
    }
    return uses;
}

bool looksLikeCommand(const std::string& s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

bool looksLikeIcon(const std::string& s) {
    return !s.empty() && s[0] >= 'a' && s[0] <= 'z' && std::all_of(s.begin(), s.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.'; });
}

}  // namespace

TEST_CASE("buttons and menus run commands that exist") {
    juce::ScopedJuceInitialiser_GUI init;
    const auto session = quietSession();
    std::vector<Use> uses = usesOf("run", 0);
    for (auto& more : {usesOf("ask", 0), usesOf("commandItem", 1), usesOf("textForCommand", 0)}) uses.insert(uses.end(), more.begin(), more.end());
    CHECK(uses.size() > 20);
    for (const auto& u : uses) {
        if (!looksLikeCommand(u.name)) continue;
        INFO(u.where << " runs \"" << u.name << "\"");
        CHECK(session->commands().find(u.name) != nullptr);
    }
}

TEST_CASE("every shortcut leads somewhere") {
    juce::ScopedJuceInitialiser_GUI init;
    const auto session = quietSession();
    const Shortcuts windows(session->settings(), false), mac(session->settings(), true);
    for (const auto* keys : {&windows, &mac}) {
        for (const auto& s : keys->all()) {
            INFO(s.id);
            CHECK_FALSE(s.title.empty());
            CHECK_FALSE(s.titleZh.empty());
            if (s.command.empty()) continue;            // a panel or the window does it
            const Command* command = session->commands().find(s.command);
            REQUIRE(command != nullptr);
            Json params = s.params;
            const auto valid = validateJson(params, command->inputSchema(), s.command);
            INFO((valid ? std::string() : valid.error().message));
            CHECK(valid.ok());
        }
        for (const auto& c : keys->conflicts()) {
            INFO(c.first->id << " and " << c.second->id << " are both on " << c.key.text(false));
            CHECK(false);
        }
    }
    std::vector<Use> uses = usesOf("runShortcut", 1);
    for (auto& more : {usesOf("shortcutItem", 1), usesOf("canRunShortcut", 1)}) uses.insert(uses.end(), more.begin(), more.end());
    for (const auto& u : uses) {
        INFO(u.where << " uses the shortcut \"" << u.name << "\"");
        CHECK(windows.byId(u.name) != nullptr);
    }
}

TEST_CASE("every icon that is used exists") {
    juce::ScopedJuceInitialiser_GUI init;
    const auto session = quietSession();                // registers the devices
    const gfx::Resources resources;
    // Functions with the position of the icon in their arguments.
    constexpr std::pair<const char*, int> places[] = {
        {"icon", 0}, {"iconIn", 0}, {"setIcon", 0}, {"item", 1}, {"submenu", 1}, {"commandItem", 3}, {"shortcutItem", 2}, {"setAction", 1},
        {"make_unique<Button>", 2}, {"make_unique<IconButton>", 1}, {"make_unique<Chip>", 2}, {"make_unique<EmptyState>", 1}, {"make_unique<TextField>", 2}};
    for (const auto& [function, argument] : places) {
        for (const auto& u : usesOf(function, argument)) {
            if (!looksLikeIcon(u.name)) continue;       // a text, or the end of a name that is put together
            INFO(u.where << " draws the icon \"" << u.name << "\"");
            CHECK(resources.icons.has(u.name));
        }
    }
    for (const auto& spec : builtinDevices()) {
        INFO(spec.type << " has the icon \"" << spec.icon << "\"");
        CHECK(resources.icons.has(spec.icon));
    }
}

TEST_CASE("commands are described for people and for AIs") {
    juce::ScopedJuceInitialiser_GUI init;
    const auto session = quietSession();
    std::size_t tools = 0, toolBytes = 0;
    std::set<std::string> titles;
    for (const auto& c : session->commands().all()) {
        INFO(c->name);
        CHECK_FALSE(c->title.empty());
        CHECK_FALSE(c->titleZh.empty());
        CHECK(c->titleZh != c->title);
        CHECK(c->description.size() > 10);
        if (c->palette) {                               // in the palette two entries with one name cannot be told apart
            CHECK(titles.insert(c->title).second);
            Json none = Json::object();
            CHECK(validateJson(none, c->inputSchema(), c->name).ok());
        }
        if (c->advanced) continue;
        ++tools;
        toolBytes += c->name.size() + c->description.size() + c->inputSchema().dump().size();
    }
    // An AI reads the whole list before it does anything, and more than about twenty tools confuse it.
    INFO(tools << " tools, " << toolBytes << " bytes");
    CHECK(tools >= 10);
    CHECK(tools <= 24);
    CHECK(toolBytes < 60000);
}
