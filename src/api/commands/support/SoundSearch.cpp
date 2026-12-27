#include "api/commands/support/SoundSearch.h"

#include "api/commands/support/Paths.h"

#include <algorithm>
#include <array>
#include <string_view>
#include <utility>

namespace bitlody::cmd {

namespace {

struct Field {
    std::string text;
    int weight;
};

bool isGap(char c) noexcept { return c == ' ' || c == '-' || c == '_' || c == '/' || c == '(' || c == ')'; }
bool isDigit(char c) noexcept { return c >= '0' && c <= '9'; }

// How well a word fits: more as a word of its own than as a part of one.
int fit(const std::string& word, const Field& f) {
    const std::string text = lowerCase(f.text);
    int best = 0;
    for (auto at = text.find(word); at != std::string::npos; at = text.find(word, at + 1)) {
        const auto end = at + word.size();
        const bool isWord = (at == 0 || isGap(text[at - 1])) && (end == text.size() || isGap(text[end]));
        best = std::max(best, f.weight * (isWord ? 2 : 1));
    }
    return best;
}

// Every word of the request counts where it is found, in its own right or by what it means. Hits with more of the
// words come first; 0 = has none of them.
int rate(const SearchWords& words, const std::vector<Field>& fields) {
    if (words.empty()) return 1;
    int score = 0, found = 0;
    for (const auto& spellings : words) {
        int best = 0;
        for (const auto& w : spellings)
            for (const auto& f : fields) best = std::max(best, fit(w, f));
        score += best;
        found += best > 0 ? 1 : 0;
    }
    return found == 0 ? 0 : score + 100 * found;
}

}  // namespace

SearchWords searchWords(const std::string& query) {
    // Words that people use for things that are called differently here.
    static constexpr std::pair<const char*, const char*> kMeans[] = {
        {"8-bit", "chip"}, {"8bit", "chip"}, {"16-bit", "chip"}, {"chiptune", "chip"}, {"nes", "chip"}, {"gameboy", "chip"}, {"retro", "chip"}, {"像素", "chip"}, {"8位", "chip"}, {"芯片", "chip"}, {"drumkit", "drums"}, {"percussion", "drum"},
        {"equalizer", "eq"}, {"equaliser", "eq"}, {"echo", "delay"}, {"distortion", "saturator"}, {"overdrive", "saturator"}, {"sidechain", "duck"}, {"vinyl", "lofi"}, {"guitar", "pluck"}, {"rhodes", "electric piano"}};
    std::string text = lowerCase(query);
    for (const char* bits : {"8 bit", "16 bit"})
        if (const auto at = text.find(bits); at != std::string::npos) text[text.find(' ', at)] = '-';
    SearchWords out;
    std::string word;
    const auto finish = [&] {
        if (word.empty()) return;
        std::vector<std::string> spellings{word};
        for (const auto& [said, meant] : kMeans)
            if (word == said) spellings.emplace_back(meant);
        if (std::find(out.begin(), out.end(), spellings) == out.end()) out.push_back(std::move(spellings));
        word.clear();
    };
    for (const char c : text) {
        if (std::string_view(" ,;:/\t\"").find(c) != std::string_view::npos) finish();
        else word += c;
    }
    finish();
    return out;
}

std::vector<SoundHit> searchSounds(Session& session, PresetStore& presets, const SearchWords& words, std::optional<DeviceKind> kind) {
    std::vector<SoundHit> hits;
    const auto wanted = [&](DeviceKind k) { return !kind || *kind == k; };
    for (const auto& d : builtinDevices()) {
        if (!wanted(d.kind)) continue;
        const bool instrument = d.kind == DeviceKind::instrument;
        if (const int score = rate(words, {{d.name, 6}, {d.type, 6}, {d.nameZh, 6}, {d.category, 4}, {d.categoryZh, 4}, {d.help, 1}}); score > 0) hits.push_back({score + 3, d.type, toString(d.kind), d.help, instrument});
        if (words.empty()) continue;
        for (const auto& p : d.presets)
            if (const int score = rate(words, {{p.name, 8}, {p.nameZh, 8}, {p.category, 5}, {p.categoryZh, 5}, {d.name, 2}, {d.type, 2}, {d.nameZh, 2}}); score > 0) hits.push_back({score, d.type + ": " + p.name, "preset", p.category, instrument});
    }
    for (const auto& p : presets.all()) {
        const auto* spec = findDeviceSpec(p.device.type);
        const auto* info = p.device.isPlugin() ? session.engine().plugins().resolve(p.device.plugin) : nullptr;
        const auto own = spec ? std::optional(spec->kind) : info ? std::optional(kindOf(*info)) : std::nullopt;
        if (kind && own != kind) continue;
        if (const int score = rate(words, {{p.name, 8}, {p.category, 5}, {deviceKindText(p.device), 2}}); score > 0)
            hits.push_back({score + 2, (p.device.isPlugin() ? p.device.plugin.name : p.device.type) + ": " + p.name, "preset", "saved by the user", own == DeviceKind::instrument});
    }
    for (const auto& info : session.engine().plugins().plugins())
        if (wanted(kindOf(info)))
            if (const int score = rate(words, {{info.ref.name, 8}, {info.ref.vendor, 4}, {info.category, 4}}); score > 0)
                hits.push_back({score + (info.favourite ? 4 : 0), info.ref.name, "plugin", std::string(info.isInstrument ? "instrument" : info.isNoteEffect ? "note effect" : "effect") + " by " + info.ref.vendor + ", " + info.ref.format, info.isInstrument});
    std::stable_sort(hits.begin(), hits.end(), [](const SoundHit& a, const SoundHit& b) { return a.score > b.score; });
    // What has only a part of the words is of no use next to something that has all of them.
    if (!hits.empty() && hits.front().score >= 100 * static_cast<int>(words.size()) && words.size() > 1) {
        const auto weak = std::find_if(hits.begin(), hits.end(), [&](const SoundHit& h) { return h.score < 100 * static_cast<int>(words.size()); });
        if (weak - hits.begin() >= 5) hits.erase(weak, hits.end());
    }
    return hits;
}

std::vector<SoundHit> searchLibraryFiles(const std::vector<SampleFile>& files, const SearchWords& words, const std::string& kind) {
    std::vector<SoundHit> hits;
    if (words.empty() && kind != "instrument_file") return hits;
    for (const auto& f : files) {
        const bool kontakt = f.file.hasFileExtension("nki");
        const bool vst = f.file.hasFileExtension("vstpreset");
        const bool instrument = kontakt || vst || f.file.hasFileExtension("sf2");
        if (!kind.empty() && (kind == "instrument_file") != instrument) continue;
        const auto device = kontakt ? "Kontakt VST3 (requires a preset_save association)" : vst ? "the matching VST3 instrument" : "soundfont";
        const int score = rate(words, {{f.path, 3}, {fromJuce(f.file.getFileNameWithoutExtension()), 6}, {instrument ? device : "", 2}});
        if (score <= 0) continue;
        if (instrument) hits.push_back({score, pathText(f.file), "instrument_file", std::string("instrument_load on ") + device, true});
        else hits.push_back({score, pathText(f.file), "sample", {}, false});
    }
    std::stable_sort(hits.begin(), hits.end(), [](const SoundHit& a, const SoundHit& b) { return a.score > b.score; });
    return hits;
}

const DeviceSpec* similarBuiltin(std::string_view name) {
    static constexpr std::pair<const char*, const char*> kSimilar[] = {
        {"vital", "poly"}, {"serum", "poly"}, {"massive", "poly"}, {"sylenth", "poly"}, {"diva", "poly"}, {"phase plant", "poly"}, {"pigments", "poly"}, {"spire", "poly"}, {"nexus", "poly"}, {"surge", "poly"}, {"dexed", "fm"}, {"fm8", "fm"},
        {"operator", "fm"}, {"magical 8bit", "chip"}, {"chipsounds", "chip"}, {"famisynth", "chip"}, {"kontakt", "sampler"}, {"battery", "drums"}, {"addictive", "drums"}, {"pro-q", "eq"}, {"equal", "eq"}, {"pro-c", "compressor"}, {"1176", "compressor"},
        {"la-2a", "compressor"}, {"pro-l", "limiter"}, {"ozone", "limiter"}, {"valhalla", "reverb"}, {"raum", "reverb"}, {"blackhole", "reverb"}, {"echoboy", "delay"}, {"decapitator", "saturator"}, {"saturn", "saturator"}, {"rc-20", "lofi"}, {"ott", "compressor"}};
    // Short names only as whole words: there is an "ott" in every "bottom".
    const std::string wanted = lowerCase(name);
    for (const auto& [known, type] : kSimilar) {
        const std::string_view brand(known);
        for (auto at = wanted.find(brand); at != std::string::npos; at = wanted.find(brand, at + 1)) {
            const auto end = at + brand.size();
            if ((at == 0 || isGap(wanted[at - 1])) && (brand.size() > 4 || end == wanted.size() || isGap(wanted[end]) || isDigit(wanted[end]))) return findDeviceSpec(type);
        }
    }
    return nullptr;
}

}  // namespace bitlody::cmd
