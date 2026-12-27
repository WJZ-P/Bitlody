#include "host/InstrumentFile.h"

#include "host/PluginHost.h"
#include "host/PluginScanner.h"
#include "host/Text.h"

#include <chrono>
#include <cstring>
#include <cstdlib>
#include <exception>
#include <memory>
#include <thread>
#include <utility>

namespace bitlody::host {

bool isKontakt(const PluginRef& plugin) {
    const auto name = toJuce(plugin.name).trim().toLowerCase();
    if (plugin.format != "VST3" || !toJuce(plugin.vendor).equalsIgnoreCase("Native Instruments")) return false;
    return name == "kontakt" || (name.startsWith("kontakt ") && name.length() > 8 && name.substring(8).containsOnly("0123456789"));
}

namespace {

constexpr int kTimeoutMs = 30000;
constexpr juce::int64 kMaxResponse = 64 << 20;

Result<std::string> prepare(const juce::StringArray& args) {
    PluginHost catalog(juce::File(args[2]), {});
    const auto* entry = catalog.find(fromJuce(args[3]));
    const juce::File file(args[4]);
    if (!entry || !entry->isInstrument || entry->ref.format != "VST3")
        return makeError("not_found", "The VST3 instrument is not in the local catalog.", "Run plugin_scan and try again.");
    juce::MemoryBlock bytes;
    if (!file.hasFileExtension("vstpreset") || file.getSize() < 48 || file.getSize() > (32 << 20)
        || !file.loadFileAsData(bytes) || bytes.getSize() < 48 || std::memcmp(bytes.getData(), "VST3", 4) != 0)
        return makeError("invalid_file", "Expected a VST3 preset of at most 32 MiB.");

    using Instance = std::unique_ptr<PluginProcessor>;
    Result<Instance> instance = makeError("load_failed", "Could not create the VST3 instrument.");
    bool ready = false;
    catalog.create(entry->ref, 48000, 512, [&](Result<Instance> r) {
        instance = std::move(r);
        ready = true;
    });
    while (!ready && juce::MessageManager::getInstance()->runDispatchLoopUntil(20)) {}
    if (!instance) return instance.error();
    // JUCE delegates the class-ID check and component/controller data to the VST3 SDK.
    auto* vst = (*instance)->instance().getVST3Client();
    if (!vst || !vst->setPreset(bytes))
        return makeError("wrong_preset", "The instrument rejected the preset.", "Select a .vstpreset made for this VST3 plug-in.");
    auto state = (*instance)->captureState();
    if (state.empty() || state.size() > kMaxResponse - 1024)
        return makeError("load_failed", "The plug-in returned an empty or oversized state.");
    return state;
}

}  // namespace

void runInstrumentImport(const juce::StringArray& args) {
    if (args.size() != 6 || args[1] != "--settings-dir" || !juce::File::isAbsolutePath(args[2])
        || !juce::File::isAbsolutePath(args[4]) || !juce::File::isAbsolutePath(args[5])) return;
    const juce::File output(args[5]);
    if (output.exists() || !output.getFileName().startsWith("bitlody-instrument-")
        || output.getParentDirectory() != juce::File::getSpecialLocation(juce::File::tempDirectory)) return;
    suppressCrashDialogs();
    std::thread([] { std::this_thread::sleep_for(std::chrono::milliseconds(kTimeoutMs + 5000)); std::_Exit(4); }).detach();
    Json reply;
    try {
        auto state = prepare(args);
        if (state) reply["state"] = std::move(*state);
        else reply = {{"code", state.error().code}, {"message", state.error().message}, {"hint", state.error().hint}};
    } catch (const std::exception& e) {
        reply = {{"code", "load_failed"}, {"message", "The plug-in failed: " + messageOf(e)}};
    }
    const auto bytes = reply.dump(-1, ' ', false, Json::error_handler_t::replace);
    output.replaceWithData(bytes.data(), bytes.size());
}

Result<std::string> loadVst3Preset(const PluginRef& plugin, const juce::File& file, const juce::File& program, const juce::File& settings) {
    if (plugin.format != "VST3" || !file.hasFileExtension("vstpreset") || !file.existsAsFile())
        return makeError("invalid_params", "Select a VST3 instrument and an existing .vstpreset file.");
    if (!program.existsAsFile() || !settings.isDirectory())
        return makeError("unavailable", "The instrument importer needs a local plug-in catalog and the Bitlody app.");
    const auto folder = juce::File::getSpecialLocation(juce::File::tempDirectory);
    const juce::TemporaryFile temp(folder.getChildFile("bitlody-instrument-" + juce::Uuid().toString() + ".json"));
    const auto output = temp.getFile();
    const juce::StringArray command{program.getFullPathName(), "--prepare-instrument", "--settings-dir", settings.getFullPathName(),
                                    toJuce(plugin.identifier), file.getFullPathName(), output.getFullPathName()};
    juce::ChildProcess child;
    if (!child.start(command, 0)) return makeError("load_failed", "Could not start the instrument importer.");
    if (!child.waitForProcessToFinish(kTimeoutMs)) {
        child.kill();
        child.waitForProcessToFinish(1000);
        return makeError("timeout", "The plug-in timed out.", "Check for missing samples or prompts in the plug-in.");
    }
    if (output.getSize() > 0 && output.getSize() <= kMaxResponse) {
        auto reply = Json::parse(fromJuce(output.loadFileAsString()), nullptr, false);
        if (reply.is_object()) {
            if (auto it = reply.find("state"); it != reply.end() && it->is_string() && !it->get_ref<const std::string&>().empty())
                return std::move(it->get_ref<std::string&>());
            if (reply.contains("message")) return makeError(reply.value("code", "load_failed"), reply.value("message", ""), reply.value("hint", ""));
        }
    }
    return makeError("load_failed", "The VST3 preset importer did not return a usable state.", "Try loading the preset in the plug-in.");
}

}  // namespace bitlody::host
