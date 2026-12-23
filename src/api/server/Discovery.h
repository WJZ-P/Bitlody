#pragma once
// How other programs of the user find a running Bitlody. Every server writes a small file into the
// settings folder, "server-8737.json", with its port, token and process id, and removes it at the end.
// After a crash the file stays behind; `instance` tells whether the program that answers on the port is
// still the one that wrote it (GET /status says who it is).
//
// Header only, because bitlody-cli uses it without linking the server.
#include "core/Json.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <filesystem>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

namespace bitlody::server {

inline constexpr int kDefaultPort = 8737;

// The folder the desktop app uses unless it is started with --settings-dir.
inline juce::File defaultSettingsDir() {
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
       #if JUCE_MAC
        .getChildFile("Application Support")
       #endif
        .getChildFile("Bitlody");
}

struct Discovery {
    int port = 0;
    int pid = 0;
    std::string token;
    std::string instance;                   // different for every start
    std::string version;
    std::string app;                        // path of the program
    double started = 0.0;                   // seconds since 1970

    Json toJson() const { return {{"port", port}, {"pid", pid}, {"token", token}, {"instance", instance}, {"version", version}, {"app", app}, {"started", started}}; }
};

inline juce::File discoveryFile(const juce::File& settingsDir, int port) { return settingsDir.getChildFile("server-" + juce::String(port) + ".json"); }

inline std::optional<Discovery> readDiscovery(const juce::File& file) {
    const Json j = Json::parse(file.loadFileAsString().toStdString(), nullptr, false);
    if (!j.is_object()) return std::nullopt;
    try {
        Discovery d;
        d.port = j.value("port", 0);
        d.pid = j.value("pid", 0);
        d.token = j.value("token", std::string());
        d.instance = j.value("instance", std::string());
        d.version = j.value("version", std::string());
        d.app = j.value("app", std::string());
        d.started = j.value("started", 0.0);
        if (d.port < 1 || d.port > 65535 || d.token.empty()) return std::nullopt;
        return d;
    } catch (const Json::exception&) {      // a member of another type
        return std::nullopt;
    }
}

// All servers that have written a file, the oldest first. Some may be gone.
inline std::vector<Discovery> readDiscoveries(const juce::File& settingsDir) {
    std::vector<Discovery> found;
    for (const auto& file : settingsDir.findChildFiles(juce::File::findFiles, false, "server-*.json"))
        if (auto d = readDiscovery(file)) found.push_back(std::move(*d));
    std::sort(found.begin(), found.end(), [](const Discovery& a, const Discovery& b) { return a.started < b.started; });
    return found;
}

// Replaces a file in one step, so that nobody ever reads half of it. Only the user can read the result:
// the permissions are set before anything secret is written. (On Windows the profile folder protects it.)
inline bool writePrivateFile(const juce::File& file, const std::string& text) {
    if (!file.getParentDirectory().createDirectory()) return false;
    const juce::File temporary = file.getSiblingFile(file.getFileName() + "." + juce::String::toHexString(juce::Random::getSystemRandom().nextInt64()) + ".tmp");
    if (!temporary.create()) return false;
   #if !JUCE_WINDOWS
    std::error_code ignored;
    std::filesystem::permissions(std::filesystem::path(temporary.getFullPathName().toStdString()), std::filesystem::perms::owner_read | std::filesystem::perms::owner_write, ignored);
   #endif
    bool written = false;
    {
        juce::FileOutputStream out(temporary);
        written = out.openedOk() && out.write(text.data(), text.size());
        out.flush();
        written = written && out.getStatus().wasOk();
    }
    // On Windows a file cannot be replaced while another program reads it, and virus scanners like to.
    for (int attempt = 0; written && attempt < 10; ++attempt) {
        if (temporary.replaceFileIn(file)) return true;
        juce::Thread::sleep(20);
    }
    temporary.deleteFile();
    return false;
}

}  // namespace bitlody::server
