#include "host/PluginScanner.h"

#include "host/PluginNative.h"
#include "host/Text.h"

#include <juce_audio_processors/juce_audio_processors.h>

#if JUCE_MAC
#include <AudioToolbox/AudioToolbox.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <optional>
#include <thread>
#include <utility>

namespace bitlody::host {

namespace {

constexpr const char* kPing = "none";                   // "format" of a request that only checks whether the scanner starts
constexpr juce::int64 kLargestAnswer = 16 << 20;
constexpr int kDeepestFolder = 10;                      // below a search folder

juce::AudioPluginFormat* findFormat(juce::AudioPluginFormatManager& formats, const std::string& name) {
    for (auto* f : formats.getFormats())
        if (fromJuce(f->getName()) == name) return f;
    return nullptr;
}

bool describesItself(const juce::File& vst3) {
    const auto contents = vst3.getChildFile("Contents");
    return contents.getChildFile("Resources").getChildFile("moduleinfo.json").existsAsFile() || contents.getChildFile("moduleinfo.json").existsAsFile();
}

// Loads one file and lists what is in it. May crash or hang: that is the plug-in's right.
ScannedFile describe(juce::AudioPluginFormat& format, const std::string& file) {
    ScannedFile result{fromJuce(format.getName()), file, 0, {}, {}};
    const bool isLoaded = result.format == "VST" || (result.format == "VST3" && !describesItself(juce::File(toJuce(file))));
    const LibraryHold hold(isLoaded ? toJuce(file) : juce::String());
    juce::OwnedArray<juce::PluginDescription> found;
    try {
        format.findAllTypesForFile(found, toJuce(file));
    } catch (const std::exception& e) {
        result.error = "reported an error while it was loaded: " + messageOf(e);
        return result;
    } catch (...) {
        result.error = "reported an error while it was loaded";
        return result;
    }
    for (const auto* d : found) {
        // Without audio and without being an instrument it can only be there for the notes. VST3 has no
        // category for that, and a description file does not mention the channels.
        const bool silent = d->numInputChannels == 0 && d->numOutputChannels == 0 && !d->isInstrument;
        const bool noteEffect = result.format == "AudioUnit" ? d->category == "MidiEffects" : result.format == "VST3" && silent && isLoaded;
        result.plugins.push_back({*d, noteEffect});
    }
    // Folders for VST 2 are full of ordinary libraries, which are nothing to worry about.
    if (result.plugins.empty() && result.format != "VST") result.error = "contains no usable plug-in: it may be damaged, incomplete or made for another type of processor";
    return result;
}

[[noreturn]] void leaveAtOnce(int code) { std::_Exit(code); }

// A link to a folder that contains it would find everything in there once more on every level.
bool leadsInCircles(const juce::File& folder) { return folder.isSymbolicLink() && folder.isAChildOf(folder.getLinkedTarget()); }

void collectFiles(juce::AudioPluginFormat& format, const juce::File& folder, int depth, const juce::Thread& thread, juce::StringArray& found) {
    for (const auto& entry : juce::RangedDirectoryIterator(folder, false, "*", juce::File::findFilesAndDirectories)) {
        if (thread.threadShouldExit()) return;
        const auto file = entry.getFile();
        if (format.fileMightContainThisPluginType(file.getFullPathName())) found.addIfNotAlreadyThere(file.getFullPathName());
        else if (depth < kDeepestFolder && file.isDirectory() && !leadsInCircles(file)) collectFiles(format, file, depth + 1, thread, found);
    }
}

#if JUCE_MAC
// Identifiers end with type, subtype and manufacturer as four characters each: "AudioUnit:Synths/aumu,dls ,appl".
std::int64_t audioUnitVersion(const juce::String& id) {
    const auto codes = id.getLastCharacters(14);
    if (codes.length() != 14) return 0;
    const auto code = [&](int at) {
        OSType value = 0;
        for (int i = 0; i < 4; ++i) value = (value << 8) | (static_cast<OSType>(codes[at + i]) & 0xffu);
        return value;
    };
    AudioComponentDescription wanted{};
    wanted.componentType = code(0);
    wanted.componentSubType = code(5);
    wanted.componentManufacturer = code(10);
    UInt32 version = 0;
    if (const auto component = AudioComponentFindNext(nullptr, &wanted)) AudioComponentGetVersion(component, &version);
    return static_cast<std::int64_t>(version);
}
#else
std::int64_t audioUnitVersion(const juce::String&) { return 0; }
#endif

}  // namespace

// ---------------------------------------------------------------------------------------- child side

#if !JUCE_WINDOWS
void suppressCrashDialogs() {
    // The system's crash reporter would show a dialog and take seconds to collect its report.
    for (const int signal : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGTRAP, SIGSYS}) std::signal(signal, [](int) { std::_Exit(3); });
}
#endif

int runScannerProcess(const juce::StringArray& args) {
    const auto valueAfter = [&](const char* name) { const int i = args.indexOf(name); return i >= 0 ? args[i + 1] : juce::String(); };
    const int at = args.indexOf("--scan-plugin");
    const auto formatName = fromJuce(args[at + 1]), file = fromJuce(args[at + 2]);
    if (at < 0 || formatName.empty() || file.empty()) {
        std::fputs("usage: --scan-plugin <format> <file or id> [--out <answer file>] [--limit <seconds>]\n", stderr);
        return 2;
    }

    suppressCrashDialogs();
   #if JUCE_MAC
    juce::Process::setDockIconVisible(false);
   #endif
    // Nobody ends this process when the parent has died and the plug-in hangs.
    const int limit = juce::jlimit(1, 3600, valueAfter("--limit").isEmpty() ? 300 : valueAfter("--limit").getIntValue());
    std::thread([limit] { std::this_thread::sleep_for(std::chrono::seconds(limit)); leaveAtOnce(4); }).detach();

    ScannedFile result{formatName, file, 0, {}, {}};
    if (formatName != kPing) {
        juce::AudioPluginFormatManager formats;
        juce::addHeadlessDefaultFormatsToManager(formats);
        juce::PluginDescription description;
        description.fileOrIdentifier = toJuce(file);
        auto* format = findFormat(formats, formatName);
        if (!format) {
            result.error = "is a " + formatName + " plug-in, which this version cannot load";
        } else if (format->requiresUnblockedMessageThreadDuringCreation(description)) {
            // Audio Units v3 are started by the system, which reports back through this thread's message loop.
            std::atomic<bool> done{false};
            std::thread loader([&] { result = describe(*format, file); done = true; });
            while (!done) juce::MessageManager::getInstance()->runDispatchLoopUntil(10);
            loader.join();
        } else {
            result = describe(*format, file);
        }
    }

    const auto answer = toJson(result).dump(-1, ' ', false, Json::error_handler_t::replace);
    const auto out = valueAfter("--out");
    if (out.isEmpty()) {
        std::printf("%s\n", answer.c_str());
        return 0;
    }
    return juce::File(out).replaceWithData(answer.data(), answer.size()) ? 0 : 5;
}

// --------------------------------------------------------------------------------------- parent side

struct PluginScanner::Child {
    Job job;
    juce::File answer;
    juce::ChildProcess process;
    juce::uint32 started = juce::Time::getMillisecondCounter();
    bool delivered = false;         // the answer is in, the process is only tidying up

    ~Child() { answer.deleteFile(); }

    juce::uint32 age() const { return juce::Time::getMillisecondCounter() - started; }
    // Only while isRunning() was true the last time: afterwards the process id may belong to somebody else.
    void end() {
        process.kill();
        process.waitForProcessToFinish(1000);
    }
    std::optional<ScannedFile> read() const {
        if (!answer.existsAsFile() || answer.getSize() > kLargestAnswer) return std::nullopt;
        auto file = scannedFileFromJson(Json::parse(answer.loadFileAsString().toStdString(), nullptr, false));
        if (!file || FileKey{file->format, file->file} != job.key) return std::nullopt;
        return file;
    }
};

PluginScanner::PluginScanner(Request request) : Thread("plug-in scan"), request_(std::move(request)) { startThread(); }

PluginScanner::~PluginScanner() { stop(); }

void PluginScanner::stop() {
    signalThreadShouldExit();
    notify();
    stopThread(-1);
}

PluginScanner::News PluginScanner::take() {
    const std::lock_guard lock(mutex_);
    News out = std::move(news_);
    news_ = {};
    news_.done = out.done;
    news_.total = out.total;
    news_.current = out.current;
    news_.finished = out.finished;
    return out;
}

void PluginScanner::run() {
    const auto jobs = listJobs();
    if (!threadShouldExit() && !jobs.empty()) {
        if (request_.program.existsAsFile()) scanWithChildren(jobs);
        else scanHere(jobs);
    }
    const std::lock_guard lock(mutex_);
    news_.current.clear();
    news_.finished = true;
}

std::vector<PluginScanner::Job> PluginScanner::listJobs() {
    juce::AudioPluginFormatManager formats;
    juce::addHeadlessDefaultFormatsToManager(formats);
    std::set<FileKey> present;
    std::vector<Job> jobs;
    for (const auto& [name, folders] : request_.folders) {
        auto* format = findFormat(formats, name);
        if (!format) continue;
        juce::StringArray found;
        if (name == "AudioUnit") {
            // Version 3 units need a free message thread while they load, which only a child process can promise.
            found = format->searchPathsForPlugins({}, true, request_.program.existsAsFile());
            // Mixers are building blocks for programs: they expect several inputs.
            for (int i = found.size(); --i >= 0;)
                if (found[i].startsWith("AudioUnit:Mixers/")) found.remove(i);
        } else if (format->isTrivialToScan()) {
            juce::FileSearchPath path;
            for (const auto& f : folders) path.addIfNotAlreadyThere(f);
            found = format->searchPathsForPlugins(path, true);
        } else {
            for (const auto& f : folders) collectFiles(*format, f, 0, *this, found);
        }
        for (const auto& file : found) {
            if (threadShouldExit()) return {};
            Job job;
            job.key = {name, fromJuce(file)};
            present.insert(job.key);
            if (format->isTrivialToScan()) {
                auto result = describe(*format, job.key.second);
                const std::lock_guard lock(mutex_);
                news_.files.push_back(std::move(result));
                continue;
            }
            job.stamp = name == "AudioUnit" ? audioUnitVersion(file) : fileStamp(juce::File(file));
            job.name = name == "AudioUnit" ? fromJuce(format->getNameOfPluginFromIdentifier(file)) : fromJuce(juce::File(file).getFileNameWithoutExtension());
            const auto known = request_.known.find(job.key);
            if (known == request_.known.end() || known->second != job.stamp) jobs.push_back(std::move(job));
        }
    }
    const std::lock_guard lock(mutex_);
    news_.listed = true;
    news_.present = std::move(present);
    news_.total = static_cast<int>(jobs.size());
    return jobs;
}

void PluginScanner::announce(const Job& job) {
    const std::lock_guard lock(mutex_);
    news_.current = job.name;
}

void PluginScanner::deliver(const Job& job, ScannedFile file) {
    file.format = job.key.first;
    file.file = job.key.second;
    file.stamp = job.stamp;
    const std::lock_guard lock(mutex_);
    news_.files.push_back(std::move(file));
    ++news_.done;
}

std::unique_ptr<PluginScanner::Child> PluginScanner::launch(const Job& job) const {
    auto child = std::make_unique<Child>();
    child->job = job;
    child->answer = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("bitlody-scan-" + juce::Uuid().toString() + ".json");
    // The child gives up by itself a little later than we do, in case we are gone by then.
    const juce::StringArray command{request_.program.getFullPathName(), "--scan-plugin", toJuce(job.key.first), toJuce(job.key.second),
                                    "--out", child->answer.getFullPathName(), "--limit", juce::String(request_.timeoutMs / 1000 + 10)};
    // No pipes: a plug-in that prints a lot would block on a pipe nobody reads.
    return child->process.start(command, 0) ? std::move(child) : nullptr;
}

bool PluginScanner::programWorks() {
    const auto child = launch({{kPing, kPing}, 0, {}});
    if (!child) return false;
    bool answered = false, running = true;
    while (running && !answered && !threadShouldExit() && child->age() < 30000) {
        wait(5);
        running = child->process.isRunning();
        answered = child->read().has_value();
    }
    if (running) child->end();
    return answered;
}

void PluginScanner::scanWithChildren(const std::vector<Job>& jobs) {
    // Otherwise a scanner that does not start would look like a computer full of broken plug-ins.
    if (!programWorks()) {
        if (threadShouldExit()) return;
        const std::lock_guard lock(mutex_);
        news_.problem = "The plug-in scanner could not be started: " + fromJuce(request_.program.getFullPathName());
        return;
    }
    std::vector<std::unique_ptr<Child>> children;
    std::size_t next = 0;
    while (!threadShouldExit() && (next < jobs.size() || !children.empty())) {
        while (static_cast<int>(children.size()) < request_.parallel && next < jobs.size()) {
            const Job& job = jobs[next++];
            announce(job);
            if (auto child = launch(job)) children.push_back(std::move(child));
            else deliver(job, {{}, {}, 0, "could not be examined: starting another process failed", {}});
        }
        for (auto& child : children) {
            // Order matters: a process that ends right after the look at its answer has still answered.
            const bool running = child->process.isRunning();
            if (!child->delivered) {
                const bool late = static_cast<int>(child->age()) > request_.timeoutMs;
                if (auto file = child->read()) {
                    deliver(child->job, std::move(*file));
                    child->delivered = true;
                    child->started = juce::Time::getMillisecondCounter();
                } else if (!running || late) {
                    deliver(child->job, {{}, {}, 0, running ? "did not finish loading within " + std::to_string((request_.timeoutMs + 999) / 1000) + " s" : std::string("crashed while it was loaded"), {}});
                    if (running) child->end();
                    child.reset();
                    continue;
                }
            }
            // Plug-ins may save their settings when they are unloaded, so give them a moment, but not forever.
            if (child->delivered && running && child->age() > 3000) child->end();
            else if (running) continue;
            child.reset();
        }
        children.erase(std::remove(children.begin(), children.end(), nullptr), children.end());
        wait(10);
    }
    for (auto& child : children) child->end();
}

void PluginScanner::scanHere(const std::vector<Job>& jobs) {
    // Most plug-ins insist on being loaded on the message thread.
    struct Shared {
        std::atomic<bool> abandoned{false};
        juce::WaitableEvent done;
        ScannedFile result;
    };
    for (const auto& job : jobs) {
        announce(job);
        auto shared = std::make_shared<Shared>();
        const bool posted = juce::MessageManager::callAsync([shared, key = job.key] {
            if (!shared->abandoned) {
                juce::AudioPluginFormatManager formats;
                juce::addHeadlessDefaultFormatsToManager(formats);
                if (auto* format = findFormat(formats, key.first)) shared->result = describe(*format, key.second);
            }
            shared->done.signal();
        });
        while (posted && !shared->done.wait(20))
            if (threadShouldExit()) {
                shared->abandoned = true;
                return;
            }
        if (!posted) return;
        deliver(job, std::move(shared->result));
    }
}

// ------------------------------------------------------------------------------------------- folders

std::int64_t fileStamp(const juce::File& file) {
    std::uint64_t sum = 0;
    const auto add = [&](const juce::File& f) {
        std::uint64_t h = static_cast<std::uint64_t>(f.getLastModificationTime().toMilliseconds()) * 1099511628211ull;
        h ^= static_cast<std::uint64_t>(f.isDirectory() ? 0 : f.getSize()) * 14695981039346656037ull;
        sum += h ^ (h >> 29);       // a sum, because folders list their files in any order
    };
    add(file);
    if (file.isDirectory()) {
        // Updates often replace the binary deep inside the bundle, which leaves the bundle's own date alone.
        for (const auto& folder : file.getChildFile("Contents").findChildFiles(juce::File::findDirectories, false)) {
            if (folder.getFileName() == "Resources" || folder.getFileName() == "_CodeSignature") continue;
            for (const auto& f : folder.findChildFiles(juce::File::findFiles, false)) add(f);
        }
        const auto description = file.getChildFile("Contents").getChildFile("Resources").getChildFile("moduleinfo.json");
        if (description.existsAsFile()) add(description);
    }
    return static_cast<std::int64_t>(sum >> 1);     // stays positive, which is easier on JSON readers
}

std::vector<juce::File> defaultPluginFolders(const std::string& format) {
    juce::AudioPluginFormatManager formats;
    juce::addHeadlessDefaultFormatsToManager(formats);
    std::vector<juce::File> out;
    const auto add = [&](const juce::String& path) {
        if (!juce::File::isAbsolutePath(path)) return;
        const juce::File folder(path);
        if (std::find(out.begin(), out.end(), folder) == out.end()) out.push_back(folder);
    };
   #if JUCE_WINDOWS
    // JUCE splits this variable at colons, which cuts "C:\VST3" in two. Its halves are dropped below.
    if (format == "VST3")
        for (const auto& path : juce::StringArray::fromTokens(juce::SystemStats::getEnvironmentVariable("VST3_PATH", {}), ";", "\"")) add(path.unquoted().trim());
   #endif
    if (auto* f = findFormat(formats, format); f && format != "AudioUnit") {
        const auto paths = f->getDefaultLocationsToSearch();
        for (int i = 0; i < paths.getNumPaths(); ++i) add(paths.getRawString(i).unquoted());
    }
    return out;
}

std::vector<std::string> hostedFormats() {
    juce::AudioPluginFormatManager formats;
    juce::addHeadlessDefaultFormatsToManager(formats);
    std::vector<std::string> out;
    for (const char* name : {"VST3", "AudioUnit", "LV2", "VST"})
        if (findFormat(formats, name)) out.push_back(name);
    return out;
}

}  // namespace bitlody::host
