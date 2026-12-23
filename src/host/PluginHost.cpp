#include "host/PluginHost.h"

#include "host/PluginCatalog.h"
#include "host/PluginInstance.h"
#include "host/PluginNative.h"
#include "host/PluginScanner.h"
#include "host/Text.h"

#include <algorithm>
#include <exception>
#include <utility>

namespace bitlody {

using namespace host;

struct PluginHost::Impl final : private juce::Timer {
    Impl(PluginHost& owner, const juce::File& cacheDir, juce::File scanner) : host(owner), scannerProgram(std::move(scanner)) {
        suppressLoaderDialogs();
        juce::addDefaultFormatsToManager(formats);
        if (cacheDir != juce::File()) {
            file = cacheDir.getChildFile("plugins.json");
            if (file.existsAsFile()) catalog.fromJson(Json::parse(file.loadFileAsString().toStdString(), nullptr, false));
        }
        updateFailed();
    }

    void save() const {
        if (file == juce::File()) return;
        file.getParentDirectory().createDirectory();
        const auto text = prettyJson(catalog.toJson());
        file.replaceWithData(text.data(), text.size());
    }

    void updateFailed() {
        status.failed.clear();
        for (const auto& [key, scanned] : catalog.files())
            if (!scanned.error.empty()) status.failed.push_back(displayName(key) + " " + scanned.error);
        if (!problem.empty()) status.failed.push_back(problem);
    }

    std::string displayName(const FileKey& key) const {
        if (key.first != "AudioUnit") return fromJuce(juce::File(toJuce(key.second)).getFileName());
        for (auto* f : formats.getFormats())
            if (f->getName() == "AudioUnit") return fromJuce(f->getNameOfPluginFromIdentifier(toJuce(key.second)));
        return key.second;
    }

    std::vector<std::string> formatsToScan() const {
        auto all = hostedFormats();
        if (!options.formats.empty())
            all.erase(std::remove_if(all.begin(), all.end(), [&](const auto& f) { return std::find(options.formats.begin(), options.formats.end(), f) == options.formats.end(); }), all.end());
        return all;
    }

    void start(bool everything) {
        stop();     // what an interrupted scan has found is kept, so starting again costs nothing
        PluginScanner::Request request;
        request.program = scannerProgram;
        request.timeoutMs = juce::jlimit(100, 600000, options.timeoutMs);
        request.parallel = options.parallel > 0 ? juce::jmin(32, options.parallel) : juce::jlimit(1, 6, juce::SystemStats::getNumCpus() / 2);
        scanned = formatsToScan();
        for (const auto& f : scanned) request.folders[f] = host.searchFolders(f);
        if (!everything)
            for (const auto& [key, f] : catalog.files()) request.known[key] = f.stamp;
        problem.clear();
        status = {true, 0, 0, {}, {}};
        updateFailed();
        scanner = std::make_unique<PluginScanner>(std::move(request));
        lastSave = juce::Time::getMillisecondCounter();
        startTimer(100);
    }

    void stop() {
        if (!scanner) return;
        scanner->stop();
        absorb();
        finish();
    }

    void finish() {
        stopTimer();
        scanner.reset();
        status.running = false;
        status.current.clear();
        save();
    }

    // Takes over what the scan has found. Returns true when there is something new to show.
    bool absorb() {
        auto news = scanner->take();
        bool changed = !news.files.empty() || news.done != status.done || news.total != status.total || news.current != status.current || !news.problem.empty();
        if (news.listed) changed |= catalog.forgetMissing(scanned, news.present);
        if (!news.files.empty()) catalog.put(std::move(news.files));
        if (!news.problem.empty()) problem = std::move(news.problem);
        status.done = news.done;
        status.total = news.total;
        status.current = std::move(news.current);
        if (changed) updateFailed();
        ended = news.finished;
        return changed;
    }

    void timerCallback() override {
        const bool changed = absorb();
        if (ended) finish();
        else if (changed && juce::Time::getMillisecondCounter() - lastSave > 3000) {
            // Not only at the end: a first scan can take minutes.
            save();
            lastSave = juce::Time::getMillisecondCounter();
        }
        if (changed || ended) host.catalogChanged();
    }

    PluginHost& host;
    juce::File file;                                    // empty: nothing is written
    const juce::File scannerProgram;
    juce::AudioPluginFormatManager formats;
    PluginCatalog catalog;
    ScanOptions options;
    ScanStatus status;
    std::string problem;                                // of the last scan as a whole
    std::vector<std::string> scanned;                   // formats of the running scan
    std::unique_ptr<PluginScanner> scanner;
    bool ended = false;
    juce::uint32 lastSave = 0;
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);     // for plug-ins that arrive after we are gone
};

PluginHost::PluginHost(juce::File cacheDir, juce::File scannerProgram) : impl_(std::make_unique<Impl>(*this, cacheDir, std::move(scannerProgram))) {}

PluginHost::~PluginHost() { impl_->stop(); }

std::vector<PluginInfo> PluginHost::plugins() const {
    std::vector<PluginInfo> out;
    for (const auto& [id, entry] : impl_->catalog.entries()) out.push_back(entry.info);
    std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return toJuce(a.ref.name).compareNatural(toJuce(b.ref.name)) < 0; });
    return out;
}

const PluginInfo* PluginHost::find(const std::string& identifier) const {
    const auto* entry = impl_->catalog.find(identifier);
    return entry ? &entry->info : nullptr;
}

const PluginInfo* PluginHost::resolve(const PluginRef& ref) const {
    const auto* entry = impl_->catalog.resolve(ref);
    return entry ? &entry->info : nullptr;
}

void PluginHost::setFavourite(const std::string& identifier, bool on) {
    impl_->catalog.setFavourite(identifier, on);
    impl_->save();
    catalogChanged();
}

std::vector<juce::File> PluginHost::searchFolders(const std::string& format) const {
    if (format == "AudioUnit") return {};      // the system keeps a register of them
    std::vector<juce::File> out;
    if (impl_->options.defaultFolders) out = defaultPluginFolders(format);
    for (const auto& path : impl_->catalog.folders) {
        const auto folder = juce::File::createFileWithoutCheckingPath(toJuce(path));
        if (std::find(out.begin(), out.end(), folder) == out.end()) out.push_back(folder);
    }
    return out;
}

void PluginHost::addSearchFolder(const juce::File& folder) {
    auto& folders = impl_->catalog.folders;
    const auto path = fromJuce(folder.getFullPathName());
    if (path.empty() || std::find(folders.begin(), folders.end(), path) != folders.end()) return;
    folders.push_back(path);
    impl_->save();
}

void PluginHost::removeSearchFolder(const juce::File& folder) {
    auto& folders = impl_->catalog.folders;
    folders.erase(std::remove(folders.begin(), folders.end(), fromJuce(folder.getFullPathName())), folders.end());
    impl_->save();
}

void PluginHost::setScanOptions(ScanOptions options) { impl_->options = std::move(options); }

void PluginHost::scan(bool rescanEverything) {
    impl_->start(rescanEverything);
    catalogChanged();
}

void PluginHost::cancelScan() {
    if (!impl_->scanner) return;
    impl_->stop();
    catalogChanged();
}

PluginHost::ScanStatus PluginHost::scanStatus() const { return impl_->status; }

void PluginHost::create(const PluginRef& ref, double sampleRate, int maxFrames, std::function<void(Result<std::unique_ptr<PluginProcessor>>)> done) {
    const auto* entry = impl_->catalog.resolve(ref);
    const auto name = "\"" + (entry ? entry->info.ref.name : ref.name) + "\"";
    if (!entry) {
        done(makeError("not_found", "The plug-in " + name + (ref.vendor.empty() ? "" : " by " + ref.vendor) + " is not installed.",
                       impl_->catalog.files().empty() ? "Scan for plug-ins first." : "Install it and scan again, or replace the device."));
        return;
    }

    using Instance = std::unique_ptr<juce::AudioPluginInstance>;
    // Runs on the message thread, possibly after this host has gone.
    auto finish = [name, file = entry->description.fileOrIdentifier, sampleRate, maxFrames, done = std::move(done), alive = std::weak_ptr<bool>(impl_->alive)](Instance instance, const juce::String& error) {
        if (alive.expired()) return;
        if (!instance) {
            done(makeError("plugin_failed", "The plug-in " + name + " could not be started" + (error.isEmpty() ? "." : ": " + fromJuce(error)), "Try it in another host, or reinstall it."));
            return;
        }
        std::unique_ptr<PluginProcessor> processor;
        const LibraryHold hold(file);
        try {
            processor = wrapPlugin(std::move(instance));
        } catch (...) {
            done(makeError("plugin_failed", "The plug-in " + name + " failed while it described its parameters.", "Try it in another host, or reinstall it."));
            return;
        }
        processor->prepare(sampleRate, maxFrames);
        done(std::move(processor));
    };

    const auto description = entry->description;
    auto* const format = [&]() -> juce::AudioPluginFormat* {
        for (auto* f : impl_->formats.getFormats())
            if (f->getName() == description.pluginFormatName) return f;
        return nullptr;
    }();
    if (format && !format->requiresUnblockedMessageThreadDuringCreation(description)) {
        // The same as JUCE's asynchronous call, except that an exception from the plug-in is caught.
        juce::MessageManager::callAsync([this, description, sampleRate, maxFrames, finish = std::move(finish), alive = std::weak_ptr<bool>(impl_->alive)] {
            if (alive.expired()) return;
            Instance instance;
            juce::String error;
            const LibraryHold hold(description.fileOrIdentifier);
            try {
                instance = impl_->formats.createPluginInstance(description, sampleRate, maxFrames, error);
            } catch (const std::exception& e) {
                error = toJuce(messageOf(e));
            } catch (...) {
                error = "unknown exception";
            }
            finish(std::move(instance), error);
        });
        return;
    }
    impl_->formats.createPluginInstanceAsync(description, sampleRate, maxFrames, [finish = std::move(finish)](Instance instance, const juce::String& error) {
        if (juce::MessageManager::existsAndIsCurrentThread()) {
            finish(std::move(instance), error);
            return;
        }
        // Audio Units v3 may answer on a thread of the system. std::function wants copyable contents, hence the box.
        auto box = std::make_shared<Instance>(std::move(instance));
        juce::MessageManager::callAsync([box, error, finish] { finish(std::move(*box), error); });
    });
}

bool PluginHost::runScannerCommand(const juce::StringArray& args) {
    if (!args.contains("--scan-plugin")) return false;
    runScannerProcess(args);
    return true;
}

}  // namespace bitlody