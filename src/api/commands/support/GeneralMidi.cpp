#include "api/commands/support/GeneralMidi.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

namespace bitlody::cmd {

namespace {

// The sixteen families of General MIDI with eight sounds each: words that describe presets for them, the most fitting
// first, and the sound that stands for the family.
struct Family {
    std::array<const char*, 3> words;
    int usual;
};
constexpr Family kFamilies[16] = {
    {{"keys", "pluck", ""}, 4},             // piano
    {{"bell", "mallet", "pluck"}, 11},      // chromatic percussion
    {{"organ", "keys", ""}, 16},            // organ
    {{"guitar", "pluck", ""}, 27},          // guitar
    {{"bass", "", ""}, 38},                 // bass
    {{"strings", "pad", ""}, 48},           // strings
    {{"strings", "choir", "pad"}, 50},      // ensemble
    {{"brass", "lead", ""}, 62},            // brass
    {{"reed", "lead", ""}, 65},             // reed
    {{"flute", "lead", ""}, 73},            // pipe
    {{"lead", "", ""}, 80},                 // synth lead
    {{"pad", "", ""}, 89},                  // synth pad
    {{"fx", "pad", ""}, 99},                // synth effects
    {{"pluck", "", ""}, 104},               // ethnic
    {{"drums", "pluck", ""}, 112},          // percussive
    {{"fx", "", ""}, 122},                  // sound effects
};

// Words of a name in lower case, without a plural "s", numbers and brackets: "String Ensemble 1" -> string, ensemble.
std::vector<std::string> wordsOf(std::string_view name) {
    std::vector<std::string> words;
    std::string word;
    const auto close = [&] {
        if (word.size() > 3 && word.back() == 's') word.pop_back();
        // These say nothing about the sound.
        static constexpr std::string_view kEmpty[] = {"synth", "acoustic", "electric", "lead", "pad", "grand"};
        if (word.size() > 2 && std::find(std::begin(kEmpty), std::end(kEmpty), word) == std::end(kEmpty)) words.push_back(word);
        word.clear();
    };
    for (const char c : name) {
        const auto u = static_cast<unsigned char>(c);
        if (std::isalpha(u) != 0 && u < 128) word += static_cast<char>(std::tolower(u));
        else close();
    }
    close();
    return words;
}

int sharedWords(const std::vector<std::string>& a, const std::vector<std::string>& b) {
    return static_cast<int>(std::count_if(a.begin(), a.end(), [&](const std::string& w) { return std::find(b.begin(), b.end(), w) != b.end(); }));
}

// How well a preset or device fits a family: 3 for its first word, fewer for the others, 0 for none.
int familyScore(const Family& family, const std::string& category, const std::string& name) {
    const std::string text = lowerCase(category + " " + name);
    for (std::size_t i = 0; i < family.words.size(); ++i)
        if (family.words[i][0] != '\0' && text.find(family.words[i]) != std::string::npos) return 3 - static_cast<int>(i);
    return 0;
}

}  // namespace

Device instrumentFor(const MidiPart& part) {
    const DeviceSpec* best = nullptr;
    const DevicePreset* preset = nullptr;
    int score = -1;
    const auto wanted = wordsOf(gmName(part.program, part.drums));
    const Family& family = kFamilies[static_cast<std::size_t>(std::clamp(part.program, 0, 127) / 8)];
    for (const auto& spec : builtinDevices()) {
        if (spec.kind != DeviceKind::instrument) continue;
        const bool isKit = spec.noteNames && !spec.noteNames(makeDevice(spec).state.get()).empty();
        if (isKit != part.drums) continue;
        if (score < 0) {
            best = &spec;
            score = 0;
        }
        if (part.drums) break;
        for (const auto& p : spec.presets) {
            const int s = 4 * sharedWords(wanted, wordsOf(p.name)) + familyScore(family, p.category, p.name);
            if (s <= score) continue;
            best = &spec;
            preset = &p;
            score = s;
        }
    }
    if (!best) return {};
    Device d = makeDevice(*best, preset);
    if (preset) d.name = preset->name;
    return d;
}

void describeSound(Session& session, const Track& track, MidiPart& part) {
    part.drums = isDrumKit(session, track);
    if (part.drums) return;
    const Device* d = instrumentOf(session, track);
    if (!d) return;
    std::string category;
    const DeviceSpec* spec = findDeviceSpec(d->type);
    if (spec)
        for (const auto& p : spec->presets)
            if (p.name == d->name) category = p.category;
    const auto wanted = wordsOf(d->name + " " + track.name);
    int score = 0;
    for (int program = 0; program < 128; ++program) {
        const Family& family = kFamilies[static_cast<std::size_t>(program / 8)];
        const int s = 8 * sharedWords(wanted, wordsOf(gmName(program))) + 2 * familyScore(family, category, d->name + " " + track.name) + (program == family.usual ? 1 : 0);
        if (s <= score) continue;
        score = s;
        part.program = program;
    }
    if (score < 2) part.program = 80;           // a square wave: what a chip sound comes closest to
}

}  // namespace bitlody::cmd
