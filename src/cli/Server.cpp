#include "cli/Server.h"

#include "cli/Http.h"
#include "cli/Launch.h"

#include <chrono>
#include <thread>
#include <utility>
#include <vector>

namespace bitlody::cli {

using server::Discovery;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

namespace {

juce::String fromEnvironment(const char* name) { return juce::SystemStats::getEnvironmentVariable(name, {}); }

// The port the user has chosen in the settings of Bitlody.
int usualPort(const juce::File& settingsDir) {
    const Json settings = Json::parse(settingsDir.getChildFile("settings.json").loadFileAsString().toStdString(), nullptr, false);
    if (settings.is_object())
        if (const auto port = settings.find("server.port"); port != settings.end() && port->is_number_integer()) return port->get<int>();
    return server::kDefaultPort;
}

bool isSwitchedOff(const juce::File& settingsDir) {
    const Json settings = Json::parse(settingsDir.getChildFile("settings.json").loadFileAsString().toStdString(), nullptr, false);
    if (!settings.is_object()) return false;
    const auto on = settings.find("server.enabled");
    return on != settings.end() && on->is_boolean() && !on->get<bool>();
}

juce::File installedApp(const Options& options) {
    if (const auto given = fromEnvironment("BITLODY_APP"); given.isNotEmpty()) return juce::File::getCurrentWorkingDirectory().getChildFile(given);
    std::vector<juce::File> places;
    const auto self = juce::File::getSpecialLocation(juce::File::currentExecutableFile).getLinkedTarget();
   #if JUCE_WINDOWS
    places.push_back(self.getSiblingFile("Bitlody.exe"));
   #elif JUCE_MAC
    if (const auto bundle = self.getParentDirectory().getParentDirectory().getParentDirectory(); bundle.hasFileExtension("app")) places.push_back(bundle);
   #else
    places.push_back(self.getSiblingFile("Bitlody"));
   #endif
    // Where it ran the last time
    if (const Json cache = readCache(options); cache.is_object())
        if (const auto app = cache.find("app"); app != cache.end() && app->is_string()) places.push_back(juce::File::createFileWithoutCheckingPath(juce::String::fromUTF8(app->get<std::string>().c_str())));
   #if JUCE_MAC
    places.push_back(juce::File("/Applications/Bitlody.app"));
    places.push_back(juce::File::getSpecialLocation(juce::File::userHomeDirectory).getChildFile("Applications/Bitlody.app"));
   #endif
    for (const auto& place : places)
        if (place.exists()) return place;
    return {};
}

// On macOS and Linux the lock is a file; a full path keeps it in the settings folder, away from a common one
// that nobody tidies up. On Windows it is an object of the system that needs a short name.
juce::String startLockName(const juce::File& settingsDir) {
   #if JUCE_WINDOWS
    return "bitlody-start-" + juce::String::toHexString(settingsDir.getFullPathName().toLowerCase().hashCode64());
   #else
    return settingsDir.getChildFile("start.lock").getFullPathName();
   #endif
}

std::vector<std::string> argumentsFor(const Options& options) {
    std::vector<std::string> out;
    if (const auto given = fromEnvironment("BITLODY_APP_ARGS"); given.isNotEmpty()) {
        for (const auto& word : juce::StringArray::fromTokens(given, " ", "\"")) out.push_back(word.unquoted().toStdString());
        return out;
    }
    if (options.ownSettingsDir) out.insert(out.end(), {"--settings-dir", options.settingsDir.getFullPathName().toStdString()});
    if (options.port > 0) out.insert(out.end(), {"--port", std::to_string(options.port)});
    if (options.headless) out.push_back("--headless");
    return out;
}

}  // namespace

Options optionsFromEnvironment() {
    Options o;
    if (const auto dir = fromEnvironment("BITLODY_SETTINGS_DIR"); dir.isNotEmpty()) {
        o.settingsDir = juce::File::getCurrentWorkingDirectory().getChildFile(dir);
        o.ownSettingsDir = true;
    }
    o.port = juce::jlimit(0, 65535, fromEnvironment("BITLODY_PORT").getIntValue());
    return o;
}

bool isAlive(const Discovery& d) {
    Outgoing q;
    q.path = "/status";
    q.connectMs = 400;
    q.readMs = 2000;
    const Reply r = request(d, q);
    // A program that takes the connection but answers too late is busy, not gone.
    if (r.status == 0) return r.sent;
    if (r.status != 200) return false;
    const Json answer = Json::parse(r.body, nullptr, false);
    const auto instance = answer.is_object() ? answer.find("instance") : answer.end();
    return answer.is_object() && instance != answer.end() && *instance == d.instance;
}

std::optional<Discovery> findServer(const Options& options) {
    const int first = options.port > 0 ? options.port : usualPort(options.settingsDir);
    if (const auto d = server::readDiscovery(server::discoveryFile(options.settingsDir, first)); d && isAlive(*d)) return d;
    if (options.port > 0) return std::nullopt;
    for (const auto& d : server::readDiscoveries(options.settingsDir))
        if (d.port != first && isAlive(d)) return d;
    return std::nullopt;
}

Result<Discovery> startServer(const Options& options) {
    if (isSwitchedOff(options.settingsDir)) return makeError("switched_off", "The user has switched off the connection for other programs in Bitlody.", "It can be switched on again under Settings > AI.");
    static constexpr int kPatience = 45000;     // AI clients give up after a minute
    // When several programs need Bitlody at the same moment, one of them starts it and the others wait here.
    struct Lock {
        explicit Lock(const juce::String& name) : lock(name), mine(lock.enter(kPatience)) {}
        ~Lock() {
            if (mine) lock.exit();
        }
        Lock(const Lock&) = delete;
        Lock& operator=(const Lock&) = delete;
        juce::InterProcessLock lock;
        const bool mine;
    };
    const Lock lock(startLockName(options.settingsDir));
    if (auto running = findServer(options)) return std::move(*running);
    if (!lock.mine) return makeError("not_started", "Another program is starting Bitlody, but it does not answer yet.", "Try again in a moment.");

    const juce::File app = installedApp(options);
    if (app == juce::File()) return makeError("not_found", "Bitlody is not running, and this program does not know where it is installed.", "Start Bitlody by hand once.");
    if (!startDetached(app.getFullPathName().toStdString(), argumentsFor(options))) return makeError("not_started", "Bitlody is not running and could not be started from " + app.getFullPathName().toStdString() + ".", "Start it by hand.");
    for (const auto start = Clock::now(); Clock::now() - start < std::chrono::milliseconds(kPatience);) {
        if (auto running = findServer(options)) return std::move(*running);
        std::this_thread::sleep_for(150ms);
    }
    return makeError("not_started", "Bitlody was started but does not answer.", "Look at its window: it may be waiting for you.");
}

Result<Discovery> findOrStart(const Options& options) {
    if (auto running = findServer(options)) return std::move(*running);
    if (!options.launch) return makeError("not_running", "Bitlody is not running.", "Start it and try again.");
    return startServer(options);
}

Json readCache(const Options& options) {
    Json cache = Json::parse(options.settingsDir.getChildFile("mcp-cache.json").loadFileAsString().toStdString(), nullptr, false);
    return cache.is_object() ? cache : Json();
}

}  // namespace bitlody::cli
