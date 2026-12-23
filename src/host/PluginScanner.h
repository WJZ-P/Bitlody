#pragma once
// Finds plug-in files and looks inside them. Loading a foreign plug-in can crash, hang or fill the
// console with rubbish, so every file is loaded by a child process of its own:
//
//     <scanner program> --scan-plugin <format> <file or id> --out <answer file> [--limit <seconds>]
//
// The child writes its answer (toJson(ScannedFile)) and renames it into place. A well-formed answer is
// the only proof of success: exit codes are not reliable, and what the child prints is thrown away.
// Without --out the answer goes to the console, which is handy for looking at one plug-in by hand.
#include "host/PluginCatalog.h"

#include <juce_core/juce_core.h>

#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace bitlody::host {

// ---------------------------------------------------------------------------------------- child side
// Runs the command line above, on the message thread of a process that exists only for this. Returns the exit code.
int runScannerProcess(const juce::StringArray& args);

// --------------------------------------------------------------------------------------- parent side
// One pass over all plug-in folders, on a thread of its own. The owner asks for news now and then.
class PluginScanner final : private juce::Thread {
public:
    struct Request {
        juce::File program;                                         // no existing file: load the plug-ins in this process
        std::map<std::string, std::vector<juce::File>> folders;     // by format. Formats that keep a register (AudioUnit) need none
        int timeoutMs = 60000;                                      // for each plug-in
        int parallel = 1;
        std::map<FileKey, std::int64_t> known;                      // stamps; files that still have theirs are left out
    };
    struct News {
        bool listed = false;                                        // true once: `present` now names every file there is
        std::set<FileKey> present;
        std::vector<ScannedFile> files;                             // scanned since the last call
        int done = 0, total = 0;
        std::string current;                                        // what is being loaded
        std::string problem;                                        // the scan itself failed, e.g. the program does not start
        bool finished = false;
    };

    explicit PluginScanner(Request request);                        // starts at once
    ~PluginScanner() override;
    News take();
    void stop();                                                    // returns when the thread and all children have ended

private:
    struct Job { FileKey key; std::int64_t stamp = 0; std::string name; };
    struct Child;
    void run() override;
    std::vector<Job> listJobs();
    void scanWithChildren(const std::vector<Job>& jobs);
    void scanHere(const std::vector<Job>& jobs);
    bool programWorks();
    std::unique_ptr<Child> launch(const Job& job) const;
    void announce(const Job& job);
    void deliver(const Job& job, ScannedFile file);

    const Request request_;
    std::mutex mutex_;
    News news_;
};

// A number that changes when a plug-in file or bundle changes.
std::int64_t fileStamp(const juce::File& file);

// Search folders of this computer for a format, without those the user added.
std::vector<juce::File> defaultPluginFolders(const std::string& format);

// Names of the formats this build can host, best first.
std::vector<std::string> hostedFormats();

// Windows shows a dialog when a program crashes, which would wait for somebody to click it. PluginScanner_win.cpp.
void suppressCrashDialogs();
// In every program that loads plug-ins: a damaged one, or one without a library it needs, fails to load and that is all.
// Otherwise Windows shows a message of its own and everything stands still until somebody has answered it.
void suppressLoaderDialogs();

}  // namespace bitlody::host
