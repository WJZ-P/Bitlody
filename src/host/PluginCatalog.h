#pragma once
// What is known about the installed plug-ins: the outcome of every scanned file, the list of usable
// plug-ins derived from it, favourites and extra search folders. Plain data for one thread; PluginHost
// feeds it and keeps it on disk as JSON.
#include "core/Json.h"
#include "host/PluginHost.h"

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::host {

struct ScannedPlugin {
    juce::PluginDescription description;        // JUCE needs it back to create an instance
    bool isNoteEffect = false;
};

// One plug-in file, or one Audio Unit, which has an id instead of a file.
struct ScannedFile {
    std::string format;                         // "VST3", "AudioUnit", "LV2", "VST"
    std::string file;                           // full path or component id
    std::int64_t stamp = 0;                     // another value means that the file changed
    std::string error;                          // why it cannot be used; empty = fine
    std::vector<ScannedPlugin> plugins;
};

using FileKey = std::pair<std::string, std::string>;    // format, file

// Path-independent, so it is the same on every computer: "VST3-5e1f2a3b-Serum".
std::string pluginIdentifier(const juce::PluginDescription& description);

// JSON of one scanned file. This is also what the scanner process answers with.
Json toJson(const ScannedFile& file);
std::optional<ScannedFile> scannedFileFromJson(const Json& json);       // null when it is not one

class PluginCatalog {
public:
    struct Entry { PluginInfo info; juce::PluginDescription description; };

    // Adds the outcomes, replacing earlier ones for the same files.
    void put(std::vector<ScannedFile> files);
    // Forgets all files of these formats that are not in `present`. Returns true when there were any.
    bool forgetMissing(const std::vector<std::string>& formats, const std::set<FileKey>& present);
    const std::map<FileKey, ScannedFile>& files() const noexcept { return files_; }

    // By identifier. When the same plug-in is installed twice, the newer version counts.
    const std::map<std::string, Entry>& entries() const noexcept { return entries_; }
    const Entry* find(const std::string& identifier) const;
    // The best match for a reference from another computer: the same identifier, then the same format and
    // class id under another name, then the same name and vendor in another version or format.
    const Entry* resolve(const PluginRef& ref) const;

    void setFavourite(const std::string& identifier, bool on);      // remembered even while the plug-in is missing
    std::vector<std::string> folders;                               // added by the user

    Json toJson() const;
    void fromJson(const Json& json);            // skips what it does not understand

private:
    void rebuild();
    std::map<FileKey, ScannedFile> files_;
    std::map<std::string, Entry> entries_;
    std::set<std::string> favourites_;
};

// Compares dotted version numbers: negative when a is older than b. Text without digits counts as 0.
int compareVersions(const std::string& a, const std::string& b) noexcept;

}  // namespace bitlody::host
