#include "host/PluginCatalog.h"

#include "host/Text.h"

#include <algorithm>
#include <cctype>
#include <iterator>

namespace bitlody::host {

namespace {

constexpr int kFileVersion = 1;

std::uint32_t classId(const juce::PluginDescription& d) noexcept {
    return static_cast<std::uint32_t>(d.uniqueId != 0 ? d.uniqueId : d.deprecatedUid);
}

// The class id inside an identifier made by pluginIdentifier(), 0 when there is none.
std::uint32_t classIdOf(const PluginRef& ref) {
    const auto text = toJuce(ref.identifier);
    const auto prefix = toJuce(ref.format) + "-";
    if (ref.format.empty() || !text.startsWith(prefix)) return 0;
    const auto hex = text.substring(prefix.length()).upToFirstOccurrenceOf("-", false, false);
    if (hex.length() != 8 || !hex.containsOnly("0123456789abcdef")) return 0;
    return static_cast<std::uint32_t>(hex.getHexValue32());
}

// Formats and versions spell names a little differently: "Pro-Q 3", "Pro-Q3 (x64)".
juce::String normalised(const std::string& text) {
    const auto lower = toJuce(text).toLowerCase().replace("(x64)", "").replace("(64 bit)", "");
    juce::String out;
    for (auto c = lower.getCharPointer(); !c.isEmpty(); ++c)
        if (juce::CharacterFunctions::isLetterOrDigit(*c) || *c > 127) out += juce::String::charToString(*c);
    return out;
}

// "FabFilter" and "FabFilter Software Instruments" are the same company. An unknown vendor matches all.
bool sameVendor(const std::string& a, const std::string& b) {
    const auto x = normalised(a), y = normalised(b);
    return x.startsWith(y) || y.startsWith(x);
}

int formatRank(const std::string& format) noexcept {
    static constexpr const char* kBestFirst[] = {"VST3", "AudioUnit", "LV2", "VST"};
    int rank = 0;
    for (const auto* f : kBestFirst) {
        if (format == f) return rank;
        ++rank;
    }
    return rank;
}

PluginInfo makeInfo(const ScannedPlugin& p) {
    const auto& d = p.description;
    PluginInfo info;
    info.ref = {fromJuce(d.pluginFormatName), pluginIdentifier(d), fromJuce(d.name), fromJuce(d.manufacturerName), fromJuce(d.version), fromJuce(d.fileOrIdentifier)};
    info.category = fromJuce(d.category);
    info.isInstrument = d.isInstrument;
    info.numInputs = d.numInputChannels;
    info.numOutputs = d.numOutputChannels;
    info.isNoteEffect = p.isNoteEffect;
    return info;
}

std::string text(const Json& json, const char* key) {
    const auto it = json.find(key);
    return it != json.end() && it->is_string() ? it->get<std::string>() : std::string();
}

template <class T>
T number(const Json& json, const char* key) {
    const auto it = json.find(key);
    return it != json.end() && it->is_number_integer() ? it->get<T>() : T{};
}

bool flag(const Json& json, const char* key) {
    const auto it = json.find(key);
    return it != json.end() && it->is_boolean() && it->get<bool>();
}

std::vector<std::string> strings(const Json& json, const char* key) {
    std::vector<std::string> out;
    if (const auto it = json.find(key); it != json.end() && it->is_array())
        for (const auto& s : *it)
            if (s.is_string()) out.push_back(s.get<std::string>());
    return out;
}

}  // namespace

std::string pluginIdentifier(const juce::PluginDescription& d) {
    return fromJuce(d.pluginFormatName + "-" + juce::String::toHexString(static_cast<int>(classId(d))).paddedLeft('0', 8) + "-" + d.name);
}

int compareVersions(const std::string& a, const std::string& b) noexcept {
    // Walks both texts number by number, so that 1.10 is newer than 1.9.
    const auto next = [](const std::string& s, std::size_t& i) {
        while (i < s.size() && !std::isdigit(static_cast<unsigned char>(s[i]))) ++i;
        std::int64_t v = 0;
        for (; i < s.size() && std::isdigit(static_cast<unsigned char>(s[i])); ++i) v = std::min<std::int64_t>(v * 10 + (s[i] - '0'), 1'000'000'000'000);
        return v;
    };
    std::size_t i = 0, j = 0;
    while (i < a.size() || j < b.size()) {
        const auto x = next(a, i), y = next(b, j);
        if (x != y) return x < y ? -1 : 1;
    }
    return 0;
}

Json toJson(const ScannedFile& file) {
    Json plugins = Json::array();
    for (const auto& p : file.plugins) {
        const auto& d = p.description;
        plugins.push_back({{"name", fromJuce(d.name)}, {"vendor", fromJuce(d.manufacturerName)}, {"version", fromJuce(d.version)}, {"category", fromJuce(d.category)},
                           {"uid", d.uniqueId}, {"oldUid", d.deprecatedUid}, {"instrument", d.isInstrument}, {"noteEffect", p.isNoteEffect},
                           {"inputs", d.numInputChannels}, {"outputs", d.numOutputChannels}, {"shell", d.hasSharedContainer}});
    }
    return {{"format", file.format}, {"file", file.file}, {"stamp", file.stamp}, {"error", file.error}, {"plugins", std::move(plugins)}};
}

std::optional<ScannedFile> scannedFileFromJson(const Json& json) {
    if (!json.is_object()) return std::nullopt;
    ScannedFile file{text(json, "format"), text(json, "file"), number<std::int64_t>(json, "stamp"), text(json, "error"), {}};
    const auto list = json.find("plugins");
    if (file.format.empty() || file.file.empty() || list == json.end() || !list->is_array()) return std::nullopt;
    for (const auto& j : *list) {
        if (!j.is_object() || text(j, "name").empty()) return std::nullopt;
        ScannedPlugin p;
        auto& d = p.description;
        d.pluginFormatName = toJuce(file.format);
        d.fileOrIdentifier = toJuce(file.file);
        d.name = d.descriptiveName = toJuce(text(j, "name"));
        d.manufacturerName = toJuce(text(j, "vendor"));
        d.version = toJuce(text(j, "version"));
        d.category = toJuce(text(j, "category"));
        d.uniqueId = number<int>(j, "uid");
        d.deprecatedUid = number<int>(j, "oldUid");
        d.isInstrument = flag(j, "instrument");
        d.numInputChannels = number<int>(j, "inputs");
        d.numOutputChannels = number<int>(j, "outputs");
        d.hasSharedContainer = flag(j, "shell");
        p.isNoteEffect = flag(j, "noteEffect");
        file.plugins.push_back(std::move(p));
    }
    return file;
}

void PluginCatalog::put(std::vector<ScannedFile> files) {
    for (auto& file : files) {
        FileKey key{file.format, file.file};
        files_[std::move(key)] = std::move(file);
    }
    rebuild();
}

bool PluginCatalog::forgetMissing(const std::vector<std::string>& formats, const std::set<FileKey>& present) {
    const auto before = files_.size();
    for (auto it = files_.begin(); it != files_.end();) {
        const bool searched = std::find(formats.begin(), formats.end(), it->first.first) != formats.end();
        it = searched && present.count(it->first) == 0 ? files_.erase(it) : std::next(it);
    }
    if (files_.size() == before) return false;
    rebuild();
    return true;
}

void PluginCatalog::rebuild() {
    // Entries that stay keep their address, because callers hold pointers to them.
    std::set<std::string> alive;
    for (const auto& [key, file] : files_) {
        for (const auto& p : file.plugins) {
            auto info = makeInfo(p);
            const auto id = info.ref.identifier;
            info.favourite = favourites_.count(id) > 0;
            auto& entry = entries_[id];
            if (!alive.insert(id).second && compareVersions(info.ref.version, entry.info.ref.version) <= 0) continue;
            entry = {std::move(info), p.description};
        }
    }
    for (auto it = entries_.begin(); it != entries_.end();) it = alive.count(it->first) ? std::next(it) : entries_.erase(it);
}

const PluginCatalog::Entry* PluginCatalog::find(const std::string& identifier) const {
    const auto it = entries_.find(identifier);
    return it != entries_.end() ? &it->second : nullptr;
}

const PluginCatalog::Entry* PluginCatalog::resolve(const PluginRef& ref) const {
    if (const auto* exact = find(ref.identifier)) return exact;

    if (const auto id = classIdOf(ref); id != 0)
        for (const auto& [key, entry] : entries_)
            if (entry.info.ref.format == ref.format && classId(entry.description) == id) return &entry;

    const auto name = normalised(ref.name);
    if (name.isEmpty()) return nullptr;
    const Entry* best = nullptr;
    const auto better = [&](const Entry& a, const Entry& b) {
        // Same format first: only there can the plug-in read the state saved in the song.
        const auto rank = [&](const Entry& e) { return e.info.ref.format == ref.format ? -1 : formatRank(e.info.ref.format); };
        return rank(a) != rank(b) ? rank(a) < rank(b) : compareVersions(a.info.ref.version, b.info.ref.version) > 0;
    };
    for (const auto& [key, entry] : entries_)
        if (normalised(entry.info.ref.name) == name && sameVendor(entry.info.ref.vendor, ref.vendor) && (!best || better(entry, *best))) best = &entry;
    return best;
}

void PluginCatalog::setFavourite(const std::string& identifier, bool on) {
    if (on) favourites_.insert(identifier);
    else favourites_.erase(identifier);
    if (const auto it = entries_.find(identifier); it != entries_.end()) it->second.info.favourite = on;
}

Json PluginCatalog::toJson() const {
    Json files = Json::array();
    for (const auto& [key, file] : files_) files.push_back(host::toJson(file));
    return {{"version", kFileVersion}, {"folders", folders}, {"favourites", favourites_}, {"files", std::move(files)}};
}

void PluginCatalog::fromJson(const Json& json) {
    files_.clear();
    favourites_.clear();
    folders.clear();
    if (json.is_object()) {
        folders = strings(json, "folders");
        for (auto& id : strings(json, "favourites")) favourites_.insert(std::move(id));
        if (const auto it = json.find("files"); it != json.end() && it->is_array() && number<int>(json, "version") == kFileVersion)
            for (const auto& j : *it)
                if (auto file = scannedFileFromJson(j)) files_[{file->format, file->file}] = std::move(*file);
    }
    rebuild();
}

}  // namespace bitlody::host
