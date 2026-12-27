#include "api/LibraryPreset.h"

#include "core/ProjectJson.h"
#include "host/InstrumentFile.h"

#include <utility>

namespace bitlody {

std::vector<LibraryPreset> readLibraryPresets(const juce::File& folder) {
    std::vector<LibraryPreset> presets;
    if (folder == juce::File()) return presets;
    for (const auto& file : folder.findChildFiles(juce::File::findFiles, false, "*.json")) {
        const Json j = Json::parse(file.loadFileAsString().toStdString(), nullptr, false);
        if (!j.is_object() || !j.contains("device") || !j.contains("name") || !j["name"].is_string()) continue;
        auto device = deviceFromJson(j["device"]);
        if (!device) continue;
        device->id = {};
        const auto category = j.find("category");
        juce::File instrument;
        if (const auto it = j.find("instrument_file"); it != j.end() && it->is_string()) {
            const auto path = juce::String::fromUTF8(it->get_ref<const std::string&>().c_str());
            if (juce::File::isAbsolutePath(path)) instrument = juce::File(path);
        }
        presets.push_back({j["name"].get<std::string>(), category != j.end() && category->is_string() ? category->get<std::string>() : std::string(), std::move(*device), instrument});
    }
    return presets;
}

Result<const LibraryPreset*> linkedInstrumentPreset(const std::vector<LibraryPreset>& presets, const PluginRef& plugin, const juce::File& file) {
    if (!file.hasFileExtension("nki") || plugin.identifier.empty() || !host::isKontakt(plugin)) return nullptr;
    const LibraryPreset* linked = nullptr;
    for (const auto& p : presets) {
        if (p.instrumentFile != file || !p.device.isPlugin() || p.device.plugin.identifier != plugin.identifier || !host::isKontakt(p.device.plugin)) continue;
        if (linked) return makeError("ambiguous", "More than one Kontakt preset is linked to " + file.getFullPathName().toStdString() + ".", "Use preset_apply by name or keep only one association.");
        if (p.device.pluginState->empty()) return makeError("invalid_file", "The linked preset has no Kontakt state.", "Save the loaded rack again with preset_save.");
        linked = &p;
    }
    return linked;
}

}  // namespace bitlody
